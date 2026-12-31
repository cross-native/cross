// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/register_verifier.hpp"

#include "common/control_flow.hpp"

#include <algorithm>
#include <deque>
#include <map>
#include <numeric>
#include <set>
#include <tuple>
#include <unordered_map>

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
    // Identify the PHIs once. Every indirect jump can reach every
    // handler, and even one edge can be visited in several iterations.
    std::vector<std::vector<const machine::Instruction*>> phis(function.blocks.size());
    for (std::size_t b = 0; b < function.blocks.size(); ++b)
        for (const auto& instruction : function.blocks[b].instructions)
            if (is_phi(instruction)) phis[b].push_back(&instruction);

    // A block only depends on the live-ins of its successors. In
    // particular, a chain of backward jumps must not force one scan
    // of the entire function for each edge that carries a demand.
    std::vector<std::vector<std::size_t>> predecessors(function.blocks.size());
    for (std::size_t b = 0; b < function.blocks.size(); ++b)
        for (auto successor : function.blocks[b].successors)
            predecessors[result.index(successor)].push_back(b);
    // Keep the initial reverse scan, but let every queued handler run
    // before visiting it again. A stack would repeatedly process the
    // same suffix of a dispatch table as each new handler becomes live.
    std::deque<std::size_t> work(function.blocks.size());
    std::iota(work.rbegin(), work.rend(), std::size_t{0});
    std::vector<bool> queued(function.blocks.size(), true);
    while (!work.empty()) {
        const auto b = work.front();
        work.pop_front();
        queued[b] = false;
        LiveSet needed;
        for (auto successor : function.blocks[b].successors) {
            const auto next = result.index(successor);
            needed.unite(result.blocks[next].in);
            for (const auto* phi : phis[next]) {
                for (std::size_t i = 0; i + 1 < phi->operands.size(); i += 2) {
                    if (std::get<machine::BlockOperand>(phi->operands[i]).target != function.blocks[b].id) continue;
                    if (auto id = identity(std::get<machine::RegisterOperand>(phi->operands[i + 1]).value)) needed.insert(*id);
                }
            }
        }
        result.blocks[b].out = needed;
        for (auto point = function.blocks[b].instructions.rbegin(); point != function.blocks[b].instructions.rend(); ++point) {
            for (auto reg : point->defs) if (auto id = identity(reg)) needed.erase(*id);
            for (auto reg : point->clobbers) if (auto id = identity(reg)) needed.erase(*id);
            if (!is_phi(*point)) for (auto reg : point->uses) if (auto id = identity(reg)) needed.insert(*id);
        }
        if (needed == result.blocks[b].in) continue;
        result.blocks[b].in = std::move(needed);
        for (auto predecessor : predecessors[b]) {
            if (queued[predecessor]) continue;
            work.push_back(predecessor);
            queued[predecessor] = true;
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
    if (policy.constraints) for (const auto& block : function.blocks) for (const auto& instruction : block.instructions) {
        if (policy.constraints(instruction).same_bits && instruction.defs.size() == 1 && instruction.uses.size() == 1 &&
            instruction.defs[0].kind == RegisterKind::Virtual && instruction.uses[0].kind == RegisterKind::Virtual) {
            groups[group(instruction.defs[0].id)] = group(instruction.uses[0].id);
        }
    }
    // A reload is another name for the value of its home.
    struct Transfer { const machine::StackSlotOperand* place; Register reg; };
    const auto transfer = [&](const machine::Instruction& i) -> std::optional<Transfer> {
        if (i.kind != machine::InstructionKind::Copy || i.operands.size() != 1 || i.may_load == i.may_store) return std::nullopt;
        const auto* place = std::get_if<machine::StackSlotOperand>(&i.operands.front());
        const auto& regs = i.may_load ? i.defs : i.uses;
        if (!place || regs.size() != 1) return std::nullopt;
        return Transfer{place, regs.front()};
    };
    const auto home_of = [&](const machine::StackSlotOperand& place) { return function.stack_slots[place.slot.value].spill_for; };
    for (const auto& block : function.blocks) for (const auto& i : block.instructions)
        if (const auto load = transfer(i); load && i.may_load && load->reg.kind == RegisterKind::Virtual && home_of(*load->place))
            groups[group(load->reg.id)] = group(home_of(*load->place)->value);
    // PHIs that bring one value from outside to each other are names for it.
    // Where a cycle of them reads several, a smaller one inside may not.
    std::vector<const machine::Instruction*> phis;
    // Two PHIs of a block with one register are one value when every edge
    // brings both the same one, as a value and its wider view.
    std::vector<std::pair<const machine::Instruction*, const machine::Instruction*>> views;
    for (const auto& block : function.blocks) {
        std::unordered_map<std::uint32_t, std::vector<const machine::Instruction*>> colors;
        for (const auto& instruction : block.instructions) {
            if (!is_phi(instruction) || instruction.defs.size() != 1 ||
                instruction.defs.front().kind != RegisterKind::Virtual) continue;
            phis.push_back(&instruction);
            const auto id = instruction.defs.front().id;
            if (id >= function.virtual_register_assignments.size() || !function.virtual_register_assignments[id]) continue;
            auto& same = colors[function.virtual_register_assignments[id]->value];
            for (const auto* other : same) views.emplace_back(other, &instruction);
            same.push_back(&instruction);
        }
    }
    const auto joined = [&](std::uint32_t a, std::uint32_t b) { return std::minmax({group(a), group(b)}); };
    // Assumes every pair and drops those with an edge that tells them apart.
    const auto equal_views = [&] {
        auto equal = views;
        std::erase_if(equal, [&](const auto& pair) { return group(pair.first->defs.front().id) == group(pair.second->defs.front().id); });
        for (std::size_t count = 0; count != equal.size();) {
            count = equal.size();
            std::set<std::pair<std::uint32_t, std::uint32_t>> assumed;
            for (const auto& [a, b] : equal) assumed.insert(joined(a->defs.front().id, b->defs.front().id));
            std::erase_if(equal, [&](const auto& pair) {
                const auto& [a, b] = pair;
                for (std::size_t i = 0; i + 1 < a->operands.size(); i += 2) {
                    const auto from = std::ranges::find(b->operands, a->operands[i]);
                    if (from == b->operands.end() || from + 1 == b->operands.end()) return true;
                    const auto* left = std::get_if<machine::RegisterOperand>(&a->operands[i + 1]);
                    const auto* right = std::get_if<machine::RegisterOperand>(&*(from + 1));
                    if (!left || !right || left->value.kind != RegisterKind::Virtual || right->value.kind != RegisterKind::Virtual) return true;
                    const auto inputs = joined(left->value.id, right->value.id);
                    if (inputs.first != inputs.second && !assumed.contains(inputs)) return true;
                }
                return false;
            });
        }
        return equal;
    };
    const auto join_phis = [&] {
        std::unordered_map<std::uint32_t, std::vector<Register>> inputs;
        std::vector<std::vector<std::uint32_t>> work(1);
        for (const auto* phi : phis) {
            const auto [node, added] = inputs.try_emplace(group(phi->defs.front().id));
            if (added) work.front().push_back(node->first);
            node->second.insert(node->second.end(), phi->uses.begin(), phi->uses.end());
        }
        bool joined = false;
        while (!work.empty()) {
            const auto nodes = std::move(work.back());
            work.pop_back();
            std::unordered_map<std::uint32_t, std::uint32_t> index;
            for (std::uint32_t n = 0; n < nodes.size(); ++n) index.emplace(nodes[n], n);
            std::vector<std::vector<machine::VirtualRegisterId>> edges(nodes.size());
            for (std::uint32_t n = 0; n < nodes.size(); ++n) for (auto input : inputs[nodes[n]])
                if (input.kind == RegisterKind::Virtual)
                    if (const auto found = index.find(group(input.id)); found != index.end()) edges[n].push_back({found->second});
            const auto component = strongly_connected_components(nodes.size(), [&](auto n) -> const auto& { return edges[n]; });
            std::map<std::uint32_t, std::vector<std::uint32_t>> cycles;
            for (std::uint32_t n = 0; n < nodes.size(); ++n) cycles[component[n]].push_back(n);
            for (const auto& [number, members] : cycles) {
                std::set<std::uint32_t> outside;
                std::vector<std::uint32_t> enclosed;
                bool physical = false;
                for (const auto n : members) {
                    bool inside = true;
                    for (auto input : inputs[nodes[n]]) {
                        if (input.kind == RegisterKind::Virtual) {
                            const auto found = index.find(group(input.id));
                            if (found != index.end() && component[found->second] == number) continue;
                            outside.insert(group(input.id));
                        } else physical = true;
                        inside = false;
                    }
                    if (inside) enclosed.push_back(nodes[n]);
                }
                if (outside.size() == 1 && !physical) {
                    for (const auto n : members) groups[nodes[n]] = *outside.begin();
                    joined = true;
                } else if (!enclosed.empty() && enclosed.size() < members.size()) work.push_back(std::move(enclosed));
            }
        }
        return joined;
    };
    bool changed;
    do {
        changed = join_phis();
        for (const auto& [a, b] : equal_views()) {
            groups[group(a->defs.front().id)] = group(b->defs.front().id);
            changed = true;
        }
    } while (changed);
    const auto physical_candidate = [&](Register reg) {
        if (policy.physical_span) return policy.physical_span(reg);
        // The same physical start can denote S0, D0 or Q0. A D input
        // occupies exactly two allocation units even when Q is available.
        if (file.part_bits) return file.view(reg.id, reg.mode.bits);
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
    const auto same_name = [&](std::uint32_t a, std::uint32_t b) { return group(a) == group(b); };
    const auto virtual_id = [](Register reg) -> std::optional<std::size_t> {
        if (reg.kind == RegisterKind::Virtual) return reg.id;
        return std::nullopt;
    };
    const auto colored_id = [&](Register reg) -> std::optional<std::size_t> {
        if (reg.kind == RegisterKind::Virtual && (virtual_colors[reg.id] || home_colors[reg.id])) return reg.id;
        return std::nullopt;
    };
    const auto live = verification_liveness(function, function.virtual_registers.size(), colored_id, is_phi);
    if (const auto entry = live.block_indices.find(function.entry.value); entry != live.block_indices.end())
        live.blocks[entry->second].in.each([&](std::size_t) {
            fail(function.location, "a value is read on a path that does not define it");
        });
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
            if (is_phi(instruction)) {
                for (std::size_t i = 0; i + 1 < instruction.operands.size(); i += 2) {
                    const auto reg = std::get<machine::RegisterOperand>(instruction.operands[i + 1]).value;
                    if (reg.kind != RegisterKind::Physical) continue;
                    file.each_unit(physical_candidate(reg), [&](unsigned unit) {
                        copy.operands.push_back(instruction.operands[i]);
                        copy.operands.emplace_back(machine::RegisterOperand{
                            Register::physical_register({unit}, reg.mode)});
                    });
                }
            }
            if (instruction.kind == machine::InstructionKind::Copy && instruction.operands.size() == 1) {
                const auto* stack = std::get_if<machine::StackSlotOperand>(&instruction.operands.front());
                const auto owner = stack ? function.stack_slots[stack->slot.value].spill_for : std::nullopt;
                if (owner && owner->value < function.virtual_register_assignments.size() &&
                    function.virtual_register_assignments[owner->value]) {
                    const auto unit = function.virtual_register_assignments[owner->value]->value;
                    for (auto* regs : {&copy.defs, &copy.uses}) std::erase_if(*regs, [&](auto reg) {
                        return reg.kind == RegisterKind::Physical && reg.id == unit;
                    });
                }
            }
            for (auto* regs : {&copy.defs, &copy.uses, &copy.clobbers}) {
                const auto original = std::move(*regs);
                for (auto reg : original) {
                    if (reg.kind != RegisterKind::Physical) continue;
                    file.each_unit(physical_candidate(reg), [&](unsigned unit) {
                        regs->push_back(Register::physical_register({unit}, reg.mode));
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
    const auto paths = machine::save_paths(function);
    DenseSet written(file.units.size());
    // The calls that each value in a volatile register crosses.
    std::map<std::uint32_t, std::vector<const machine::Instruction*>> split;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        const auto& block = function.blocks[b];
        std::vector<DenseSet> physical_after(block.instructions.size(), DenseSet(file.units.size()));
        verification_walk(physical_function.blocks[b], physical_live.blocks[b], [](Register reg) -> std::optional<std::size_t> {
            return reg.kind == RegisterKind::Physical ? std::optional<std::size_t>(reg.id) : std::nullopt;
        }, is_phi, [&](std::size_t i, const LiveSet&, const LiveSet& after) { after.each([&](std::size_t unit) { physical_after[i].insert(unit); }); });
        verification_walk(block, live.blocks[b], colored_id, is_phi,
            [&](std::size_t index, const LiveSet& before, const LiveSet& after) {
                const auto& instruction = block.instructions[index];
                if (instruction.kind == machine::InstructionKind::Call && instruction.fixed_arguments) {
                    for (std::size_t i = 0; i < instruction.operands.size(); ++i) {
                        const auto* argument = std::get_if<machine::RegisterOperand>(&instruction.operands[i]);
                        if (!argument) continue;
                        if (i != 0 && argument->value.kind != RegisterKind::Physical)
                            fail(instruction.location, "fixed call argument has no physical endpoint");
                        if (std::ranges::find(instruction.uses, argument->value) == instruction.uses.end())
                            fail(instruction.location, "fixed call register is missing from its uses");
                    }
                }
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
                                fail(instruction.location, "live values %" + std::to_string(*occupied[unit]) + " and %" +
                                    std::to_string(id) + " share storage");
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
                                instruction.uses.front().kind == RegisterKind::Physical)
                                units.subtract(file.candidate_units(physical_candidate(instruction.uses.front())));
                            if (units.intersects(physical_after[index])) fail(instruction.location, "definition overwrites a physical live range");
                        }
                    }
                    after.each([&](std::size_t id) {
                        if (def.kind == RegisterKind::Virtual && same_storage_value(def.id, static_cast<std::uint32_t>(id))) return;
                        const auto value = Register::virtual_register({static_cast<std::uint32_t>(id)},
                                                                      function.virtual_registers[id]);
                        const bool copied_source = instruction.kind == machine::InstructionKind::Copy &&
                            instruction.uses.size() == 1 && instruction.uses.front() == value;
                        // A reload restores its value and what shares its storage.
                        const auto* home = instruction.kind == machine::InstructionKind::Copy && instruction.may_load &&
                            !instruction.operands.empty() ? std::get_if<machine::StackSlotOperand>(&instruction.operands.front()) : nullptr;
                        const auto restored = home ? function.stack_slots[home->slot.value].spill_for : std::nullopt;
                        const bool split_reload = restored && (restored->value == id ||
                            (def.mode.bits >= value.mode.bits && same_name(restored->value, static_cast<std::uint32_t>(id))));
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
                            split[reg.id].push_back(&instruction);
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
                if (!paths.contains(block.id)) return;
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
    // Follow every such value on all paths: a call needs it in a home, and a
    // read needs it back in its register.
    if (!split.empty()) {
        // What a transfer moves: a physical register stands for the slot's owner.
        const auto moves = [&](const Transfer& t, std::uint32_t id) {
            const auto from = t.reg.kind == RegisterKind::Virtual ? std::optional{machine::VirtualRegisterId{t.reg.id}} : home_of(*t.place);
            return from && same_name(from->value, id) && t.place->offset == 0 && t.reg.mode.bits >= function.virtual_registers[id].bits;
        };
        struct Place { std::uint32_t value; machine::StackSlotId slot; };
        std::vector<Place> places;
        std::vector<std::uint32_t> values;
        for (const auto& [id, calls] : split) values.push_back(id);
        for (const auto& block : function.blocks) for (const auto& i : block.instructions) if (const auto t = transfer(i))
            for (auto id : values) if (moves(*t, id) && std::ranges::none_of(places, [&](const Place& p) { return p.value == id && p.slot == t->place->slot; }))
                places.push_back({id, t->place->slot});
        const auto alias = [&](const machine::StackSlotOperand& a, machine::StackSlotId b) {
            const auto& left = function.stack_slots[a.slot.value];
            const auto& right = function.stack_slots[b.value];
            return left.id == right.id || (left.frame_offset && right.frame_offset &&
                *left.frame_offset < *right.frame_offset + static_cast<std::int64_t>(right.size) &&
                *right.frame_offset < *left.frame_offset + static_cast<std::int64_t>(left.size));
        };
        // The values in each unit and with each name.
        std::vector<std::vector<std::size_t>> occupants(file.units.size());
        std::unordered_map<std::uint32_t, std::vector<std::size_t>> named;
        for (std::size_t v = 0; v < values.size(); ++v) {
            file.each_unit(*assigned(Register::virtual_register({values[v]}, function.virtual_registers[values[v]])),
                [&](unsigned unit) { occupants[unit].push_back(v); });
            named[group(values[v])].push_back(v);
        }
        std::vector<std::size_t> all(values.size());
        std::iota(all.begin(), all.end(), std::size_t{0});
        // Narrower names that this block has reloaded since the last call.
        std::vector<std::uint32_t> fresh;
        // The values in their registers, then the places that hold theirs.
        const auto step = [&](const machine::Instruction& i, DenseSet& state, bool check) {
            const auto held = [&](std::uint32_t id) {
                bool found = false;
                for (std::size_t p = 0; p < places.size(); ++p) found |= places[p].value == id && state.contains(values.size() + p);
                return found;
            };
            const auto t = transfer(i);
            const bool call = i.kind == machine::InstructionKind::Call;
            const auto preservation = call ? instruction_preservation(file, i) : CallPreservation{};
            if (call) fresh.clear();
            std::vector<std::size_t> touched;
            if (!call) for (const auto* regs : {&i.defs, &i.uses, &i.clobbers}) for (auto reg : *regs) {
                if (const auto color = assigned(reg)) file.each_unit(*color, [&](unsigned unit) {
                    touched.insert(touched.end(), occupants[unit].begin(), occupants[unit].end());
                });
                if (regs == &i.defs && reg.kind == RegisterKind::Virtual)
                    if (const auto found = named.find(group(reg.id)); found != named.end())
                        touched.insert(touched.end(), found->second.begin(), found->second.end());
            }
            std::ranges::sort(touched);
            touched.erase(std::ranges::unique(touched).begin(), touched.end());
            for (const auto v : call ? all : touched) {
                const auto id = values[v];
                const auto value = Register::virtual_register({id}, function.virtual_registers[id]);
                if (check && !is_phi(i) && !state.contains(v)) for (auto use : i.uses)
                    if (use.kind == RegisterKind::Virtual && same_name(use.id, id) && overlap(use, value) &&
                        std::ranges::find(fresh, use.id) == fresh.end())
                        fail(i.location, "a value is read behind a call that overwrites it");
                if (check && call && std::ranges::find(split.at(id), &i) != split.at(id).end() && !held(id))
                    fail(i.location, "a call overwrites a value that is not in its home");
                if (call && !preservation.preserves(*assigned(value), value.mode.bits)) state.erase(v);
                if (!call) for (auto clobber : i.clobbers) if (overlap(clobber, value)) state.erase(v);
                // An argument that already is where the call wants it stays.
                if (i.kind == machine::InstructionKind::Copy && i.uses.size() == 1 && i.defs.size() == 1 &&
                    i.defs[0].kind == RegisterKind::Physical && assigned(i.uses[0]) == assigned(i.defs[0])) continue;
                for (auto def : i.defs) {
                    const bool again = def.kind == RegisterKind::Virtual && same_name(def.id, id);
                    if (t && i.may_load && overlap(def, value)) {
                        state.erase(v);
                        // A fresh reload can share a name and a color with a
                        // split value. A wholly spilled source is defined by
                        // its stores or PHIs, checked by memory liveness below.
                        const auto owner = home_of(*t->place);
                        if (again && owner && !virtual_colors[owner->value] && !home_colors[owner->value]) {
                            if (moves(*t, id)) state.insert(v);
                            // A copy makes the wider value of a narrower one.
                            else if (t->place->offset == 0 && t->reg.mode.bits >= function.virtual_registers[owner->value].bits)
                                fresh.push_back(def.id);
                        }
                        for (std::size_t p = 0; p < places.size(); ++p)
                            if (places[p].value == id && places[p].slot == t->place->slot && moves(*t, id) && state.contains(values.size() + p)) state.insert(v);
                    } else if (again) {
                        const bool copy = !i.uses.empty() && std::ranges::all_of(i.uses, [&](Register use) {
                            return use.kind == RegisterKind::Virtual && same_name(use.id, id);
                        });
                        // The load of an argument defines what its slot holds.
                        if (!copy && !(t && i.may_load))
                            for (std::size_t p = 0; p < places.size(); ++p) if (places[p].value == id) {
                                if (function.stack_slots[places[p].slot.value].arrives) state.insert(values.size() + p);
                                else state.erase(values.size() + p);
                            }
                        if (overlap(def, value)) state.insert(v);
                    } else if (overlap(def, value)) state.erase(v);
                }
            }
            if (t && i.may_store) for (std::size_t p = 0; p < places.size(); ++p) if (alias(*t->place, places[p].slot)) {
                if (places[p].slot == t->place->slot && moves(*t, places[p].value)) state.insert(values.size() + p);
                else state.erase(values.size() + p);
            }
        };
        std::vector<DenseSet> out(function.blocks.size(), DenseSet(values.size() + places.size()));
        for (auto& set : out) for (std::size_t bit = 0; bit < values.size() + places.size(); ++bit) set.insert(bit);
        const auto entering = [&](const machine::Block& block) {
            DenseSet state(values.size() + places.size());
            if (block.id == function.entry || block.predecessors.empty()) return state;
            state = out[live.index(block.predecessors.front())];
            for (auto pred : block.predecessors) state.intersect(out[live.index(pred)]);
            return state;
        };
        for (bool again = true; again;) {
            again = false;
            for (std::size_t b = 0; b < function.blocks.size(); ++b) {
                auto state = entering(function.blocks[b]);
                fresh.clear();
                for (const auto& i : function.blocks[b].instructions) step(i, state, false);
                if (state == out[b]) continue;
                out[b] = std::move(state);
                again = true;
            }
        }
        for (const auto& block : function.blocks) {
            auto state = entering(block);
            fresh.clear();
            for (const auto& i : block.instructions) step(i, state, true);
        }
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
    LiveSet checked_homes;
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
                if (instruction.spill_value || (instruction.kind == machine::InstructionKind::Copy && slot.spill_for)) {
                    if (!instruction.spill_value || instruction.spill_value != slot.spill_for) {
                        fail(instruction.location, "spill transfer accesses another value's home or lacks provenance");
                    } else {
                        const auto bytes = (stack->mode.bits + 7U) / 8U;
                        if (slot.elided || stack->offset != 0 || bytes > slot.size)
                            fail(instruction.location, "spill transfer does not cover its value's home");
                        checked_homes.insert(slot.id.value);
                    }
                }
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
    if (!memory.blocks.empty()) {
        const auto entry = memory_live.block_indices.find(memory.entry.value);
        if (entry != memory_live.block_indices.end()) memory_live.blocks[entry->second].in.each([&](std::size_t slot) {
            if (checked_homes.contains(slot)) fail(function.location, "spill reload has no reaching store on an entry path");
        });
    }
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
    const std::vector<ParallelSwap>& swaps, Diagnostics& diagnostics,
    const std::vector<CopyLocation>& temporaries, const ParallelCopyStorage& storage) {
    // A byte's token is its entry location. Stack aliases resolve to their
    // frame color before layout and their actual displacement afterwards.
    enum class Space { Register, Frame, Color, Slot };
    using Address = std::tuple<Space, std::uint32_t, std::int64_t>;
    using Byte = std::optional<Address>;
    std::map<Address, Byte> state, expected;
    std::set<Address> destinations, scratch, sources;
    bool valid = true;
    const auto fail = [&](const char* message) {
        diagnostics.error(function.location, std::string("invalid PHI copies: ") + message);
        valid = false;
    };
    const auto addresses = [&](const CopyLocation& place, bool whole_register = false) {
        auto width = std::visit([](const auto& value) { return (value.mode.bits + 7U) / 8U; }, place);
        std::vector<Address> bytes;
        if (const auto* reg = std::get_if<Register>(&place)) {
            if (reg->kind != RegisterKind::Physical || width > 64) {
                fail("invalid register in edge program");
                return bytes;
            }
            const auto unit = storage.unit_bytes ? storage.unit_bytes(*reg) : 64U;
            if (whole_register) width = storage.unit_bytes
                ? (width + unit - 1) / unit * unit : std::max(width, 16U);
            for (unsigned i = 0; i < width; ++i)
                bytes.emplace_back(Space::Register, reg->id + i / unit, i % unit);
        } else {
            const auto& home = std::get<machine::StackSlotOperand>(place);
            if (home.slot.value >= function.stack_slots.size()) {
                fail("invalid home in edge program");
                return bytes;
            }
            const auto& slot = function.stack_slots[home.slot.value];
            if (slot.elided || home.offset < 0 || static_cast<std::uint64_t>(home.offset) + width > slot.size) {
                fail("edge access exceeds its home");
                return bytes;
            }
            const auto space = slot.frame_offset ? Space::Frame : slot.frame_color ? Space::Color : Space::Slot;
            const auto id = slot.frame_offset ? 0 : slot.frame_color.value_or(slot.id.value);
            for (unsigned i = 0; i < width; ++i)
                bytes.emplace_back(space, id, static_cast<std::int64_t>(slot.frame_offset.value_or(0)) + home.offset + i);
        }
        return bytes;
    };
    for (const auto& move : moves) {
        const auto from = addresses(move.from), to = addresses(move.to);
        sources.insert(from.begin(), from.end());
        if (to != from) {
            const auto writes = addresses(move.to, true);
            destinations.insert(writes.begin(), writes.end());
        }
        for (std::size_t i = 0; i < to.size(); ++i) {
            const Byte token = i < from.size() ? Byte{from[i]} : std::nullopt;
            const auto [at, inserted] = expected.emplace(to[i], token);
            if (!inserted && at->second != token) fail("parallel results disagree on a destination");
        }
    }
    for (const auto& place : temporaries) for (auto byte : addresses(place, true)) {
        if ((!storage.reuse_dead_sources && sources.contains(byte)) ||
            expected.contains(byte) || destinations.contains(byte))
            fail("temporary overlaps a parallel operand");
        scratch.insert(byte);
    }
    for (auto reg : storage.borrowed) for (auto byte : addresses(reg, true)) {
        if (!destinations.contains(byte) && !scratch.contains(byte)) expected.try_emplace(byte, byte);
        destinations.insert(byte);
    }
    const auto read = [&](Address byte) -> Byte {
        if (auto at = state.find(byte); at != state.end()) return at->second;
        if (sources.contains(byte)) return byte;
        if (scratch.contains(byte)) fail("read of an uninitialized edge temporary");
        else if (std::get<0>(byte) != Space::Register) fail("read from a non-source home");
        else return byte;
        return std::nullopt;
    };
    const auto transfer = [&](const CopyLocation& to, const CopyLocation& from) {
        std::vector<Byte> values;
        for (auto byte : addresses(from)) values.push_back(read(byte));
        const auto written = addresses(to, true);
        for (std::size_t i = 0; i < written.size(); ++i) {
            const auto byte = written[i];
            if (!destinations.contains(byte) && !scratch.contains(byte))
                fail(std::get<0>(byte) == Space::Register ? "write to a non-destination register" :
                                                           "write to a non-destination home");
            state[byte] = i < values.size() ? values[i] : std::nullopt;
        }
    };
    auto next_swap = swaps.begin();
    for (std::size_t i = 0; i < code.size(); ++i) {
        if (next_swap != swaps.end() && next_swap->instruction == i) {
            const auto& swap = *next_swap++;
            const auto& a = swap.left;
            const auto& b = swap.right;
            if (swap.count != 3 || code.size() - i < 3 || swap.xor_opcode.empty() || a.id == b.id) {
                fail("invalid register exchange");
                break;
            }
            const std::vector<Register> uses{a, b};
            // A target may add an operand of its own, such as a lane size.
            const std::array<machine::Operand, 2> operands{machine::RegisterOperand{a}, machine::RegisterOperand{b}};
            for (unsigned j = 0; j < 3; ++j) {
                const auto& op = code[i + j];
                if (op.kind != machine::InstructionKind::Target || op.opcode != swap.xor_opcode ||
                    op.defs != std::vector<Register>{j == 1 ? b : a} || op.uses != uses ||
                    op.operands.size() < 2 || !std::equal(operands.begin(), operands.end(), op.operands.begin()) ||
                    !op.clobbers.empty() || op.may_load || op.may_store || op.has_side_effects)
                    fail("invalid word in register exchange");
            }
            const auto left = addresses(a);
            std::vector<Byte> saved;
            for (auto byte : left) saved.push_back(read(byte));
            transfer(a, b);
            const auto right = addresses(b, true);
            for (std::size_t j = 0; j < right.size(); ++j) {
                if (!destinations.contains(right[j])) fail("exchange writes a non-destination register");
                state[right[j]] = j < saved.size() ? saved[j] : std::nullopt;
            }
            i += 2;
            continue;
        }
        const auto& copy = code[i];
        if (copy.kind == machine::InstructionKind::Copy && !copy.patch && copy.clobbers.empty()) {
            if (copy.operands.empty() && copy.defs.size() == 1 && copy.uses.size() == 1 &&
                !copy.may_load && !copy.may_store && !copy.has_side_effects) {
                transfer(copy.defs.front(), copy.uses.front());
                continue;
            }
            if (copy.operands.size() == 1) if (const auto* home = std::get_if<machine::StackSlotOperand>(&copy.operands.front())) {
                if (copy.may_load && !copy.may_store && !copy.has_side_effects && copy.uses.empty() &&
                    copy.defs.size() == 1 && copy.defs.front().mode == home->mode) {
                    transfer(copy.defs.front(), *home);
                    continue;
                }
                if (copy.may_store && !copy.may_load && copy.defs.empty() &&
                    copy.uses.size() == 1 && copy.uses.front().mode == home->mode) {
                    transfer(*home, copy.uses.front());
                    continue;
                }
            }
        }
        fail("unrecognized copy operation");
    }
    if (next_swap != swaps.end()) fail("unmatched register exchange");
    for (const auto& [byte, token] : expected)
        if (read(byte) != token) fail("sequential copies change a parallel result");
    return valid;
}

} // namespace cross::native
