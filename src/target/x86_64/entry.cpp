// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace cross::x86_64 {

bool MachineLowerer::parameter_instruction(
    const machine::Instruction& instruction) {
    return instruction.source_parameter ||
           (instruction.kind == machine::InstructionKind::Target && !instruction.parameter_memory &&
            (instruction.opcode == Opcode::Parameter ||
             instruction.opcode == Opcode::Fparameter ||
             instruction.opcode == Opcode::Vparameter ||
             instruction.opcode == Opcode::AggregateParameter));
}

MachineLowerer::InsertionPoints MachineLowerer::insertion_points() const {
    InsertionPoints points;
    points.after_definition.resize(current_.virtual_registers.size());
    // The stack pointer is never a scratch register.
    const auto stack = find_register_view("rsp")->storage_id;
    const auto unit = [stack](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind == machine::RegisterKind::Physical && reg.id != stack) return reg.id;
        return {};
    };
    const auto live = native::compute_liveness(current_, flags_storage.value + 1, unit, phi_instruction);
    for (const auto& block : current_.blocks) {
        const machine::Instruction* anchor = nullptr;
        const auto& code = block.instructions;
        native::walk_liveness(block, live.blocks[live.index(block.id)], unit, phi_instruction,
            [&](std::size_t i, const auto& before, const auto& after) {
                const auto& op = code[i];
                if (block.id == current_.entry) {
                    if (i + 1 == code.size())
                        points.before_entry_terminator = before == native::LiveSet{} &&
                            (!i || (!code[i - 1].must_tail && !code[i - 1].tail_transfer));
                    if (!phi_instruction(op) && !parameter_instruction(op)) {
                        points.entry.reset();
                        if (before == native::LiveSet{}) points.entry = i;
                    }
                }
                if (i + 1 == code.size() || op.tail_transfer || op.must_tail) {
                    anchor = nullptr;
                } else {
                    const auto& next = code[i + 1];
                    // Delay only across captures. A general instruction
                    // may already use the value we want to replace.
                    if (!parameter_instruction(next)) {
                        if (after == native::LiveSet{}) anchor = &op;
                        else if (next.kind != machine::InstructionKind::Copy ||
                                 next.uses.size() != 1 || !unit(next.uses.front())) anchor = nullptr;
                    }
                }
                if (op.defs.size() == 1 && op.defs.front().kind == machine::RegisterKind::Virtual)
                    points.after_definition[op.defs.front().id] = anchor;
            });
    }
    return points;
}

void MachineLowerer::insert_after(Additions& additions) {
    if (additions.empty()) return;
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        for (auto& op : block.instructions) {
            code.push_back(std::move(op));
            if (const auto found = additions.find(&op); found != additions.end())
                std::move(found->second.begin(), found->second.end(), std::back_inserter(code));
        }
        block.instructions = std::move(code);
    }
}

unsigned MachineLowerer::parameter_index(const machine::Instruction& instruction) {
    if (instruction.source_parameter) return *instruction.source_parameter;
    return static_cast<unsigned>(
        std::get<machine::ImmediateOperand>(instruction.operands.front()).value);
}

void MachineLowerer::select_variadic_entry(std::vector<machine::Instruction>& registers) {
    const auto& entity = hir_.function(current_.source);
    if (!entity.variadic || entity.variadic_bindings.empty()) return;
    const auto& abi = *abi_model(current_.abi);
    const auto marker = target_instruction(Opcode::AbiStore, current_.location);
    const auto save_bank = [&](const AbiRegisterBank& bank, BoundaryAddress address,
                               unsigned bits, unsigned stride, std::size_t first = 0) {
        address.offset += static_cast<std::int64_t>(first) * stride;
        for (std::size_t index = first; index < bank.arguments.size(); ++index) {
            const auto& spelling = bank.arguments[index];
            ValuePiece piece;
            piece.location.kind = LocationKind::Register;
            piece.location.reg = spelling;
            piece.value_bits = static_cast<std::uint16_t>(bits);
            if (!selectable_register_piece(piece)) {
                diagnostics_.error(entity.location,
                    "x86-64 cannot select a variadic save register view");
                return;
            }
            registers.push_back(boundary_access(marker, address,
                piece_endpoint(piece, piece_mode(piece)), bits, false, &piece));
            address.offset += stride;
        }
    };
    if (const auto* bank = abi_bank(abi, abi.variadic_home_bank)) {
        auto address = abi_stack(machine::AbiStackArea::Incoming, 0);
        address.offset = abi.variadic_home_base;
        const auto first = abi.variadic_home_base < 0
            ? abi_cursor_count(own_layout_->call.named_cursors, bank->cursor) : 0;
        save_bank(*bank, address, bank->register_bits, abi.variadic_home_stride, first);
    }
    const auto home = std::ranges::find(current_.stack_slots, "$variadic.save",
                                       &machine::StackSlot::name);
    if (home == current_.stack_slots.end()) return;
    for (const auto& name : abi.variadic_save_banks) {
        const auto* bank = abi_bank(abi, name);
        if (!bank) continue;
        auto address = frame_address(home->id);
        address.offset = static_cast<std::int64_t>(variadic_save_bank_offset(abi, name));
        save_bank(*bank, address, bank->register_bits, std::max(1U, bank->register_bits / 8U));
    }
}

// Delay a pointer's fixed-register read to its immediate consumer when
// the intervening captures leave the endpoint intact.
void MachineLowerer::fold_entry_pointer_captures(machine::Block& entry, std::size_t count) {
    auto& code = entry.instructions;
    const auto address_scratch = find_register_view("r11")->storage_id;
    for (std::size_t index = 0; index < count; ++index) {
        auto& copy = code[index];
        if (copy.opcode != Opcode::AbiMemoryCopy ||
            std::get<machine::ImmediateOperand>(copy.operands[2]).value)
            continue;
        auto* address = std::get_if<machine::RegisterOperand>(&copy.operands.front());
        if (!address || address->value.kind != machine::RegisterKind::Virtual) continue;
        const auto pointer = address->value;
        auto origin = index;
        while (origin > 0 && std::ranges::find(code[origin - 1].defs, pointer) == code[origin - 1].defs.end())
            --origin;
        if (origin == 0) continue;
        auto& capture = code[origin - 1];
        if (capture.kind != machine::InstructionKind::Copy ||
            capture.parameter_address || !capture.source_parameter ||
            capture.source_parameter != copy.source_parameter ||
            capture.uses.front().kind != machine::RegisterKind::Physical)
            continue;
        const auto source = capture.uses.front();
        const auto* view = canonical_storage_view({source.id});
        if (!view || view->register_class != RegisterClass::integer) continue;
        const auto overwrites = [&](machine::Register reg) {
            return reg.kind == machine::RegisterKind::Physical && reg.id == source.id;
        };
        const auto safe = [&](const machine::Instruction& instruction) {
            return (instruction.kind == machine::InstructionKind::Copy ||
                    instruction.opcode == Opcode::AbiStore ||
                    instruction.opcode == Opcode::AbiMemoryCopy ||
                    (instruction.opcode == Opcode::AbiLoad &&
                     instruction.defs.front().kind == machine::RegisterKind::Physical)) &&
                   std::ranges::none_of(instruction.defs, overwrites) &&
                   std::ranges::none_of(instruction.clobbers, overwrites);
        };
        if (!std::ranges::all_of(std::span(code).subspan(origin, index - origin), safe))
            continue;
        std::erase_if(copy.clobbers, [&](machine::Register reg) {
            return reg.id == address_scratch;
        });
        if (std::ranges::any_of(copy.clobbers, overwrites)) {
            append_fixed_clobber(copy, "r11", machine::i64);
            continue;
        }
        address->value = source;
        copy.abi_copy_endpoints = capture.abi_copy_endpoints;
        std::ranges::replace(copy.uses, pointer, source);
        code.erase(code.begin() + static_cast<std::ptrdiff_t>(origin - 1));
        --index;
        --count;
    }
}

// A wrapper with a single use of the incoming result pointer can
// capture it in a virtual register like any other register parameter.
// A named result still needs the stable home used by its debug entry.
bool MachineLowerer::capture_forwarded_pointer(machine::Block& entry, std::size_t parameters,
                               const ValuePiece& piece, const machine::Instruction& boundary,
                               std::vector<machine::Instruction>& registers) {
    if (!result_pointer_home_ || current_.blocks.size() != 1 || !options_.register_allocation ||
        piece.location.kind != LocationKind::Register || piece.value_bits != 64 ||
        fixed_piece_access(piece) ||
        std::ranges::any_of(current_.stack_slots, [&](const auto& slot) {
            return slot.address_home == result_pointer_home_;
        })) return false;
    auto& code = entry.instructions;
    if (code.size() < 2 || !code[code.size() - 2].forwards_result) return false;
    auto load = code.end();
    for (auto it = code.begin(); it != code.end(); ++it) {
        for (const auto& operand : it->operands) {
            const auto* slot = std::get_if<machine::StackSlotOperand>(&operand);
            if (!slot || slot->slot != *result_pointer_home_) continue;
            if (load != code.end() || it->opcode != Opcode::AbiLoad || slot->offset ||
                it->defs.size() != 1 || it->defs.front().kind != machine::RegisterKind::Virtual ||
                it->defs.front().mode != machine::i64 || std::size_t(it - code.begin()) < parameters)
                return false;
            load = it;
        }
    }
    if (load == code.end()) return false;
    registers.push_back(boundary_copy(load->defs.front(), piece_endpoint(piece, machine::i64), boundary));
    code.erase(load);
    current_.stack_slots[result_pointer_home_->value].elided = true;
    return true;
}

void MachineLowerer::hoist_parameter_captures() {
    if (manual_plans_.find(current_.source)) return;
    const auto count =
        native::hoist_entry_captures(current_, parameter_instruction);
    std::vector<machine::Instruction> registers;
    select_variadic_entry(registers);
    if (count == 0 && selected_result_homes_.empty() && registers.empty() && tail_input_homes_.empty()) return;
    const auto entry = std::find_if(
        current_.blocks.begin(), current_.blocks.end(),
        [&](const machine::Block& block) {
            return block.id == current_.entry;
        });
    const auto captures = entry->instructions.begin();
    const auto& capture_plan = parameter_storage_;
    const auto scratch_free = [&](const machine::Instruction& instruction, unsigned index) {
        if (instruction.opcode == Opcode::AbiLoad ||
            (instruction.opcode == Opcode::IncomingLoad && instruction.defs.front().mode.bits >= 128) ||
            instruction.opcode == Opcode::AbiMemoryCopy) return false;
        return instruction.parameter_byte_offset ||
               instruction.opcode == Opcode::AbiStore ||
               instruction.kind == machine::InstructionKind::Copy ||
               (index < capture_plan.scratch_free_capture.size() &&
                capture_plan.scratch_free_capture[index]);
    };
    std::stable_sort(
        captures, captures + static_cast<std::ptrdiff_t>(count),
        [&](const machine::Instruction& left, const machine::Instruction& right) {
            const auto left_index = parameter_index(left);
            const auto right_index = parameter_index(right);
            const auto left_direct = scratch_free(left, left_index);
            const auto right_direct = scratch_free(right, right_index);
            if (left_direct != right_direct) return left_direct;
            return left_index < right_index;
        });
    auto result = own_result();
    const auto boundary = target_instruction(Opcode::AbiStore, current_.location);
    std::vector<machine::Instruction> stack;
    for (std::size_t index = 0; index < selected_result_homes_.size(); ++index) {
        const auto& piece = result->pieces[index];
        if (selected_result_homes_.size() == 1 &&
            capture_forwarded_pointer(*entry, count, piece, boundary, registers)) continue;
        const auto home = frame_address(selected_result_homes_[index]);
        if (piece.location.kind == LocationKind::Register)
            registers.push_back(boundary_access(boundary, home,
                piece_endpoint(piece, piece_mode(piece)), piece.value_bits, false, &piece));
        else
            stack.push_back(boundary_memory_copy(boundary,
                abi_stack(machine::AbiStackArea::Incoming, piece.location.stack_offset),
                home, piece.value_bits));
    }
    for (const auto& [piece, slot] : tail_input_homes_) {
        const auto home = frame_address(slot);
        if (piece.location.kind == LocationKind::Register)
            registers.push_back(boundary_access(boundary, home, piece_endpoint(piece, piece_mode(piece)),
                                                 piece.value_bits, false, &piece));
        else
            stack.push_back(boundary_memory_copy(boundary,
                abi_stack(machine::AbiStackArea::Incoming, piece.location.stack_offset), home, piece.value_bits));
    }
    entry->instructions.insert(entry->instructions.begin() + static_cast<std::ptrdiff_t>(count),
        std::make_move_iterator(stack.begin()), std::make_move_iterator(stack.end()));
    entry->instructions.insert(entry->instructions.begin(),
        std::make_move_iterator(registers.begin()), std::make_move_iterator(registers.end()));
    fold_entry_pointer_captures(*entry, count + registers.size());
}

// A parameter that crosses calls only below one branch of the entry
// block is copied there, so the entry block can leave it in its argument
// register and stay outside a shrink-wrapped frame.
void MachineLowerer::split_entry_parameters() {
    const auto& entity = hir_.function(current_.source);
    if (!options_.shrink_wrap || !options_.register_allocation ||
        options_.unwind_model != UnwindModel::None ||
        options_.unwind_tables || options_.asynchronous_unwind_tables ||
        current_.frame.elide_incoming_saves || entity.variadic ||
        manual_plans_.find(current_.source) ||
        std::any_of(entity.parameters.begin(), entity.parameters.end(),
                    [](const hir::Parameter& parameter) {
                        return parameter.mode != ParameterMode::In;
                    }) ||
        std::any_of(current_.stack_slots.begin(),
                    current_.stack_slots.end(),
                    [](const machine::StackSlot& slot) {
                        return slot.hard_register.has_value();
                    })) {
        return;
    }
    // Without a preserved register of its class, a parameter crossing a
    // call never makes the entry block need the frame; a copy only costs.
    // RBP does not count; allocation often reserves it as frame pointer.
    const auto preserves =
        [&](std::initializer_list<std::string_view> names) {
            return std::any_of(
                names.begin(), names.end(), [&](std::string_view name) {
                    const auto* view = find_register_view(name);
                    return view && !current_function_may_clobber(*view);
                });
        };
    const bool integer_preserved = preserves(
        {"rbx", "rsi", "rdi", "r12", "r13", "r14", "r15"});
    const bool floating_preserved = preserves(
        {"xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9",
         "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15"});
    if (!machine::split_entry_parameters(
            current_,
            [&](const machine::Instruction& instruction) {
                // A promoted parameter's narrow value stands for it.
                if ((!instruction.source_parameter &&
                     instruction.opcode != Opcode::Parameter &&
                     instruction.opcode != Opcode::Fparameter &&
                     (instruction.opcode != Opcode::Trunc ||
                      instruction.defs.empty() ||
                      !promoted_.contains(instruction.defs.front().id))) ||
                    instruction.defs.size() != 1 ||
                    instruction.defs.front().kind !=
                        machine::RegisterKind::Virtual ||
                    instruction.defs.front().mode.bits > 64) {
                    return false;
                }
                const auto kind = current_.virtual_register_classes
                    [instruction.defs.front().id];
                return (integer_preserved &&
                        kind == machine::VirtualRegisterClass::Integer) ||
                       (floating_preserved &&
                        kind == machine::VirtualRegisterClass::Floating);
            },
            phi_instruction, [&](const machine::Instruction& instruction) {
                // A packed loop carries the stream bases across its
                // mask test. A long live range here can put even the
                // initial scalar probe in a call-preserved register.
                return options_.optimize_for == OptimizationGoal::Speed &&
                       instruction.opcode == Opcode::VpackMask;
            })) {
        return;
    }
    // A copy to or from a frame home goes through the emitter's scratch;
    // one to a fixed register loads straight into it.
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Copy ||
                instruction.defs.front().kind != machine::RegisterKind::Virtual ||
                instruction.uses.front().kind == machine::RegisterKind::Physical) {
                continue;
            }
            const bool floating =
                current_.virtual_register_classes
                    [instruction.defs.front().id] ==
                machine::VirtualRegisterClass::Floating;
            append_fixed_clobber(instruction, floating ? "xmm0" : "rax",
                                 floating ? machine::i128 : machine::i64);
        }
    }
}

} // namespace cross::x86_64
