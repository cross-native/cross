// Copyright (C) 2026 Cross contributors
#include <span>
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/machine_ir.hpp"

#include "middle/shrink_wrap.hpp"

#include <algorithm>
#include <bit>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace cross::machine {
bool is_terminator(InstructionKind kind) {
    return kind == InstructionKind::Branch || kind == InstructionKind::ConditionalBranch ||
           kind == InstructionKind::IndirectBranch ||
           kind == InstructionKind::Return || kind == InstructionKind::Unreachable ||
           kind == InstructionKind::Trap;
}

namespace {

bool fail(Diagnostics& diagnostics, SourceLocation location, std::string_view message) {
    diagnostics.error(location, message);
    return false;
}

using BlockIndex = std::unordered_map<std::uint32_t, const Block*>;

bool contains(const std::vector<BlockId>& ids, BlockId wanted) {
    return std::any_of(ids.begin(), ids.end(), [wanted](BlockId id) { return id == wanted; });
}

bool is_power_of_two(std::uint32_t value) {
    return value != 0 && std::has_single_bit(value);
}

bool block_operand(const Operand& operand, BlockId& result) {
    if (const auto* value = std::get_if<BlockOperand>(&operand)) {
        result = value->target;
        return true;
    }
    return false;
}

std::vector<BlockId> block_operands(const Instruction& instruction) {
    std::vector<BlockId> result;
    for (const Operand& operand : instruction.operands) {
        BlockId target;
        if (block_operand(operand, target)) {
            result.push_back(target);
        }
    }
    return result;
}

bool register_operand(const Operand& operand) {
    return std::holds_alternative<RegisterOperand>(operand);
}

bool symbol_operand(const Operand& operand) {
    return std::holds_alternative<SymbolOperand>(operand);
}

bool verify_register(const Register& reg, const Function& function,
                     std::unordered_set<std::uint32_t>& defined_virtuals,
                     bool defining, Diagnostics& diagnostics, SourceLocation location) {
    bool ok = true;
    if (!reg.mode.valid()) {
        ok = fail(diagnostics, location, "machine register has an invalid integer mode");
    }
    if (reg.kind == RegisterKind::Virtual) {
        if (reg.id >= function.virtual_registers.size()) {
            return fail(diagnostics, location, "machine instruction references an unknown virtual register");
        }
        if (function.virtual_registers[reg.id] != reg.mode) {
            ok = fail(diagnostics, location, "machine virtual register mode disagrees with its declaration");
        }
        if (defining && !defined_virtuals.insert(reg.id).second) {
            ok = fail(diagnostics, location, "machine virtual register has more than one definition");
        }
    }
    return ok;
}

bool verify_instruction(const Instruction& instruction, const Function& function,
                        const BlockIndex& blocks_by_id,
                        std::unordered_set<std::uint32_t>& defined_virtuals,
                        Diagnostics& diagnostics) {
    bool ok = true;
    if (instruction.kind == InstructionKind::Target && instruction.opcode.empty()) {
        ok = fail(diagnostics, instruction.location, "target machine instruction has no opcode");
    }
    // Final control words may retain a generic kind for their CFG or call
    // semantics while naming the exact target encoding.
    if (instruction.kind != InstructionKind::Target && !instruction.opcode.empty() &&
        instruction.kind != InstructionKind::Call && !is_terminator(instruction.kind)) {
        ok = fail(diagnostics, instruction.location, "generic machine instruction must not carry a target opcode");
    }
    if (instruction.kind != InstructionKind::ConditionalBranch &&
        instruction.kind != InstructionKind::Target &&
        !instruction.condition_predicate.empty()) {
        ok = fail(diagnostics, instruction.location,
                  "machine condition predicate appears on an unconditional "
                  "generic instruction");
    }
    for (const Register& reg : instruction.defs) {
        ok = verify_register(reg, function, defined_virtuals, true, diagnostics,
                             instruction.location) && ok;
    }
    for (const Register& reg : instruction.uses) {
        ok = verify_register(reg, function, defined_virtuals, false, diagnostics,
                             instruction.location) && ok;
    }
    for (const Register& reg : instruction.clobbers) {
        ok = verify_register(reg, function, defined_virtuals, false, diagnostics,
                             instruction.location) && ok;
    }
    for (const auto& tie : instruction.ties) {
        if (tie.definition >= instruction.defs.size() ||
            tie.use >= instruction.uses.size() ||
            instruction.defs[tie.definition].mode != instruction.uses[tie.use].mode) {
            ok = fail(diagnostics, instruction.location, "invalid machine operand tie");
        }
    }
    for (const auto& operand : instruction.allocation_operands) {
        if (operand.pair.definition >= instruction.defs.size() ||
            operand.pair.use >= instruction.uses.size() ||
            (operand.when_dead && (*operand.when_dead >= instruction.uses.size() ||
                operand.kind != AllocationOperand::Kind::ReadAfterWrite)))
            ok = fail(diagnostics, instruction.location, "invalid machine allocation operand");
    }
    using Constraint = OperandConstraint;
    for (const auto& constraint : instruction.constraints) {
        const auto& values = constraint.role == Constraint::Role::Def ? instruction.defs : instruction.uses;
        if (constraint.index >= values.size() ||
            (constraint.kind == Constraint::Kind::Early && constraint.role != Constraint::Role::Def)) {
            ok = fail(diagnostics, instruction.location, "invalid machine operand constraint");
            continue;
        }
        for (const auto& other : instruction.constraints) {
            if (constraint.role == other.role && constraint.index == other.index &&
                constraint.kind == Constraint::Kind::Fixed && other.kind == Constraint::Kind::Fixed &&
                constraint.unit != other.unit) {
                ok = fail(diagnostics, instruction.location, "contradictory machine operand constraints");
            }
        }
    }
    for (const auto id : instruction.required_homes) {
        if (id.value >= function.virtual_registers.size())
            ok = fail(diagnostics, instruction.location, "invalid machine home requirement");
    }
    for (const auto& reservation : instruction.register_reservations) {
        if (reservation.exempt && reservation.exempt->value >= function.virtual_registers.size()) {
            ok = fail(diagnostics, instruction.location, "invalid machine register reservation");
        }
    }
    for (const auto& effect : instruction.home_register_effects) {
        if (effect.units.empty() || std::ranges::any_of(effect.when_unassigned, [&](auto id) {
                return id.value >= function.virtual_registers.size();
            })) ok = fail(diagnostics, instruction.location, "invalid machine home register effect");
    }
    for (const auto& reg : instruction.call_preserved_views) {
        if (reg.kind != RegisterKind::Physical) {
            ok = fail(diagnostics, instruction.location, "machine register effect requires physical storage");
        }
        ok = verify_register(reg, function, defined_virtuals, false, diagnostics, instruction.location) && ok;
    }
    if (!instruction.call_preserved_views.empty() && instruction.kind != InstructionKind::Call) {
        ok = fail(diagnostics, instruction.location, "preserved views require a machine call");
    }
    for (const Register& reg : instruction.live_across_call) {
        if (reg.kind != RegisterKind::Virtual) {
            ok = fail(diagnostics, instruction.location,
                      "machine call-live value must be a virtual register");
        }
        ok = verify_register(reg, function, defined_virtuals, false,
                             diagnostics, instruction.location) && ok;
    }
    for (const Operand& operand : instruction.operands) {
        if (const auto* immediate = std::get_if<ImmediateOperand>(&operand)) {
            if (!immediate->mode.valid() || immediate->mode.bits > 128) {
                ok = fail(diagnostics, instruction.location,
                          "machine immediate must have an integer mode from 1 through 128 bits");
            } else if (immediate->mode.bits <= 64 && immediate->high != 0) {
                ok = fail(diagnostics, instruction.location,
                          "machine immediate has high bits outside its mode");
            }
        } else if (const auto* symbol = std::get_if<SymbolOperand>(&operand)) {
            if (symbol->name.empty()) {
                ok = fail(diagnostics, instruction.location, "machine symbol operand has an empty name");
            }
        } else if (const auto* block = std::get_if<BlockOperand>(&operand)) {
            if (!blocks_by_id.contains(block->target.value)) {
                ok = fail(diagnostics, instruction.location, "machine instruction targets an unknown block");
            }
        } else if (const auto* address = std::get_if<FrameAddressOperand>(&operand)) {
            if (address->base.kind != RegisterKind::Physical || !address->base.mode.valid() ||
                std::ranges::find(instruction.uses, address->base) == instruction.uses.end()) {
                ok = fail(diagnostics, instruction.location,
                          "machine frame address requires an explicit physical base use");
            }
        } else if (const auto* stack = std::get_if<StackSlotOperand>(&operand)) {
            if (stack->slot.value >= function.stack_slots.size() || !stack->mode.valid()) {
                ok = fail(diagnostics, instruction.location,
                          "machine stack operand references an unknown slot or invalid mode");
            }
        }
    }

    const auto expect_block_count = [&](std::size_t count, std::string_view message) {
        std::size_t actual = 0;
        for (const Operand& operand : instruction.operands) {
            actual += std::holds_alternative<BlockOperand>(operand);
        }
        if (actual != count) {
            ok = fail(diagnostics, instruction.location, message);
        }
    };
    switch (instruction.kind) {
    case InstructionKind::ImplicitDef:
    case InstructionKind::Scratch:
        if (instruction.defs.size() != 1 || !instruction.uses.empty() || !instruction.operands.empty() ||
            instruction.may_load || instruction.may_store || instruction.has_side_effects) {
            ok = fail(diagnostics, instruction.location, "invalid implicit or scratch definition");
        }
        break;
    case InstructionKind::Copy:
        if (!(instruction.defs.size() == 1 && instruction.uses.size() == 1) &&
            !(instruction.operands.size() == 1 &&
              std::holds_alternative<StackSlotOperand>(instruction.operands.front()) &&
              ((instruction.defs.size() == 1 && instruction.uses.empty() && instruction.may_load && !instruction.may_store) ||
               (instruction.uses.size() == 1 && instruction.defs.empty() && instruction.may_store && !instruction.may_load)))) {
            ok = fail(diagnostics, instruction.location, "invalid machine register or stack copy");
        }
        break;
    case InstructionKind::Call:
        if (instruction.operands.empty() ||
            (!register_operand(instruction.operands.front()) && !symbol_operand(instruction.operands.front()))) {
            ok = fail(diagnostics, instruction.location,
                      "machine call requires a symbol or register callee as its first operand");
        }
        if (instruction.direct_callee &&
            (instruction.operands.empty() ||
             !symbol_operand(instruction.operands.front()))) {
            ok = fail(diagnostics, instruction.location,
                      "direct machine call identity requires a symbol callee");
        }
        if (instruction.call_signature &&
            (instruction.direct_callee || instruction.operands.empty() ||
             !register_operand(instruction.operands.front()))) {
            ok = fail(diagnostics, instruction.location,
                      "indirect machine call signature requires a register "
                      "target and no direct identity");
        }
        if (!instruction.call_argument_pieces.empty() &&
            (instruction.call_argument_pieces.size() !=
                 instruction.call_argument_types.size() ||
             std::ranges::find(instruction.call_argument_pieces, 0U) !=
                 instruction.call_argument_pieces.end())) {
            ok = fail(diagnostics, instruction.location,
                      "machine call argument pieces disagree with its "
                      "arguments");
        } else {
            std::size_t argument_operands = 0;
            for (std::size_t index = 0;
                 index < instruction.call_argument_types.size(); ++index) {
                argument_operands +=
                    call_argument_operands(instruction, index).count;
            }
            // With all arguments already placed, a non-tail call can
            // carry the size of the outgoing area its callee pops.
            auto fields = argument_operands + 1;
            if (!argument_operands && instruction.operands.size() == 2 &&
                !instruction.must_tail && !instruction.tail_transfer) {
                if (const auto* bytes = std::get_if<ImmediateOperand>(&instruction.operands.back());
                    bytes && bytes->mode == i64 && !bytes->is_signed && bytes->value &&
                    bytes->value <= function.frame.outgoing_argument_size)
                    ++fields;
            }
            const auto object_cell = [&](const Operand& operand) {
                const auto* cell = std::get_if<StackSlotOperand>(&operand);
                if (!cell || cell->slot.value >= function.stack_slots.size()) return false;
                const auto& slot = function.stack_slots[cell->slot.value];
                if (slot.elided || !slot.spill_for || slot.spill_for->value >= function.virtual_registers.size() || slot.spill_for->value >= function.virtual_register_classes.size()) return false;
                const auto owner = *slot.spill_for;
                if (function.virtual_register_classes[owner.value] != VirtualRegisterClass::Memory ||
                    cell->offset != 0 || cell->mode != function.virtual_registers[owner.value]) return false;
                const auto value = Register::virtual_register(owner, cell->mode);
                return std::ranges::find(instruction.uses, value) != instruction.uses.end() ||
                    std::ranges::find(instruction.defs, value) != instruction.defs.end();
            };
            if (fields > instruction.operands.size() || !std::ranges::all_of(
                    std::span(instruction.operands).subspan(fields), object_cell)) {
                ok = fail(diagnostics, instruction.location,
                          "machine call argument type metadata disagrees "
                          "with operands");
            }
        }
        break;
    case InstructionKind::Branch:
        if (!instruction.defs.empty()) {
            ok = fail(diagnostics, instruction.location, "machine branch cannot define a register");
        }
        expect_block_count(1, "machine branch requires exactly one block target");
        break;
    case InstructionKind::ConditionalBranch:
        if (!instruction.defs.empty()) {
            ok = fail(diagnostics, instruction.location,
                      "machine conditional branch cannot define a register");
        }
        expect_block_count(2, "machine conditional branch requires exactly two block targets");
        break;
    case InstructionKind::IndirectBranch: {
        // A jump out of a naked body also uses the registers that it
        // passes on.
        const auto physical = [](Register value) { return value.kind == RegisterKind::Physical; };
        if (instruction.operands.size() == 1 && instruction.defs.empty()) {
            // A direct jump to a foreign label or to a function entry.
            const auto* symbol = std::get_if<SymbolOperand>(&instruction.operands.front());
            if (symbol && (symbol->label || symbol->function) && std::ranges::all_of(instruction.uses, physical)) break;
        }
        if (!instruction.defs.empty() || instruction.uses.empty() ||
            !std::ranges::all_of(instruction.uses | std::views::drop(1), physical) ||
            instruction.operands.empty() ||
            !register_operand(instruction.operands.front())) {
            ok = fail(diagnostics, instruction.location,
                      "machine indirect branch requires one address register");
        }
        // A register-held alternate entry may have no targets in this CFG.
        break;
    }
    case InstructionKind::Return:
    case InstructionKind::Unreachable:
    case InstructionKind::Trap:
        if (!instruction.defs.empty()) {
            ok = fail(diagnostics, instruction.location, "machine terminator cannot define a register");
        }
        break;
    case InstructionKind::Target:
        break;
    }
    if (instruction.kind != InstructionKind::Call &&
        !instruction.live_across_call.empty()) {
        ok = fail(diagnostics, instruction.location,
                  "call-live values may appear only on a machine call");
    }
    if (instruction.kind != InstructionKind::Call && instruction.must_tail) {
        ok = fail(diagnostics, instruction.location,
                  "must-tail metadata may appear only on a machine call");
    }
    if (instruction.kind != InstructionKind::Call &&
        (!instruction.call_argument_types.empty() ||
         !instruction.call_argument_pieces.empty() ||
         !instruction.call_memory_alignments.empty() ||
         instruction.call_signature)) {
        ok = fail(diagnostics, instruction.location,
                  "call argument types may appear only on a machine call");
    }
    if (!instruction.call_memory_alignments.empty() &&
        instruction.call_memory_alignments.size() != instruction.call_argument_types.size()) {
        ok = fail(diagnostics, instruction.location,
                  "machine call memory arguments disagree with its arguments");
    }
    if ((instruction.result_slot &&
         (instruction.kind == InstructionKind::Call ? !instruction.defs.empty()
          : instruction.kind != InstructionKind::Return || !instruction.uses.empty())) ||
        (instruction.returned_memory_alignment != 0 &&
         (instruction.kind != InstructionKind::Return || instruction.uses.size() != 1))) {
        ok = fail(diagnostics, instruction.location,
                  "machine record boundary in memory has a register value");
    }
    const bool parameter_value = instruction.kind == InstructionKind::Target ||
                                 instruction.kind == InstructionKind::Copy;
    if ((instruction.parameter_memory && !instruction.parameter_byte_offset) ||
        (instruction.parameter_slot &&
         (instruction.kind != InstructionKind::Target ||
          instruction.parameter_slot->value >= function.stack_slots.size() ||
          !instruction.defs.empty() || !instruction.may_store ||
          !instruction.has_side_effects)) ||
        (instruction.parameter_byte_offset &&
         (!parameter_value || instruction.defs.size() != 1 ||
          instruction.parameter_slot || instruction.parameter_address)) ||
        (instruction.parameter_address &&
         (!parameter_value || instruction.defs.size() != 1 ||
          instruction.parameter_slot))) {
        ok = fail(diagnostics, instruction.location, "invalid machine record parameter capture");
    }
    if (!instruction.variadic_state.empty() &&
        instruction.kind != InstructionKind::Target) {
        ok = fail(diagnostics, instruction.location,
                  "variadic state metadata requires its target operation");
    }
    if (instruction.input_projection &&
        (instruction.kind != InstructionKind::Target ||
         instruction.defs.size() != 1 ||
         instruction.input_projection->bit_width == 0 ||
         instruction.input_projection->bit_width !=
             instruction.defs.front().mode.bits)) {
        ok = fail(diagnostics, instruction.location,
                  "machine input projection requires one equally wide "
                  "target definition");
    }
    if (instruction.memory && !instruction.may_load &&
        !instruction.may_store) {
        ok = fail(diagnostics, instruction.location,
                  "machine memory access facts require a load or store");
    }
    if (instruction.result_extension != ExtensionKind::None &&
        (instruction.kind != InstructionKind::Return ||
         instruction.uses.size() != 1)) {
        ok = fail(diagnostics, instruction.location,
                  "machine result extension requires one return value");
    }
    if (instruction.result_composition != ResultComposition::None &&
        (instruction.kind == InstructionKind::Call
             ? instruction.defs.size() < 2
             : instruction.kind != InstructionKind::Return ||
                   instruction.uses.size() < 2 ||
                   instruction.result_extension != ExtensionKind::None)) {
        ok = fail(
            diagnostics, instruction.location,
            "machine result composition requires a return or call of "
            "several pieces and no result extension");
    }
    if (const auto& slot = instruction.delay_slot) {
        const auto kind = instruction.kind;
        if ((kind != InstructionKind::Branch && kind != InstructionKind::ConditionalBranch &&
             kind != InstructionKind::IndirectBranch && kind != InstructionKind::Call &&
             kind != InstructionKind::Return) ||
            (slot->kind != InstructionKind::Target && slot->kind != InstructionKind::Copy) ||
            slot->delay_slot) {
            ok = fail(diagnostics, instruction.location, "invalid machine delay-slot bundle");
        } else {
            ok = verify_instruction(*slot, function, blocks_by_id, defined_virtuals,
                                    diagnostics) && ok;
        }
    }
    if (instruction.patch) {
        if (instruction.kind != InstructionKind::Target ||
            instruction.patch->field_bits == 0 ||
            instruction.patch->field_bits > 64) {
            ok = fail(diagnostics, instruction.location,
                      "machine patch metadata requires a target instruction "
                      "with a 1-through-64-bit field");
        }
    }
    return ok;
}

} // namespace

std::vector<std::uint32_t> reverse_postorder(const Function& function) {
    std::vector<std::uint32_t> order;
    std::vector<bool> seen(function.blocks.size());
    std::vector<std::pair<std::uint32_t, std::size_t>> stack{
        {function.entry.value, 0}};
    seen[function.entry.value] = true;
    while (!stack.empty()) {
        auto& [block, next] = stack.back();
        const auto& successors = function.blocks[block].successors;
        if (next < successors.size()) {
            const auto successor = successors[next++].value;
            if (successor < seen.size() && !seen[successor]) {
                seen[successor] = true;
                stack.push_back({successor, 0});
            }
            continue;
        }
        order.push_back(block);
        stack.pop_back();
    }
    std::reverse(order.begin(), order.end());
    return order;
}

CallArgumentOperands call_argument_operands(const Instruction& call,
                                            std::size_t index) {
    if (call.call_argument_pieces.empty()) return {index + 1, 1};
    std::size_t first = 1;
    for (std::size_t argument = 0; argument < index; ++argument) {
        first += call.call_argument_pieces[argument];
    }
    return {first, call.call_argument_pieces[index]};
}

bool rematerialized(const Function& function, std::uint32_t id) {
    return (id < function.rematerialized_immediates.size() &&
            function.rematerialized_immediates[id]) ||
           (id < function.rematerialized_definitions.size() &&
            function.rematerialized_definitions[id]);
}

std::optional<PhysicalRegisterId> home_register(const Function& function, std::uint32_t id) {
    if (id < function.virtual_register_assignments.size() &&
        function.virtual_register_assignments[id]) {
        return std::nullopt;
    }
    return id < function.virtual_register_homes.size() ? function.virtual_register_homes[id]
                                                       : std::nullopt;
}

std::optional<PhysicalRegisterId> storage_register(const Function& function, std::uint32_t id) {
    if (id < function.virtual_register_assignments.size() &&
        function.virtual_register_assignments[id]) {
        return function.virtual_register_assignments[id];
    }
    return home_register(function, id);
}

std::uint32_t next_frame_color(const Function& function) {
    std::uint32_t next = 0;
    for (const auto& slot : function.stack_slots) {
        if (slot.frame_color) next = std::max(next, *slot.frame_color + 1);
    }
    return next;
}

void share_frame_slots(Function& function, const mir::SlotConflicts& conflicts) {
    std::vector<std::uint32_t> order;
    for (std::uint32_t id = 0; id < conflicts.shared.size(); ++id) {
        if (conflicts.shared[id] && !function.stack_slots[id].elided) order.push_back(id);
    }
    std::stable_sort(order.begin(), order.end(), [&](std::uint32_t left, std::uint32_t right) {
        const auto& a = function.stack_slots[left];
        const auto& b = function.stack_slots[right];
        return a.size != b.size ? a.size > b.size : a.alignment > b.alignment;
    });
    std::vector<std::optional<std::size_t>> group(conflicts.shared.size());
    std::vector<std::vector<std::uint32_t>> groups;
    // Stamp the groups blocked for this slot, without clearing the
    // marks or walking the same conflicts again for each candidate.
    std::vector<std::uint32_t> blocked(order.size(), UINT32_MAX);
    for (const auto id : order) {
        for (const auto other : conflicts.conflicts[id]) {
            if (group[other]) blocked[*group[other]] = id;
        }
        std::size_t chosen = 0;
        while (blocked[chosen] == id) ++chosen;
        if (chosen == groups.size()) groups.emplace_back();
        groups[chosen].push_back(id);
        group[id] = chosen;
    }
    auto color = next_frame_color(function);
    for (const auto& members : groups) {
        if (members.size() < 2) continue;
        for (const auto id : members) function.stack_slots[id].frame_color = color;
        ++color;
    }
}

std::vector<std::uint32_t> frame_slot_alias_roots(const Function& function,
                                                std::size_t count) {
    std::vector<std::uint32_t> storage(count);
    std::unordered_map<std::uint32_t, std::uint32_t> leaders;
    for (std::uint32_t id = 0; id < count; ++id) {
        const auto color = function.stack_slots[id].frame_color;
        storage[id] = color ? leaders.try_emplace(*color, id).first->second : id;
    }
    return storage;
}

std::unordered_map<std::uint32_t, FrameColorShape> frame_color_shapes(const Function& function) {
    std::unordered_map<std::uint32_t, FrameColorShape> shapes;
    for (const auto& slot : function.stack_slots) {
        if (slot.elided || !slot.frame_color) continue;
        auto& shape = shapes[*slot.frame_color];
        shape.size = std::max(shape.size, slot.size);
        shape.alignment = std::max(shape.alignment, slot.alignment);
    }
    return shapes;
}

std::uint32_t place_frame_slots(Function& function,
                                const std::vector<StackSlotId>& order,
                                std::uint32_t begin) {
    struct Hole { std::uint32_t begin, end; };
    std::vector<Hole> holes;
    const auto shapes = frame_color_shapes(function);
    std::unordered_map<std::uint32_t, std::int32_t> colors;
    const auto aligned = [](std::uint32_t value, std::uint32_t alignment) {
        return (value + alignment - 1U) & ~(alignment - 1U);
    };
    auto end = begin;
    for (const auto id : order) {
        auto& slot = function.stack_slots[id.value];
        if (slot.elided) continue;
        if (slot.frame_color && colors.contains(*slot.frame_color)) {
            slot.frame_offset = colors.at(*slot.frame_color);
            continue;
        }
        const auto shape = slot.frame_color ? shapes.at(*slot.frame_color)
            : FrameColorShape{slot.size, slot.alignment};
        auto offset = aligned(end, shape.alignment);
        bool filled = false;
        for (std::size_t index = 0; index < holes.size(); ++index) {
            const auto hole = holes[index];
            const auto at = aligned(hole.begin, shape.alignment);
            if (at > hole.end || shape.size > hole.end - at) continue;
            offset = at;
            const auto place = static_cast<std::ptrdiff_t>(index);
            holes.erase(holes.begin() + place);
            if (hole.end > at + shape.size) {
                holes.insert(holes.begin() + place, {at + shape.size, hole.end});
            }
            if (at > hole.begin) {
                holes.insert(holes.begin() + place, {hole.begin, at});
            }
            filled = true;
            break;
        }
        if (!filled) {
            if (offset > end) holes.push_back({end, offset});
            end = offset + shape.size;
        }
        slot.frame_offset = static_cast<std::int32_t>(offset);
        if (slot.frame_color) colors.emplace(*slot.frame_color, *slot.frame_offset);
    }
    return end;
}

bool verify_structure(const Function& function, Diagnostics& diagnostics) {
    bool ok = true;
    if (function.blocks.empty()) {
        return fail(diagnostics, function.location, "machine function has no blocks");
    }
    if (function.symbol.empty()) {
        ok = fail(diagnostics, function.location, "machine function has an empty linkage symbol");
    }
    if (!function.abi.valid()) {
        ok = fail(diagnostics, function.location,
                  "machine function has no resolved ABI identity");
    }

    BlockIndex blocks_by_id;
    blocks_by_id.reserve(function.blocks.size());
    for (const Block& block : function.blocks) {
        if (!blocks_by_id.emplace(block.id.value, &block).second) {
            ok = fail(diagnostics, block.location, "machine function contains duplicate block IDs");
        }
    }
    if (!blocks_by_id.contains(function.entry.value)) {
        ok = fail(diagnostics, function.location, "machine function entry block does not exist");
    }
    std::unordered_set<std::uint32_t> local_labels;
    for (const auto& label : function.labels) {
        if (!blocks_by_id.contains(label.block.value) ||
            !local_labels.insert(label.label.value).second) {
            ok = fail(diagnostics, function.location,
                      "machine local-label map is invalid");
        }
    }
    if (function.layout.size() != function.blocks.size()) {
        ok = fail(diagnostics, function.location, "machine function layout must contain every block exactly once");
    }
    std::unordered_set<std::uint32_t> layout_blocks;
    bool cold_part = false;
    for (BlockId id : function.layout) {
        if (!blocks_by_id.contains(id.value) || !layout_blocks.insert(id.value).second) {
            ok = fail(diagnostics, function.location,
                      "machine function layout contains an unknown or duplicate block");
            continue;
        }
        if (blocks_by_id.at(id.value)->cold) {
            cold_part = true;
        } else if (cold_part) {
            ok = fail(diagnostics, function.location,
                      "machine function layout puts a hot block after a cold one");
        }
    }
    for (IntegerMode mode : function.virtual_registers) {
        if (!mode.valid()) {
            ok = fail(diagnostics, function.location, "machine function declares a virtual register with invalid mode");
        }
    }
    if (function.virtual_register_classes.size() !=
        function.virtual_registers.size()) {
        ok = fail(diagnostics, function.location,
                  "machine register-class table must cover every virtual register");
    }
    if (function.virtual_register_assignments.size() !=
        function.virtual_registers.size()) {
        ok = fail(diagnostics, function.location,
                  "machine physical-assignment table must cover every "
                  "virtual register");
    }
    if (function.rematerialized_immediates.size() !=
        function.virtual_registers.size()) {
        ok = fail(diagnostics, function.location,
                  "machine rematerialization table must cover every virtual "
                  "register");
    } else {
        for (std::size_t index = 0;
             index < function.rematerialized_immediates.size(); ++index) {
            const auto& immediate =
                function.rematerialized_immediates[index];
            if (!immediate) continue;
            const bool zero_vector_recipe =
                index < function.virtual_register_classes.size() &&
                function.virtual_register_classes[index] ==
                    VirtualRegisterClass::Vector &&
                immediate->mode == function.virtual_registers[index] &&
                immediate->value == 0 && immediate->high == 0;
            const bool scalar_recipe =
                immediate->mode.valid() && immediate->mode.bits <= 128 &&
                immediate->mode == function.virtual_registers[index] &&
                (immediate->mode.bits > 64 || immediate->high == 0);
            if (!zero_vector_recipe && !scalar_recipe) {
                ok = fail(
                    diagnostics, function.location,
                    "machine rematerialized immediate disagrees with its "
                    "virtual register mode");
            }
        }
    }
    if (function.rematerialized_definitions.size() >
        function.virtual_registers.size()) {
        ok = fail(diagnostics, function.location,
                  "machine rematerialization table names an unknown virtual "
                  "register");
    }
    if (!is_power_of_two(function.frame.stack_alignment)) {
        ok = fail(diagnostics, function.location, "machine frame stack alignment must be a power of two");
    }
    if (!is_power_of_two(function.frame.outgoing_argument_alignment)) {
        ok = fail(diagnostics, function.location,
                  "machine outgoing-argument alignment must be a power of two");
    }
    if (function.frame.prologue_block && !function.frame.regional() &&
        (function.frame.elide_incoming_saves ||
         !valid_prologue_block(function, *function.frame.prologue_block))) {
        ok = fail(diagnostics, function.location,
                  "shrink-wrapped prologue block must lie on no cycle and "
                  "dominate every block it reaches");
    }
    std::vector<bool> referenced_virtuals(function.virtual_registers.size());
    std::vector<bool> referenced_slots(function.stack_slots.size());
    for (const auto& slot : function.stack_slots) {
        if (slot.address_home && slot.address_home->value < referenced_slots.size()) {
            referenced_slots[slot.address_home->value] = true;
        }
    }
    const auto mark_virtual = [&](const Register& value) {
        if (value.kind == RegisterKind::Virtual &&
            value.id < referenced_virtuals.size()) {
            referenced_virtuals[value.id] = true;
        }
    };
    for_each_instruction(function, [&](const Instruction& instruction) {
        for (const auto& definition : instruction.defs)
            mark_virtual(definition);
        for (const auto& use : instruction.uses) mark_virtual(use);
        for (const auto& live : instruction.live_across_call)
            mark_virtual(live);
        for (const auto& operand : instruction.operands) {
            if (const auto* reg =
                    std::get_if<RegisterOperand>(&operand)) {
                mark_virtual(reg->value);
            } else if (const auto* stack =
                           std::get_if<StackSlotOperand>(&operand);
                       stack && stack->slot.value < referenced_slots.size()) {
                referenced_slots[stack->slot.value] = true;
            }
        }
    });
    std::unordered_set<std::uint32_t> spill_homes;
    for (std::size_t index = 0; index < function.stack_slots.size(); ++index) {
        const StackSlot& slot = function.stack_slots[index];
        if (slot.id.value != index || slot.size == 0 || !is_power_of_two(slot.alignment)) {
            ok = fail(diagnostics, slot.location,
                      "machine stack slot IDs must be dense with nonzero size and power-of-two alignment");
        }
        if (slot.spill_for &&
            ((slot.kind != StackSlotKind::Spill && slot.kind != StackSlotKind::IncomingArgument) ||
             slot.spill_for->value >= function.virtual_registers.size() ||
             !spill_homes.insert(slot.spill_for->value).second)) {
            ok = fail(diagnostics, slot.location,
                      "machine virtual-register spill home is invalid or duplicated");
        }
        if (slot.hard_register && !slot.hard_register->valid()) {
            ok = fail(diagnostics, slot.location,
                      "machine hard-register slot has an invalid target view");
        }
        if (slot.address_home && (slot.address_home->value >= function.stack_slots.size() ||
                                  slot.address_home->value == index)) {
            ok = fail(diagnostics, slot.location, "machine stack slot has an invalid address home");
        }
        if ((slot.kind == StackSlotKind::CalleeSave) != slot.saved_register.has_value() ||
            (slot.saved_register &&
             (slot.saved_register->kind != RegisterKind::Physical ||
              !slot.saved_register->mode.valid() ||
              slot.saved_register->mode.bits != slot.size * 8U))) {
            ok = fail(diagnostics, slot.location,
                      "machine callee-save slot requires its exact physical register mode");
        }
        const bool assigned_spill =
            slot.spill_for &&
            slot.spill_for->value <
                function.virtual_register_assignments.size() &&
            function.virtual_register_assignments[slot.spill_for->value]
                .has_value();
        // A value that lives in a register of another bank needs no slot.
        const bool rematerialized_spill =
            slot.spill_for && (rematerialized(function, slot.spill_for->value) ||
                               home_register(function, slot.spill_for->value));
        const bool unused_spill =
            slot.spill_for &&
            slot.spill_for->value < referenced_virtuals.size() &&
            !referenced_virtuals[slot.spill_for->value];
        // A local that nothing addresses may stay only to keep the
        // numbering of the slots.
        const bool unused_local = slot.kind == StackSlotKind::Local &&
                                  !slot.spill_for && !referenced_slots[index];
        if (slot.elided &&
            ((!assigned_spill && !rematerialized_spill && !unused_spill &&
              !unused_local) ||
             slot.frame_offset)) {
            ok = fail(diagnostics, slot.location,
                      "machine stack slot may be elided only for an assigned, "
                      "rematerialized, or register-homed virtual register, one "
                      "removed from Machine IR, or a local that nothing addresses");
        }
        if (function.frame.finalized && !slot.elided &&
            !slot.frame_offset.has_value()) {
            ok = fail(diagnostics, slot.location, "finalized machine frame has an unassigned stack slot");
        }
        if (function.frame.finalized && !slot.elided &&
            slot.frame_offset.has_value() &&
            *slot.frame_offset % static_cast<std::int32_t>(slot.alignment) != 0) {
            ok = fail(diagnostics, slot.location,
                      "finalized machine stack slot offset violates its alignment");
        }
    }

    std::unordered_set<std::uint32_t> defined_virtuals;
    for (const Block& block : function.blocks) {
        bool saw_terminator = false;
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            const Instruction& instruction = block.instructions[index];
            if (saw_terminator) {
                ok = fail(diagnostics, instruction.location,
                          "machine instruction follows a block terminator");
            }
            ok = verify_instruction(instruction, function, blocks_by_id, defined_virtuals,
                                    diagnostics) && ok;
            saw_terminator = is_terminator(instruction.kind);
        }
        if (!block.instructions.empty() && !saw_terminator && !block.successors.empty()) {
            ok = fail(diagnostics, block.location,
                      "machine block with successors must end in an explicit terminator");
        }
        for (const auto& program : block.edge_programs) {
            if (block.successors.empty() ||
                (program.target && !contains(block.successors, *program.target))) {
                ok = fail(diagnostics, block.location, "machine edge program has no CFG edge");
            }
            for (const auto& instruction : program.instructions) {
                if (is_terminator(instruction.kind) || instruction.kind == InstructionKind::Call) {
                    ok = fail(diagnostics, instruction.location, "machine edge program transfers control");
                }
                ok = verify_instruction(instruction, function, blocks_by_id, defined_virtuals,
                                        diagnostics) && ok;
            }
        }
        for (BlockId successor : block.successors) {
            if (!blocks_by_id.contains(successor.value)) {
                ok = fail(diagnostics, block.location, "machine block has an unknown successor");
            }
        }
        for (BlockId predecessor : block.predecessors) {
            if (!blocks_by_id.contains(predecessor.value)) {
                ok = fail(diagnostics, block.location, "machine block has an unknown predecessor");
            }
        }
        if (saw_terminator) {
            const Instruction& terminator = block.instructions.back();
            if ((terminator.kind == InstructionKind::Return ||
                 terminator.kind == InstructionKind::Unreachable ||
                 terminator.kind == InstructionKind::Trap) &&
                !block.successors.empty()) {
                ok = fail(diagnostics, terminator.location,
                          "machine return, unreachable, or trap block cannot have successors");
            }
            if (terminator.kind == InstructionKind::Branch ||
                terminator.kind == InstructionKind::ConditionalBranch ||
                terminator.kind == InstructionKind::IndirectBranch) {
                const std::vector<BlockId> targets = block_operands(terminator);
                if (targets != block.successors) {
                    ok = fail(diagnostics, terminator.location,
                              "machine branch successors must match its target operands in order");
                }
            }
        }
    }

    for (const Block& block : function.blocks) {
        for (BlockId successor : block.successors) {
            const auto successor_it = blocks_by_id.find(successor.value);
            if (successor_it != blocks_by_id.end() &&
                !contains(successor_it->second->predecessors, block.id)) {
                ok = fail(diagnostics, block.location,
                          "machine CFG successor is missing its reciprocal predecessor");
            }
        }
        for (BlockId predecessor : block.predecessors) {
            const auto predecessor_it = blocks_by_id.find(predecessor.value);
            if (predecessor_it != blocks_by_id.end() &&
                !contains(predecessor_it->second->successors, block.id)) {
                ok = fail(diagnostics, block.location,
                          "machine CFG predecessor is missing its reciprocal successor");
            }
        }
    }
    if (function.frame.program) {
        for (const auto* instructions : {&function.frame.program->prologue,
                                         &function.frame.program->epilogue}) {
            for (const auto& instruction : *instructions) {
                ok = verify_instruction(instruction, function, blocks_by_id, defined_virtuals,
                                        diagnostics) && ok;
            }
        }
    }
    return ok;
}

bool verify(const Function& function, Diagnostics& diagnostics) {
    bool ok = verify_structure(function, diagnostics);
    if (const auto message = invalid_components(function); !message.empty()) {
        ok = fail(diagnostics, function.location, message);
    }
    return verify_frame_program(function, diagnostics) && ok;
}

bool verify(const Module& module, Diagnostics& diagnostics) {
    bool ok = true;
    std::unordered_set<std::uint32_t> functions;
    for (const Function& function : module.functions) {
        if (!functions.insert(function.source.value).second) {
            ok = fail(diagnostics, function.location,
                      "machine module contains more than one body for a HIR function");
        }
        ok = verify(function, diagnostics) && ok;
    }
    return ok;
}

} // namespace cross::machine
