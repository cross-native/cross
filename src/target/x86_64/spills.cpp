// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/jump_tables.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/variable_locations.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/expansion_audit.hpp"
#include "target/x86_64/expansion_registers.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/final_words.hpp"
#include "target/x86_64/floating_forms.hpp"
#include "target/x86_64/frame.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/jump_tables.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/select_operations.hpp"
#include "target/x86_64/simd_selection.hpp"
#include "target/x86_64/tail_calls.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

std::vector<std::optional<machine::StackSlotId>> MachineLowerer::spill_homes() const {
    std::vector<std::optional<machine::StackSlotId>> homes(current_.virtual_registers.size());
    for (const auto& slot : current_.stack_slots) {
        if (slot.spill_for && !homes[slot.spill_for->value])
            homes[slot.spill_for->value] = slot.id;
    }
    return homes;
}

machine::Instruction MachineLowerer::spill_transfer(const machine::Instruction& near,
                                           machine::Register reg,
                                           machine::StackSlotOperand slot, bool reload) {
    auto transfer = target_instruction(reload ? Opcode::SpillRestore : Opcode::SpillSave,
                                       near.location);
    transfer.inline_site = near.inline_site;
    transfer.take_debug_place(near);
    transfer.operands = {slot};
    if (reload) {
        transfer.defs = {reg};
        transfer.may_load = true;
    } else {
        transfer.operands.push_back(register_operand(reg));
        transfer.uses = {reg};
        transfer.may_store = true;
    }
    return transfer;
}

std::optional<machine::Register> MachineLowerer::assigned(machine::Register value) const {
    if (value.kind == machine::RegisterKind::Physical) return value;
    if (const auto color = current_.virtual_register_assignments[value.id])
        return machine::Register::physical_register(*color, value.mode);
    return std::nullopt;
}

bool MachineLowerer::cheap_call_recipe(const machine::Instruction& op) const {
    const auto reg = op.defs.front();
    if (!op.uses.empty() || !op.clobbers.empty() || op.patch || op.has_side_effects ||
        op.may_load || op.may_store || op.may_trap || op.operands.size() != 1 ||
        (reg.mode.bits != 32 && reg.mode.bits != 64)) return false;
    auto recipe = Instruction::Leaq;
    if (op.opcode == Opcode::Constant) {
        const auto value = std::get<machine::ImmediateOperand>(op.operands.front()).value;
        if (!value) recipe = Instruction::Xorl;
        else if (reg.mode.bits == 32 || std::in_range<std::uint32_t>(value)) recipe = Instruction::Movl;
        else recipe = std::in_range<std::int32_t>(static_cast<std::int64_t>(value))
            ? Instruction::Movq : Instruction::Movabsq;
    } else if (op.opcode != Opcode::StackAddress) return false;
    const auto move = subtarget_.instruction_cost(reg.mode.bits == 32 ? Instruction::Movl : Instruction::Movq);
    const auto form = subtarget_.instruction_cost(recipe);
    return form.available && std::max(form.issue, form.latency) <
        std::uint64_t{2} * move.issue + cache_hit_latency;
}

void MachineLowerer::materialize_call_saves() {
    for (auto& block : current_.blocks) for (auto& call : block.instructions)
        if (call.live_across_call.size() > 1) call.live_across_call = native::saved_values(current_, call);
    const auto homes = spill_homes();
    native::DenseSet split(current_.virtual_registers.size());
    if (options_.rematerialize &&
        (options_.optimize_for == OptimizationGoal::Speed || optimizing_for_size(options_)))
        for (const auto& block : current_.blocks)
            for (const auto& call : block.instructions)
                for (const auto reg : call.live_across_call) split.insert(reg.id);
    std::optional<native::CallSplitRecipes> recipes;
    if (split.count()) {
        const auto required = native::required_allocation_homes(current_);
        recipes.emplace(current_, [&](const auto& op) {
            const auto id = op.defs.front().id;
            return split.contains(id) && !required.contains(id) && cheap_call_recipe(op);
        });
    }
    const bool share = options_.optimize_for == OptimizationGoal::Speed && !current_.calls_returns_twice;
    const auto available = share ? native::saved_calls(current_) : native::SavedCalls{};
    const bool dynamic_stack = has_dynamic_stack(current_);
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            auto& instruction = block.instructions[index];
            if (instruction.live_across_call.empty() ||
                tail_call_failure(hir_, manual_plans_, dynamic_plans_, subtarget_,
                                  options_, dynamic_stack, current_, block.instructions,
                                  index).empty()) {
                code.push_back(std::move(instruction));
                continue;
            }
            const auto prior = available.find(&instruction);
            const auto kept = share ? native::kept_in_home(current_, block, index) : native::CallHomeSet{};
            std::vector<machine::Instruction> restores;
            for (const auto value : instruction.live_across_call) {
                const auto assigned = current_.virtual_register_assignments[value.id];
                const auto home = homes[value.id];
                if (!assigned || !home) {
                    diagnostics_.error(instruction.location,
                                       "x86-64 call-live value needs an assigned register and home");
                    continue;
                }
                const auto physical = machine::Register::physical_register(*assigned, value.mode);
                if (recipes) {
                    if (auto restore = recipes->restore(value.id, physical, instruction)) {
                        current_.stack_slots[home->value].elided = true;
                        if (!kept.contains(value.id)) restores.push_back(std::move(*restore));
                        continue;
                    }
                }
                const machine::StackSlotOperand slot{*home, 0, value.mode};
                if (prior == available.end() || !prior->second.contains(value.id))
                    code.push_back(spill_transfer(instruction, physical, slot, false));
                if (!kept.contains(value.id))
                    restores.push_back(spill_transfer(instruction, physical, slot, true));
            }
            code.push_back(std::move(instruction));
            for (auto& restore : restores) code.push_back(std::move(restore));
        }
        block.instructions = std::move(code);
    }
}

void MachineLowerer::materialize_simd_slot_access(const machine::Instruction& operation,
                                  const std::vector<std::optional<machine::StackSlotId>>& homes,
                                  std::vector<machine::Instruction>& code, bool load) {
    const auto value = load ? operation.defs.front() : operation.uses.front();
    const auto external = std::get<machine::StackSlotOperand>(operation.operands.front());
    const bool x87 = value.mode.bits == 80;
    const machine::IntegerMode width = x87 ? value.mode : machine::IntegerMode{
        static_cast<std::uint16_t>(memory_vector_width(subtarget_, value))};
    const auto resident = width == value.mode ? assigned(value) : std::nullopt;
    const auto scratch = resident.value_or(x87 ? x87_top() : temps_(vector_scratch(0, width)));
    const auto reg = register_operand(scratch);
    const auto read = x87 ? Opcode::X87SlotLoad : Opcode::PackedMove;
    const auto write = x87 ? Opcode::X87SlotStore : Opcode::PackedMove;
    const auto zero = !load && is_rematerialized_zero_vector(current_, value);
    const auto chunks = static_cast<unsigned>(external.mode.bits) / width.bits;
    for (unsigned chunk = 0; chunk < chunks; ++chunk) {
        const auto offset = static_cast<std::int32_t>(chunk * (x87 ? 10U : width.bits / 8U));
        const machine::StackSlotOperand slot{external.slot, external.offset + offset, width};
        if (load) {
            append_location_move(code, operation, read, slot, reg);
            code.back().has_side_effects = operation.has_side_effects;
            if (!resident)
                append_location_move(code, operation, write, reg,
                                     machine::StackSlotOperand{homes[value.id].value(), offset, width});
            if (chunk + 1 == chunks) code.back().defs.push_back(value);
        } else {
            if (zero) {
                auto literal = target_instruction(Opcode::PackedZero, operation.location);
                literal.inline_site = operation.inline_site;
                literal.take_debug_place(operation);
                literal.defs = {scratch};
                code.push_back(std::move(literal));
            } else if (!resident) {
                append_location_move(code, operation, read,
                                     machine::StackSlotOperand{homes[value.id].value(), offset, width}, reg);
                code.back().uses.push_back(value);
            }
            append_location_move(code, operation, write, reg, slot);
            code.back().has_side_effects = operation.has_side_effects;
            if (resident) code.back().uses.push_back(value);
        }
    }
}

bool MachineLowerer::materialize_x87_arithmetic(const machine::Instruction& operation,
                                const std::vector<std::optional<machine::StackSlotId>>& homes,
                                std::vector<machine::Instruction>& code) {
    if (operation.defs.size() != 1 || operation.defs.front().mode.bits != 80) return false;
    const auto opcode = operation.opcode == Opcode::Fadd ? Opcode::X87Add
        : operation.opcode == Opcode::Fsub ? Opcode::X87Sub
        : operation.opcode == Opcode::Fmul ? Opcode::X87Mul
        : operation.opcode == Opcode::Fdiv ? Opcode::X87Div
        : operation.opcode == Opcode::Fneg ? Opcode::X87Neg : Opcode::Invalid;
    if (opcode == Opcode::Invalid || operation.uses.size() != (opcode == Opcode::X87Neg ? 1U : 2U))
        return false;
    const auto st0 = x87_top();
    const auto st1 = machine::Register::physical_register({find_register_view("st1")->storage_id}, {80});
    for (const auto& use : operation.uses) {
        append_location_move(code, operation, Opcode::X87SlotLoad,
                             stack_operand(homes[use.id].value(), use.mode), register_operand(st0));
        if (&use != &operation.uses.front()) {
            code.back().uses.push_back(st0);
            code.back().defs.push_back(st1);
        }
        code.back().uses.push_back(use);
    }
    auto arithmetic = target_instruction(opcode, operation.location);
    arithmetic.inline_site = operation.inline_site;
    arithmetic.take_debug_place(operation);
    arithmetic.may_trap = operation.may_trap;
    arithmetic.has_side_effects = operation.has_side_effects;
    arithmetic.defs = {st0};
    arithmetic.uses = {st0};
    if (opcode != Opcode::X87Neg) {
        arithmetic.uses.push_back(st1);
        arithmetic.clobbers.push_back(st1);
    } else {
        arithmetic.ties = {{0, 0}};
    }
    code.push_back(std::move(arithmetic));
    const auto target = operation.defs.front();
    append_location_move(code, operation, Opcode::X87SlotStore, register_operand(st0),
                         stack_operand(homes[target.id].value(), target.mode));
    code.back().defs.push_back(target);
    return true;
}

// Carry the literal and the input it scales into the final qword
// multiply. The emitter no longer has scalar or splat definitions to walk.
void MachineLowerer::annotate_qword_multiply_scales() {
    std::vector<const machine::Instruction*> definitions(current_.virtual_registers.size());
    for (const auto& block : current_.blocks)
        for (const auto& operation : block.instructions)
            if (operation.defs.size() == 1 &&
                operation.defs.front().kind == machine::RegisterKind::Virtual)
                definitions[operation.defs.front().id] = &operation;
    const auto definition = [&](machine::Register value) {
        return value.kind == machine::RegisterKind::Virtual ? definitions[value.id] : nullptr;
    };
    const auto constant = [&](machine::Register value) -> const machine::ImmediateOperand* {
        const auto* splat = definition(value);
        if (!splat || splat->operands.empty()) return nullptr;
        if (splat->opcode == Opcode::VsplatConstant)
            return std::get_if<machine::ImmediateOperand>(&splat->operands.front());
        if (splat->opcode == Opcode::Vsplat && splat->uses.size() == 1) {
            if (const auto* scalar = definition(splat->uses.front());
                scalar && scalar->opcode == Opcode::Constant && !scalar->operands.empty())
                return std::get_if<machine::ImmediateOperand>(&scalar->operands.front());
        }
        return nullptr;
    };
    for (auto& block : current_.blocks) {
        for (auto& operation : block.instructions) {
            const auto shape = vector_shape(operation);
            if (operation.opcode != Opcode::Vmul || shape.floating || shape.element_bits != 64)
                continue;
            for (const auto index : {1U, 0U}) {
                if (const auto* factor = constant(operation.uses[index]); factor && factor->high == 0) {
                    operation.operands.insert(operation.operands.end() - 1,
                        {immediate_operand(1U - index, 0, machine::i8), *factor});
                    break;
                }
            }
        }
    }
}

// Once the scratches are chosen, a whole-register reload of a
// constant can read its pool entry directly. Keep a home for any
// use that needs a subrange, PHI transfer or an addressable slot.
void MachineLowerer::reload_vector_literals(const std::vector<std::optional<machine::StackSlotId>>& homes) {
    if (!options_.rematerialize) return;
    std::unordered_map<std::uint32_t, machine::LiteralPoolOperand> literals;
    for (const auto& block : current_.blocks) for (const auto& i : block.instructions) {
        if (i.opcode != Opcode::Vconstant || i.defs.size() != 1 || i.patch) continue;
        const auto reg = i.defs.front();
        if (assigned(reg) || !homes[reg.id] || memory_vector_width(subtarget_, reg) != reg.mode.bits) continue;
        literals.emplace(reg.id, vector_pool_entry(i));
    }
    if (literals.empty()) return;
    const auto required = native::required_allocation_homes(current_);
    std::erase_if(literals, [&](const auto& pair) { return required.contains(pair.first); });
    const auto reload = [&](const machine::Instruction& i, std::uint32_t id) {
        if ((i.opcode != Opcode::PackedMove && i.opcode != Opcode::PackedReload) ||
            i.patch || !i.may_load || i.may_store || i.uses.size() != 1 ||
            i.uses.front().kind != machine::RegisterKind::Virtual || i.uses.front().id != id ||
            i.defs.empty() || i.defs.front().kind != machine::RegisterKind::Physical ||
            i.operands.empty()) return false;
        const auto* slot = std::get_if<machine::StackSlotOperand>(&i.operands.front());
        return slot && slot->slot == homes[id] && slot->offset == 0 &&
               slot->mode == i.uses.front().mode && slot->mode == i.defs.front().mode;
    };
    for (const auto& block : current_.blocks) for (const auto& i : block.instructions) {
        for (auto reg : i.uses)
            if (reg.kind == machine::RegisterKind::Virtual && literals.contains(reg.id) && !reload(i, reg.id))
                literals.erase(reg.id);
        for (const auto& operand : i.operands) {
            const auto* slot = std::get_if<machine::StackSlotOperand>(&operand);
            if (!slot) continue;
            const auto owner = current_.stack_slots[slot->slot.value].spill_for;
            if (owner && literals.contains(owner->value) && !reload(i, owner->value)) literals.erase(owner->value);
        }
    }
    if (literals.empty()) return;
    for (auto& block : current_.blocks) {
        erase_if(block.instructions, [&](const machine::Instruction& i) {
            return i.opcode == Opcode::Vconstant && literals.contains(i.defs.front().id);
        });
        for (auto& i : block.instructions) {
            if (i.uses.size() != 1 || i.uses.front().kind != machine::RegisterKind::Virtual) continue;
            const auto entry = literals.find(i.uses.front().id);
            if (entry == literals.end()) continue;
            const auto to = i.defs.front();
            i.opcode = to.mode.bits == 512 ? Opcode::VectorLiteralVmovdqu64 :
                to.mode.bits == 256 || subtarget_.has_feature(Feature::Avx) ?
                Opcode::VectorLiteralVmovdqu : Opcode::VectorLiteralMovdqu;
            i.operands = {entry->second, register_operand(to)};
            i.uses.clear();
        }
    }
}

void MachineLowerer::materialize_simd_operands() {
    annotate_qword_multiply_scales();
    const auto homes = spill_homes();
    const auto packed_float = [](const auto& instruction) {
        return vector_shape(instruction).floating;
    };
    const auto contractions = floating_contraction(options_) && subtarget_.has_feature(Feature::Fma)
        ? find_contractions(current_, Opcode::Vadd, Opcode::Vmul, packed_float)
        : decltype(find_contractions(current_, Opcode::Vadd, Opcode::Vmul, packed_float)){};
    std::vector<bool> fused(current_.virtual_registers.size());
    for (const auto& [sum, product] : contractions) fused[product->defs.front().id] = true;
    if (!contractions.empty()) native::discard_debug_values(current_, fused);

    unsigned next_local_label = 0;
    std::optional<machine::StackSlotId> control_word, underflow_operand;
    const auto scratch = [&](auto& id, unsigned size, unsigned alignment,
                             std::string_view name) {
        if (!id) {
            id = machine::StackSlotId{static_cast<std::uint32_t>(current_.stack_slots.size())};
            machine::StackSlot slot;
            slot.id = *id;
            slot.kind = machine::StackSlotKind::Local;
            slot.size = size;
            slot.alignment = alignment;
            slot.location = current_.location;
            slot.name = name;
            current_.stack_slots.push_back(std::move(slot));
        }
        return id;
    };
    ExpansionAudit audit(current_, hir_, options_, diagnostics_);
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        audit.enter(block);
        for (auto& operation : block.instructions) {
            audit.step(code);
            const auto start = code.size();
            SimdSelection selection(temps_, current_, subtarget_, options_, homes, operation, code,
                                    &next_local_label, comparison_mask_, hir_.function(current_.source).naked);
            if (selection.run(diagnostics_) || materialize_x87_arithmetic(operation, homes, code)) {
                // SIMD expansion replaces the virtual destination by
                // physical views. A later argument copy can disappear
                // entirely, so preserve the completed vector definition.
                if (!current_.debug_states.empty() && start < code.size() && operation.defs.size() == 1) {
                    const auto result = operation.defs.front();
                    const bool view = low_vector_view(operation);
                    if (result.kind == machine::RegisterKind::Virtual &&
                        (view || current_.virtual_register_classes[result.id] == machine::VirtualRegisterClass::Vector) &&
                        current_.virtual_register_assignments[result.id]) {
                        // Widening just the register view leaves the
                        // named input in its original low lanes.
                        const auto held = view && result.mode.bits == 128 &&
                            code.back().opcode == Opcode::IntrinsicNoop ? operation.uses.front() : result;
                        code.back().debug_definition = machine::VirtualRegisterId{held.id};
                    }
                }
                const auto [precision, flush] =
                    x87_environment_changes(operation, subtarget_, options_);
                // Adding 2^64 back to the signed interpretation of a
                // u64 produces an exactly representable f80.
                const bool exact_u64_conversion = operation.opcode == Opcode::Uitofp &&
                    operation.uses.front().mode.bits == 64;
                if (precision && operation.may_trap && !exact_u64_conversion) {
                    diagnostics_.error(operation.location,
                        "x86-64 Windows f80 operation requires a temporary x87 precision "
                        "change with a potentially enabled trap");
                    continue;
                }
                if (precision || flush) {
                    const auto control = precision ? scratch(control_word, 4, 2, "$x87.control") : std::nullopt;
                    selection.select_x87_environment(start, control,
                        flush ? scratch(underflow_operand, 10, 8, "$x87.underflow") : std::nullopt);
                }
                continue;
            }
            const bool slot_load = operation.opcode == Opcode::Vload ||
                (operation.opcode == Opcode::Fload && operation.defs.front().mode.bits == 80);
            const bool slot_store = operation.opcode == Opcode::Vstore ||
                (operation.opcode == Opcode::Fstore && operation.uses.front().mode.bits == 80);
            if (slot_load || slot_store) {
                materialize_simd_slot_access(operation, homes, code, slot_load);
                continue;
            }
            const auto shape = vector_shape(operation);
            const auto opcode = operation.opcode == Opcode::Vadd ? Opcode::PackedAdd
                : operation.opcode == Opcode::Vsub ? Opcode::PackedSub
                : operation.opcode == Opcode::Vmul ? Opcode::PackedMul
                : operation.opcode == Opcode::Vand ? Opcode::PackedAnd
                : operation.opcode == Opcode::Vor ? Opcode::PackedOr
                : operation.opcode == Opcode::Vxor ? Opcode::PackedXor
                : operation.opcode == Opcode::Vshl ? Opcode::PackedShl
                : operation.opcode == Opcode::VshrS ? Opcode::PackedShrS
                : operation.opcode == Opcode::VshrU ? Opcode::PackedShrU
                : operation.opcode == Opcode::Vsdiv && shape.floating ? Opcode::PackedDiv
                : Opcode::Invalid;
            const bool shift = opcode == Opcode::PackedShl || opcode == Opcode::PackedShrS ||
                               opcode == Opcode::PackedShrU;
            const auto* immediate = shift && operation.uses.size() == 1 &&
                operation.operands.size() >= 3
                ? std::get_if<machine::ImmediateOperand>(&operation.operands[1]) : nullptr;
            const bool indexed = operation.may_load && (opcode == Opcode::PackedAdd ||
                opcode == Opcode::PackedSub || opcode == Opcode::PackedMul ||
                opcode == Opcode::PackedDiv || opcode == Opcode::PackedXor);
            if (opcode == Opcode::Invalid || operation.defs.size() != 1 ||
                (!immediate && !indexed && operation.uses.size() != 2) ||
                shape.lanes * shape.element_bits != operation.defs.front().mode.bits) {
                code.push_back(std::move(operation));
                continue;
            }
            const auto target = operation.defs.front();
            if (fused[target.id]) continue;
            const auto contraction = contractions.find(&operation);
            const auto* product = contraction == contractions.end() ? nullptr : contraction->second;
            const auto first = product ? product->uses.front() : operation.uses.front();
            const auto second = product && operation.uses.back() == product->defs.front()
                ? operation.uses.front() : operation.uses.back();
            const auto bits = shape.floating ? floating_operation_width(subtarget_, options_, target)
                : integer_operation_width(subtarget_, options_, operation, shape);
            if (bits == 0 || (!shape.floating && opcode == Opcode::PackedMul &&
                    (shape.element_bits == 64 || (shape.element_bits == 32 && bits == 128 &&
                     !subtarget_.has_feature(Feature::Sse41))))) {
                code.push_back(std::move(operation));
                continue;
            }
            const machine::IntegerMode width{static_cast<std::uint16_t>(bits)};
            const auto chunks = static_cast<unsigned>(target.mode.bits) / width.bits;
            const auto resident = [&](machine::Register value) -> std::optional<machine::Register> {
                return value.mode == width ? assigned(value) : std::nullopt;
            };
            const bool vex = shape.floating ? subtarget_.has_feature(Feature::Avx)
                                            : vex_packed_integer_form(subtarget_, bits);
            for (unsigned chunk = 0; chunk < chunks; ++chunk) {
                const auto slot = [&](machine::Register value) {
                    return machine::StackSlotOperand{homes[value.id].value(),
                        static_cast<std::int32_t>(chunk * (width.bits / 8U)), width};
                };
                const auto step = [&](Opcode op) {
                    auto result = target_instruction(op, operation.location);
                    result.take_debug_place(operation);
                    result.inline_site = operation.inline_site;
                    return result;
                };
                const auto move = [&](machine::Register from, machine::Register to) {
                    if (from == to) return;
                    auto copy = step(shape.floating ? Opcode::PackedCopy : Opcode::PackedIntCopy);
                    copy.uses = {from};
                    copy.defs = {to};
                    code.push_back(std::move(copy));
                };
                const auto load_vector = [&](machine::Register value, unsigned index) {
                    if (const auto color = resident(value)) return *color;
                    const auto reg = temps_(vector_scratch(index, width));
                    if (is_rematerialized_zero_vector(current_, value)) {
                        auto zero = step(Opcode::PackedZero);
                        zero.defs = {reg};
                        code.push_back(std::move(zero));
                    } else {
                        auto reload = spill_transfer(operation, reg, slot(value), true);
                        reload.opcode = Opcode::PackedReload;
                        reload.uses = {value};
                        code.push_back(std::move(reload));
                    }
                    return reg;
                };
                auto left = load_vector(first, 0);
                auto right = indexed || immediate ? machine::Register{} : load_vector(second, 1);
                auto destination = resident(target).value_or(resident(first) ?
                    temps_(vector_scratch(2, width)) : left);
                auto arithmetic = step(product ? Opcode::PackedFma : opcode);
                if (indexed && operation.uses.size() == 1) {
                    auto address = std::get<machine::AbiStackOperand>(operation.operands[1]);
                    address.offset += chunk * (width.bits / 8U);
                    arithmetic.operands.push_back(address);
                    arithmetic.may_load = true;
                } else if (indexed) {
                    for (unsigned index = 1; index < operation.uses.size(); ++index) {
                        auto address = std::get<machine::RegisterOperand>(operation.operands[index]).value;
                        if (const auto color = assigned(address)) {
                            address = *color;
                        } else {
                            const auto staging = fixed_gpr(index == 1 ? "rax" : "rcx", address.mode);
                            auto reload = spill_transfer(operation, staging,
                                {homes[address.id].value(), 0, address.mode}, true);
                            reload.uses = {address};
                            code.push_back(std::move(reload));
                            address = staging;
                        }
                        arithmetic.uses.push_back(address);
                        arithmetic.operands.push_back(register_operand(address));
                    }
                    if (operation.uses.size() == 3)
                        arithmetic.operands.push_back(operation.operands[3]);
                    auto displacement = std::get<machine::ImmediateOperand>(
                        operation.operands[operation.operands.size() - 2]);
                    displacement.value += chunk * (width.bits / 8U);
                    arithmetic.operands.push_back(displacement);
                    arithmetic.may_load = true;
                }
                if (product) {
                    const auto factor = load_vector(product->uses.back(), 2);
                    // FMA3 can overwrite either factor or the addend.
                    // Preserve the order of the factors, including
                    // when the destination aliases several inputs.
                    if (!resident(target)) destination = temps_(vector_scratch(0, width));
                    if (destination == right) {
                        arithmetic.opcode = Opcode::PackedFma231;
                        arithmetic.uses = {right, left, factor};
                    } else if (destination == factor) {
                        arithmetic.opcode = Opcode::PackedFma213;
                        arithmetic.uses = {factor, left, right};
                    } else {
                        move(left, destination);
                        arithmetic.uses = {destination, right, factor};
                    }
                } else {
                    if (!vex) {
                        if (!immediate && !indexed && destination == right && destination != left) {
                            if (!shift && opcode != Opcode::PackedSub && opcode != Opcode::PackedDiv)
                                std::swap(left, right);
                            else
                                destination = temps_(vector_scratch(2, width));
                        }
                        move(left, destination);
                        left = destination;
                    }
                    arithmetic.uses.insert(arithmetic.uses.begin(), left);
                    if (immediate) arithmetic.operands.push_back(*immediate);
                    else if (!indexed) arithmetic.uses.push_back(right);
                }
                arithmetic.defs = {destination};
                if (product || !vex) arithmetic.ties = {{0, 0}};
                arithmetic.operands.push_back(operation.operands.back());
                const auto color = resident(target);
                if (color == destination) arithmetic.defs.push_back(target);
                code.push_back(std::move(arithmetic));
                if (color && *color != destination) {
                    move(destination, *color);
                    code.back().defs.push_back(target);
                } else if (!color) {
                    auto save = spill_transfer(operation, destination, slot(target), false);
                    save.opcode = Opcode::PackedSpill;
                    if (chunk + 1 == chunks) save.defs.push_back(target);
                    code.push_back(std::move(save));
                }
            }
        }
        audit.step(code);
        block.instructions = std::move(code);
    }
    reload_vector_literals(homes);
}

void MachineLowerer::forward_scalar_spills(std::vector<machine::Instruction>& code,
                           const std::vector<unsigned>& reads) {
    std::vector<bool> remove(code.size());
    for (std::size_t i = 0; i < code.size(); ++i) {
        const auto& save = code[i];
        if (save.opcode != Opcode::SpillSave || save.defs.size() != 1 ||
            save.defs.front().kind != machine::RegisterKind::Virtual) continue;
        const auto value = save.defs.front();
        const auto scratch = save.uses.front();
        const auto& home = std::get<machine::StackSlotOperand>(save.operands.front());
        if (current_.virtual_register_classes[value.id] != machine::VirtualRegisterClass::Integer ||
            scratch.mode != value.mode || home.mode != value.mode) continue;
        const auto unit = register_unit(current_, scratch);
        if (!unit) continue;
        const auto overwrites = [&](machine::Register reg) { return register_unit(current_, reg) == unit; };
        for (auto j = i + 1; j < code.size(); ++j) {
            auto& read = code[j];
            if (read.kind != machine::InstructionKind::Target || read.patch ||
                read.has_side_effects || read.may_store) break;
            const bool binary = !scalar_arithmetic(read.opcode).empty() &&
                read.uses.size() == 2 && !read.ties.empty();
            const bool cast = read.opcode == Opcode::Trunc || read.opcode == Opcode::Zext ||
                read.opcode == Opcode::Sext || read.opcode == Opcode::Reinterpret;
            const auto input = binary ? 1U : 0U;
            const bool reload = read.opcode == Opcode::SpillRestore && read.uses.size() == 1 &&
                read.defs.front().mode == scratch.mode;
            if ((reload || cast || binary) && read.may_load && input < read.uses.size() &&
                read.uses[input] == value && read.operands[input] == machine::Operand(home)) {
                if (reload) {
                    const auto target = read.defs.front();
                    if (target == scratch && target.mode.bits != 32) {
                        remove[j] = true;
                    } else if (target == scratch) {
                        // A dword reload also clears the high half.
                        read.opcode = Opcode::SimdMovl;
                        read.uses = {scratch};
                        read.operands = {register_operand(scratch), register_operand(target)};
                        read.may_load = false;
                    } else {
                        read = integer_copy(read, target, scratch);
                    }
                } else {
                    read.uses[input] = scratch;
                    read.operands[input] = register_operand(scratch);
                    read.may_load = false;
                }
                if (reads[value.id] == 1) {
                    remove[i] = true;
                    current_.stack_slots[home.slot.value].elided = true;
                    break;
                }
            }
            if (remove[j]) continue;
            // Cross only operations whose selected destination accounts
            // for every scratch write. A new store ends the home fact.
            const bool move = read.opcode == Opcode::ScalarMove && assigned(read.uses.front());
            if (!(binary || move || read.opcode == Opcode::SpillRestore ||
                  read.opcode == Opcode::SimdMovl) ||
                read.defs.size() != 1 || read.defs.front().mode.bits > 64 ||
                read.uses.empty() || read.uses.front().mode.bits > 64 || !assigned(read.defs.front()) ||
                std::ranges::any_of(read.defs, overwrites) ||
                std::ranges::any_of(read.clobbers, overwrites)) break;
        }
    }
    std::size_t kept = 0;
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (remove[i]) continue;
        if (i != kept) code[kept] = std::move(code[i]);
        ++kept;
    }
    code.resize(kept);
}

void MachineLowerer::materialize_scalar_spills() {
    const auto homes = spill_homes();
    const auto slot = [&](machine::Register value) {
        return machine::StackSlotOperand{homes[value.id].value(), 0, value.mode};
    };
    const auto reads = allocated_value_reads(current_);

    // A spilled local object address can be the displacement of an
    // indexed load. Wait for allocation so a resident base keeps its
    // shorter encoding and no other range is displaced.
    std::unordered_map<std::uint32_t, machine::SymbolOperand> spilled_bases;
    if (options_.optimize_for == OptimizationGoal::Speed && options_.combine_addresses &&
        options_.fold_memory_operands && allocates_registers() && absolute_indexed_address(subtarget_, options_)) {
        for (const auto& block : current_.blocks) for (const auto& op : block.instructions) {
            if (op.opcode != Opcode::GlobalAddress || op.patch || op.defs.size() != 1 ||
                op.defs.front().kind != machine::RegisterKind::Virtual || assigned(op.defs.front())) continue;
            const auto& symbol = std::get<machine::SymbolOperand>(op.operands.front());
            if (!symbol.object || symbol.addend) continue;
            const auto& object = hir_.object(*symbol.object);
            if (object.linkage != Linkage::Global && object.definition && !object.is_thread_local &&
                !object.fixed_address && !object.weak)
                spilled_bases.emplace(op.defs.front().id, symbol);
        }
    }

    const auto scalar_result = [](const machine::Instruction& value) {
        return value.defs.size() == 1 && value.defs.front().mode.bits <= 64;
    };
    const auto fmas = floating_contraction(options_) && subtarget_.has_feature(Feature::Fma)
        ? find_contractions(current_, Opcode::Fadd, Opcode::Fmul, scalar_result)
        : decltype(find_contractions(current_, Opcode::Fadd, Opcode::Fmul, scalar_result)){};
    std::unordered_set<const machine::Instruction*> fused_products;
    std::vector<bool> elided;
    if (!fmas.empty()) {
        elided.resize(current_.virtual_registers.size());
        for (const auto& match : fmas) {
            fused_products.insert(match.second);
            elided[match.second->defs.front().id] = true;
        }
    }
    // Allocation may have erased an identity copy to a physical ABI
    // endpoint. Its consumer still needs the literal in that register.
    const bool immediate_stores = options_.machine_combine &&
        (options_.optimize_for == OptimizationGoal::Speed || optimizing_for_size(options_));
    const bool narrow_stores = immediate_stores && options_.peephole2 &&
        subtarget_.has_instruction(Instruction::Movl) && subtarget_.latency(Instruction::Movl) != 0;
    const auto live = immediate_stores
        ? native::unit_liveness(current_, flags_storage.value + 1, phi_instruction, true, {}, true)
        : native::MachineLiveness{};
    const auto unit = [&](auto reg) { return register_unit(current_, reg); };
    for (auto& block : current_.blocks) {
        std::vector<bool> dead_input(block.instructions.size());
        if (immediate_stores) {
            native::walk_liveness(block, live.blocks[live.index(block.id)], unit, phi_instruction,
                [&](std::size_t index, const auto&, const auto& after) {
                    const auto& store = block.instructions[index];
                    if (store.opcode == Opcode::Fselect && store.uses.size() == 4) {
                        const auto truth = unit(store.uses[2]);
                        dead_input[index] = truth && !after.contains(*truth);
                        return;
                    }
                    if (store.opcode != Opcode::PointerStore && store.opcode != Opcode::IndexedStore &&
                        store.opcode != Opcode::Store && store.opcode != Opcode::GlobalStore &&
                        store.opcode != Opcode::OutgoingStore) return;
                    const auto color = unit(store.opcode == Opcode::OutgoingStore ? store.uses.front() : store.uses.back());
                    dead_input[index] = !color || !after.contains(*color);
                });
        }
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        bool fused_input = false;
        bool shared_test = false;
        for (auto& operation : block.instructions) {
            if (fused_products.contains(&operation)) continue;
            const bool test_ready = std::exchange(shared_test,
                &operation != &block.instructions.back() &&
                same_fused_select_condition(operation, *(&operation + 1)));
            const bool fused_output = std::exchange(fused_input, false);
            // An adjacent LEA fold can bypass the intermediate's home.
            // Its real result is already in a register.
            const auto can_fuse_next = [&] {
                if (!options_.peephole2 || operation.defs.size() != 1 ||
                    operation.patch || operation.has_side_effects ||
                    defines_arithmetic_flags(operation) ||
                    &operation == &block.instructions.back()) return false;
                const auto target = operation.defs.front();
                if (target.kind != machine::RegisterKind::Virtual ||
                    assigned(target) || reads[target.id] != 1 ||
                    (target.mode.bits != 32 && target.mode.bits != 64)) return false;
                const auto& next = *(&operation + 1);
                if (next.opcode != Opcode::AddImm || next.uses.front() != target ||
                    !assigned(next.defs.front()) || next.patch || next.has_side_effects ||
                    defines_arithmetic_flags(next)) return false;
                const auto displacement = static_cast<std::int64_t>(
                    std::get<machine::ImmediateOperand>(next.operands[1]).value);
                if (target.mode.bits == 64 &&
                    (displacement < std::numeric_limits<std::int32_t>::min() ||
                     displacement > std::numeric_limits<std::int32_t>::max()))
                    return false;
                if (operation.opcode == Opcode::Add)
                    return assigned(operation.uses[0]) && assigned(operation.uses[1]);
                if (operation.opcode != Opcode::MulImm || !assigned(operation.uses[0]))
                    return false;
                const auto factor = std::get<machine::ImmediateOperand>(operation.operands[1]).value;
                return factor == 3 || factor == 5 || factor == 9;
            };
            if (fused_output || (fused_input = can_fuse_next())) {
                code.push_back(std::move(operation));
                continue;
            }
            const auto load_into = [&](machine::Register value, machine::Register reg) {
                if (const auto color = assigned(value)) {
                    if (*color != reg) code.push_back(integer_copy(operation, reg, value));
                } else {
                    auto reload = spill_transfer(operation, reg, slot(value), true);
                    reload.uses.push_back(value);
                    code.push_back(std::move(reload));
                }
                return reg;
            };
            const auto save_value = [&](machine::Register value, machine::Register reg) {
                auto save = spill_transfer(operation, reg, slot(value), false);
                save.defs.push_back(value);
                return save;
            };
            const auto xmm = [&](std::string_view name, machine::IntegerMode mode) {
                return temps_(machine::Register::physical_register({find_register_view(name)->storage_id}, mode));
            };
            const auto literal = [&](machine::Register reg) {
                return reg.kind == machine::RegisterKind::Virtual &&
                    current_.rematerialized_immediates[reg.id]
                    ? &*current_.rematerialized_immediates[reg.id] : nullptr;
            };
            const auto move_to = [&](machine::Register value, machine::Register scratch) {
                if (!assigned(value)) {
                    if (const auto* immediate = literal(value)) {
                        auto form = target_instruction(Opcode::PhiLiteral, operation.location);
                        form.take_debug_place(operation);
                        form.inline_site = operation.inline_site;
                        form.defs = {scratch};
                        form.operands = {*immediate, register_operand(scratch)};
                        code.push_back(std::move(form));
                        return scratch;
                    }
                }
                return load_into(value, scratch);
            };
            const auto place = [&](machine::Register value, machine::Register scratch) {
                return assigned(value) ? value : move_to(value, scratch);
            };
            const auto finish = [&](machine::Register target, machine::Register scratch) {
                if (assigned(target)) {
                    code.push_back(std::move(operation));
                } else {
                    operation.defs.front() = scratch;
                    auto save = save_value(target, scratch);
                    code.push_back(std::move(operation));
                    code.push_back(std::move(save));
                }
            };
            const auto make = [&](Opcode opcode) {
                auto form = target_instruction(opcode, operation.location);
                form.take_debug_place(operation);
                form.inline_site = operation.inline_site;
                return form;
            };
            if (const auto fused = fmas.find(&operation); fused != fmas.end()) {
                const auto& multiply = *fused->second;
                const auto target = operation.defs.front();
                const auto addend = operation.uses[0] == multiply.defs.front()
                    ? operation.uses[1] : operation.uses[0];
                const auto dest = move_to(multiply.uses[0], xmm("xmm0", target.mode));
                const auto second = move_to(addend, xmm("xmm1", target.mode));
                const auto third = move_to(multiply.uses[1], xmm("xmm2", target.mode));
                operation.opcode = Opcode::ScalarFma;
                operation.uses = {dest, second, third};
                operation.operands = {register_operand(dest), register_operand(second), register_operand(third)};
                operation.ties = {{0, 0}};
                if (assigned(target) == dest) {
                    code.push_back(std::move(operation));
                } else {
                    operation.defs.front() = dest;
                    auto save = assigned(target) ? integer_copy(operation, target, dest)
                                                 : save_value(target, dest);
                    code.push_back(std::move(operation));
                    code.push_back(std::move(save));
                }
                continue;
            }
            if (operation.kind == machine::InstructionKind::IndirectBranch &&
                (!native::jump_table_index(operation) ||
                 (!assigned(operation.uses.front()) && !literal(operation.uses.front())))) {
                const auto target = operation.uses.front();
                if (const auto address = assigned(target)) {
                    operation.uses.front() = *address;
                    operation.operands.front() = register_operand(*address);
                    code.push_back(std::move(operation));
                    continue;
                }
                const auto rax = fixed_gpr("rax", target.mode);
                const auto* view = canonical_storage_view({rax.id});
                if (!current_function_may_clobber(*view)) add_preserved_storage(rax.id);
                operation.uses.front() = load_into(target, rax);
                operation.operands.front() = register_operand(rax);
                code.push_back(std::move(operation));
                continue;
            }
            if (operation.opcode == Opcode::ScalarMove) {
                const auto source = operation.uses.front();
                const auto target = operation.defs.front();
                if (const auto destination = assigned(target); destination && !assigned(source)) {
                    load_into(source, *destination);
                    if (target.kind == machine::RegisterKind::Virtual)
                        code.back().defs = {target};
                    continue;
                }
                if (const auto color = assigned(source); color && !assigned(target)) {
                    code.push_back(save_value(target, *color));
                    continue;
                }
            }
            if (!scalar_arithmetic(operation.opcode).empty() &&
                operation.defs.front().mode.bits <= 64 &&
                operation.uses.front().mode == operation.defs.front().mode) {
                auto lhs = operation.uses[0];
                auto rhs = operation.uses[1];
                const auto target = operation.defs.front();
                const auto target_color = assigned(target);
                const auto left_color = assigned(lhs);
                const auto right_color = assigned(rhs);
                if (!left_color || !right_color || !target_color ||
                    (operation.opcode == Opcode::Sub && target_color == right_color &&
                     target_color != left_color)) {
                    auto destination = target_color.value_or(fixed_gpr("rax", target.mode));
                    if (lhs != rhs && right_color == destination) {
                        if (operation.opcode == Opcode::Sub)
                            destination = fixed_gpr("rax", target.mode);
                        else
                            std::swap(lhs, rhs);
                    }
                    load_into(lhs, destination);
                    operation.uses = {destination};
                    operation.operands = {register_operand(destination)};
                    if (lhs == rhs) {
                        operation.uses.push_back(destination);
                        operation.operands.push_back(register_operand(destination));
                    } else if (const auto color = assigned(rhs)) {
                        operation.uses.push_back(rhs);
                        operation.operands.push_back(register_operand(*color));
                    } else {
                        operation.uses.push_back(rhs);
                        operation.operands.push_back(slot(rhs));
                        operation.may_load = true;
                    }
                    operation.ties = {{0, 0}};
                    if (target_color == destination) {
                        code.push_back(std::move(operation));
                    } else {
                        operation.defs.front() = destination;
                        auto save = target_color ? integer_copy(operation, target, destination)
                                                 : save_value(target, destination);
                        code.push_back(std::move(operation));
                        code.push_back(std::move(save));
                    }
                    continue;
                }
            }
            if (!scalar_float_arithmetic(operation.opcode).empty() &&
                operation.defs.front().mode.bits <= 64) {
                auto lhs = operation.uses[0];
                auto rhs = operation.uses[1];
                const auto target = operation.defs.front();
                const auto target_color = assigned(target);
                const bool legacy_overlap = !subtarget_.has_feature(Feature::Avx) &&
                    target_color && assigned(rhs) == target_color && assigned(lhs) != target_color &&
                    (operation.opcode == Opcode::Fsub || operation.opcode == Opcode::Fdiv ||
                     operation.opcode == Opcode::FselectMin || operation.opcode == Opcode::FselectMax);
                if (!target_color || !assigned(lhs) || !assigned(rhs) || legacy_overlap) {
                    const auto fp = [&](std::string_view name) {
                        return xmm(name, target.mode);
                    };
                    const bool commutative = operation.opcode == Opcode::Fadd ||
                                             operation.opcode == Opcode::Fmul;
                    if (commutative && literal(lhs) && !literal(rhs)) std::swap(lhs, rhs);
                    const bool avx = subtarget_.has_feature(Feature::Avx);
                    auto destination = target_color.value_or(fp("xmm0"));
                    // When a destructive SSE operation needs a fresh
                    // accumulator, load the literal there directly.
                    // Its load can run independently of the other input.
                    if (commutative && !avx && target_color && assigned(lhs) &&
                        assigned(lhs) != target_color && !assigned(rhs) && literal(rhs) &&
                        !optimizing_for_size(options_)) std::swap(lhs, rhs);
                    if (!avx && target_color && assigned(rhs) == target_color &&
                        assigned(lhs) != target_color) {
                        if (commutative) std::swap(lhs, rhs);
                        else destination = fp("xmm0");
                    }
                    // A destructive SSE operation can reload directly into
                    // its accumulator unless the other input still needs it.
                    const bool direct = target_color && assigned(rhs) != target_color &&
                                        (!avx || literal(lhs));
                    auto left = *assigned(place(lhs, direct ? destination :
                        fp(literal(lhs) ? "xmm2" : "xmm0")));
                    machine::Operand right;
                    std::optional<machine::Register> right_reg;
                    if (rhs == lhs) {
                        right_reg = avx ? left : destination;
                    } else if (const auto color = assigned(rhs)) {
                        right_reg = *color;
                    } else if (const auto* immediate = literal(rhs); immediate && immediate->value) {
                        right = scalar_literal(*immediate);
                        operation.may_load = true;
                    } else if (literal(rhs)) {
                        right_reg = assigned(place(rhs, left == fp("xmm2") ? fp("xmm1") : fp("xmm2")));
                    } else {
                        right = slot(rhs);
                        operation.may_load = true;
                    }
                    if (!avx && left != destination) {
                        code.push_back(integer_copy(operation, destination, left));
                        left = destination;
                    }
                    operation.operands = {register_operand(left),
                        right_reg ? register_operand(*right_reg) : std::move(right)};
                    operation.uses = {left};
                    if (right_reg) operation.uses.push_back(*right_reg);
                    else operation.uses.push_back(rhs);
                    if (!avx) operation.ties = {{0, 0}};
                    if (target_color == destination) {
                        code.push_back(std::move(operation));
                    } else {
                        operation.defs.front() = destination;
                        auto save = target_color ? integer_copy(operation, target, destination)
                                                 : save_value(target, destination);
                        code.push_back(std::move(operation));
                        code.push_back(std::move(save));
                    }
                    continue;
                }
            }
            if (operation.opcode == Opcode::ShldImm || operation.opcode == Opcode::ShrdImm) {
                const auto target = operation.defs.front();
                const auto dest = assigned(target);
                const auto input = assigned(operation.uses[0]);
                const auto other = assigned(operation.uses[1]);
                const auto acc = fixed_gpr("rax", machine::i64);
                const auto scratch = fixed_gpr("rcx", machine::i64);
                if (!input) operation.uses[0] = load_into(operation.uses[0], acc);
                if (!other) operation.uses[1] = load_into(operation.uses[1], scratch);
                if (!dest) operation.defs.front() = acc;
                const auto result = operation.defs.front();
                code.push_back(std::move(operation));
                if (!dest) code.push_back(save_value(target, result));
                continue;
            }
            const auto base_opcode = x86_64::base_opcode(operation.opcode);
            if (has_property(operation.opcode, OpcodeProperty::Immediate) &&
                (!scalar_arithmetic(base_opcode).empty() || !variable_shift(base_opcode).empty()) &&
                operation.uses.front().mode.bits <= 64) {
                const auto target = operation.defs.front();
                const auto source = operation.uses.front();
                const auto target_color = assigned(target);
                const auto source_color = assigned(source);
                if (!target_color || !source_color) {
                    const auto destination = target_color.value_or(fixed_gpr("rax", target.mode));
                    const auto& immediate = std::get<machine::ImmediateOperand>(operation.operands[1]);
                    const auto bits = source.mode.bits;
                    if (!target_color && !source_color && options_.fold_memory_operands &&
                        immediate_home_update(operation) && !literal(source)) {
                        const auto home = current_.stack_slots[slot(target).slot.value].frame_color;
                        if (home && home == current_.stack_slots[slot(source).slot.value].frame_color) {
                            auto update = make(SimdSelection::alu_form(decode_opcode(base_opcode), bits));
                            update.operands = {immediate_operand(immediate.value, 0, machine::i64, bits == 64),
                                               slot(target)};
                            update.uses = {source};
                            update.defs = {machine::Register::physical_register(flags_storage, machine::i64), target};
                            update.may_load = update.may_store = true;
                            code.push_back(std::move(update));
                            continue;
                        }
                    }
                    const bool factor = options_.peephole2 && base_opcode == Opcode::Mul && bits >= 32 &&
                        (immediate.value == 0 || immediate.value == 3 ||
                         immediate.value == 5 || immediate.value == 9);
                    const bool rorx = options_.peephole2 &&
                        (base_opcode == Opcode::Rotl || base_opcode == Opcode::Rotr) &&
                        (bits == 32 || bits == 64) && !defines_arithmetic_flags(operation) &&
                        subtarget_.has_feature(Feature::Bmi2) &&
                        subtarget_.has_instruction(bits == 64 ? Instruction::Rorxq : Instruction::Rorxl) &&
                        source_color && source_color != destination;
                    const auto input = source_color && (factor || rorx)
                        ? *source_color : load_into(source, destination);
                    operation.uses.front() = input;
                    operation.operands.front() = register_operand(input);
                    if (input == destination && !factor && !rorx) operation.ties = {{0, 0}};
                    if (target_color) {
                        code.push_back(std::move(operation));
                    } else {
                        operation.defs.front() = destination;
                        auto save = save_value(target, destination);
                        code.push_back(std::move(operation));
                        code.push_back(std::move(save));
                    }
                    continue;
                }
            }
            const bool branch = operation.kind == machine::InstructionKind::ConditionalBranch;
            const auto folded = branch ? operation.condition_predicate : operation.opcode;
            if (has_property(folded, OpcodeProperty::Memory)) {
                const auto base = x86_64::base_opcode(folded);
                const bool scalar = !scalar_arithmetic(base).empty() ||
                    has_property(base, OpcodeProperty::Comparison) ||
                    base == Opcode::Fadd || base == Opcode::Fsub ||
                    base == Opcode::Fmul || base == Opcode::Fdiv;
                const auto offset = branch ? 2U : 0U;
                if (scalar && operation.operands.size() >= 5 + offset) {
                    for (unsigned index = 1; index <= 2; ++index) {
                        auto* operand = std::get_if<machine::RegisterOperand>(
                            &operation.operands[index + offset]);
                        if (!operand || assigned(operand->value)) continue;
                        const auto scratch = fixed_gpr(index == 1 ? "rax" : "rcx",
                                                       operand->value.mode);
                        operand->value = load_into(operand->value, scratch);
                        operation.uses[index] = scratch;
                    }
                }
            }
            if (operation.opcode == Opcode::Fselect) {
                const auto target = operation.defs.front();
                const auto mode = target.mode;
                if (operation.uses.size() == 1 && operation.operands.size() >= 4) {
                    SimdSelection(temps_, current_, subtarget_, options_, homes,
                                  operation, code).run(diagnostics_);
                    continue;
                }
                const auto x0 = xmm("xmm0", mode);
                const auto x1 = xmm("xmm1", mode);
                const auto x2 = xmm("xmm2", mode);
                const bool avx = subtarget_.has_feature(Feature::Avx);
                const bool fused = !operation.condition_predicate.empty();
                const bool literals = !fused && operation.uses.size() == 1;
                const auto destination = assigned(target);
                const auto emit = [&](Opcode opcode, machine::Register dest,
                                      std::initializer_list<machine::Register> inputs, bool tied = false) {
                    auto step = make(opcode);
                    step.defs = {dest};
                    step.uses = inputs;
                    for (const auto input : inputs) step.operands.push_back(register_operand(input));
                    if (tied) step.ties = {{0, 0}};
                    code.push_back(std::move(step));
                };
                auto result = x0;
                if (fused) {
                    auto left = operation.uses[0];
                    auto right = operation.uses[1];
                    const auto pred = operation.condition_predicate;
                    if (pred == Opcode::FcmpGt || pred == Opcode::FcmpGe) std::swap(left, right);
                    // SSE2 can consume a dead true arm in place. The
                    // comparison overwrites the other accumulator and
                    // its mask is still intact when ANDN reads it.
                    const auto index = static_cast<std::size_t>(&operation - block.instructions.data());
                    if (!avx && !subtarget_.has_feature(Feature::Sse41) && dead_input[index] &&
                        destination && destination == assigned(left)) {
                        const auto truth = assigned(operation.uses[2]);
                        const auto falsity = assigned(operation.uses[3]);
                        if (truth && falsity && truth != destination && falsity != destination &&
                            truth != falsity) {
                            const auto rhs = place(right, x1);
                            emit(Opcode::ScalarMaskCompare, *destination, {left, rhs}, true);
                            code.back().condition_predicate = pred;
                            emit(Opcode::ScalarMaskAnd, *truth, {operation.uses[2], *destination}, true);
                            emit(Opcode::ScalarMaskAndNot, *destination, {*destination, operation.uses[3]}, true);
                            emit(Opcode::ScalarMaskOr, target, {*destination, *truth}, true);
                            continue;
                        }
                    }
                    const auto lhs = avx ? place(left, x1) : move_to(left, x0);
                    const auto rhs = place(right, avx ? x2 : x1);
                    emit(Opcode::ScalarMaskCompare, x0, {lhs, rhs}, !avx);
                    code.back().condition_predicate = pred;
                } else {
                    const auto condition = operation.uses.front();
                    const auto acc = fixed_gpr("rax", mode);
                    if (condition.mode.bits < 32) {
                        auto extend = make(Opcode::Zext);
                        extend.defs = {fixed_gpr("rax", machine::i32)};
                        extend.uses = {condition};
                        if (assigned(condition)) extend.operands = {register_operand(condition)};
                        else {
                            extend.operands = {slot(condition)};
                            extend.may_load = true;
                        }
                        code.push_back(std::move(extend));
                    } else {
                        load_into(condition, fixed_gpr("rax", condition.mode));
                    }
                    emit(Opcode::ScalarMaskNegate, acc, {acc}, true);
                    code.back().clobbers = {
                        machine::Register::physical_register(flags_storage, machine::i64)};
                    if (literals) {
                        const auto truth = std::get<machine::ImmediateOperand>(operation.operands[1]).value;
                        const auto falsity = std::get<machine::ImmediateOperand>(operation.operands[2]).value;
                        const auto alu = [&](Opcode opcode, std::uint64_t imm) {
                            emit(opcode, acc, {acc}, true);
                            code.back().operands.push_back(immediate_operand(imm, 0, machine::i32));
                            code.back().clobbers = {
                                machine::Register::physical_register(flags_storage, machine::i64)};
                        };
                        const auto difference = static_cast<std::uint32_t>(truth ^ falsity);
                        if (difference != std::numeric_limits<std::uint32_t>::max())
                            alu(Opcode::AndImm, difference);
                        if (falsity != 0) alu(Opcode::XorImm, falsity);
                        result = destination.value_or(x0);
                    }
                    emit(Opcode::ScalarMaskBits, result, {acc});
                }
                if (!literals) {
                    const auto plan = select_instructions(subtarget_, {mode.bits, true, fused});
                    const auto planned = [&](Instruction instruction) {
                        return std::find(plan.begin(), plan.end(), InstructionCostId{instruction}) != plan.end();
                    };
                    const auto truth = operation.uses[operation.uses.size() - 2];
                    const auto falsity = operation.uses.back();
                    if (planned(Instruction::Vblendvps) || planned(Instruction::Vblendvpd)) {
                        const auto lhs = place(falsity, x2);
                        const auto rhs = place(truth, x1);
                        result = destination.value_or(x1);
                        emit(Opcode::ScalarMaskBlend, result, {lhs, rhs, x0});
                    } else if (planned(Instruction::Blendvps) || planned(Instruction::Blendvpd)) {
                        const auto rhs = place(truth, x2);
                        result = destination && destination != assigned(rhs) ? *destination : x1;
                        move_to(falsity, result);
                        emit(Opcode::ScalarMaskBlend, result, {result, rhs, x0}, true);
                    } else {
                        const auto lhs = place(falsity, x2);
                        if (!avx) code.push_back(integer_copy(operation, x1, x0));
                        emit(Opcode::ScalarMaskAndNot, x1, {avx ? x0 : x1, lhs}, !avx);
                        const auto rhs = place(truth, x2);
                        emit(Opcode::ScalarMaskAnd, x0, {x0, rhs}, !avx);
                        emit(Opcode::ScalarMaskOr, x0, {x0, x1}, !avx);
                    }
                }
                if (destination) {
                    if (*destination != result) code.push_back(integer_copy(operation, target, result));
                    else code.back().defs = {target};
                } else {
                    code.push_back(save_value(target, result));
                }
                continue;
            }
            if (operation.opcode == Opcode::Select) {
                const auto target = operation.defs.front();
                const auto assigned_target = assigned(target);
                const auto dest = assigned_target.value_or(fixed_gpr("rax", target.mode));
                const auto scratch = fixed_gpr(dest.id == fixed_gpr("rax", target.mode).id
                    ? "rcx" : "rax", target.mode);
                const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
                const bool borrow = operation.condition_predicate == Opcode::SubBorrowImm;
                const auto left_arm = operation.uses[operation.uses.size() - 2];
                const auto right_arm = operation.uses.back();
                // A min or max of two spills needs the first input in a
                // register for CMP. Load it straight into the result and
                // keep it as the initial arm of CMOV. Neither input can
                // occupy that register, and CMP leaves the reload intact.
                const bool reuse = options_.peephole2 && !test_ready && !borrow &&
                    !operation.patch && operation.uses.size() == 4 &&
                    !operation.condition_predicate.empty() &&
                    flags_condition(operation.condition_predicate).empty() &&
                    (dest.mode.bits == 32 || dest.mode.bits == 64) &&
                    ((operation.uses[0] == left_arm && operation.uses[1] == right_arm) ||
                     (operation.uses[0] == right_arm && operation.uses[1] == left_arm)) &&
                    !assigned(left_arm) && !assigned(right_arm);
                const bool invert = reuse ? operation.uses[0] == left_arm :
                    !borrow && assigned_target && assigned(left_arm) == assigned_target;
                const auto initial = invert || borrow ? left_arm : right_arm;
                const auto alternative = invert || borrow ? right_arm : left_arm;
                if (borrow) {
                    const bool keep = std::get<machine::ImmediateOperand>(operation.operands[1]).value != 0;
                    operation.condition_predicate = keep ? Opcode::FlagsUge : Opcode::FlagsUlt;
                } else if (flags_condition(operation.condition_predicate).empty() && !test_ready) {
                    auto test = make(Opcode::ScalarSelectTest);
                    test.defs = {flags};
                    test.condition_predicate = operation.condition_predicate;
                    const auto lhs = operation.uses.front();
                    const auto lhs_reg = place(lhs, reuse ? dest : fixed_gpr("rax", lhs.mode));
                    test.uses = {lhs_reg};
                    test.operands = {register_operand(lhs_reg)};
                    if (!operation.condition_predicate.empty()) {
                        if (has_property(operation.condition_predicate, OpcodeProperty::Immediate)) {
                            test.operands.push_back(operation.operands[1]);
                        } else {
                            const auto rhs = operation.uses[1];
                            test.uses.push_back(rhs);
                            if (assigned(rhs)) test.operands.push_back(register_operand(rhs));
                            else {
                                test.operands.push_back(slot(rhs));
                                test.may_load = true;
                            }
                        }
                    }
                    code.push_back(std::move(test));
                }
                auto right = assigned(alternative);
                if (right && right->id == dest.id && assigned(initial) != dest) {
                    right = load_into(alternative, scratch);
                }
                if (!reuse) load_into(initial, dest);
                if (borrow) {
                    auto subtract = make(Opcode::SubImm);
                    subtract.defs = {dest};
                    subtract.uses = {dest};
                    subtract.clobbers = {flags};
                    subtract.ties = {{0, 0}};
                    subtract.operands = {register_operand(dest), immediate_operand(1, 0, dest.mode)};
                    code.push_back(std::move(subtract));
                }
                const auto zero_extend = [&](machine::Register reg) {
                    auto extend = make(Opcode::Zext);
                    auto dword = reg;
                    dword.mode = machine::i32;
                    extend.defs = {dword};
                    extend.uses = {reg};
                    extend.operands = {register_operand(reg)};
                    code.push_back(std::move(extend));
                };
                if (dest.mode.bits < 32) {
                    zero_extend(dest);
                    if (!right) right = load_into(alternative, scratch);
                    if (*right != dest) zero_extend(*right);
                }
                operation.opcode = invert ? Opcode::ScalarCmovInverted : Opcode::ScalarCmov;
                operation.uses = {dest, right.value_or(alternative), flags};
                operation.operands = {register_operand(dest),
                    right ? register_operand(*right) : machine::Operand(slot(alternative))};
                operation.ties = {{0, 0}};
                operation.clobbers.clear();
                operation.may_load = !right;
                finish(target, dest);
                continue;
            }
            if ((operation.opcode == Opcode::Iszero || operation.opcode == Opcode::Fiszero) &&
                operation.uses.front().mode.bits <= 64) {
                const auto source = operation.uses.front();
                const auto target = operation.defs.front();
                const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
                if (operation.opcode == Opcode::Iszero) {
                    const auto dest = assigned(target).value_or(fixed_gpr("rax", target.mode));
                    const auto input = move_to(source,
                        machine::Register::physical_register({dest.id}, source.mode));
                    auto test = make(Opcode::ScalarSelectTest);
                    test.defs = {flags};
                    test.uses = {input};
                    test.operands = {register_operand(input)};
                    code.push_back(std::move(test));
                    operation.opcode = Opcode::FlagsEq;
                    operation.uses = {flags};
                    operation.operands.clear();
                    operation.clobbers.clear();
                } else {
                    const auto input = place(source, xmm("xmm0", source.mode));
                    if (hir_.function(current_.source).naked) {
                        operation.opcode = Opcode::FcmpEq;
                        operation.uses = {input};
                        operation.operands = {register_operand(input), immediate_operand(0, 0, source.mode)};
                        finish(target, fixed_gpr("rax", target.mode));
                        continue;
                    }
                    const auto zero = xmm("xmm1", source.mode);
                    auto clear = make(Opcode::PhiLiteral);
                    clear.defs = {zero};
                    clear.operands = {immediate_operand(0, 0, source.mode), register_operand(zero)};
                    code.push_back(std::move(clear));
                    operation.opcode = Opcode::FcmpEq;
                    operation.uses = {input, zero};
                    operation.operands = {register_operand(input), register_operand(zero),
                        register_operand(fixed_gpr("rdx", machine::i8))};
                }
                finish(target, fixed_gpr("rax", target.mode));
                continue;
            }
            const auto predicate = x86_64::base_opcode(operation.opcode);
            const bool flags_result = !flags_condition(operation.opcode).empty();
            const bool integer_test = predicate == Opcode::TestEq || predicate == Opcode::TestNe;
            const bool comparison = has_property(predicate, OpcodeProperty::Comparison);
            if (operation.kind == machine::InstructionKind::Target &&
                !has_property(predicate, OpcodeProperty::Vector) &&
                operation.defs.size() == 1 && (flags_result || integer_test || comparison) &&
                (operation.uses.empty() || operation.uses.front().mode.bits <= 64)) {
                const auto target = operation.defs.front();
                if (!flags_result) {
                    const bool fp = has_property(predicate, OpcodeProperty::Floating);
                    const bool pointer = has_property(operation.opcode, OpcodeProperty::Memory);
                    const bool immediate = has_property(operation.opcode, OpcodeProperty::Immediate);
                    const bool swapped = predicate == Opcode::FcmpLt || predicate == Opcode::FcmpLe;
                    const unsigned lhs = swapped ? 1U : 0U;
                    const unsigned rhs = swapped ? 0U : 1U;
                    const auto left = operation.uses[lhs];
                    const auto left_reg = place(left, fp ? xmm(swapped ? "xmm1" : "xmm0", left.mode)
                        : fixed_gpr(pointer ? "rdx" : "rax", left.mode));
                    operation.uses[lhs] = left_reg;
                    operation.operands[lhs] = register_operand(left_reg);
                    if (!pointer && !immediate) {
                        const auto right = operation.uses[rhs];
                        if (right != left && !assigned(right) && !literal(right)) {
                            operation.operands[rhs] = slot(right);
                            operation.may_load = true;
                        } else {
                            const auto reg = right == left ? left_reg : place(right,
                                fp ? xmm(swapped ? "xmm0" : "xmm1", right.mode) : fixed_gpr("rcx", right.mode));
                            operation.uses[rhs] = reg;
                            operation.operands[rhs] = register_operand(reg);
                        }
                    }
                }
                if (!hir_.function(current_.source).naked && (predicate == Opcode::FcmpEq || predicate == Opcode::FcmpNe))
                    operation.operands.push_back(register_operand(fixed_gpr("rdx", machine::i8)));
                finish(target, fixed_gpr("rax", target.mode));
                continue;
            }
            const bool to_fp = operation.opcode == Opcode::Sitofp || operation.opcode == Opcode::Uitofp;
            const bool from_fp = operation.opcode == Opcode::Fptosi || operation.opcode == Opcode::Fptoui;
            if ((to_fp || from_fp) && operation.uses.front().mode.bits <= 64 &&
                operation.defs.front().mode.bits <= 64) {
                const auto source = operation.uses.front();
                const auto target = operation.defs.front();
                const bool sign = operation.opcode == Opcode::Sitofp || operation.opcode == Opcode::Fptosi;
                const bool wide_unsigned = !sign && (to_fp ? source.mode.bits : target.mode.bits) == 64;
                const auto fp_mode = to_fp ? target.mode : source.mode;
                const bool constrained = hir_.function(current_.source).naked;
                const auto x0 = constrained && !to_fp && wide_unsigned
                    ? machine::Register::physical_register({operation.clobbers.front().id}, fp_mode)
                    : xmm("xmm0", fp_mode);
                const auto acc = constrained && to_fp && (source.mode.bits < 32 || !sign)
                    ? operation.clobbers.front() : fixed_gpr("rax", to_fp ? machine::i64 : target.mode);
                const auto output = constrained ? *assigned(target) : to_fp ? x0 : acc;
                const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
                if (wide_unsigned) {
                    const auto input = move_to(source, to_fp ? acc : x0);
                    operation.opcode = to_fp ? Opcode::ScalarUintToFloat : Opcode::ScalarFloatToUint;
                    operation.uses = {input};
                    operation.operands = {register_operand(input)};
                    operation.clobbers = {flags, input};
                    if (!constrained) {
                        operation.clobbers.push_back(temps_(fixed_gpr("r10", machine::i64)));
                        if (from_fp) operation.clobbers.push_back(xmm("xmm1", fp_mode));
                    }
                    if (assigned(target) == output) {
                        code.push_back(std::move(operation));
                    } else {
                        operation.defs = {output};
                        auto save = assigned(target) ? integer_copy(operation, target, output)
                                                     : save_value(target, output);
                        code.push_back(std::move(operation));
                        code.push_back(std::move(save));
                    }
                } else {
                    const auto dest = assigned(target).value_or(output);
                    const bool clear = to_fp && !optimizing_for_size(options_);
                    const auto merge = operation.uses.size() == 2
                        ? assigned(operation.uses[1]) : std::nullopt;
                    operation.uses.resize(1);
                    if (to_fp && (source.mode.bits < 32 || !sign)) {
                        auto extend = make(sign ? Opcode::Sext : Opcode::Zext);
                        extend.defs = {acc};
                        extend.uses = {source};
                        if (assigned(source)) extend.operands = {register_operand(source)};
                        else {
                            extend.operands = {slot(source)};
                            extend.may_load = true;
                        }
                        operation.uses = {acc};
                        operation.operands = {register_operand(acc)};
                        code.push_back(std::move(extend));
                    } else if (assigned(source)) {
                        operation.operands = {register_operand(source)};
                    } else if (literal(source)) {
                        const auto reg = move_to(source, x0);
                        operation.uses = {reg};
                        operation.operands = {register_operand(reg)};
                    } else {
                        operation.operands = {slot(source)};
                        operation.may_load = true;
                    }
                    if (merge) {
                        operation.uses.push_back(*merge);
                    } else if (clear) {
                        auto zero = make(Opcode::ScalarClearFloat);
                        zero.defs = {dest};
                        code.push_back(std::move(zero));
                        operation.uses.push_back(dest);
                        operation.ties = {{0, 1}};
                    }
                    operation.opcode = to_fp ? Opcode::ScalarIntToFloat : Opcode::ScalarFloatToInt;
                    finish(target, output);
                }
                continue;
            }
            if ((operation.opcode == Opcode::Trunc || operation.opcode == Opcode::Sext ||
                 operation.opcode == Opcode::Zext || operation.opcode == Opcode::Reinterpret ||
                 operation.opcode == Opcode::Freinterpret || operation.opcode == Opcode::Fextend ||
                 operation.opcode == Opcode::Ftruncate) &&
                operation.uses.front().mode.bits <= 64 && operation.defs.front().mode.bits <= 64) {
                const auto source = operation.uses.front();
                const auto target = operation.defs.front();
                const auto floating = [&](machine::Register reg) {
                    return reg.kind == machine::RegisterKind::Virtual &&
                        current_.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Floating;
                };
                const bool from_float = floating(source);
                const bool to_float = floating(target);
                const auto output = to_float ? xmm("xmm0", target.mode) : fixed_gpr("rax", target.mode);
                const bool bitcast = from_float != to_float;
                const bool staged_extension = !options_.peephole2 && assigned(source) &&
                    source.mode.bits < target.mode.bits &&
                    (operation.opcode == Opcode::Sext ||
                     (operation.opcode == Opcode::Zext && source.mode.bits < 32));
                if (staged_extension) {
                    auto dest = assigned(target).value_or(output);
                    dest.mode = source.mode;
                    operation.uses.front() = load_into(source, dest);
                    operation.operands.front() = register_operand(dest);
                } else if ((!from_float && !to_float && !assigned(source)) ||
                           (bitcast && !assigned(source) && !literal(source))) {
                    operation.operands.front() = slot(source);
                    operation.may_load = true;
                } else {
                    const auto reg = place(source, from_float ? xmm("xmm0", source.mode)
                        : fixed_gpr("rax", source.mode));
                    operation.uses.front() = reg;
                    operation.operands.front() = register_operand(reg);
                }
                finish(target, output);
                continue;
            }
            const auto opcode = operation.opcode;
            // An immediate store saves the instruction that constructs
            // its only data operand. Zeroing a register can be shorter.
            const auto stored_immediate = [&](machine::Register target) -> std::optional<machine::ImmediateOperand> {
                if (!dead_input[static_cast<std::size_t>(&operation - block.instructions.data())] ||
                    code.empty() || code.back().opcode != Opcode::Constant ||
                    target.kind != machine::RegisterKind::Virtual || reads[target.id] != 1 ||
                    code.back().defs.size() != 1 || code.back().defs.front() != target ||
                    code.back().patch || operation.patch || code.back().has_side_effects) return std::nullopt;
                auto immediate = std::get<machine::ImmediateOperand>(code.back().operands.front());
                const auto bits = target.mode.bits;
                if ((optimizing_for_size(options_) && bits >= 32 && !immediate.value) || bits > 64 ||
                    (bits == 64 && !std::in_range<std::int32_t>(static_cast<std::int64_t>(immediate.value))))
                    return std::nullopt;
                bind_debug_constant(target, immediate);
                immediate.is_signed = bits == 64;
                return immediate;
            };
            if (opcode == Opcode::Store || opcode == Opcode::GlobalStore) {
                if (auto immediate = stored_immediate(operation.uses.front())) {
                    immediate->mode = operation.uses.front().mode;
                    operation.operands.back() = *immediate;
                    operation.uses.clear();
                    code.back() = std::move(operation);
                } else {
                    code.push_back(std::move(operation));
                }
                continue;
            }
            if (opcode == Opcode::OutgoingStore) {
                if (auto immediate = stored_immediate(operation.uses.front())) {
                    immediate->mode = operation.uses.front().mode;
                    operation.operands.front() = *immediate;
                    operation.uses.erase(operation.uses.begin());
                    code.back() = std::move(operation);
                } else {
                    code.push_back(std::move(operation));
                }
                continue;
            }
            const bool load = opcode == Opcode::PointerLoad || opcode == Opcode::IndexedLoad;
            const bool store = opcode == Opcode::PointerStore || opcode == Opcode::IndexedStore;
            const bool indexed = opcode == Opcode::IndexedLoad || opcode == Opcode::IndexedStore;
            if ((!load && !store) ||
                (load ? operation.defs.front().mode : operation.uses.back().mode).bits > 64) {
                code.push_back(std::move(operation));
                continue;
            }

            const auto base = operation.uses.front();
            const auto target = load ? operation.defs.front() : operation.uses.back();
            const auto color = assigned(target);
            const auto use = [&](std::size_t index, machine::Register reg) {
                operation.uses[index] = reg;
                operation.operands[index] = register_operand(reg);
            };
            const auto rcx = fixed_gpr("rcx", machine::i64);
            const auto rax = fixed_gpr("rax", machine::i64);
            const auto address_start = code.size();
            const auto base_color = assigned(base);
            const auto symbol = indexed && load && !base_color && !operation.patch &&
                operation.operands.size() <= 3 && base.kind == machine::RegisterKind::Virtual
                ? spilled_bases.find(base.id) : spilled_bases.end();
            if (symbol != spilled_bases.end()) {
                operation.operands.front() = symbol->second;
            } else if (!base_color || (!indexed && store && !color && base_color->id == rcx.id)) {
                const auto scratch = !indexed && store && color && color->id == rax.id
                    ? temps_(fixed_gpr("r10", base.mode)) : fixed_gpr("rax", base.mode);
                use(0, load_into(base, scratch));
            }
            if (indexed) {
                const auto index = operation.uses[1];
                const auto at = load ? 2u : 3u;
                if (operation.operands.size() == at)
                    operation.operands.push_back(immediate_operand(mode_bytes(target.mode), 0, machine::i64));
                auto& scale = std::get<machine::ImmediateOperand>(operation.operands[at]);
                if (scale.value != 1 && scale.value != 2 &&
                    scale.value != 4 && scale.value != 8) {
                    const auto scratch = load_into(index, fixed_gpr("rcx", index.mode));
                    auto scale_index = target_instruction(Opcode::ScaleIndex, operation.location);
                    scale_index.inline_site = operation.inline_site;
                    scale_index.take_debug_place(operation);
                    scale_index.defs = {rcx};
                    scale_index.uses = {rcx};
                    scale_index.operands = {scale};
                    scale_index.ties = {{0, 0}};
                    scale_index.clobbers = {
                        machine::Register::physical_register(flags_storage, machine::i64)};
                    code.push_back(std::move(scale_index));
                    use(1, scratch);
                    scale.value = 1;
                } else if (!assigned(index)) {
                    use(1, load_into(index, fixed_gpr("rcx", index.mode)));
                }
            }
            operation.clobbers.clear();
            if (load) {
                if (symbol != spilled_bases.end()) operation.uses.erase(operation.uses.begin());
                operation.opcode = indexed ? Opcode::ScalarIndexedLoad : Opcode::ScalarPointerLoad;
                if (!color) {
                    const auto scratch = fixed_gpr("rax", target.mode);
                    auto save = save_value(target, scratch);
                    operation.defs.front() = scratch;
                    code.push_back(std::move(operation));
                    code.push_back(std::move(save));
                    continue;
                }
            } else {
                if (const auto immediate = stored_immediate(target)) {
                    const auto bits = target.mode.bits;
                    const auto at = indexed ? 2U : 1U;
                    operation.uses.pop_back();
                    operation.operands.erase(operation.operands.begin() + at);
                    for (unsigned i = 0; i < at; ++i) {
                        operation.uses[i] = *assigned(operation.uses[i]);
                        operation.operands[i] = register_operand(operation.uses[i]);
                    }
                    operation.operands.insert(operation.operands.begin(), *immediate);
                    if (operation.operands.size() == (indexed ? 4U : 2U))
                        operation.operands.push_back(immediate_operand(0, 0, machine::i64));
                    operation.opcode = bits == 8 ? Opcode::ScalarIndexedMovb :
                        bits == 16 ? Opcode::ScalarIndexedMovw :
                        bits == 32 ? Opcode::ScalarIndexedMovl : Opcode::ScalarIndexedMovq;
                    code.back() = std::move(operation);
                    continue;
                }
                operation.opcode = indexed ? Opcode::ScalarIndexedStore : Opcode::ScalarPointerStore;
                const auto value_at = indexed ? 2U : 1U;
                // A dword store can read the low view of an assigned qword.
                // A reload preparing the address can separate the cast
                // and store. It must leave the source register intact.
                const auto store_index = static_cast<std::size_t>(&operation - block.instructions.data());
                // A spilled truncation has an extra save between the
                // cast and address setup. Bypass both and the reload.
                const auto count = color ? 1U : 2U;
                if (narrow_stores && dead_input[store_index] && !operation.patch &&
                    target.kind == machine::RegisterKind::Virtual && target.mode == machine::i32 &&
                    reads[target.id] == 1 && address_start >= count) {
                    const auto& cast = code[address_start - count];
                    const auto& last = code[address_start - 1];
                    if (cast.opcode == Opcode::Trunc && !cast.patch && cast.defs.size() == 1 &&
                        last.defs.size() == 1 && last.defs.front() == target &&
                        (color || (last.opcode == Opcode::SpillSave && !last.patch &&
                         last.uses.size() == 1 && last.uses.front() == cast.defs.front())) &&
                        cast.uses.size() == 1 && cast.uses.front().mode == machine::i64 &&
                        std::holds_alternative<machine::RegisterOperand>(cast.operands.front())) {
                        const auto source = assigned(cast.uses.front());
                        const auto* view = source ? canonical_storage_view({source->id}) : nullptr;
                        if (view && view->register_class == RegisterClass::integer &&
                            (!color || source->id != color->id) &&
                            std::ranges::all_of(std::span(code).subspan(address_start), [&](const auto& op) {
                                return op.opcode == Opcode::SpillRestore && op.defs.front().id != source->id;
                            }) &&
                            std::ranges::none_of(operation.register_reservations, [&](const auto& reserved) {
                                return reserved.unit.value == source->id;
                            })) {
                            use(value_at, machine::Register::physical_register({source->id}, machine::i32));
                            if (elided.empty()) elided.resize(current_.virtual_registers.size());
                            elided[target.id] = true;
                            if (!color) current_.stack_slots[homes[target.id]->value].elided = true;
                            const auto end = code.begin() + static_cast<std::ptrdiff_t>(address_start);
                            code.erase(end - count, end);
                        }
                    }
                }
                if (!color && operation.uses[value_at] == target)
                    use(value_at, load_into(target, temps_(fixed_gpr(indexed ? "r10" : "rcx", target.mode))));
            }
            code.push_back(std::move(operation));
        }
        if (options_.peephole2) forward_scalar_spills(code, reads);
        block.instructions = std::move(code);
    }
    if (!elided.empty()) native::discard_debug_values(current_, elided);
}

} // namespace cross::x86_64
