// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_transform.hpp"
#include "middle/mir_permutation.hpp"
#include "target/abi_lowering.hpp"
#include "target/tail_transport.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/tail_calls.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::x86_64 {

machine::Register MachineLowerer::manual_register(const RegisterView& view, unsigned bits) {
    return machine::Register::physical_register(
        {view.storage_id}, {static_cast<std::uint16_t>(bits)});
}

bool MachineLowerer::manual_direct_register(const ManualBoundary& boundary) {
    return (boundary.kind == ManualBoundaryKind::DirectRegister ||
            boundary.kind == ManualBoundaryKind::RegisterPieces) && !boundary.is_x87();
}

MachineLowerer::BoundaryAddress MachineLowerer::manual_home(std::string_view name) const {
    return frame_address(std::ranges::find(current_.stack_slots, name,
                                           &machine::StackSlot::name)->id);
}

MachineLowerer::BoundaryAddress MachineLowerer::manual_stack(const ManualAbiPlan& plan, const ManualBoundary& boundary,
                                    machine::AbiStackArea area, unsigned extent) {
    auto address = abi_stack(area, manual_caller_offset(plan, boundary));
    address.extent = extent;
    return address;
}

bool MachineLowerer::manual_shared_address(const ManualParameterPlan& parameter) {
    const auto& input = parameter.input;
    const auto& output = parameter.output;
    if (input.kind != output.kind) return false;
    if (input.kind == ManualBoundaryKind::IndirectRegister)
        return input.register_view->storage_id == output.register_view->storage_id;
    return input.kind == ManualBoundaryKind::IndirectStack &&
           input.stack_offset == output.stack_offset;
}

MachineLowerer::BoundaryAddress MachineLowerer::manual_operand_home(const machine::Operand& operand) {
    if (std::holds_alternative<machine::RegisterOperand>(operand))
        return {operand, 0, true};
    return {operand};
}

std::vector<ValuePiece> MachineLowerer::manual_pieces(const ManualBoundary& boundary, unsigned bits) {
    std::vector<ValuePiece> pieces;
    const auto append = [&](const RegisterView& view, unsigned offset, unsigned width,
                            unsigned carrier, AbiExtensionKind extension, AbiExtensionKind promotion) {
        pieces.push_back({{LocationKind::Register, std::string(view.name)},
            offset, width, carrier, 0, extension, false, promotion});
    };
    if (boundary.kind == ManualBoundaryKind::RegisterPieces) {
        for (const auto& piece : boundary.register_pieces)
            append(*piece.register_view, piece.value_bit_offset, piece.value_bits,
                   piece.carrier_bits, piece.extension, piece.promotion);
    } else {
        append(*boundary.register_view, 0, bits, boundary.carrier_bits ? boundary.carrier_bits : bits,
               boundary.extension, AbiExtensionKind::None);
    }
    return pieces;
}

void MachineLowerer::manual_register_transfer(const machine::Instruction& boundary,
                              const ManualBoundary& channel, unsigned bits,
                              BoundaryAddress address, bool load,
                              std::vector<machine::Instruction>& code,
                              std::vector<machine::Register>* endpoints,
                              const RegisterView* scratch) {
    for (const auto& piece : manual_pieces(channel, bits)) {
        const auto endpoint = piece_endpoint(piece, piece_mode(piece));
        auto at = address;
        at.offset += piece.value_bit_offset / 8U;
        const auto* view = find_register_view(piece.location.reg);
        // The last piece can use a whole integer move when its padding
        // is inside the owned home.
        const auto bytes = (piece.value_bits + 7U) / 8U;
        const auto carrier = std::bit_ceil(bytes);
        const bool padded = view->register_class == RegisterClass::integer &&
            view->bit_offset == 0 && carrier != bytes && carrier <= 8 &&
            boundary_capacity(at) >= carrier &&
            piece.value_bit_offset / 8U + bytes == (bits + 7U) / 8U;
        const auto width = padded ? carrier * 8U : piece.value_bits;
        auto transfer = boundary_access(boundary, at, endpoint, width, load, &piece);
        const bool frame = std::holds_alternative<machine::StackSlotOperand>(at.base) ||
                           at.value_home;
        if (load && width == piece.value_bits && carrier != bytes && scratch && frame &&
            piece.extension == AbiExtensionKind::None && piece.promotion == AbiExtensionKind::None) {
            transfer.operands.push_back(immediate_operand(scratch->storage_id, 0, machine::i16));
            append_fixed_clobber(transfer, scratch->storage_name, machine::i64);
        }
        code.push_back(std::move(transfer));
        if (endpoints) endpoints->push_back(endpoint);
    }
}

const RegisterView* MachineLowerer::manual_piece_scratch(const ManualAbiPlan& plan) const {
    const auto endpoints = manual_call_registers(plan);
    for (const auto name : {"r11", "r10"}) {
        const auto* reg = canonical_storage_view({temps_.unit(find_register_view(name)->storage_id)});
        if (std::ranges::find(endpoints, reg->storage_name) == endpoints.end()) return reg;
    }
    return nullptr;
}

machine::Register MachineLowerer::x87_endpoint(unsigned position) {
    return machine::Register::physical_register(
        {static_cast<std::uint32_t>(find_register_view("st0")->storage_id + position)}, {80});
}

machine::Instruction MachineLowerer::manual_x87_access(const machine::Instruction& boundary,
                                       BoundaryAddress address, hir::TypeId type,
                                       unsigned depth, bool push) {
    auto access = target_instruction(push ? Opcode::AbiX87Push : Opcode::AbiX87Pop,
                                     boundary.location);
    access.inline_site = boundary.inline_site;
    add_boundary_address(access, std::move(address), "r11", push);
    access.operands.push_back(immediate_operand(type_bits(hir_, type), 0, machine::i16));
    for (unsigned position = 0; position < depth - unsigned(push); ++position)
        access.uses.push_back(x87_endpoint(position));
    for (unsigned position = 0; position < depth - unsigned(!push); ++position)
        access.defs.push_back(x87_endpoint(position));
    if (!push) access.clobbers.push_back(x87_endpoint(depth - 1));
    access.may_load = push;
    access.may_store = !push;
    access.has_side_effects = true;
    return access;
}

MachineLowerer::BoundaryAddress MachineLowerer::manual_parameter_home(const machine::Instruction& value) {
    return value.parameter_slot ? frame_address(*value.parameter_slot)
                                : value_home(value.defs.front());
}

MachineLowerer::BoundaryAddress MachineLowerer::manual_entry_snapshot(unsigned bytes, SourceLocation location,
                                      std::string name) {
    machine::StackSlot slot;
    slot.id = {static_cast<std::uint32_t>(current_.stack_slots.size())};
    slot.location = location;
    slot.size = std::max(16U, bytes);
    slot.alignment = 16;
    slot.name = std::move(name);
    const auto address = frame_address(slot.id);
    current_.stack_slots.push_back(std::move(slot));
    return address;
}

std::vector<machine::Instruction> MachineLowerer::capture_manual_entry(
    const ManualAbiPlan& plan, machine::Block& block, std::size_t count) {
    const auto boundary = target_instruction(Opcode::AbiStore, current_.location);
    std::vector<machine::Instruction> captures;
    std::vector<std::optional<std::size_t>> whole(plan.parameters.size());
    std::vector<bool> fragmented(plan.parameters.size());
    std::vector<bool> selected(count);
    for (std::size_t index = 0; index < count; ++index) {
        const auto& value = block.instructions[index];
        const auto parameter = parameter_index(value);
        if (value.parameter_byte_offset || whole[parameter])
            fragmented[parameter] = true;
        else
            whole[parameter] = index;
    }
    const auto capture_value = [&](std::vector<machine::Instruction>& code,
                                   std::size_t index, std::size_t first) {
        selected[*whole[index]] = true;
        const auto& value = block.instructions[*whole[index]];
        code.back().defs = value.defs;
        for (auto& capture : std::span(code).subspan(first)) {
            capture.source_parameter = index;
            capture.take_debug_place(value);
        }
    };
    for (unsigned position = 0; position < plan.x87.input_depth; ++position) {
        const auto index = *plan.x87.inputs[position];
        const auto direct = whole[index] && !fragmented[index];
        const auto& value = direct ? block.instructions[*whole[index]] : boundary;
        const auto home = direct ? manual_parameter_home(value)
            : manual_entry_snapshot(16, value.location, "$x87in." + std::to_string(position));
        const auto first = captures.size();
        captures.push_back(manual_x87_access(value, home, plan.parameters[index].type,
                                             plan.x87.input_depth - position, false));
        if (direct) capture_value(captures, index, first);
    }
    for (const auto& parameter : plan.parameters) {
        const auto index = parameter.parameter_index;
        if (parameter.mode != ParameterMode::Out && manual_direct_register(parameter.input) &&
            (whole[index] || fragmented[index])) {
            const auto bits = type_bits(hir_, parameter.type);
            const auto pieces = manual_pieces(parameter.input, bits);
            const auto direct = whole[index] && !fragmented[index];
            const auto& value = direct ? block.instructions[*whole[index]] : boundary;
            const auto first = captures.size();
            std::optional<machine::Register> scalar;
            if (direct && !value.parameter_slot && scalar_boundary_type(parameter.type) &&
                pieces.size() == 1 && pieces.front().value_bit_offset == 0 &&
                pieces.front().value_bits == bits &&
                find_register_view(pieces.front().location.reg)->storage_id < 32)
                scalar = scalar_endpoint(pieces.front(), value.defs.front());
            if (scalar) {
                captures.push_back(boundary_copy(value.defs.front(), *scalar, value));
                capture_value(captures, index, first);
            } else {
                const auto home = direct ? manual_parameter_home(value) : BoundaryAddress{};
                const bool needs_piece_scratch = std::ranges::any_of(pieces, [](const ValuePiece& piece) {
                    const auto bytes = (piece.value_bits + 7U) / 8U;
                    return bytes < 8 && !std::has_single_bit(bytes);
                });
                if (direct && (!needs_piece_scratch || !hard_register_boundaries_)) {
                    manual_register_transfer(value, parameter.input, bits, home, false, captures);
                    capture_value(captures, index, first);
                } else {
                    const auto snapshot = manual_entry_snapshot(value_size(hir_, parameter.type),
                        value.location, "$manualregin." + std::to_string(index));
                    manual_register_transfer(boundary, parameter.input, bits, snapshot, false, captures);
                }
            }
        }
        for (const auto& [channel, prefix] : {
                 std::pair{&parameter.input, "$paraminptr."},
                 std::pair{&parameter.output, "$paramoutptr."}}) {
            if (channel->kind == ManualBoundaryKind::IndirectRegister &&
                (channel == &parameter.input || !manual_shared_address(parameter))) {
                captures.push_back(boundary_access(boundary,
                    manual_home(prefix + std::to_string(index)), manual_register(*channel->register_view, 64),
                    64, false));
            }
        }
    }
    const auto& result = plan.result.output;
    if (result.kind == ManualBoundaryKind::IndirectRegister) {
        captures.push_back(boundary_access(boundary, manual_home("$manualresultptr"),
            manual_register(*result.register_view, 64), 64, false));
    }
    // Only these captures need a scratch. The incoming registers are
    // already saved, including pointers used solely for publication.
    const auto capture_stack_pointer = [&](const ManualBoundary& channel, const std::string& name) {
        if (channel.kind == ManualBoundaryKind::IndirectStack)
            captures.push_back(boundary_memory_copy(boundary,
                manual_stack(plan, channel, machine::AbiStackArea::Incoming),
                manual_home(name), 64));
    };
    capture_stack_pointer(result, "$manualresultptr");
    for (const auto& parameter : plan.parameters) {
        const auto index = std::to_string(parameter.parameter_index);
        capture_stack_pointer(parameter.input, "$paraminptr." + index);
        if (!manual_shared_address(parameter))
            capture_stack_pointer(parameter.output, "$paramoutptr." + index);
    }
    auto index = std::size_t{};
    const auto prefix = block.instructions.begin() + static_cast<std::ptrdiff_t>(count);
    const auto end = std::remove_if(block.instructions.begin(), prefix,
                                   [&](const auto&) { return selected[index++]; });
    block.instructions.erase(end, prefix);
    return captures;
}

MachineLowerer::BoundaryAddress MachineLowerer::manual_dereference(const machine::Instruction& boundary, BoundaryAddress pointer,
                                   std::vector<machine::Instruction>& code, unsigned extent) {
    const auto scratch = temps_(manual_register(*find_register_view("r10"), 64));
    code.push_back(boundary_access(boundary, pointer, scratch, 64, true));
    return {register_operand(scratch), 0, false, extent};
}

void MachineLowerer::select_manual_parameter(const ManualAbiPlan& plan, const machine::Instruction& value,
                             std::vector<machine::Instruction>& code) {
    const auto index = parameter_index(value);
    const auto& parameter = plan.parameters[index];
    if (parameter.mode == ParameterMode::Out) return;
    const auto& input = parameter.input;
    const auto destination = manual_parameter_home(value);
    const auto extent = value_size(hir_, parameter.type);
    BoundaryAddress from;
    if (input.is_x87())
        from = manual_home("$x87in." + std::string(input.register_view->name.substr(2)));
    else if (manual_direct_register(input))
        from = manual_home("$manualregin." + std::to_string(index));
    else if (input.is_indirect())
        from = manual_dereference(value, manual_home("$paraminptr." + std::to_string(index)), code, extent);
    else
        from = manual_stack(plan, input, machine::AbiStackArea::Incoming, extent);
    from.offset += value.parameter_byte_offset.value_or(0);
    const auto width = value.parameter_byte_offset ? value.defs.front().mode.bits
        : type_bits(hir_, parameter.type);
    auto capture = manual_memory_copy(value, from, destination, width);
    capture.defs = value.defs;
    capture.source_parameter = index;
    capture.parameter_byte_offset = value.parameter_byte_offset;
    capture.parameter_memory = value.parameter_memory;
    code.push_back(std::move(capture));
}

machine::Instruction MachineLowerer::manual_stack_rewind(const machine::Instruction& call, std::uint64_t bytes) {
    auto rewind = target_instruction(Opcode::AbiStackRewind, call.location);
    rewind.inline_site = call.inline_site;
    const auto rsp = manual_register(*find_register_view("rsp"), 64);
    rewind.uses = rewind.defs = {rsp};
    rewind.operands = {immediate_operand(bytes, 0, machine::i32)};
    rewind.has_side_effects = true;
    return rewind;
}

void MachineLowerer::select_manual_call(const ManualAbiPlan& plan, machine::Instruction call,
                        bool tail, std::vector<machine::Instruction>& code,
                        const ManualTailArguments* mandatory) {
    const auto direct_target = mandatory ? materialize_large_tail_target(call, code) : std::nullopt;
    const auto operand_home = [&](std::size_t index) {
        const auto& operand = call.operands[index + 1];
        if (index < call.call_memory_alignments.size() && call.call_memory_alignments[index]) {
            auto address = value_address(std::get<machine::RegisterOperand>(operand).value);
            address.extent = value_size(hir_, plan.parameters[index].type);
            return address;
        }
        return manual_operand_home(operand);
    };
    const auto has_result = call.result_slot || !call.defs.empty();
    const auto result_value = !call.result_slot && !call.defs.empty()
        ? std::optional{call.defs.front()} : std::nullopt;
    auto result_home = !tail && has_result ? delivery_address(call, code) : BoundaryAddress{};
    if (has_result) result_home.extent = value_size(hir_, plan.result.type);
    auto transfer = call;
    transfer.fixed_arguments = true;
    transfer.operands.resize(1);
    transfer.uses.clear();
    transfer.defs.clear();
    transfer.result_slot.reset();
    if (const auto* target = std::get_if<machine::RegisterOperand>(&transfer.operands.front()))
        transfer.uses.push_back(target->value);

    if (!tail) select_hard_register_transfers(call, code, false);
    const bool large_target = !tail && call.direct_callee && options_.code_model == CodeModel::Large;
    if (large_target) code.push_back(prepare_call(call));

    // Stack placements and address materialization can use scratch.
    // Complete them before loading any fixed register arguments.
    const auto outgoing = mandatory ? machine::AbiStackArea::Incoming : machine::AbiStackArea::Outgoing;
    const auto* scratch = manual_piece_scratch(plan);
    const auto place = [&](const ManualBoundary& channel, BoundaryAddress address,
                           unsigned bits, unsigned extent, bool registers) {
        if (channel.kind == ManualBoundaryKind::None || channel.is_x87() ||
            channel.is_register() != registers) return;
        if (channel.kind == ManualBoundaryKind::IndirectRegister) {
            const auto endpoint = manual_register(*channel.register_view, 64);
            code.push_back(boundary_address(call, address, endpoint));
            code.back().abi_copy_endpoints.push_back({endpoint.id});
            transfer.uses.push_back(endpoint);
        } else if (channel.kind == ManualBoundaryKind::IndirectStack) {
            const auto* base = std::get_if<machine::RegisterOperand>(&address.base);
            auto pointer = base ? base->value : machine::Register{};
            if (!base || address.value_home || address.offset != 0) {
                pointer = manual_register(*find_register_view("rax"), 64);
                code.push_back(boundary_address(call, address, pointer));
            }
            code.push_back(boundary_access(call, manual_stack(plan, channel, outgoing),
                                           pointer, 64, false));
        } else if (registers) {
            manual_register_transfer(call, channel, bits, address, true, code, &transfer.uses, scratch);
        } else {
            code.push_back(manual_memory_copy(call, address,
                manual_stack(plan, channel, outgoing, extent), bits));
        }
    };
    for (const bool registers : {false, true}) {
        for (const auto& parameter : plan.parameters) {
            const auto index = parameter.parameter_index;
            const auto source = operand_home(index);
            const auto* reg = std::get_if<machine::RegisterOperand>(&call.operands[index + 1]);
            const auto bits = type_bits(hir_, parameter.type);
            const auto extent = value_size(hir_, parameter.type);
            const auto channel = mandatory ? mandatory->channels[index] : std::nullopt;
            const auto copy = mandatory ? mandatory->copies[index] : std::nullopt;
            if (parameter.mode != ParameterMode::Out) {
                if (mandatory && mandatory->untouched[index]) {
                    if (registers) transfer.uses.push_back(manual_register(*parameter.input.register_view, bits));
                } else {
                    const auto input = manual_shared_address(parameter) && channel ? *channel
                        : copy.value_or(source);
                    place(parameter.input, input, reg && input.value_home
                        ? std::max<unsigned>(bits, reg->value.mode.bits) : bits, extent, registers);
                }
            }
            if (parameter.mode != ParameterMode::In && parameter.output.is_indirect() &&
                !manual_shared_address(parameter))
                place(parameter.output, channel.value_or(source), bits, extent, registers);
        }
        if (!plan.result.output.is_indirect()) continue;
        if (!tail) {
            place(plan.result.output, result_home, 64, 8, registers);
        } else if (mandatory && mandatory->result_pointer) {
            if (registers && plan.result.output.is_register()) {
                const auto endpoint = manual_register(*plan.result.output.register_view, 64);
                code.push_back(boundary_access(call, *mandatory->result_pointer, endpoint, 64, true));
                transfer.uses.push_back(endpoint);
            } else if (!registers && !plan.result.output.is_register()) {
                const auto pointer = receive_pointer(call, *mandatory->result_pointer, code, 64);
                place(plan.result.output, {register_operand(pointer)}, 64, 8, false);
            }
        } else if (registers && plan.result.output.kind == ManualBoundaryKind::IndirectRegister) {
            const auto endpoint = manual_register(*plan.result.output.register_view, 64);
            code.push_back(boundary_access(call, manual_home("$manualresultptr"), endpoint, 64, true));
            transfer.uses.push_back(endpoint);
        }
    }
    for (unsigned position = plan.x87.input_depth; position != 0; --position) {
        const auto index = *plan.x87.inputs[position - 1];
        code.push_back(manual_x87_access(call, operand_home(index), plan.parameters[index].type,
                                        plan.x87.input_depth - position + 1, true));
        transfer.uses.push_back(x87_endpoint(position - 1));
    }
    if (plan.stack.outgoing_area_size)
        transfer.uses.push_back(manual_register(*find_register_view("rsp"), 64));

    for (const auto& parameter : plan.parameters) {
        auto& channel = parameter.mode == ParameterMode::Out ? parameter.output : parameter.input;
        if (channel.is_register() && channel.kind != ManualBoundaryKind::RegisterPieces) {
            transfer.operands.push_back(register_operand(manual_register(*channel.register_view,
                channel.is_x87() ? 80U : channel.is_indirect() ? 64U : type_bits(hir_, parameter.type))));
        } else if (channel.kind == ManualBoundaryKind::RegisterPieces) {
            for (const auto& piece : manual_pieces(channel, type_bits(hir_, parameter.type)))
                transfer.operands.push_back(register_operand(piece_endpoint(piece, piece_mode(piece))));
        } else {
            transfer.operands.push_back(manual_stack(plan, channel, outgoing).base);
        }
        const auto count = channel.kind == ManualBoundaryKind::RegisterPieces ? channel.register_pieces.size() : 1U;
        transfer.call_argument_pieces.push_back(static_cast<std::uint16_t>(count));
    }

    if (tail) {
        transfer.tail_transfer = true;
        if (mandatory)
            transfer.uses.insert(transfer.uses.end(), mandatory->delivered.begin(), mandatory->delivered.end());
        if (std::holds_alternative<machine::RegisterOperand>(transfer.operands.front())) {
            const auto* view = mandatory ? mandatory->jump_register
                : manual_tail_jump_register(current_, *manual_plans_.find(current_.source), plan);
            const auto target = manual_register(*view, 64);
            code.push_back(boundary_copy(target, transfer.uses.front(), call));
            transfer.uses.front() = target;
            transfer.operands.front() = direct_target
                ? machine::Operand{*direct_target} : register_operand(target);
        }
        code.push_back(std::move(transfer));
        return;
    }

    std::vector<machine::Instruction> captures;
    if (plan.callee_cleanup && plan.stack.outgoing_area_size)
        captures.push_back(manual_stack_rewind(call, plan.stack.outgoing_area_size));
    for (unsigned position = 0; position < plan.x87.output_depth; ++position) {
        const bool result = plan.x87.result == position;
        const auto index = plan.x87.outputs[position];
        const auto type = result ? plan.result.type : plan.parameters[*index].type;
        captures.push_back(manual_x87_access(call, result ? result_home : operand_home(*index),
                                            type, plan.x87.output_depth - position, false));
        transfer.defs.push_back(x87_endpoint(position));
        if (result_value && result) captures.back().defs.push_back(*result_value);
    }
    const auto capture = [&](const ManualBoundary& channel, hir::TypeId type, BoundaryAddress address) {
        if (manual_direct_register(channel))
            manual_register_transfer(call, channel, type_bits(hir_, type), address, false,
                                     captures, &transfer.defs);
        else if (channel.kind == ManualBoundaryKind::Stack)
            captures.push_back(manual_memory_copy(call,
                manual_stack(plan, channel, outgoing, value_size(hir_, type)), address, type_bits(hir_, type)));
    };
    for (const bool registers : {true, false}) {
        for (const auto& parameter : plan.parameters) {
            if (parameter.mode != ParameterMode::In &&
                manual_direct_register(parameter.output) == registers)
                capture(parameter.output, parameter.type, operand_home(parameter.parameter_index));
        }
        if (has_result && !plan.result.output.is_x87() &&
            manual_direct_register(plan.result.output) == registers) {
            capture(plan.result.output, plan.result.type, result_home);
            if (result_value) {
                if (plan.result.output.is_indirect()) transfer.defs.push_back(*result_value);
                else captures.back().defs.push_back(*result_value);
            }
        }
    }
    if (!plan.result.indirect_result_register.empty())
        transfer.defs.push_back(manual_register(*find_register_view(plan.result.indirect_result_register), 64));
    select_hard_register_transfers(call, captures, true);
    code.push_back(std::move(transfer));
    std::move(captures.begin(), captures.end(), std::back_inserter(code));
}

void MachineLowerer::select_manual_return(const ManualAbiPlan& plan, machine::Instruction& result,
                          std::vector<machine::Instruction>& code) {
    const auto has_result = result.result_slot || !result.uses.empty();
    auto source = result.result_slot ? frame_address(*result.result_slot)
        : !has_result ? BoundaryAddress{}
        : result.returned_memory_alignment ? value_address(result.uses.front())
                                           : value_home(result.uses.front());
    if (has_result) source.extent = value_size(hir_, plan.result.type);
    result.uses.clear();
    result.operands.clear();
    result.result_slot.reset();
    result.returned_memory_alignment = 0;
    const auto cell = [&](std::size_t index) {
        return manual_home("$param." + std::to_string(index));
    };
    const auto* scratch = manual_piece_scratch(plan);
    const auto publish = [&](const ManualBoundary& channel, hir::TypeId type,
                              BoundaryAddress from, const std::string& pointer) {
        const auto bits = type_bits(hir_, type);
        if (manual_direct_register(channel))
            manual_register_transfer(result, channel, bits, from, true, code, &result.uses, scratch);
        else if (channel.kind == ManualBoundaryKind::Stack)
            code.push_back(manual_memory_copy(result, from,
                manual_stack(plan, channel, machine::AbiStackArea::Incoming, value_size(hir_, type)), bits));
        else if (channel.is_indirect())
            code.push_back(manual_memory_copy(result, from,
                manual_dereference(result, manual_home(pointer), code, value_size(hir_, type)), bits));
    };
    for (const bool registers : {false, true}) {
        for (const auto& parameter : plan.parameters) {
            const auto index = parameter.parameter_index;
            if (parameter.mode != ParameterMode::In &&
                manual_direct_register(parameter.output) == registers &&
                !parameter.output.is_x87())
                publish(parameter.output, parameter.type, cell(index),
                    (manual_shared_address(parameter) ? "$paraminptr." : "$paramoutptr.") +
                        std::to_string(index));
        }
        if (has_result && manual_direct_register(plan.result.output) == registers &&
            !plan.result.output.is_x87())
            publish(plan.result.output, plan.result.type, source, "$manualresultptr");
    }
    if (!plan.result.indirect_result_register.empty()) {
        const auto endpoint = manual_register(*find_register_view(plan.result.indirect_result_register), 64);
        code.push_back(boundary_access(result, manual_home("$manualresultptr"), endpoint, 64, true));
        result.uses.push_back(endpoint);
    }
    for (unsigned position = plan.x87.output_depth; position != 0; --position) {
        const bool ordinary = plan.x87.result == position - 1;
        const auto index = plan.x87.outputs[position - 1];
        const auto type = ordinary ? plan.result.type : plan.parameters[*index].type;
        code.push_back(manual_x87_access(result, ordinary ? source : cell(*index), type,
                                        plan.x87.output_depth - position + 1, true));
        result.uses.push_back(x87_endpoint(position - 1));
    }
    for (const auto reg : result.uses) result.operands.push_back(register_operand(reg));
    if (plan.callee_cleanup && plan.stack.outgoing_area_size) {
        result.operands.push_back(immediate_operand(plan.stack.outgoing_area_size, 0, machine::i16));
    }
}

std::optional<MachineLowerer::BoundaryAddress> MachineLowerer::tail_output_pointer(
    const ManualParameterPlan& parameter, const machine::Instruction& call,
    std::vector<machine::Instruction>& code) {
    if (!parameter.output.is_indirect()) return std::nullopt;
    const auto prefix = manual_shared_address(parameter) ? "$paraminptr." : "$paramoutptr.";
    const auto pointer = receive_pointer(call, manual_home(prefix + std::to_string(parameter.parameter_index)),
                                         code, 64);
    return BoundaryAddress{register_operand(pointer)};
}

bool MachineLowerer::same_manual_output(const ManualAbiPlan& own, const ManualBoundary& left,
                               const ManualAbiPlan& callee, const ManualBoundary& right) {
    if (left.kind != right.kind) return false;
    if (left.kind == ManualBoundaryKind::Stack)
        return manual_caller_offset(own, left) == manual_caller_offset(callee, right);
    if (left.kind == ManualBoundaryKind::DirectRegister)
        return left.register_view->storage_id == right.register_view->storage_id &&
               left.register_view->bit_offset == right.register_view->bit_offset &&
               left.extension == right.extension && left.promotion == right.promotion &&
               left.carrier_bits == right.carrier_bits;
    return left.kind == ManualBoundaryKind::RegisterPieces &&
        std::ranges::equal(left.register_pieces, right.register_pieces, [](const auto& a, const auto& b) {
            return a.register_view == b.register_view && a.value_bit_offset == b.value_bit_offset &&
                a.value_bits == b.value_bits && a.carrier_bits == b.carrier_bits &&
                a.extension == b.extension && a.promotion == b.promotion;
        });
}

std::string_view MachineLowerer::deliver_manual_tail_outputs(const ManualAbiPlan& own, const mir::ManagedValue& value,
    const machine::Instruction& call, const CallLayout& outgoing,
    std::vector<machine::Instruction>& code, std::vector<machine::Register>& delivered,
    const ManualAbiPlan* callee,
    const SignatureLayout* automatic) {
    for (const auto& slot : source_->slots) {
        if (!slot.live_on_return || !slot.source_parameter) continue;
        if (std::ranges::any_of(value.call_arguments, [&](const auto& argument) {
                return argument.cell == slot.id;
            })) continue;
        const auto& parameter = own.parameters[*slot.source_parameter];
        const auto& output = parameter.output;
        const auto bits = type_bits(hir_, parameter.type);
        const auto source = frame_address({slot.id.value});
        if (auto destination = tail_output_pointer(parameter, call, code)) {
            code.push_back(boundary_memory_copy(call, source, *destination, bits));
        } else if (output.kind == ManualBoundaryKind::Stack) {
            if (manual_caller_offset(own, output) < outgoing.used_stack_size)
                return "the callee's stack area overlaps an already delivered output";
            code.push_back(boundary_memory_copy(call, source,
                manual_stack(own, output, machine::AbiStackArea::Incoming), bits));
        } else if (manual_direct_register(output)) {
            const auto kept = dynamic_plans_.preserved_ranges(hir_, call.direct_callee, call.call_signature);
            for (const auto& piece : manual_pieces(output, bits)) {
                const auto* view = find_register_view(piece.location.reg);
                if (kept[view->storage_id].begin > view->bit_offset ||
                    kept[view->storage_id].end < view->bit_offset + piece.value_bits ||
                    (automatic && layout_uses_register(*automatic, piece.location.reg)) ||
                    (callee && std::ranges::any_of(callee->parameters, [&](const auto& p) {
                        return (p.input.register_view && shares_register_storage(*view, *p.input.register_view)) ||
                               (p.output.register_view && shares_register_storage(*view, *p.output.register_view)) ||
                               std::ranges::any_of(p.input.register_pieces, [&](const auto& in) {
                                   return shares_register_storage(*view, *in.register_view);
                               }) || std::ranges::any_of(p.output.register_pieces, [&](const auto& out) {
                                   return shares_register_storage(*view, *out.register_view);
                               });
                    }))) return "the callee would overwrite an already delivered output";
            }
            manual_register_transfer(call, output, bits, source, true, code, &delivered, manual_piece_scratch(own));
        } else {
            return "the callee cannot preserve an already delivered output";
        }
    }
    return {};
}

std::string_view MachineLowerer::prepare_manual_tail(const ManualAbiPlan& plan, const mir::ManagedValue& value,
    const machine::Instruction& call, ManualTailArguments& tail, std::vector<machine::Instruction>& code) {
    const auto* own = manual_plans_.find(current_.source);
    const auto outgoing = tail_manual_stack(plan);
    if (!plan.valid || (own && !own->valid)) return "the caller or callee manual ABI plan is invalid";
    if (const auto failure = tail_boundary_failure(call, outgoing, tail_manual_results(plan), *plan.abi_info,
            plan.callee_cleanup ? outgoing.outgoing_area_size : 0); !failure.empty()) return failure;
    if (plan.result.output.is_indirect())
        tail.result_pointer = own ? manual_home("$manualresultptr") : frame_address(selected_result_homes_.front());

    const auto& incoming = own ? tail_manual_stack(*own) : *entry_arguments();
    TailCopyStorage storage(incoming, outgoing);
    if (own) reserve_tail_outputs(*own, storage);
    std::vector<BoundaryAddress> buffers;
    if (own) {
        for (const auto& parameter : own->parameters) {
            if (parameter.mode != ParameterMode::In || !parameter.input.is_indirect()) continue;
            storage.buffers.push_back({value_size(hir_, parameter.type), storage_alignment(hir_, parameter.type)});
            buffers.push_back(manual_home("$paraminptr." + std::to_string(parameter.parameter_index)));
        }
    } else {
        for (const auto& argument : incoming.arguments) {
            if (!argument.indirect || argument.value.transport != ValueTransport::Direct) continue;
            for (const auto& piece : argument.pieces) {
                if (piece.callee_copies) continue;
                storage.buffers.push_back({(piece.indirect_value_bits + 7U) / 8U,
                    std::max(1U, argument.value.alignment_bits / 8U)});
                buffers.push_back(frame_address(tail_input_home(piece)));
            }
        }
    }
    tail.copies.resize(plan.parameters.size());
    tail.channels.resize(plan.parameters.size());
    tail.untouched.resize(plan.parameters.size());
    for (const auto& parameter : plan.parameters) {
        const auto index = parameter.parameter_index;
        const auto& argument = value.call_arguments[index];
        const auto& input = parameter.input;
        const auto bits = type_bits(hir_, parameter.type);
        auto source = manual_operand_home(call.operands[index + 1]);
        if (argument.in_memory)
            source = value_address(std::get<machine::RegisterOperand>(call.operands[index + 1]).value);
        if (parameter.mode != ParameterMode::In) {
            if (argument.cell && own) {
                const auto from = *source_->slots[argument.cell->value].source_parameter;
                const auto& original = own->parameters[from];
                tail.channels[index] = tail_output_pointer(original, call, code);
                if (parameter.output.is_indirect() ? !tail.channels[index]
                    : !same_manual_output(*own, original.output, plan, parameter.output))
                    return "caller and callee parameter output channels are incompatible";
                if (tail.channels[index] && parameter.mode == ParameterMode::InOut &&
                    manual_shared_address(parameter))
                    code.push_back(boundary_memory_copy(call, source, *tail.channels[index], bits));
            } else if (argument.value && parameter.output.is_indirect()) {
                tail.channels[index] = value_address(std::get<machine::RegisterOperand>(call.operands[index + 1]).value);
                if (parameter.mode == ParameterMode::InOut) source = *tail.channels[index];
            } else {
                return "caller and callee parameter output channels are incompatible";
            }
        }
        if (input.is_indirect() && !(tail.channels[index] && manual_shared_address(parameter))) {
            const auto available = storage.take(value_size(hir_, parameter.type), storage_alignment(hir_, parameter.type));
            if (!available) return "a by-address argument has no surviving copy storage";
            auto address = available->buffer
                ? BoundaryAddress{register_operand(receive_pointer(call, buffers[*available->buffer], code, 64))}
                : abi_stack(machine::AbiStackArea::Incoming, available->stack_offset);
            code.push_back(boundary_memory_copy(call, source, address, bits));
            tail.copies[index] = address;
        } else if (!argument.cell && parameter.mode == ParameterMode::InOut && !manual_shared_address(parameter)) {
            tail.copies[index] = source;
        }
        const auto preserved = [&](const RegisterView& view) {
            return !current_function_may_clobber(view);
        };
        if (input.register_view && !input.is_x87() && preserved(*input.register_view)) {
            const auto* from = tail_entry_parameter(*source_, argument);
            const auto* original = from && own ? &own->parameters[from->parameter_index].input : nullptr;
            const auto same = [&](const auto& piece) {
                return piece.location.kind == LocationKind::Register &&
                    same_tail_register(piece.location.reg, input.register_view->name) &&
                    piece.value_bits == bits && piece.value_bit_offset == 0 &&
                    piece.extension == input.extension && piece.promotion == input.promotion;
            };
            const bool forwards = input.kind == ManualBoundaryKind::DirectRegister &&
                (original ? original->kind == ManualBoundaryKind::DirectRegister &&
                  same_manual_output(*own, *original, plan, input)
                : from && from->parameter_index < incoming.arguments.size() &&
                  incoming.arguments[from->parameter_index].pieces.size() == 1 &&
                  same(incoming.arguments[from->parameter_index].pieces.front()));
            if (!forwards) return "a tail argument endpoint is preserved by the caller contract";
            tail.untouched[index] = true;
        }
        if (std::ranges::any_of(input.register_pieces, [&](const auto& piece) {
                return preserved(*piece.register_view);
            }) || (parameter.output.kind == ManualBoundaryKind::IndirectRegister &&
                   preserved(*parameter.output.register_view)))
            return "a tail argument endpoint is preserved by the caller contract";
    }
    if (plan.result.output.kind == ManualBoundaryKind::IndirectRegister &&
        !current_function_may_clobber(*plan.result.output.register_view))
        return "a hidden result pointer would overwrite a preserved register";
    if (own) {
        if (const auto failure = deliver_manual_tail_outputs(*own, value, call, outgoing, code,
                                                             tail.delivered, &plan);
            !failure.empty()) return failure;
    }
    if (!call.direct_callee || options_.code_model == CodeModel::Large) {
        if (own) tail.jump_register = manual_tail_jump_register(current_, *own, plan, tail.delivered);
        else {
            std::vector<machine::Register> inputs;
            for (const auto* view : manual_tail_inputs(plan))
                inputs.push_back(manual_register(*view, 64));
            tail.jump_register = tail_jump_register(inputs);
        }
        if (!tail.jump_register) return "no register can hold the target across frame restoration";
    }
    return {};
}

void MachineLowerer::select_manual_boundaries() {
    const auto* own = manual_plans_.find(current_.source);
    const auto callee_plan = [&](const machine::Instruction& call) {
        return manual_plans_.find(call.direct_callee, call.call_signature);
    };
    const auto tail_failure = [&](const auto& code, std::size_t index) {
        return tail_call_failure(hir_, manual_plans_, dynamic_plans_, subtarget_,
                                 options_, dynamic_stack_, current_, code, index);
    };
    if (!own && std::ranges::none_of(current_.blocks, [&](const machine::Block& block) {
            return std::ranges::any_of(block.instructions, [&](const machine::Instruction& value) {
                return value.kind == machine::InstructionKind::Call && callee_plan(value);
            });
        })) return;
    auto entry = std::ranges::find(current_.blocks, current_.entry, &machine::Block::id);
    std::vector<machine::Instruction> captures;
    if (own) {
        const auto count = native::hoist_entry_captures(current_, parameter_instruction);
        select_variadic_entry(captures);
        auto parameters = capture_manual_entry(*own, *entry, count);
        captures.insert(captures.end(), std::make_move_iterator(parameters.begin()),
                        std::make_move_iterator(parameters.end()));
    }
    if (own && options_.optimize_sibling_calls) {
        (void)native::duplicate_tail_returns(current_,
            [](const auto& instruction) { return instruction.opcode == Opcode::Phi; },
            [&](auto left, auto right) { return same_storage(current_, left, right); },
            [&](const auto& code, std::size_t index) {
                return callee_plan(code[index]) && tail_failure(code, index).empty();
            });
    }
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        bool tail = false;
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            auto& value = block.instructions[index];
            const auto first = code.size();
            const auto debug_state = value.debug_state, debug_order = value.debug_order;
            if (own && parameter_instruction(value)) {
                select_manual_parameter(*own, value, code);
            } else if (value.kind == machine::InstructionKind::Call &&
                       !value.fixed_arguments && callee_plan(value)) {
                if (value.must_tail) {
                    const auto& mir_block = source_->blocks[block.id.value];
                    const auto found = std::ranges::find_if(mir_block.values, [&](auto id) {
                        return source_->values[id.value].must_tail;
                    });
                    const auto& source = source_->values[found->value];
                    ManualTailArguments arguments;
                    const auto& plan = *callee_plan(value);
                    const auto failure = prepare_manual_tail(plan, source, value, arguments, code);
                    tail = failure.empty();
                    if (!tail) {
                        diagnostics_.error(value.location,
                            "x86-64 cannot satisfy musttail: " + std::string(failure));
                    } else {
                        select_manual_call(plan, std::move(value), true, code, &arguments);
                    }
                } else {
                    tail = tail_failure(block.instructions, index).empty();
                    select_manual_call(*callee_plan(value), std::move(value), tail, code);
                }
            } else if ((own || tail) && value.kind == machine::InstructionKind::Return) {
                if (tail || (!code.empty() && code.back().tail_transfer)) {
                    value.uses.clear();
                    value.operands.clear();
                    value.result_slot.reset();
                    value.returned_memory_alignment = 0;
                } else {
                    select_manual_return(*own, value, code);
                }
                code.push_back(std::move(value));
            } else {
                code.push_back(std::move(value));
            }
            for (auto& selected : std::span(code).subspan(first)) {
                selected.debug_state = debug_state;
                selected.debug_order = debug_order;
            }
        }
        block.instructions = std::move(code);
    }
    if (own) {
        auto& code = std::ranges::find(current_.blocks, current_.entry, &machine::Block::id)->instructions;
        code.insert(code.begin(), std::make_move_iterator(captures.begin()),
                                 std::make_move_iterator(captures.end()));
    }
}

} // namespace cross::x86_64
