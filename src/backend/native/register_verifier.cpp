// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/register_verifier.hpp"

#include <algorithm>
#include <map>
#include <numeric>

namespace cross::native {
namespace {
using machine::Register;
using machine::RegisterKind;
using Constraint = machine::OperandConstraint;
// Solve demands backwards through instructions, independently of the allocator's
// block summaries and liveness walker.
MachineLiveness verification_liveness(const machine::Function& function, std::size_t size,
    const LivenessIdentity& identity, const InstructionPredicate& is_phi) {
    MachineLiveness result;
    result.size = size;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        result.block_indices.emplace(function.blocks[b].id.value, b);
        result.blocks.emplace_back();
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (std::size_t b = function.blocks.size(); b-- > 0;) {
            LiveSet needed;
            for (auto successor : function.blocks[b].successors) {
                const auto next = result.index(successor);
                needed.unite(result.blocks[next].in);
                for (const auto& phi : function.blocks[next].instructions) {
                    if (!is_phi(phi)) continue;
                    for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2) {
                        if (std::get<machine::BlockOperand>(phi.operands[i]).target != function.blocks[b].id) continue;
                        if (auto id = identity(std::get<machine::RegisterOperand>(phi.operands[i + 1]).value)) needed.insert(*id);
                    }
                }
            }
            result.blocks[b].out = needed;
            for (auto point = function.blocks[b].instructions.rbegin(); point != function.blocks[b].instructions.rend(); ++point) {
                for (auto reg : point->defs) if (auto id = identity(reg)) needed.erase(*id);
                for (auto reg : point->clobbers) if (auto id = identity(reg)) needed.erase(*id);
                if (!is_phi(*point)) for (auto reg : point->uses) if (auto id = identity(reg)) needed.insert(*id);
            }
            if (needed != result.blocks[b].in) { result.blocks[b].in = std::move(needed); changed = true; }
        }
    }
    return result;
}
void verification_walk(const machine::Block& block, const BlockLiveness& live,
    const LivenessIdentity& identity, const InstructionPredicate& is_phi,
    const std::function<void(std::size_t, const LiveSet&, const LiveSet&)>& visit) {
    LiveSet needed(live.out), after;
    for (std::size_t i = block.instructions.size(); i-- > 0;) {
        after = needed;
        for (auto reg : block.instructions[i].defs) if (auto id = identity(reg)) needed.erase(*id);
        for (auto reg : block.instructions[i].clobbers) if (auto id = identity(reg)) needed.erase(*id);
        if (!is_phi(block.instructions[i])) for (auto reg : block.instructions[i].uses) if (auto id = identity(reg)) needed.insert(*id);
        visit(i, needed, after);
    }
}

}

bool verify_allocation(const machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const InstructionPredicate& is_phi, Diagnostics& diagnostics,
    const AllocationVerification& policy) {
    bool valid = true;
    const auto fail = [&](const SourceLocation& location, const std::string& message) {
        diagnostics.error(location, "invalid register allocation: " + message);
        valid = false;
    };
    std::vector<std::uint32_t> groups(function.virtual_registers.size());
    std::iota(groups.begin(), groups.end(), 0);
    const auto group = [&](std::uint32_t id) {
        while (groups[id] != id) {
            groups[id] = groups[groups[id]];
            id = groups[id];
        }
        return id;
    };
    // A PHI that carries one value through a loop is another name for it.
    // Joining one such PHI can expose a self-edge in the next.
    std::vector<const machine::Instruction*> phis;
    for (const auto& block : function.blocks) for (const auto& instruction : block.instructions)
        if (is_phi(instruction) && instruction.defs.size() == 1 &&
            instruction.defs.front().kind == RegisterKind::Virtual)
            phis.push_back(&instruction);
    bool changed;
    do {
        changed = false;
        for (const auto* phi : phis) {
            const auto result = group(phi->defs.front().id);
            std::optional<std::uint32_t> input;
            for (const auto reg : phi->uses) {
                if (reg.kind != RegisterKind::Virtual) { input.reset(); break; }
                const auto source = group(reg.id);
                if (source == result) continue;
                if (input && *input != source) { input.reset(); break; }
                input = source;
            }
            if (input) {
                groups[result] = *input;
                changed = true;
            }
        }
    } while (changed);
    if (policy.constraints) for (const auto& block : function.blocks) for (const auto& instruction : block.instructions) {
        if (policy.constraints(instruction).same_bits && instruction.defs.size() == 1 && instruction.uses.size() == 1 &&
            instruction.defs[0].kind == RegisterKind::Virtual && instruction.uses[0].kind == RegisterKind::Virtual) {
            groups[group(instruction.defs[0].id)] = group(instruction.uses[0].id);
        }
    }
    const auto physical_candidate = [&](Register reg) {
        RegisterCandidate result{static_cast<std::uint16_t>(reg.id)};
        if (reg.mode.bits > file.units[reg.id].bits) for (const auto& cls : file.classes) for (auto candidate : cls.order) {
            if (candidate.first == reg.id && candidate.count > result.count) result = candidate;
        }
        return result;
    };
    std::vector<std::optional<RegisterCandidate>> virtual_colors(function.virtual_registers.size());
    // The registers of another class that values without a color live in,
    // each one a transfer of the register file reaches from the value's
    // class and width (color_home_registers).
    std::vector<std::optional<RegisterCandidate>> home_colors(function.virtual_registers.size());
    for (std::size_t id = 0; id < function.virtual_registers.size(); ++id) {
        const auto cls = file.class_for(function.virtual_register_classes[id], function.virtual_registers[id].bits);
        if (const auto home = machine::home_register(function, static_cast<std::uint32_t>(id))) {
            const auto reaches = [&](const RegisterTransfer& transfer) {
                if (!cls || transfer.from != *cls || function.virtual_registers[id].bits > transfer.bits ||
                    transfer.to >= file.classes.size()) return false;
                const auto& order = file.classes[transfer.to].order;
                return std::any_of(order.begin(), order.end(), [&](RegisterCandidate candidate) {
                    return candidate.count == 1 && candidate.first == home->value && file.available(candidate);
                });
            };
            if (std::any_of(file.transfers.begin(), file.transfers.end(), reaches)) {
                home_colors[id] = RegisterCandidate{static_cast<std::uint16_t>(home->value)};
            } else {
                fail(function.location, "a home register is outside the transfers of its value's class");
            }
        }
        if (id >= function.virtual_register_assignments.size() || !function.virtual_register_assignments[id]) continue;
        if (cls) for (auto candidate : file.classes[*cls].order) {
            if (candidate.first == function.virtual_register_assignments[id]->value) virtual_colors[id] = candidate;
        }
    }
    // `colored` gives a value's color, and `assigned` also the home register
    // of a value without one, which interference and clobbers concern alike.
    const auto colored = [&](Register reg) -> std::optional<RegisterCandidate> {
        if (reg.kind == RegisterKind::Physical) return physical_candidate(reg);
        return reg.id < virtual_colors.size() ? virtual_colors[reg.id] : std::nullopt;
    };
    const auto assigned = [&](Register reg) -> std::optional<RegisterCandidate> {
        if (const auto color = colored(reg)) return color;
        return reg.kind == RegisterKind::Virtual && reg.id < home_colors.size() ? home_colors[reg.id] : std::nullopt;
    };
    const auto same_storage_value = [&](std::uint32_t a, std::uint32_t b) {
        return group(a) == group(b) &&
            (virtual_colors[a] ? virtual_colors[a] : home_colors[a]) ==
            (virtual_colors[b] ? virtual_colors[b] : home_colors[b]);
    };
    const auto overlap = [&](Register left, Register right) {
        const auto a = assigned(left), b = assigned(right);
        return a && b && file.overlaps(*a, *b);
    };
    const auto virtual_id = [](Register reg) -> std::optional<std::size_t> {
        if (reg.kind == RegisterKind::Virtual) return reg.id;
        return std::nullopt;
    };
    const auto colored_id = [&](Register reg) -> std::optional<std::size_t> {
        if (reg.kind == RegisterKind::Virtual && (virtual_colors[reg.id] || home_colors[reg.id])) return reg.id;
        return std::nullopt;
    };
    const auto live = verification_liveness(function, function.virtual_registers.size(), colored_id, is_phi);
    // Each value's first home slot, and the bits of its widest live home.
    std::vector<std::optional<std::size_t>> first_home(function.virtual_registers.size());
    std::vector<std::uint64_t> home_bits(function.virtual_registers.size());
    for (std::size_t slot = 0; slot < function.stack_slots.size(); ++slot) {
        const auto& home = function.stack_slots[slot];
        if (!home.spill_for || home.spill_for->value >= first_home.size()) continue;
        if (!first_home[home.spill_for->value]) first_home[home.spill_for->value] = slot;
        if (!home.elided) home_bits[home.spill_for->value] = std::max<std::uint64_t>(home_bits[home.spill_for->value], home.size * 8U);
    }
    machine::Function physical_function;
    for (const auto& source : function.blocks) {
        machine::Block block; block.id = source.id; block.successors = source.successors;
        for (const auto& instruction : source.instructions) {
            machine::Instruction copy;
            copy.opcode = instruction.opcode;
            copy.defs = instruction.defs; copy.uses = instruction.uses; copy.clobbers = instruction.clobbers;
            if (is_phi(instruction)) copy.operands = instruction.operands;
            if (instruction.kind == machine::InstructionKind::Copy && instruction.operands.size() == 1) {
                const auto* stack = std::get_if<machine::StackSlotOperand>(&instruction.operands.front());
                const auto owner = stack ? function.stack_slots[stack->slot.value].spill_for : std::nullopt;
                if (owner && function.virtual_register_assignments[owner->value]) {
                    const auto unit = function.virtual_register_assignments[owner->value]->value;
                    for (auto* regs : {&copy.defs, &copy.uses}) std::erase_if(*regs, [&](auto reg) {
                        return reg.kind == RegisterKind::Physical && reg.id == unit;
                    });
                }
            }
            block.instructions.push_back(std::move(copy));
        }
        physical_function.blocks.push_back(std::move(block));
    }
    const auto physical_live = verification_liveness(physical_function, file.units.size(), [](Register reg) -> std::optional<std::size_t> {
        if (reg.kind == RegisterKind::Physical) return reg.id;
        return std::nullopt;
    }, is_phi);
    DenseSet written(file.units.size());
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        const auto& block = function.blocks[b];
        std::vector<DenseSet> physical_after(block.instructions.size(), DenseSet(file.units.size()));
        verification_walk(physical_function.blocks[b], physical_live.blocks[b], [](Register reg) -> std::optional<std::size_t> {
            return reg.kind == RegisterKind::Physical ? std::optional<std::size_t>(reg.id) : std::nullopt;
        }, is_phi, [&](std::size_t i, const LiveSet&, const LiveSet& after) { after.each([&](std::size_t unit) { physical_after[i].insert(unit); }); });
        verification_walk(block, live.blocks[b], colored_id, is_phi,
            [&](std::size_t index, const LiveSet& before, const LiveSet& after) {
                const auto& instruction = block.instructions[index];
                if (instruction.kind == machine::InstructionKind::Copy) {
                    for (const auto& operand : instruction.operands) if (const auto* access = std::get_if<machine::StackSlotOperand>(&operand)) {
                        const auto& slot = function.stack_slots[access->slot.value];
                        const auto& regs = instruction.may_load ? instruction.defs : instruction.uses;
                        if (slot.elided || regs.size() != 1 || regs.front().mode != access->mode || access->offset < 0 ||
                            static_cast<std::uint64_t>(access->offset) + (access->mode.bits + 7U) / 8U > slot.size) {
                            fail(instruction.location, "copy width exceeds or disagrees with its home");
                        }
                    }
                }
                const auto check_set = [&](const LiveSet& values) {
                    std::vector<std::optional<std::uint32_t>> occupied(file.units.size());
                    values.each([&](std::size_t id) {
                        const auto color = virtual_colors[id] ? virtual_colors[id] : home_colors[id];
                        if (color) file.each_unit(*color, [&](unsigned unit) {
                            if (occupied[unit] && !same_storage_value(*occupied[unit], static_cast<std::uint32_t>(id))) {
                                fail(instruction.location, "live values share storage");
                            }
                            occupied[unit] = static_cast<std::uint32_t>(id);
                        });
                    });
                };
                check_set(before);
                check_set(after);
                for (const auto* registers : {&instruction.uses, &instruction.defs}) {
                    for (auto reg : *registers) {
                        if (reg.kind != RegisterKind::Virtual) continue;
                        const auto color = colored(reg);
                        const bool has_assignment = reg.id < function.virtual_register_assignments.size() && function.virtual_register_assignments[reg.id];
                        const bool homed_value = is_phi(instruction) &&
                            ((reg.id < home_bits.size() && home_bits[reg.id] != 0 && home_bits[reg.id] >= reg.mode.bits) ||
                             home_colors[reg.id]);
                        // A byte object can track ordering for field accesses.
                        // The instruction must also name the object's actual cell.
                        const bool object = function.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Memory &&
                            std::ranges::any_of(instruction.operands, [&](const auto& operand) {
                                const auto* field = std::get_if<machine::StackSlotOperand>(&operand);
                                return field && function.stack_slots[field->slot.value].spill_for == machine::VirtualRegisterId{reg.id} &&
                                    !function.stack_slots[field->slot.value].elided;
                            });
                        const bool token = policy.registerless && policy.registerless(reg);
                        if (!has_assignment && (homed_value || token || object)) continue;
                        if (!color || !file.available(*color)) {
                            fail(instruction.location, "operand has no legal, unreserved class candidate");
                        }
                    }
                }
                for (auto def : instruction.defs) {
                    if (def.kind == RegisterKind::Virtual) {
                        if (auto color = assigned(def)) {
                            auto units = file.candidate_units(*color);
                            if (instruction.kind == machine::InstructionKind::Copy && instruction.uses.size() == 1 &&
                                instruction.uses.front().kind == RegisterKind::Physical) units.erase(instruction.uses.front().id);
                            if (units.intersects(physical_after[index])) fail(instruction.location, "definition overwrites a physical live range");
                        }
                    }
                    after.each([&](std::size_t id) {
                        if (def.kind == RegisterKind::Virtual && same_storage_value(def.id, static_cast<std::uint32_t>(id))) return;
                        const auto value = Register::virtual_register({static_cast<std::uint32_t>(id)},
                                                                      function.virtual_registers[id]);
                        const bool copied_source = instruction.kind == machine::InstructionKind::Copy &&
                            instruction.uses.size() == 1 && instruction.uses.front() == value;
                        const bool split_reload = instruction.kind == machine::InstructionKind::Copy && instruction.may_load &&
                            !instruction.operands.empty() && std::holds_alternative<machine::StackSlotOperand>(instruction.operands.front()) &&
                            function.stack_slots[std::get<machine::StackSlotOperand>(instruction.operands.front()).slot.value].spill_for == machine::VirtualRegisterId{static_cast<std::uint32_t>(id)};
                        if (copied_source || split_reload || !overlap(def, value)) return;
                        // A saved value may use an unobserved physical call
                        // result's unit. The call-split check below verifies
                        // its spill and reload; a live result still conflicts.
                        if (instruction.kind == machine::InstructionKind::Call &&
                            def.kind == RegisterKind::Physical &&
                            !file.candidate_units(*assigned(def)).intersects(physical_after[index]) &&
                            std::ranges::find(instruction.live_across_call, value) != instruction.live_across_call.end())
                            return;
                        fail(instruction.location, "definition overwrites a live value");
                    });
                }
                if (!is_phi(instruction) && instruction.kind != machine::InstructionKind::Copy) {
                    for (std::size_t i = 0; i < instruction.uses.size(); ++i) {
                        for (std::size_t j = 0; j < i; ++j) {
                            if (instruction.uses[i] != instruction.uses[j] &&
                                !(instruction.uses[i].kind == RegisterKind::Virtual && instruction.uses[j].kind == RegisterKind::Virtual &&
                                  same_storage_value(instruction.uses[i].id, instruction.uses[j].id)) &&
                                overlap(instruction.uses[i], instruction.uses[j])) {
                                fail(instruction.location, "different inputs share storage");
                            }
                        }
                    }
                }
                auto crossing = after;
                for (auto def : instruction.defs) if (auto id = virtual_id(def)) crossing.erase(*id);
                const bool call = instruction.kind == machine::InstructionKind::Call;
                const auto preservation = call ? instruction_preservation(file, instruction) : CallPreservation{};
                crossing.each([&](std::size_t id) {
                    const auto reg = Register::virtual_register({static_cast<std::uint32_t>(id)},
                                                                function.virtual_registers[id]);
                    const auto color = assigned(reg);
                    if (!color) return;
                    if (call) {
                        if (!preservation.preserves(*color, reg.mode.bits) &&
                            std::find(instruction.live_across_call.begin(),
                                      instruction.live_across_call.end(), reg) == instruction.live_across_call.end()) {
                            fail(instruction.location, "call-clobbered live value is not split");
                        } else if (!preservation.preserves(*color, reg.mode.bits)) {
                            const auto owner = first_home[id]
                                ? function.stack_slots.begin() + static_cast<std::ptrdiff_t>(*first_home[id])
                                : function.stack_slots.end();
                            bool stored = false, reloaded = false;
                            if (owner != function.stack_slots.end() && !owner->elided && owner->size * 8U >= reg.mode.bits) {
                                const auto same_home = [&](const machine::StackSlotOperand& access) {
                                    const auto& slot = function.stack_slots[access.slot.value];
                                    return slot.id == owner->id || (slot.frame_offset && owner->frame_offset &&
                                        *slot.frame_offset + access.offset == *owner->frame_offset);
                                };
                                for (std::size_t point = index; point-- > 0;) {
                                    const auto& code = block.instructions[point];
                                    if (code.kind != machine::InstructionKind::Copy || !code.may_store || code.operands.size() != 1) continue;
                                    const auto* stack = std::get_if<machine::StackSlotOperand>(&code.operands.front());
                                    if (!stack || !same_home(*stack)) continue;
                                    stored = stack->slot == owner->id && stack->offset == 0 && stack->mode.bits >= reg.mode.bits && code.uses.size() == 1 && code.uses[0].mode.bits >= reg.mode.bits && overlap(code.uses[0], reg);
                                    break;
                                }
                                for (std::size_t point = index + 1; point < block.instructions.size(); ++point) {
                                    const auto& code = block.instructions[point];
                                    if (code.kind == machine::InstructionKind::Copy && code.may_load && code.operands.size() == 1) {
                                        const auto* stack = std::get_if<machine::StackSlotOperand>(&code.operands.front());
                                        if (stack && stack->slot == owner->id && stack->offset == 0 && stack->mode.bits >= reg.mode.bits && code.defs.size() == 1 && code.defs[0].mode.bits >= reg.mode.bits && overlap(code.defs[0], reg)) { reloaded = true; break; }
                                    }
                                    if (std::find(code.uses.begin(), code.uses.end(), reg) != code.uses.end() || code.kind == machine::InstructionKind::Call) break;
                                }
                            }
                            if (!stored || !reloaded) fail(instruction.location, "call split has no matching store and reload");
                        }
                    } else {
                        for (auto clobber : instruction.clobbers) {
                            if (overlap(reg, clobber)) fail(instruction.location, "live value overlaps a clobber");
                        }
                    }
                });
                if (!call) for (auto use : instruction.uses) {
                    for (auto clobber : instruction.clobbers) {
                        if (overlap(use, clobber)) fail(instruction.location, "operand overlaps a clobber");
                    }
                }
                if (policy.constraints) for (const auto& [left, right] : policy.constraints(instruction).distinct) {
                    if (left != right && overlap(left, right)) fail(instruction.location, "distinct operands share storage");
                }
                for (const auto& constraint : instruction.constraints) {
                    const auto& operands = constraint.role == Constraint::Role::Def ? instruction.defs : instruction.uses;
                    if (constraint.index >= operands.size()) { fail(instruction.location, "constraint index is out of range"); continue; }
                    const auto value = operands[constraint.index];
                    // A value without a color meets its constraints in the
                    // register it is moved into.
                    const auto color = colored(value);
                    if (!color) continue;
                    switch (constraint.kind) {
                    case Constraint::Kind::Fixed:
                        if (color->first != constraint.unit.value) fail(instruction.location, "fixed operand disagrees");
                        break;
                    case Constraint::Kind::Subset:
                        if (constraint.subset >= file.subsets.size()) {
                            fail(instruction.location, "unknown register subset");
                        } else {
                            auto units = file.candidate_units(*color);
                            units.subtract(file.subsets[constraint.subset]);
                            if (units.count()) fail(instruction.location, "operand is outside its subset");
                        }
                        break;
                    case Constraint::Kind::Early:
                        for (auto use : instruction.uses) {
                            if (overlap(value, use)) fail(instruction.location, "early definition overlaps a use");
                        }
                        break;
                    }
                }
                if (call) {
                    for (std::size_t unit = 0; unit < file.units.size(); ++unit) {
                        if (preservation.preserved_bits[unit] < own.preserved_bits[unit]) written.insert(unit);
                    }
                }
                for (const auto* defs : {&instruction.defs, &instruction.clobbers}) {
                    if (call) continue;
                    for (auto def : *defs) {
                        // A coalesced capture leaves the incoming value intact.
                        if (instruction.kind == machine::InstructionKind::Copy && instruction.uses.size() == 1 &&
                            instruction.defs.size() == 1 && overlap(def, instruction.uses[0])) continue;
                        if (auto color = assigned(def)) file.insert_units(written, *color);
                    }
                }
            });
    }
    std::map<std::uint32_t, std::pair<std::uint32_t, std::uint32_t>> color_layouts;
    for (const auto& slot : function.stack_slots) if (!slot.elided && slot.frame_color && slot.kind == machine::StackSlotKind::Spill) {
        const auto layout = std::pair{slot.size, slot.alignment};
        const auto [at, inserted] = color_layouts.emplace(*slot.frame_color, layout);
        if (!inserted && at->second != layout) fail(function.location, "shared home color has inconsistent size or alignment");
    }
    machine::Function memory;
    memory.entry = function.entry;
    std::vector<std::optional<machine::StackSlotId>> homes(function.virtual_registers.size());
    for (const auto& slot : function.stack_slots) if (slot.spill_for) homes[slot.spill_for->value] = slot.id;
    for (const auto& block : function.blocks) {
        machine::Block copy;
        copy.id = block.id; copy.successors = block.successors;
        for (const auto& instruction : block.instructions) {
            machine::Instruction access;
            access.opcode = instruction.opcode;
            const auto home_reg = [&](Register reg) -> std::optional<Register> {
                if (reg.kind == RegisterKind::Virtual && !assigned(reg) && homes[reg.id] &&
                    !function.stack_slots[homes[reg.id]->value].elided)
                    return Register::virtual_register({homes[reg.id]->value}, machine::i64);
                return std::nullopt;
            };
            if (is_phi(instruction)) {
                for (auto def : instruction.defs) if (auto reg = home_reg(def)) access.defs.push_back(*reg);
                for (std::size_t i = 0; i + 1 < instruction.operands.size(); i += 2) {
                    if (auto reg = home_reg(std::get<machine::RegisterOperand>(instruction.operands[i + 1]).value)) {
                        access.operands.push_back(instruction.operands[i]);
                        access.operands.push_back(machine::RegisterOperand{*reg});
                    }
                }
            }
            if (!is_phi(instruction)) for (const auto& operand : instruction.operands) {
                const auto* stack = std::get_if<machine::StackSlotOperand>(&operand);
                if (!stack || function.stack_slots[stack->slot.value].kind != machine::StackSlotKind::Spill) continue;
                const auto reg = Register::virtual_register({stack->slot.value}, machine::i64);
                const auto& slot = function.stack_slots[stack->slot.value];
                // A byte copy reads one object and writes another. When it
                // names an object's storage and SSA dependency, the latter
                // specifies this particular operand's direction.
                if (slot.spill_for && function.virtual_register_classes[slot.spill_for->value] ==
                        machine::VirtualRegisterClass::Memory) {
                    const auto object = Register::virtual_register(*slot.spill_for, function.virtual_registers[slot.spill_for->value]);
                    const bool reads = std::ranges::find(instruction.uses, object) != instruction.uses.end();
                    const bool writes = std::ranges::find(instruction.defs, object) != instruction.defs.end();
                    if (reads || writes) {
                        if (reads) access.uses.push_back(reg);
                        if (writes) access.defs.push_back(reg);
                        continue;
                    }
                }
                if (instruction.may_load) access.uses.push_back(reg);
                if (instruction.may_store) access.defs.push_back(reg);
            }
            copy.instructions.push_back(std::move(access));
        }
        memory.blocks.push_back(std::move(copy));
    }
    const auto memory_live = verification_liveness(memory, function.stack_slots.size(), virtual_id, is_phi);
    const auto home_overlap = [&](std::size_t a, std::size_t b) {
        const auto& left = function.stack_slots[a]; const auto& right = function.stack_slots[b];
        if (left.frame_offset && right.frame_offset) {
            return *left.frame_offset < *right.frame_offset + static_cast<std::int64_t>(right.size) &&
                   *right.frame_offset < *left.frame_offset + static_cast<std::int64_t>(left.size);
        }
        return left.frame_color && right.frame_color && left.frame_color == right.frame_color;
    };
    // PHI inputs are read in parallel on the incoming edge. The edge
    // resolver may move an input before another result overwrites its cell.
    // Ordinary liveness still requires distinct cells for live results.
    for (std::size_t b = 0; b < memory.blocks.size(); ++b) {
        verification_walk(memory.blocks[b], memory_live.blocks[b], virtual_id, is_phi,
            [&](std::size_t i, const LiveSet&, const LiveSet& after) {
                const auto& access = memory.blocks[b].instructions[i];
                for (auto def : access.defs) after.each([&](std::size_t other) {
                    if (def.id != other && home_overlap(def.id, other)) fail(function.location, "store overwrites a live spill home");
                });
                if (!is_phi(access)) for (auto def : access.defs) for (auto use : access.uses) {
                    if (def.id != use.id && home_overlap(def.id, use.id)) fail(function.location, "a result's home overlaps an operand's home");
                }
            });
    }
    // A save stores its slot from the saved register's first unit on: an
    // FR=0 doubleword save covers the odd half also when the even register
    // is reserved and in no palette.
    const auto saved_span = [&](const machine::StackSlot& slot) {
        const unsigned bits = file.units[slot.saved_register->id].bits;
        return RegisterCandidate{static_cast<std::uint16_t>(slot.saved_register->id),
            static_cast<std::uint16_t>(bits ? std::max(1U, slot.size * 8U / bits) : 1U)};
    };
    if (!function.frame.elide_incoming_saves) written.each([&](std::size_t unit) {
        if (unit >= own.preserved_bits.size() || !own.preserved_bits[unit]) return;
        const auto saved = std::find_if(function.stack_slots.begin(), function.stack_slots.end(),
            [&](const machine::StackSlot& slot) {
                if (slot.elided || slot.kind != machine::StackSlotKind::CalleeSave || !slot.saved_register) return false;
                const auto span = saved_span(slot);
                return file.overlaps(span, {static_cast<std::uint16_t>(unit)}) &&
                    slot.saved_register->mode.bits / span.count >= own.preserved_bits[unit] &&
                    slot.size * 8 / span.count >= own.preserved_bits[unit];
            });
        if (saved == function.stack_slots.end()) fail(function.location, "written preserved unit " + std::to_string(unit) + " has no save");
    });
    return valid;
}

bool verify_parallel_copies(const machine::Function& function,
    const std::vector<ParallelMove>& moves, const std::vector<machine::Instruction>& code,
    const std::vector<ParallelSwap>& swaps, Diagnostics& diagnostics) {
    using Bytes = std::vector<std::uint64_t>;
    std::unordered_map<std::int64_t, std::uint64_t> memory;
    std::size_t register_bytes = 0;
    const auto include = [&](const CopyLocation& place) {
        if (const auto* reg = std::get_if<Register>(&place)) register_bytes = std::max(register_bytes, (static_cast<std::size_t>(reg->id) + 1) * 32);
    };
    for (const auto& move : moves) { include(move.to); include(move.from); }
    for (const auto& instruction : code) {
        for (auto reg : instruction.defs) include(reg);
        for (auto reg : instruction.uses) include(reg);
    }
    std::vector<std::uint64_t> registers(register_bytes);
    for (std::size_t i = 0; i < registers.size(); ++i) registers[i] = i + 1;
    bool valid = true;
    const auto fail = [&](const char* message) {
        diagnostics.error(function.location, std::string("invalid PHI copies: ") + message); valid = false;
    };
    const auto bits = [](const CopyLocation& place) { return std::visit([](const auto& value) { return value.mode.bits; }, place); };
    const auto address = [&](const CopyLocation& place, unsigned byte) {
        if (const auto* reg = std::get_if<Register>(&place)) return std::pair{false, static_cast<std::int64_t>(reg->id) * 32 + byte};
        const auto& home = std::get<machine::StackSlotOperand>(place);
        return std::pair{true, static_cast<std::int64_t>(*function.stack_slots[home.slot.value].frame_offset) + home.offset + byte};
    };
    const auto read = [&](const CopyLocation& place, bool snapshot) {
        Bytes bytes;
        const auto width = (bits(place) + 7U) / 8U;
        if (const auto* home = std::get_if<machine::StackSlotOperand>(&place)) {
            const auto& slot = function.stack_slots[home->slot.value];
            if (slot.elided || home->offset < 0 || static_cast<std::uint64_t>(home->offset) + width > slot.size)
                fail("load exceeds its home");
        }
        for (unsigned i = 0; i < width; ++i) {
            const auto [stack, offset] = address(place, i);
            const auto token = stack ? (static_cast<std::uint64_t>(offset) | (std::uint64_t{1} << 63)) : static_cast<std::uint64_t>(offset + 1);
            const auto found = memory.find(offset);
            bytes.push_back(snapshot ? token : stack ? (found == memory.end() ? token : found->second) : registers[static_cast<std::size_t>(offset)]);
        }
        return bytes;
    };
    const auto write_bytes = [&](const CopyLocation& place, const Bytes& bytes) {
        const auto width = (bits(place) + 7U) / 8U;
        if (const auto* home = std::get_if<machine::StackSlotOperand>(&place)) {
            const auto& slot = function.stack_slots[home->slot.value];
            if (slot.elided || home->offset < 0 || static_cast<std::uint64_t>(home->offset) + width > slot.size)
                fail("store exceeds its home");
        }
        for (unsigned i = 0; i < width; ++i) {
            const auto [stack, offset] = address(place, i);
            const auto value = i < bytes.size() ? bytes[i] : 0;
            if (stack) memory[offset] = value;
            else registers[static_cast<std::size_t>(offset)] = value;
        }
        if (const auto* reg = std::get_if<Register>(&place)) {
            for (unsigned i = width; i < 16; ++i) registers[static_cast<std::size_t>(address(*reg, i).second)] = 0;
        }
    };
    std::vector<Bytes> expected;
    for (const auto& move : moves) {
        (void)read(move.to, true);
        expected.push_back(read(move.from, true));
    }
    for (std::size_t i = 0; i < code.size(); ++i) {
        const auto swap = std::find_if(swaps.begin(), swaps.end(), [&](const auto& item) { return item.instruction == i; });
        if (swap != swaps.end()) {
            const auto left = read(swap->left, false), right = read(swap->right, false);
            write_bytes(swap->left, right); write_bytes(swap->right, left);
            i += swap->count - 1;
            continue;
        }
        const auto& copy = code[i];
        if (copy.kind != machine::InstructionKind::Copy) { fail("unrecognized copy operation"); continue; }
        CopyLocation to, from;
        if (copy.defs.empty()) to = std::get<machine::StackSlotOperand>(copy.operands.front());
        else to = copy.defs.front();
        if (copy.uses.empty()) from = std::get<machine::StackSlotOperand>(copy.operands.back());
        else from = copy.uses.front();
        if (!copy.operands.empty()) {
            const auto& access = std::get<machine::StackSlotOperand>(copy.operands.front());
            const auto reg = copy.may_load ? copy.defs.front() : copy.uses.front();
            if (access.mode != reg.mode) fail("home and register transfer widths disagree");
        }
        write_bytes(to, read(from, false));
    }
    for (std::size_t i = 0; i < moves.size(); ++i) {
        auto wanted = expected[i]; wanted.resize((bits(moves[i].to) + 7U) / 8U);
        if (read(moves[i].to, false) != wanted) fail("sequential copies change a parallel result");
    }
    return valid;
}

} // namespace cross::native
