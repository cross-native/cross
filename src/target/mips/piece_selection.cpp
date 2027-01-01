// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// The ABI assignment of the integer `in` parameter that `value` captures
// whole, when the ABI carries it in several pieces.
const ArgumentAssignment* MachineLowerer::piece_parameter(
    const machine::Function& function, const SignatureLayout& layout,
    const machine::Instruction& value) const {
    if (value.opcode != Opcode::Parameter || value.input_projection ||
        value.operands.empty() || value.defs.size() != 1) {
        return nullptr;
    }
    const auto& entity = hir_.function(function.source);
    const auto* index =
        std::get_if<machine::ImmediateOperand>(&value.operands[0]);
    if (!index || index->value >= entity.parameters.size() ||
        index->value >= layout.call.arguments.size()) {
        return nullptr;
    }
    const auto& parameter = entity.parameters[index->value];
    const auto& assignment = layout.call.arguments[index->value];
    if (parameter.mode != ParameterMode::In ||
        is_aggregate(hir_, parameter.type) ||
        is_floating(hir_, parameter.type) || assignment.indirect ||
        assignment.pieces.size() < 2 ||
        type_bits(hir_, parameter.type) != value.defs.front().mode.bits) {
        return nullptr;
    }
    return &assignment;
}

// The function's own ABI interface, when its model classifies it.
std::optional<ManagedSignatureLayout> MachineLowerer::own_interface_layout(
    const machine::Function& function) const {
    const auto& entity = hir_.function(function.source);
    const auto* abi =
        managed_abi_model(hir_, entity, subtarget_, options_);
    return abi ? classify_function_interface(entity, *abi)
               : std::optional<ManagedSignatureLayout>{};
}

// A scalar integer result that its ABI carries in several register
// pieces, while one register holds the whole value, returns piece by
// piece: one truncation per piece of the bits the piece carries, which
// narrow_bit_ranges may then take from narrower values.
bool MachineLowerer::split_boundary_results(machine::Function& function) {
    const auto& entity = hir_.function(function.source);
    if (naked_ || is_void(hir_, entity.result_type) ||
        is_floating(hir_, entity.result_type) ||
        is_aggregate(hir_, entity.result_type) ||
        is_vector(hir_, entity.result_type)) {
        return false;
    }
    const auto layout = own_interface_layout(function);
    if (!layout || layout->results.size() != 1) return false;
    const auto& result = layout->results.front();
    const auto bits = type_bits(hir_, entity.result_type);
    const auto order = subtarget_.target().data_layout.byte_order;
    const unsigned register_bits =
        subtarget_.has_feature(Feature::Mips3) ? 64U : 32U;
    if (result.indirect || result.pieces.size() < 2 ||
        bits > register_bits ||
        std::any_of(result.pieces.begin(), result.pieces.end(),
                    [&](const ValuePiece& piece) {
                        return (piece.location.kind == LocationKind::Register &&
                                !gpr_id(piece.location.reg)) ||
                            piece.value_bits == 0 ||
                            piece.value_bits >= bits ||
                            effective_piece_offset(piece, bits, order) +
                                    piece.value_bits > bits;
                    })) {
        return false;
    }
    const machine::IntegerMode mode{static_cast<std::uint16_t>(bits)};
    bool changed = false;
    for (auto& block : function.blocks) {
        if (block.instructions.empty()) continue;
        auto returned = block.instructions.back();
        if (returned.kind != machine::InstructionKind::Return ||
            returned.uses.size() != 1 ||
            returned.result_composition !=
                machine::ResultComposition::None) {
            continue;
        }
        auto source = returned.uses.front();
        if (source.kind != machine::RegisterKind::Virtual ||
            source.id >= function.virtual_register_classes.size() ||
            function.virtual_register_classes[source.id] !=
                machine::VirtualRegisterClass::Integer) {
            continue;
        }
        // A call's result returned as is may leave as a tail call.
        if (block.instructions.size() >= 2) {
            const auto& previous =
                block.instructions[block.instructions.size() - 2];
            if (previous.kind == machine::InstructionKind::Call &&
                previous.defs.size() == 1 &&
                previous.defs.front() == source) {
                continue;
            }
        }
        std::vector<machine::Instruction> added;
        const auto add = [&](Opcode opcode, machine::Register input,
                             machine::IntegerMode output_mode,
                             std::optional<std::uint64_t> amount) {
            const auto output = create_integer_temporary(
                function, output_mode, returned.location, "result.piece");
            auto value = target_instruction(opcode, returned.location);
            value.inline_site = returned.inline_site;
            value.operands = {register_operand(input)};
            if (amount) {
                value.operands.push_back(
                    immediate_operand(*amount, 0, machine::i32));
            }
            value.uses = {input};
            value.defs = {output};
            added.push_back(std::move(value));
            return output;
        };
        if (returned.result_extension != machine::ExtensionKind::None) {
            source = add(returned.result_extension ==
                                 machine::ExtensionKind::Zero
                             ? Opcode::Zext
                             : Opcode::Sext,
                         source, mode, std::nullopt);
        }
        if (source.mode != mode) continue;
        std::vector<machine::Register> pieces;
        for (const auto& piece : result.pieces) {
            const auto offset = effective_piece_offset(piece, bits, order);
            const auto from = offset == 0
                ? source
                : add(Opcode::ShrU, source, mode, offset);
            pieces.push_back(add(Opcode::Trunc, from,
                                 {piece.value_bits}, std::nullopt));
        }
        (void)place_result_pieces(pieces, result.pieces, returned, added);
        block.instructions.pop_back();
        for (auto& value : added) {
            block.instructions.push_back(std::move(value));
        }
        block.instructions.push_back(std::move(returned));
        changed = true;
    }
    return changed;
}

// TRUNC.W is signed. Only the upper half of the unsigned range
// subtracts the bias, so the untaken conversion cannot affect FCSR.
bool MachineLowerer::split_unsigned_conversions(machine::Function& function) {
    if (!subtarget_.has_feature(Feature::Mips2)) return false;
    bool changed = false;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        auto& block = function.blocks[b];
        const auto point = std::ranges::find_if(block.instructions, [&](const auto& op) {
            return op.opcode == Opcode::Fptoui && op.defs.size() == 1 && op.uses.size() == 1 &&
                   op.defs.front().mode.bits == 32 && (naked_ || (assigned_gpr(function, op.defs.front()) &&
                   (op.uses.front().kind == machine::RegisterKind::Physical ||
                    machine::storage_register(function, op.uses.front().id))));
        });
        if (point == block.instructions.end()) continue;
        const auto op = *point;
        const auto src = op.uses.front(), dst = op.defs.front();
        const auto temp = [&](machine::IntegerMode mode, unsigned unit) {
            if (naked_) return unit >= fpr_physical_base
                ? create_floating_temporary(function, op.location, "convert", mode)
                : create_integer_temporary(function, mode, op.location, "convert");
            const auto id = static_cast<std::uint32_t>(function.virtual_registers.size());
            function.virtual_registers.push_back(mode);
            function.virtual_register_classes.push_back(unit >= fpr_physical_base ?
                machine::VirtualRegisterClass::Floating : machine::VirtualRegisterClass::Integer);
            function.virtual_register_assignments.push_back(machine::PhysicalRegisterId{unit});
            function.rematerialized_immediates.push_back(std::nullopt);
            return machine::Register::virtual_register({id}, mode);
        };
        const auto make_block = [&](unsigned extra) {
            machine::Block part;
            part.id = {static_cast<std::uint32_t>(function.blocks.size() + extra)};
            part.location = op.location;
            part.origins = block.origins;
            part.reachable = block.reachable;
            part.cold = block.cold;
            return part;
        };
        auto low = make_block(0), high = make_block(1), join = make_block(2);
        const auto emit = [&](machine::Block& part, machine::Instruction insn) {
            insn.location = op.location;
            insn.inline_site = op.inline_site;
            insn.take_debug_place(op);
            part.instructions.push_back(std::move(insn));
        };
        join.successors = block.successors;
        join.prediction = std::exchange(block.prediction, std::nullopt);
        join.predecessors = {low.id, high.id};
        low.predecessors = high.predecessors = {block.id};
        low.successors = high.successors = {join.id};
        const auto output = naked_ ? 0U : dst.kind == machine::RegisterKind::Physical ? dst.id :
            machine::storage_register(function, dst.id)->value;
        const auto limit_unit = release6(subtarget_) && release6_condition_fpr(subtarget_) == "f4" ? 2U : 4U;
        const auto bias = temp(src.mode, fpr_physical_base + limit_unit);
        const auto left = temp(machine::i32, output), right = temp(machine::i32, output);
        const auto adjusted = temp(src.mode, fpr_physical_base + 2), truncated = temp(machine::i32, staging_gpr(function, 0).value);
        const auto sign = temp(machine::i32, staging_gpr(function, 1).value);
        auto phi = target_instruction(Opcode::Phi, op.location);
        phi.defs = {dst};
        phi.uses = {left, right};
        phi.operands = {block_operand(low.id), register_operand(left),
                        block_operand(high.id), register_operand(right)};
        emit(join, std::move(phi));
        join.instructions.insert(join.instructions.end(), std::make_move_iterator(point + 1),
                                 std::make_move_iterator(block.instructions.end()));
        block.instructions.erase(point, block.instructions.end());
        block.instructions.shrink_to_fit();
        auto constant = target_instruction(Opcode::Fconstant, op.location);
        constant.defs = {bias};
        constant.operands = {immediate_operand(src.mode.bits == 32 ? 0x4f000000ULL :
                                               0x41e0000000000000ULL, 0, src.mode)};
        emit(block, std::move(constant));
        machine::Instruction branch;
        branch.kind = machine::InstructionKind::ConditionalBranch;
        branch.condition_predicate = Opcode::FcmpLt;
        branch.uses = {src, bias};
        branch.operands = {register_operand(src), block_operand(low.id), block_operand(high.id)};
        branch.has_side_effects = op.has_side_effects;
        emit(block, std::move(branch));
        block.successors = {low.id, high.id};
        auto lower = register_instruction(Opcode::Fptosi, left, {src}, op.location);
        lower.has_side_effects = op.has_side_effects;
        emit(low, std::move(lower));
        auto sub = register_instruction(Opcode::Fsub, adjusted, {src, bias}, op.location);
        sub.has_side_effects = op.has_side_effects;
        emit(high, std::move(sub));
        auto upper = register_instruction(Opcode::Fptosi, truncated, {adjusted}, op.location);
        upper.has_side_effects = op.has_side_effects;
        emit(high, std::move(upper));
        emit(high, constant_instruction(sign, 0x80000000, op.location));
        emit(high, register_instruction(Opcode::Xor, right, {truncated, sign}, op.location));
        machine::Instruction jump;
        jump.kind = machine::InstructionKind::Branch;
        jump.operands = {block_operand(join.id)};
        emit(low, jump);
        emit(high, jump);
        for (const auto successor : join.successors) {
            auto& succ = function.blocks[successor.value];
            std::replace(succ.predecessors.begin(), succ.predecessors.end(), block.id, join.id);
            for (auto& inst : succ.instructions) {
                if (!phi_instruction(inst)) continue;
                for (auto& field : inst.operands)
                    if (auto* from = std::get_if<machine::BlockOperand>(&field); from && from->target == block.id)
                        from->target = join.id;
            }
        }
        const auto at = std::ranges::find(function.layout, block.id);
        if (at != function.layout.end()) function.layout.insert(at + 1, {low.id, high.id, join.id});
        function.blocks.push_back(std::move(low));
        function.blocks.push_back(std::move(high));
        function.blocks.push_back(std::move(join));
        changed = true;
    }
    return changed;
}

// FPXX lacks an instruction that moves the upper half of a D register.
// Use an aligned private transfer cell, with explicit endian offsets.
// Other configurations keep the two-word projection for late selection.
bool MachineLowerer::split_floating_words(machine::Function& function) {
    if (naked_) return false;
    bool changed = false;
    std::optional<machine::StackSlotId> cell;
    for (auto& block : function.blocks) {
        Instructions code;
        for (auto& value : block.instructions) {
            const auto before = code.size();
            const auto loc = value.location;
            const auto temp = [&](unsigned bits) {
                return create_integer_temporary(function, {static_cast<std::uint16_t>(bits)}, loc, "float.bits");
            };
            const auto transfer = [&](machine::Register dst, std::vector<machine::Register> src,
                                      std::optional<unsigned> projection = {}) {
                auto cast = target_instruction(Opcode::Freinterpret, loc);
                cast.defs = {dst};
                cast.uses = std::move(src);
                for (const auto use : cast.uses) cast.operands.push_back(register_operand(use));
                if (projection) cast.input_projection = machine::ValueProjection{
                    static_cast<std::uint16_t>(*projection), 32};
                if (fpr_words_through_memory(subtarget_) && (projection || cast.uses.size() == 2)) {
                    const auto area = transfer_area(cell, "$fp.words", 0, 8, 8, loc);
                    const auto hi = subtarget_.target().data_layout.byte_order == ByteOrder::Big ? 0U : 4U;
                    if (projection) {
                        access_record(area, 0, cast.uses.front(), false, false, loc, code);
                        access_record(area, *projection ? hi : 4U - hi, dst, true, false, loc, code);
                    } else {
                        access_record(area, 4U - hi, cast.uses[0], false, false, loc, code);
                        access_record(area, hi, cast.uses[1], false, false, loc, code);
                        access_record(area, 0, dst, true, false, loc, code);
                    }
                } else code.push_back(std::move(cast));
            };
            if (value.opcode == Opcode::FnegSign && value.defs.front().mode.bits == 64 &&
                !subtarget_.has_feature(Feature::Mips3)) {
                const auto src = value.uses.front(), dst = value.defs.front();
                const bool pair = src.mode.bits == 64 && !subtarget_.has_feature(Feature::Mips3);
                const auto width = pair ? 32U : src.mode.bits;
                const auto bits = temp(width), mask = temp(width), flipped = temp(width);
                transfer(bits, {src}, pair ? std::optional<unsigned>(32) : std::nullopt);
                code.push_back(constant_instruction(mask, std::uint64_t{1} << (width - 1), loc));
                code.push_back(register_instruction(Opcode::Xor, flipped, {bits, mask}, loc));
                if (pair) {
                    const auto low = temp(32);
                    transfer(low, {src}, 0);
                    transfer(dst, {low, flipped});
                } else transfer(dst, {flipped});
            } else if (value.opcode == Opcode::Freinterpret && fpr_words_through_memory(subtarget_) &&
                       (value.input_projection || value.uses.size() == 2)) {
                transfer(value.defs.front(), value.uses, value.input_projection
                    ? std::optional<unsigned>(value.input_projection->bit_offset) : std::nullopt);
            } else {
                code.push_back(std::move(value));
                continue;
            }
            changed = true;
            for (auto i = before; i < code.size(); ++i) {
                code[i].inline_site = value.inline_site;
                code[i].take_debug_place(value);
            }
        }
        block.instructions = std::move(code);
    }
    return changed;
}

// Complete scalar endpoints after call forwarding and word legalization.
// Fixed output cells, when present, are additional uses of the return.
bool MachineLowerer::select_scalar_returns(machine::Function& function) {
    const auto& entity = hir_.function(function.source);
    if (is_void(hir_, entity.result_type) || is_aggregate(hir_, entity.result_type))
        return false;
    const auto layout = own_interface_layout(function);
    // Signature classification owns errors for unplaceable parameters
    // and results. A missing layout has no transport to select.
    if (!layout) return false;
    bool changed = false;
    for (auto& block : function.blocks) {
        if (block.instructions.empty()) continue;
        auto& ret = block.instructions.back();
        if (ret.kind != machine::InstructionKind::Return || ret.uses.empty() ||
            ret.uses.front().kind != machine::RegisterKind::Virtual) continue;
        if (layout->results.size() != 1 || layout->results.front().pieces.empty()) {
            diagnostics_.error(ret.location, "MIPS scalar return needs a direct ABI result");
            continue;
        }
        const auto bits = type_bits(hir_, entity.result_type);
        auto source = ret.uses.front();
        Instructions code, copies;
        if (ret.result_extension != machine::ExtensionKind::None) {
            source = record_cast(source, bits, ret.result_extension == machine::ExtensionKind::Sign
                ? Opcode::Sext : Opcode::Zext, ret.location, code);
        }
        const auto& pieces = layout->results.front().pieces;
        std::vector<machine::Register> fixed;
        if (layout->results.front().indirect) {
            access_record({register_operand(result_pointers_.front()), record_alignment(entity.result_type)},
                          0, source, false, false, ret.location, code);
        } else for (const auto& piece : pieces) {
            const auto carrier = argument_piece(register_operand(source), piece, bits,
                pieces.size() > 1 || piece.value_bits < bits, ret.location, code);
            const auto endpoint = send_piece(carrier, piece, true, ret.location, code, copies);
            if (const auto* reg = std::get_if<machine::RegisterOperand>(&endpoint))
                fixed.push_back(reg->value);
        }
        // A register result held back for tail-call selection is now a
        // plain copy. Its source is available before the epilogue.
        if (code.empty() && copies.size() == 1 && pieces.size() == 1 &&
            copies.front().uses.front() == source) {
            forwarded_results_.insert(source.id);
        }
        fixed.insert(fixed.end(), ret.uses.begin() + 1, ret.uses.end());
        ret.uses = std::move(fixed);
        ret.operands.clear();
        for (const auto reg : ret.uses) ret.operands.push_back(register_operand(reg));
        ret.result_extension = machine::ExtensionKind::None;
        for (auto& copy : copies) code.push_back(std::move(copy));
        for (auto& part : code) {
            part.inline_site = ret.inline_site;
            part.take_debug_place(ret);
        }
        block.instructions.insert(block.instructions.end() - 1,
            std::make_move_iterator(code.begin()), std::make_move_iterator(code.end()));
        changed = true;
    }
    return changed;
}

// Whether a word piece of a value that one register holds can travel
// as its own operand or result: a register of that word moves to or
// from the piece's GPR (a sign-canonical word meets a sign-extending or
// unextended carrier), or, for an argument, stores to its stack slot.
bool MachineLowerer::separable_piece(const ValuePiece& piece, unsigned bits,
                     bool stack) const {
    const auto order = subtarget_.target().data_layout.byte_order;
    if (!subtarget_.has_feature(Feature::Mips3) || bits > 64 ||
        piece.value_bits != 32 || piece.carrier_bits != 32 ||
        piece.value_bits >= bits ||
        effective_piece_offset(piece, bits, order) + piece.value_bits >
            bits) {
        return false;
    }
    if (piece.location.kind == LocationKind::Stack) return stack;
    return piece.location.kind == LocationKind::Register &&
        gpr_id(piece.location.reg) &&
        (piece.extension == AbiExtensionKind::None ||
         piece.extension == AbiExtensionKind::Sign);
}

// Expose integer argument pieces to narrowing on calls whose record
// or variadic transport still requires the emitter's placement.
bool MachineLowerer::split_call_pieces(machine::Function& function) {
    if (naked_) return false;
    const auto order = subtarget_.target().data_layout.byte_order;
    const auto integer = [&](machine::Register value, unsigned bits) {
        return value.kind == machine::RegisterKind::Virtual &&
            value.id < function.virtual_register_classes.size() &&
            function.virtual_register_classes[value.id] ==
                machine::VirtualRegisterClass::Integer &&
            value.mode.bits == bits;
    };
    const auto scalar_integer = [&](hir::TypeId type) {
        return !is_void(hir_, type) && !is_floating(hir_, type) &&
            !is_aggregate(hir_, type) && !is_vector(hir_, type);
    };
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<machine::Instruction> rebuilt;
        rebuilt.reserve(block.instructions.size());
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            auto& call = block.instructions[index];
            const auto site = call.kind == machine::InstructionKind::Call &&
                    call.call_argument_pieces.empty() &&
                    call.result_composition ==
                        machine::ResultComposition::None
                ? classify_call_site(hir_, subtarget_, options_, call)
                : std::nullopt;
            const auto callee = site
                ? hir::call_signature(hir_, call.direct_callee,
                                      call.call_signature)
                : std::nullopt;
            if (!site || !callee ||
                site->second.call.arguments.size() !=
                    call.call_argument_types.size() ||
                call.operands.size() !=
                    call.call_argument_types.size() + 1) {
                rebuilt.push_back(std::move(call));
                continue;
            }
            const auto& layout = site->second;
            const auto add = [&](std::vector<machine::Instruction>& list,
                                 Opcode opcode, machine::Register input,
                                 machine::IntegerMode mode,
                                 std::optional<std::uint64_t> amount) {
                const auto result = create_integer_temporary(
                    function, mode, call.location, "call.piece");
                auto value = target_instruction(opcode, call.location);
                value.inline_site = call.inline_site;
                value.operands = {register_operand(input)};
                if (amount) {
                    value.operands.push_back(
                        immediate_operand(*amount, 0, machine::i32));
                }
                value.uses = {input};
                value.defs = {result};
                list.push_back(std::move(value));
                return result;
            };

            std::vector<machine::Instruction> before;
            std::vector<std::uint16_t> counts;
            std::vector<machine::Operand> operands{call.operands.front()};
            bool split_argument = false;
            for (std::size_t argument = 0;
                 argument < call.call_argument_types.size(); ++argument) {
                const auto& operand = call.operands[argument + 1];
                const auto type = call.call_argument_types[argument];
                const auto& assignment = layout.call.arguments[argument];
                const auto bits = type_bits(hir_, type);
                const auto* source =
                    std::get_if<machine::RegisterOperand>(&operand);
                const bool in = argument >= callee->parameters.size() ||
                    callee->parameters[argument].mode == ParameterMode::In;
                if (!source || !integer(source->value, bits) || !in ||
                    !scalar_integer(type) ||
                    assignment.indirect || !assignment.shadows.empty() ||
                    assignment.pieces.size() < 2 ||
                    !std::all_of(assignment.pieces.begin(),
                                 assignment.pieces.end(),
                                 [&](const ValuePiece& piece) {
                                     return separable_piece(piece, bits,
                                                            true);
                                 })) {
                    operands.push_back(operand);
                    counts.push_back(1);
                    continue;
                }
                const machine::IntegerMode mode{
                    static_cast<std::uint16_t>(bits)};
                for (const auto& piece : assignment.pieces) {
                    const auto offset =
                        effective_piece_offset(piece, bits, order);
                    const auto from = offset == 0
                        ? source->value
                        : add(before, Opcode::ShrU, source->value, mode,
                              offset);
                    operands.push_back(register_operand(
                        add(before, Opcode::Trunc, from,
                            {piece.value_bits}, std::nullopt)));
                }
                counts.push_back(static_cast<std::uint16_t>(
                    assignment.pieces.size()));
                split_argument = true;
            }

            if (split_argument) {
                call.operands = std::move(operands);
                call.call_argument_pieces = std::move(counts);
                call.uses.clear();
                for (const auto& operand : call.operands) {
                    if (const auto* value =
                            std::get_if<machine::RegisterOperand>(
                                &operand)) {
                        call.uses.push_back(value->value);
                    }
                }
            }
            changed |= split_argument;
            for (auto& value : before) rebuilt.push_back(std::move(value));
            rebuilt.push_back(std::move(call));
        }
        block.instructions = std::move(rebuilt);
    }
    return changed;
}

// A parameter that crosses calls only below one branch of the entry
// block is copied there, so the entry block can leave it in a volatile
// register and stay outside a shrink-wrapped frame. Only values the
// allocator can color are split.
bool MachineLowerer::split_entry_parameters(machine::Function& function) const {
    const auto& entity = hir_.function(function.source);
    if (!options_.register_allocation) return false;
    const auto* abi = managed_abi_model(hir_, entity, subtarget_, options_);
    if (!abi || std::ranges::none_of(function.blocks, [](const auto& block) {
            return std::ranges::any_of(block.instructions, [](const auto& instruction) {
                return instruction.kind == machine::InstructionKind::Call;
            });
        })) return false;
    // Without a preserved color, a parameter crossing a call already
    // lives in its home around the call; a copy only costs.
    const auto file = register_file(function);
    const auto own = native::call_preservation(
        file, subtarget_.target(), *abi, pic_ != PicModel::None, physical_register_id);
    const auto splittable = [&](const machine::Instruction& instruction) {
        const auto opcode = decode_opcode(instruction.opcode);
        if ((!instruction.source_parameter && opcode != Opcode::Parameter && opcode != Opcode::Fparameter) ||
            instruction.defs.size() != 1 ||
            instruction.defs.front().kind != machine::RegisterKind::Virtual) {
            return false;
        }
        const auto value = instruction.defs.front();
        const auto kind = function.virtual_register_classes[value.id];
        const auto cls = file.class_for(kind, value.mode.bits);
        return cls && std::ranges::any_of(file.classes[*cls].order, [&](auto color) {
            return file.available(color) && own.preserves(color, value.mode.bits) &&
                std::ranges::none_of(entity.clobbers, [&](const auto& name) {
                    const auto reg = physical_register_id(name);
                    return reg && reg->value >= color.first &&
                        reg->value < color.first + color.count;
                });
        });
    };
    // A parameter that the entry block's first call passes on keeps its
    // argument register up to that call.
    const bool changed = machine::split_call_arguments(function, splittable);
    if (!options_.shrink_wrap ||
        options_.unwind_model != UnwindModel::None ||
        options_.unwind_tables || options_.asynchronous_unwind_tables ||
        function.frame.elide_incoming_saves ||
        binds_variadic_state(entity) ||
        std::any_of(entity.parameters.begin(), entity.parameters.end(),
                    [](const hir::Parameter& parameter) {
                        return parameter.mode != ParameterMode::In;
                    })) {
        return changed;
    }
    // Incoming stack pieces keep the prologue at entry anyway.
    const auto layout =
        abi ? classify_function_interface(entity, *abi) : std::nullopt;
    if (!layout || !register_interface(*layout)) return changed;
    return machine::split_entry_parameters(function, splittable,
                                           phi_instruction) || changed;
}

} // namespace detail

} // namespace cross::mips
