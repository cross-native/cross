// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_loop_memory.hpp"
#include "common/floating_semantics.hpp"
#include "common/sample_profile.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_if_conversion.hpp"
#include "middle/mir_invariant.hpp"
#include "middle/mir_pressure.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

namespace {

bool has_call(const ManagedFunction& function, const ManagedBlock& block) {
    return std::ranges::any_of(block.values, [&](ValueId id) { return function.values[id.value].kind == ValueKind::Call; });
}

// Free colors at each call, after its result and arguments cease to overlap.
auto preserved_register_room(const ManagedFunction& function, const hir::Module& module,
                             const Subtarget& subtarget, const CompilerOptions& options,
                             const RegisterBudget& budget, const BlockLiveness& liveness) {
    decltype(CallRegisterRoom::room) result;
    // Toward CISC a spilled value is a memory operand, about as cheap to
    // use as a register: tolerate up to twice the colors, as LICM does.
    const auto balance = std::min(options.risc_cisc_balance, 100U);
    for (const auto& block : function.blocks) if (has_call(function, block)) {
        auto live = liveness.live_out[block.id.value];
        if (block.terminator.value) live.insert(block.terminator.value->value);
        for (auto id = block.values.rbegin(); id != block.values.rend(); ++id) {
            const auto& value = function.values[id->value];
            live.erase(id->value);
            if (value.kind == ValueKind::Call) {
                const auto signature =
                    hir::call_signature(module, value.callee, value.call_signature);
                const std::array<const AbiEntry*, 1> abi{
                    signature ? find_abi(subtarget.target(), signature->abi) : nullptr};
                auto preserved = budget.capacity(abi);
                std::array<unsigned, 2> across{};
                for (const auto held : live) {
                    const auto units = budget.weight(ValueId{held});
                    for (unsigned bank = 0; bank < across.size(); ++bank) across[bank] += units[bank];
                }
                std::array<unsigned, 2> room{};
                for (unsigned bank = 0; bank < room.size(); ++bank) {
                    preserved[bank] += preserved[bank] * balance / 100U;
                    room[bank] = preserved[bank] > across[bank] ? preserved[bank] - across[bank] : 0U;
                }
                result.emplace(id->value, room);
            }
            if (value.kind == ValueKind::Phi) continue;
            for (const auto operand : value.operands) live.insert(operand.value);
            for (const auto& argument : value.call_arguments) {
                if (argument.value) live.insert(argument.value->value);
            }
        }
    }
    return result;
}

} // namespace

CallRegisterRoom call_register_room(const ManagedFunction& function, const hir::Module& module,
                                    const Subtarget& subtarget, const CompilerOptions& options) {
    CallRegisterRoom result;
    if (std::ranges::none_of(function.blocks, [&](const auto& block) { return has_call(function, block); }))
        return result;
    const auto budget = std::make_shared<const RegisterBudget>(function, module, subtarget, options);
    if (!budget->modeled()) return result;
    result.room = preserved_register_room(function, module, subtarget, options, *budget,
                                          block_liveness(function));
    result.weight = [budget](ValueId id) { return budget->weight(id); };
    return result;
}

namespace {

// The loop blocks in reverse postorder from the header.
std::vector<BlockId> loop_reverse_postorder(const ManagedFunction& function,
                                            const NaturalLoop& loop) {
    const auto header = loop.header;
    const auto inside = [&](BlockId block) { return loop.blocks.contains(block.value); };
    std::vector<BlockId> order;
    std::vector<bool> seen(function.blocks.size());
    std::vector<std::pair<BlockId, std::size_t>> stack{{header, 0}};
    seen[header.value] = true;
    while (!stack.empty()) {
        auto& [block, next] = stack.back();
        const auto& successors = function.blocks[block.value].terminator.successors;
        if (next == successors.size()) {
            order.push_back(block);
            stack.pop_back();
            continue;
        }
        const auto successor = successors[next++];
        if (inside(successor) && !seen[successor.value]) {
            seen[successor.value] = true;
            stack.push_back({successor, 0});
        }
    }
    std::reverse(order.begin(), order.end());
    return order;
}

// The one block outside the loop that branches to its header: the preheader,
// or a block whose test guards the loop.
std::optional<BlockId> entering_block(const ManagedFunction& function, const NaturalLoop& loop,
                                      const DominatorTree& dominators) {
    if (loop.preheader || dominators.root(loop.header)) return loop.preheader;
    std::optional<BlockId> entering;
    for (const auto block : function.blocks[loop.header.value].predecessors) {
        if (loop.blocks.contains(block.value)) continue;
        if (entering || function.blocks[block.value].terminator.kind != TerminatorKind::ConditionalBranch)
            return std::nullopt;
        entering = block;
    }
    return entering;
}

} // namespace

// Holds a fixed memory location in value SSA, recording whether a store
// executed for exits that a store does not dominate.
bool promote_loop_stores(const ManagedModule& module, ManagedFunction& function,
                         const hir::Module& hir_module, const Subtarget& subtarget,
                         const CompilerOptions& options,
                         const GroupEffects* effects) {
    struct AccessSite {
        BlockId block;
        ValueId id;
        MemoryAccess access;
        bool store;
    };
    struct State {
        ValueId value;
        ValueId dirty;
    };
    const auto& target = subtarget.target();
    const auto& environment = options.floating_environment;
    const bool size_goal = options.optimize_for != OptimizationGoal::Speed;
    const auto bool_type = *hir_module.builtin(BuiltinType::Bool);
    // Every round takes accesses out of a loop, or finds a loop that no guard
    // can enter.
    bool changed = false;
    std::unordered_set<std::uint32_t> unguarded;
    std::optional<bool> ordinary;
    for (;;) {
        const DominatorTree dominators(function);
        const LoopForest forest(function, dominators);
        if (forest.loops().empty() || !reducible_control_flow(function, dominators)) break;
        const AccessAnalysis analysis(function, hir_module, target, effects);
        const UseLists uses(function);
        std::optional<RegisterBudget> budget;
        std::optional<BlockLiveness> liveness;
        std::optional<std::vector<std::uint64_t>> frequencies;
        std::vector<bool> labeled(function.blocks.size());
        for (const auto& label : function.labels) labeled[label.block.value] = true;
        bool promoted = false;
        for (const auto& loop : forest.loops()) {
            const auto entering = entering_block(function, loop, dominators);
            if (!entering) continue;
            const auto preheader = *entering;
            const auto inside = [&](BlockId block) { return loop.blocks.contains(block.value); };
            const auto reaches_entry = [&](ValueId id) {
                const auto definition = uses.definition_block(id);
                return definition && dominators.dominates(*definition, preheader);
            };
            const auto can_form = [&](ValueId id) {
                while (!reaches_entry(id)) {
                    const auto& step = function.values[id.value];
                    if (step.kind == ValueKind::SlotAddress || step.kind == ValueKind::GlobalAddress ||
                        step.kind == ValueKind::ConstantInteger) return !step.rare->patch_sink;
                    if ((step.kind != ValueKind::Cast || step.cast != CastOperation::Reinterpret) &&
                        (step.kind != ValueKind::IndexedAddress ||
                         function.values[step.operands[1].value].kind != ValueKind::ConstantInteger)) {
                        return false;
                    }
                    id = step.operands[0];
                }
                return true;
            };
            const auto order = loop_reverse_postorder(function, loop);
            if (order.size() != loop.blocks.size()) continue;
            std::vector<std::pair<BlockId, BlockId>> exits;
            std::vector<AccessSite> sites;
            std::vector<ValueId> calls;
            std::vector<SlotId> lifetimes;
            bool blocked = false;
            for (const auto block_id : order) {
                const auto& block = function.blocks[block_id.value];
                const auto& term = block.terminator;
                if (labeled[block_id.value] || !dominators.dominates(loop.header, block_id) ||
                    (term.kind != TerminatorKind::Branch &&
                     term.kind != TerminatorKind::ConditionalBranch)) {
                    blocked = true;
                    break;
                }
                for (const auto successor : term.successors) {
                    if (!inside(successor) &&
                        std::ranges::find(exits, std::pair{block_id, successor}) == exits.end())
                        exits.emplace_back(block_id, successor);
                }
                for (const auto id : block.values) {
                    const auto& value = function.values[id.value];
                    if (value.rare->patch_sink || value.kind == ValueKind::PatchValue ||
                        traps_in_place(value, function, hir_module, environment)) {
                        blocked = true;
                        break;
                    }
                    if (!value.effect_input && !value.effect_output) continue;
                    if (value.kind == ValueKind::Call) {
                        calls.push_back(id);
                    } else if (value.kind == ValueKind::LifetimeStart ||
                               value.kind == ValueKind::LifetimeEnd) {
                        lifetimes.push_back(*value.slot);
                    } else if (const auto access = analysis.access(value)) {
                        const bool store = value.kind == ValueKind::Store ||
                            value.kind == ValueKind::GlobalStore || value.kind == ValueKind::PointerStore;
                        sites.push_back({block_id, id, *access, store});
                    } else {
                        blocked = true;
                        break;
                    }
                }
                if (blocked) break;
            }
            if (blocked || exits.empty()) continue;
            // Every candidate sees the same loop until a promotion
            // succeeds. Then we leave both loops and rebuild the forest.
            std::optional<LoopPressure> pressure;
            std::array<unsigned, 2> capacity{}, preserved{};
            for (const auto& candidate : sites) {
                const auto& access = candidate.access;
                const auto& address = access.address;
                const auto& store = function.values[candidate.id.value];
                // One location for the whole loop. Exit stores run only
                // after source stores, and an entry load only where the
                // first pass accesses the location, so both may fault only
                // where the source does.
                if (!candidate.store ||
                    (address.base == MemoryAddress::Base::Value && !reaches_entry(ValueId{address.id})) ||
                    (address.index && !reaches_entry(*address.index)) ||
                    std::ranges::any_of(lifetimes, [&](SlotId slot) {
                        return analysis.may_touch(slot, access);
                    })) {
                    continue;
                }
                if (address.base == MemoryAddress::Base::Slot) {
                    const auto& slot = function.slots[address.id];
                    if (slot.result || slot.is_volatile || slot.physical_location) continue;
                }
                if (store.kind == ValueKind::PointerStore && !can_form(store.operands[0])) continue;
                const auto stored = store.operands.back();
                const auto type = function.values[stored.value].type;
                if ((!integer_type(hir_module, type) && !pointer_type(hir_module, type) &&
                     !floating_type(hir_module, type)) || access.size > 8) continue;
                // A cold call that borrows an automatic object may see the
                // promoted field. Synchronize its home around that call.
                std::optional<ValueId> observer;
                const bool local = address.base == MemoryAddress::Base::Slot && address.own &&
                    !address.index && !function.slots[address.id].source_parameter &&
                    !function.slots[address.id].live_on_return && function.labels.empty() &&
                    !hir_module.function(function.source).naked && !size_goal;
                if (std::ranges::any_of(calls, [&](ValueId id) {
                        const auto& call = function.values[id.value];
                        if (analysis.call_preserves(call, access)) return false;
                        if (!local || observer || !effects || !call.callee ||
                            call.callee->value >= effects->functions.size() ||
                            !effects->functions[call.callee->value].known ||
                            effects->functions[call.callee->value].memory_barrier ||
                            analysis.captured(SlotId{address.id}, id)) return true;
                        observer = id;
                        return false;
                    })) continue;

                const auto count = function.blocks.size();
                std::unordered_set<std::uint32_t> group;
                std::vector<bool> writes(count);
                std::size_t store_sites = 0;
                std::optional<ValueId> load;
                bool aliases = false;
                for (const auto& site : sites) {
                    const auto& value = function.values[site.id.value];
                    const auto site_type = site.store
                        ? function.values[value.operands.back().value].type : value.type;
                    if (site.access == access && site_type == type &&
                        !value.partial_update_read && !value.copy_out_read) {
                        // Any store may supply the exit store's value, and
                        // any access the entry load's validity.
                        if (value.memory_alignment != store.memory_alignment) {
                            aliases = true;
                            break;
                        }
                        group.insert(site.id.value);
                        if (site.store) {
                            writes[site.block.value] = true;
                            ++store_sites;
                        } else if (!load) {
                            load = site.id;
                        }
                    } else if (analysis.may_access_loop_store(access, site.access, site.store)) {
                        aliases = true;
                        break;
                    }
                }
                if (aliases) continue;
                if (observer) {
                    if (!load) continue;
                    if (!ordinary) {
                        ordinary = std::ranges::none_of(function.values, [&](const ManagedValue& op) {
                            return op.kind == ValueKind::DynamicAlloca ||
                                   (op.kind == ValueKind::Call && op.callee &&
                                    hir_module.function(*op.callee).returns_twice());
                        });
                    }
                    if (!*ordinary) continue;
                    const auto block = *uses.definition_block(*observer);
                    if (!frequencies)
                        frequencies = block_frequencies(module, function, hir_module, 1U << 20);
                    if ((*frequencies)[block.value] * 4 >= (*frequencies)[candidate.block.value]) continue;
                    // Never introduce a write on a path with none. The
                    // original store's address also dominates the call.
                    if (block == candidate.block || !dominators.dominates(candidate.block, block))
                        continue;
                }

                // Whether every path to the end of a block has stored.
                std::vector<bool> written(count, true);
                for (bool progress = true; progress;) {
                    progress = false;
                    for (const auto block : order) {
                        if (writes[block.value] || !written[block.value]) continue;
                        for (const auto pred : function.blocks[block.value].predecessors) {
                            if (inside(pred) && written[pred.value]) continue;
                            written[block.value] = false;
                            progress = true;
                            break;
                        }
                    }
                }
                const auto& header_test = function.blocks[loop.header.value].terminator;
                const bool top_tested = header_test.kind == TerminatorKind::ConditionalBranch &&
                    inside(header_test.successors[0]) != inside(header_test.successors[1]);
                const bool exit_on_true = top_tested && !inside(header_test.successors[0]);
                const auto first_address_test_continues = [&] {
                    const auto& test = function.values[header_test.value->value];
                    if (test.kind != ValueKind::Binary ||
                        (test.binary != BinaryOperation::Equal && test.binary != BinaryOperation::NotEqual) ||
                        !pointer_type(hir_module, function.values[test.operands[0].value].type)) {
                        return false;
                    }
                    const auto entry_address = [&](ValueId id) {
                        const auto& value = function.values[id.value];
                        if (value.kind == ValueKind::Phi && uses.definition_block(id) == loop.header) {
                            const auto incoming = std::ranges::find(value.incoming, preheader,
                                                                    &PhiIncoming::predecessor);
                            if (incoming != value.incoming.end()) id = incoming->value;
                        }
                        MemoryAccess result;
                        result.address = analysis.decompose(id);
                        // The end pointer may be one past its object.
                        return result;
                    };
                    const auto left = entry_address(test.operands[0]);
                    const auto right = entry_address(test.operands[1]);
                    const auto& a = left.address;
                    const auto& b = right.address;
                    if (a.base != b.base || a.id != b.id ||
                        !faultless_access(function, hir_module, target, left, 1) ||
                        !faultless_access(function, hir_module, target, right, 1)) {
                        return false;
                    }
                    const bool equal = a.offset == b.offset;
                    const bool condition = test.binary == BinaryOperation::Equal ? equal : !equal;
                    return condition != exit_on_true;
                };
                const bool first_iteration = top_tested &&
                    (first_test_continues(function, hir_module, dominators, preheader,
                                          loop.header, *header_test.value, exit_on_true) ||
                     first_address_test_continues());
                const bool latches_write = std::ranges::all_of(loop.latches, [&](BlockId latch) {
                    return written[latch.value];
                });
                // The first header test can only enter, and any later
                // test has followed a store if every backedge writes.
                if (first_iteration && latches_write) written[loop.header.value] = true;
                const auto count_guards = [&] {
                    return std::ranges::count_if(exits, [&](const auto& exit) {
                        return !written[exit.first.value];
                    });
                };
                auto guards = count_guards();
                if (!load && group.size() == 1 && guards == 0 && calls.empty() &&
                    std::ranges::all_of(exits, [&](const auto& exit) {
                        return dominators.dominates(candidate.block, exit.first);
                    })) {
                    // The dominating-store fast path already handles this.
                    continue;
                }
                bool guard_entry = false;
                // Every exit follows a store in a loop that is entered only to
                // run its body.
                const auto guard_stores = [&] {
                    if (!guards || !top_tested || !latches_write || written[loop.header.value] ||
                        unguarded.contains(loop.header.value)) return;
                    written[loop.header.value] = guard_entry = true;
                    if (count_guards()) written[loop.header.value] = guard_entry = false;
                    else guards = 0;
                };
                std::unordered_map<std::uint32_t, ValueId> header_loads;
                if (load) {
                    const auto& prototype = function.values[load->value];
                    if (!std::ranges::all_of(prototype.operands, can_form)) continue;
                    // A load where the source has no access could fault, or
                    // read what another thread is free to write. Require a
                    // source access before any exit, call, or infinite path.
                    std::vector<bool> accessed(count), stops(count);
                    for (const auto block : order) {
                        for (const auto id : function.blocks[block.value].values) {
                            if (group.contains(id.value)) {
                                accessed[block.value] = true;
                                break;
                            }
                            if (function.values[id.value].kind == ValueKind::Call) {
                                stops[block.value] = true;
                                break;
                            }
                        }
                    }
                    for (bool progress = true; progress;) {
                        progress = false;
                        for (auto it = order.rbegin(); it != order.rend(); ++it) {
                            const auto block = *it;
                            if (accessed[block.value] || stops[block.value]) continue;
                            const auto& term = function.blocks[block.value].terminator;
                            if (!std::ranges::all_of(term.successors, [&](BlockId successor) {
                                    return accessed[successor.value];
                                })) continue;
                            accessed[block.value] = true;
                            progress = true;
                        }
                    }
                    if (!accessed[loop.header.value]) {
                        if (stops[loop.header.value] || !top_tested ||
                            !accessed[header_test.successors[exit_on_true ? 1 : 0].value]) continue;
                        guard_entry = !first_iteration;
                        if (guard_entry && latches_write) {
                            written[loop.header.value] = true;
                            guards = count_guards();
                        }
                    } else {
                        // The guard may test what the header loads.
                        guard_stores();
                        if (guard_entry)
                            for (const auto id : function.blocks[loop.header.value].values)
                                if (group.contains(id.value)) header_loads.emplace(id.value, id);
                    }
                } else {
                    guard_stores();
                }

                // The general forwarding pass has already run. Plan the
                // reloads whose every predecessor has the promoted value.
                std::map<std::uint32_t, std::vector<ValueId>> exit_loads;
                for (const auto& exit : exits) {
                    const auto to = exit.second;
                    const auto& destination = function.blocks[to.value];
                    if (labeled[to.value] || exit_loads.contains(to.value) ||
                        (guard_entry && header_test.successors[exit_on_true ? 0 : 1] == to) ||
                        !std::ranges::all_of(destination.predecessors, [&](BlockId predecessor) {
                            return inside(predecessor) && (load || written[predecessor.value]);
                        })) {
                        continue;
                    }
                    for (const auto id : destination.values) {
                        const auto& value = function.values[id.value];
                        if (!value.effect_input && !value.effect_output) continue;
                        if (value.kind != ValueKind::Load && value.kind != ValueKind::GlobalLoad &&
                            value.kind != ValueKind::PointerLoad && value.kind != ValueKind::IndexedLoad)
                            break;
                        const auto other = analysis.access(value);
                        if (!other) break;
                        if (*other == access && value.type == type &&
                            !value.partial_update_read && !value.copy_out_read)
                            exit_loads[to.value].push_back(id);
                    }
                }

                // An unobserved frame store needs no exit write when every
                // exit can forward its reads and then overwrites the bytes
                // or returns without exposing the slot.
                bool dead = false;
                if (options.tree_dse && !load && address.base == MemoryAddress::Base::Slot) {
                    const SlotId slot{address.id};
                    std::vector<std::optional<bool>> overwritten(count);
                    const auto kills = [&](auto&& self, BlockId block) -> bool {
                        if (labeled[block.value] || inside(block)) return false;
                        auto& known = overwritten[block.value];
                        if (known) return *known;
                        known = false;
                        const auto& destination = function.blocks[block.value];
                        const auto reloads = exit_loads.find(block.value);
                        for (const auto id : destination.values) {
                            const auto& value = function.values[id.value];
                            if (value.rare->patch_sink || traps_in_place(value, function, hir_module, environment))
                                return false;
                            if (!value.effect_input && !value.effect_output) continue;
                            if (analysis.captured(slot, id)) return false;
                            if (value.kind == ValueKind::LifetimeStart || value.kind == ValueKind::LifetimeEnd) {
                                if (value.slot != slot) continue;
                                known = true;
                                return true;
                            }
                            if (value.kind == ValueKind::Call &&
                                (!value.callee || !hir_module.function(*value.callee).returns_twice()) &&
                                !analysis.call_may_read(value, access)) {
                                continue;
                            }
                            if (reloads != exit_loads.end() &&
                                std::ranges::find(reloads->second, id) != reloads->second.end()) {
                                continue;
                            }
                            const auto other = analysis.access(value);
                            if (!other || value.partial_update_read || value.copy_out_read) return false;
                            if (value.kind == ValueKind::Store || value.kind == ValueKind::GlobalStore ||
                                value.kind == ValueKind::PointerStore) {
                                if (other->address == address && other->size == access.size) {
                                    known = true;
                                    return true;
                                }
                            } else if (analysis.may_read_written(access, *other)) {
                                return false;
                            }
                        }
                        const auto& term = destination.terminator;
                        if (term.kind == TerminatorKind::Return && !term.in_memory) {
                            known = true;
                            return true;
                        }
                        if (term.kind != TerminatorKind::Branch &&
                            term.kind != TerminatorKind::ConditionalBranch) return false;
                        const auto all_paths = std::ranges::all_of(term.successors, [&](BlockId next) {
                            return self(self, next);
                        });
                        known = all_paths;
                        return all_paths;
                    };
                    dead = std::ranges::all_of(group, [&](std::uint32_t id) {
                        return !analysis.captured(slot, ValueId{id});
                    }) && std::ranges::all_of(exits, [&](const auto& exit) {
                        return kills(kills, exit.second);
                    });
                }
                if (dead) guards = 0;
                const bool discard = dead && exit_loads.empty();

                const auto bytes = static_cast<unsigned>(access.size);
                const auto bits = type_bits(hir_module, type);
                const auto copy_cost = floating_type(hir_module, type) ? 1U :
                    (bits + subtarget.integer_register_bits() - 1) / subtarget.integer_register_bits();
                const auto memory_cost = [&](const ManagedValue& value, bool is_store) {
                    const auto alignment = value.memory_alignment
                        ? value.memory_alignment : access_alignment(hir_module, type, target);
                    const auto instructions = subtarget.memory_access_instructions(
                        options, {bytes, alignment, is_store});
                    // A target can lack an exact scalar access estimate (for
                    // example, a register pair). Charge at least its parts.
                    return instructions ? instructions : copy_cost;
                };
                const auto load_speed = subtarget.integer_reload_latency(bits).value_or(1U);
                const auto store_cost = memory_cost(store, true);
                const auto bool_bits = type_bits(hir_module, bool_type);
                const auto flag_set = subtarget.integer_constant_materialization_cost(
                    {bool_bits, 1, 0, false});
                const auto flag_clear = subtarget.integer_constant_materialization_cost(
                    {bool_bits, 0, 0, false});
                const auto initial_value = floating_type(hir_module, type) ? 1U :
                    subtarget.integer_constant_materialization_cost({bits, 0, 0, false});
                const auto init_size = load ? memory_cost(function.values[load->value], false) :
                                             initial_value;
                const auto branch = target.cost_model.conditional_branch;
                const auto branch_speed = branch && subtarget.has_instruction(*branch)
                    ? std::max(1U, subtarget.instruction_cost(*branch).issue) : 1U;
                // The extra first test can repeat part of the pure header.
                // Count its non-phi operations as well as the new branch.
                const auto repeated = guard_entry ? static_cast<std::uint64_t>(
                    std::ranges::count_if(function.blocks[loop.header.value].values, [&](ValueId id) {
                        return function.values[id.value].kind != ValueKind::Phi;
                    })) : 0;
                const auto entry_size = discard ? 0 : init_size + (guards ? flag_clear : 0U) +
                    (guard_entry ? 1 + repeated : 0);
                const auto entry_speed = entry_size + (load ? load_speed : 0U) +
                    (guard_entry ? branch_speed - 1U : 0U);
                if (!frequencies)
                    frequencies = block_frequencies(module, function, hir_module,
                                                    std::uint64_t{1} << 20);
                const auto& runs = *frequencies;
                const auto entries = std::min(runs[preheader.value], runs[loop.header.value]);
                std::uint64_t removed_size = 0, added_size = entry_size;
                UInt128 removed_body, added_body;
                for (const auto& site : sites) {
                    if (!group.contains(site.id.value)) continue;
                    const auto& value = function.values[site.id.value];
                    const auto memory = memory_cost(value, site.store);
                    // A single value supplied on every backedge can share
                    // its carried register. Price a copy for competing
                    // definitions, including one carried past a skipped store.
                    const auto scalar = site.store && !discard ? (guards ? flag_set : 0U) +
                        (!latches_write || store_sites > 1 ? copy_cost : 0U) : 0U;
                    const auto frequency = runs[site.block.value];
                    removed_size += memory;
                    added_size += scalar;
                    removed_body = add(removed_body,
                        multiply(frequency, memory + (site.store ? 0U : load_speed)));
                    added_body = add(added_body, multiply(frequency, scalar));
                }
                if (observer) {
                    const auto frequency = runs[uses.definition_block(*observer)->value];
                    const auto sync = store_cost + init_size;
                    added_size += sync;
                    added_body = add(added_body, multiply(frequency, sync + load_speed));
                }
                auto removed_speed = removed_body;
                auto added_speed = add(added_body, multiply(entries, entry_speed));
                for (const auto& [from, to] : exits) {
                    if (dead) break;
                    const bool guarded = !written[from.value];
                    // A shared destination can require a jump from the new
                    // exit block. A single-predecessor exit can merge with it.
                    const bool jump = function.blocks[to.value].predecessors.size() > 1;
                    const auto frequency = std::min({entries, runs[from.value], runs[to.value]});
                    added_size += store_cost + guarded + jump;
                    added_speed = add(added_speed,
                        multiply(frequency, store_cost + (guarded ? branch_speed : 0U) + jump));
                }
                for (const auto& [block, reloads] : exit_loads) {
                    const auto frequency = std::min(entries, runs[block]);
                    for (const auto reload : reloads) {
                        const auto memory = memory_cost(function.values[reload.value], false);
                        removed_size += memory;
                        removed_speed = add(removed_speed, multiply(frequency, memory + load_speed));
                    }
                    if (function.blocks[block].predecessors.size() > 1) {
                        added_size += copy_cost;
                        added_speed = add(added_speed, multiply(frequency, copy_cost));
                    }
                }
                const bool speed_gain = added_body < removed_body && added_speed < removed_speed;
                const bool profitable = size_goal && added_size != removed_size
                    ? added_size < removed_size : speed_gain;
                if (!profitable) continue;
                const auto stores_leave = [&] {
                    for (const auto& site : sites) {
                        const auto& address = site.access.address;
                        if (site.store && group.contains(site.id.value) && address.base == MemoryAddress::Base::Slot)
                            keep_departing_assignment(function, site.block, site.id, SlotId{address.id},
                                                      !address.index && !address.offset);
                    }
                };
                if (discard) {
                    stores_leave();
                    remove_effectful_values(function, group);
                    changed = promoted = true;
                    break;
                }

                if (!budget) budget.emplace(function, hir_module, subtarget, options);
                if (budget->modeled()) {
                    if (!pressure) {
                        if (!liveness) liveness = block_liveness(function);
                        pressure = loop_pressure(function, *budget, *liveness, loop.blocks);
                        capacity = budget->capacity();
                        const auto interfaces = loop_call_abis(function, hir_module, target, loop.blocks);
                        preserved = budget->capacity(interfaces);
                    }
                    auto extra = budget->weight(stored);
                    extra[0] += guards != 0;
                    bool fits = true;
                    for (unsigned bank = 0; bank < extra.size(); ++bank) {
                        if (extra[bank] == 0) continue;
                        fits &= pressure->peak[bank] + extra[bank] <= capacity[bank] &&
                            (calls.empty() || pressure->across[bank] + extra[bank] <= preserved[bank]);
                    }
                    if (!fits) {
                        // The cold call splits the live range. Charge at
                        // least one copy per trip for a carried value
                        // unless we already priced competing definitions.
                        if (!observer || guards || !latches_write) continue;
                        if (store_sites == 1 &&
                            !(add(added_speed, multiply(runs[loop.header.value], copy_cost)) < removed_speed))
                            continue;
                    }
                }

                const auto store_copy = store;
                auto entry = loop.preheader ? preheader : insert_edge_block(function, preheader, loop.header);
                const auto append = [&](BlockId block, ManagedValue value, bool phi = false) {
                    value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                    const auto result = value.id;
                    auto& values = function.blocks[block.value].values;
                    values.insert(phi ? values.begin() : values.end(), result);
                    function.values.push_back(std::move(value));
                    return result;
                };
                const auto form = [&](BlockId block, ValueId address_value) {
                    return *form_address_again(function, address_value, block,
                                               function.blocks[block.value].values.size(),
                                               reaches_entry);
                };
                const auto literal = [&](hir::TypeId literal_type, bool one = false) {
                    ManagedValue value;
                    value.location = store_copy.location;
                    // Neither the initial value nor the dirty flag
                    // in the preheader executes the store in the loop.
                    value.location.moved = true;
                    value.type = literal_type;
                    value.kind = floating_type(hir_module, literal_type)
                        ? ValueKind::ConstantFloating : ValueKind::ConstantInteger;
                    value.integer = one;
                    return append(entry, std::move(value));
                };
                State initial;
                const auto load_entry = [&] {
                    auto prototype = function.values[load->value];
                    // The initial load precedes the first iteration.
                    prototype.location.moved = true;
                    for (auto& operand : prototype.operands) operand = form(entry, operand);
                    initial.value = append_effectful_value(function, entry, std::move(prototype));
                };
                if (!header_loads.empty()) {
                    load_entry();
                    for (auto& [id, first] : header_loads) first = initial.value;
                }
                if (guard_entry) {
                    const CanonicalLoop canonical{loop.header, entry, loop.blocks};
                    const auto guard = guard_loop_entry(function, hir_module, environment,
                                                        canonical, dominators, header_loads);
                    if (!guard) {
                        // The next round has the exits test whether a store
                        // ran, or keeps an access that needs the guard.
                        if (!unguarded.insert(loop.header.value).second && loop.preheader) continue;
                        if (!header_loads.empty()) remove_effectful_values(function, {initial.value.value});
                        changed = promoted = true;
                        break;
                    }
                    entry = *guard;
                }
                if (load && header_loads.empty()) load_entry();
                else if (!load) initial.value = literal(type);
                ValueId yes{};
                if (guards) {
                    initial.dirty = literal(bool_type);
                    yes = literal(bool_type, true);
                }
                std::optional<ValueId> sync_store, sync_load;
                if (observer) {
                    // Replace the call's effect edge with write, call,
                    // read. Preserve the old output for all its users.
                    const auto block = *uses.definition_block(*observer);
                    auto& values = function.blocks[block.value].values;
                    const auto where = std::ranges::find(values, *observer) - values.begin();
                    auto before = store_copy;
                    before.location.moved = true;
                    auto after = function.values[initial.value.value];
                    const auto fresh = [&](ValueId op, EffectId input) {
                        const EffectId id{static_cast<std::uint32_t>(function.effects.size())};
                        auto& value = function.values[op.value];
                        function.effects.push_back({id, value.location, EffectKind::Operation, input, op, {}});
                        value.effect_input = input;
                        value.effect_output = id;
                        return id;
                    };
                    const auto add_sync = [&](ManagedValue value, std::ptrdiff_t index) {
                        const ValueId id{static_cast<std::uint32_t>(function.values.size())};
                        value.id = id;
                        values.insert(values.begin() + index, id);
                        function.values.push_back(std::move(value));
                        return id;
                    };
                    sync_store = add_sync(std::move(before), where);
                    sync_load = add_sync(std::move(after), where + 2);
                    auto& call = function.values[observer->value];
                    const auto output = *call.effect_output;
                    const auto stored_effect = fresh(*sync_store, *call.effect_input);
                    const auto called_effect = fresh(*observer, stored_effect);
                    auto& read = function.values[sync_load->value];
                    read.effect_input = called_effect;
                    read.effect_output = output;
                    function.effects[output.value].operation = read.id;
                    function.effects[output.value].input = called_effect;
                }
                const auto phi = [&](BlockId block, hir::TypeId phi_type) {
                    ManagedValue value;
                    value.location = store_copy.location;
                    value.location.moved = true;
                    value.type = phi_type;
                    value.kind = ValueKind::Phi;
                    return append(block, std::move(value), true);
                };
                std::vector<std::optional<State>> merges(count);
                std::vector<State> leaving(count);
                ValueReplacements replacements;
                for (const auto block : order) {
                    const auto& preds = function.blocks[block.value].predecessors;
                    State current;
                    if (preds.size() > 1) {
                        current.value = phi(block, type);
                        if (guards) current.dirty = phi(block, bool_type);
                        merges[block.value] = current;
                    } else {
                        const auto pred = preds.front();
                        current = pred == entry ? initial : leaving[pred.value];
                    }
                    for (const auto id : function.blocks[block.value].values) {
                        if (id == sync_store) function.values[id.value].operands.back() = current.value;
                        if (id == sync_load) current.value = id;
                        if (!group.contains(id.value)) continue;
                        const auto& operation = function.values[id.value];
                        if (operation.kind == ValueKind::Store ||
                            operation.kind == ValueKind::GlobalStore ||
                            operation.kind == ValueKind::PointerStore) {
                            current = {operation.operands.back(), yes};
                        } else {
                            replacements.add(id, current.value);
                        }
                    }
                    leaving[block.value] = current;
                }
                for (const auto block : order) {
                    if (!merges[block.value]) continue;
                    const auto merge = *merges[block.value];
                    for (const auto pred : function.blocks[block.value].predecessors) {
                        const auto incoming = pred == entry ? initial : leaving[pred.value];
                        function.values[merge.value.value].incoming.push_back({pred, incoming.value});
                        if (guards)
                            function.values[merge.dirty.value].incoming.push_back({pred, incoming.dirty});
                    }
                }
                std::map<std::uint32_t, std::vector<PhiIncoming>> exit_values;
                for (const auto& [from, to] : exits) {
                    const auto state = leaving[from.value];
                    if (dead) {
                        if (exit_loads.contains(to.value)) exit_values[to.value].push_back({from, state.value});
                        continue;
                    }
                    auto edge = insert_edge_block(function, from, to);
                    if (!written[from.value]) {
                        const auto check = edge;
                        edge = insert_edge_block(function, check, to);
                        auto& test = function.blocks[check.value].terminator;
                        test.kind = TerminatorKind::ConditionalBranch;
                        test.value = state.dirty;
                        test.successors = {edge, to};
                        auto& destination = function.blocks[to.value];
                        destination.predecessors.push_back(check);
                        if (exit_loads.contains(to.value))
                            exit_values[to.value].push_back({check, state.value});
                        auto& merge = function.effects[destination.effect.value];
                        merge.incoming.push_back({check, test.effect});
                        for (const auto id : destination.values) {
                            auto& incoming = function.values[id.value].incoming;
                            const auto incoming_store = std::ranges::find(incoming, edge, &PhiIncoming::predecessor);
                            if (incoming_store != incoming.end()) {
                                const auto value = incoming_store->value;
                                incoming.push_back({check, value});
                            }
                        }
                    }
                    auto copy = store_copy;
                    // Flushing the final value on exit is not another
                    // execution of the source assignment in the loop.
                    copy.location.moved = true;
                    if (copy.kind == ValueKind::PointerStore) copy.operands[0] = form(edge, copy.operands[0]);
                    copy.operands.back() = state.value;
                    append_effectful_value(function, edge, std::move(copy));
                    if (exit_loads.contains(to.value)) exit_values[to.value].push_back({edge, state.value});
                }

                for (auto& [id, incoming] : exit_values) {
                    auto value = incoming.front().value;
                    if (!std::ranges::all_of(incoming, [&](const PhiIncoming& argument) {
                            return argument.value == value;
                        })) {
                        value = phi(BlockId{id}, type);
                        function.values[value.value].incoming = std::move(incoming);
                    }
                    for (const auto reload : exit_loads.at(id)) {
                        replacements.add(reload, value);
                        group.insert(reload.value);
                    }
                }
                stores_leave();
                replacements.apply(function);
                remove_effectful_values(function, group);
                propagate_trivial_copies(function, hir_module);
                changed = promoted = true;
                break;
            }
            if (promoted) break;
        }
        if (!promoted) return changed;
    }
    return changed;
}

namespace {

// A recipe is a value already in SSA, or a pure operation to form on an
// incoming edge. Recipes stay separate from the function until a plan pays.
class LoopLoadAddress {
public:
    LoopLoadAddress(const ManagedFunction& function, const hir::Module& module,
                    const floating::Environment& environment, const UseLists& uses,
                    const NaturalLoop& loop)
        : function_(function), module_(module), environment_(environment), uses_(uses),
          loop_(loop), first_(function.values.size()) {}

    std::optional<ValueId> at_header(ValueId id, unsigned depth = 0) {
        if (depth == 32) return std::nullopt;
        const auto owner = uses_.definition_block(id);
        if (!owner) return std::nullopt;
        const auto& value = function_.values[id.value];
        if (!loop_.blocks.contains(owner->value) ||
            (*owner == loop_.header && value.kind == ValueKind::Phi)) return id;
        return rewrite(value, [&](ValueId operand) { return at_header(operand, depth + 1); });
    }

    std::optional<ValueId> on_edge(ValueId id, BlockId from, BlockId to) {
        if (id.value >= first_) {
            const auto value = recipes_[id.value - first_].value;
            return rewrite(value, [&](ValueId operand) { return on_edge(operand, from, to); });
        }
        if (uses_.definition_block(id) != to) return id;
        const auto& value = function_.values[id.value];
        if (value.kind == ValueKind::Phi) {
            const auto edge = std::ranges::find(value.incoming, from, &PhiIncoming::predecessor);
            if (edge == value.incoming.end()) return std::nullopt;
            return edge->value;
        }
        return rewrite(value, [&](ValueId operand) { return on_edge(operand, from, to); });
    }

    // Compare an edge recipe to an existing SSA address. Only look
    // through the pure operations rebuilt by the translation. In
    // particular, a PHI input is a leaf in the predecessor's iteration.
    bool matches(ValueId recipe, ValueId id) const {
        if (recipe.value < first_) return recipe == id;
        const auto& a = recipes_[recipe.value - first_].value;
        const auto& b = function_.values[id.value];
        if (a.kind != b.kind || a.type != b.type || b.rare->patch_sink) return false;
        switch (a.kind) {
        case ValueKind::ConstantInteger:
            return a.integer == b.integer && a.integer_high == b.integer_high;
        case ValueKind::Cast:
            return a.cast == b.cast && matches(a.operands[0], b.operands[0]);
        case ValueKind::IndexedAddress:
            return matches(a.operands[0], b.operands[0]) &&
                   matches(a.operands[1], b.operands[1]);
        default:
            return false;
        }
    }

    bool available(ValueId id, BlockId at, const DominatorTree& dominators) const {
        if (id.value >= first_) {
            return std::ranges::all_of(recipes_[id.value - first_].value.operands,
                [&](ValueId op) { return available(op, at, dominators); });
        }
        const auto owner = uses_.definition_block(id);
        return owner && dominators.dominates(*owner, at);
    }

    bool has_phi(ValueId id, const auto& matches) const {
        if (id.value >= first_) {
            return std::ranges::any_of(recipes_[id.value - first_].value.operands,
                [&](ValueId op) { return has_phi(op, matches); });
        }
        const auto owner = uses_.definition_block(id);
        return owner && function_.values[id.value].kind == ValueKind::Phi && matches(*owner);
    }

    ValueId form(ManagedFunction& function, BlockId at, ValueId id,
                 std::unordered_map<std::uint32_t, ValueId>& formed) const {
        if (id.value < first_) return id;
        if (const auto live = formed.find(id.value); live != formed.end()) return live->second;
        auto value = recipes_[id.value - first_].value;
        for (auto& operand : value.operands) operand = form(function, at, operand, formed);
        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        const auto result = value.id;
        function.blocks[at.value].values.push_back(result);
        function.values.push_back(std::move(value));
        formed.emplace(id.value, result);
        return result;
    }

private:
    template<class Translate>
    std::optional<ValueId> rewrite(const ManagedValue& value, const Translate& translate) {
        if (value.effect_input || value.effect_output || value.rare->patch_sink ||
            (value.id.value < first_ &&
             traps_where_speculated(value, function_, module_, environment_)) ||
            (!integer_type(module_, value.type) && !pointer_type(module_, value.type))) {
            return std::nullopt;
        }
        switch (value.kind) {
        case ValueKind::Binary:
            if (value.binary == BinaryOperation::UnsignedDivide ||
                value.binary == BinaryOperation::SignedDivide ||
                value.binary == BinaryOperation::UnsignedRemainder ||
                value.binary == BinaryOperation::SignedRemainder) return std::nullopt;
            break;
        case ValueKind::Cast:
            if (value.cast > CastOperation::Reinterpret) return std::nullopt;
            break;
        case ValueKind::ConstantInteger:
        case ValueKind::SlotAddress:
        case ValueKind::GlobalAddress:
        case ValueKind::IndexedAddress:
        case ValueKind::Unary:
        case ValueKind::Select:
            break;
        default:
            return std::nullopt;
        }
        auto clone = value;
        for (auto& op : clone.operands) {
            const auto translated = translate(op);
            if (!translated) return std::nullopt;
            op = *translated;
        }
        if (value.id.value >= first_ && value.operands == clone.operands) return value.id;
        const auto source = value.id.value < first_ ? value.id
            : recipes_[value.id.value - first_].source;
        // A translation may return to the original address after it has
        // followed a latch phi to the path that keeps the old operands.
        for (const auto& recipe : recipes_) {
            if (recipe.source == source && recipe.value.operands == clone.operands)
                return recipe.value.id;
        }
        if (recipes_.size() == 64) return std::nullopt;
        clone.id = ValueId{static_cast<std::uint32_t>(first_ + recipes_.size())};
        recipes_.push_back({source, std::move(clone)});
        return recipes_.back().value.id;
    }

    const ManagedFunction& function_;
    const hir::Module& module_;
    const floating::Environment& environment_;
    const UseLists& uses_;
    const NaturalLoop& loop_;
    std::size_t first_;
    struct Recipe {
        ValueId source;
        ManagedValue value;
    };
    std::vector<Recipe> recipes_;
};

struct LoopLoadEvent {
    ValueId value;
    bool call{};
    bool stops{};
    std::optional<MemoryAccess> written;
};

// Load PRE for an address whose header phis retain their inputs on some
// backedges. A write that can reach the location rules out this plan;
// invariant addresses (including locations written on cold paths) use
// the ordinary availability and anticipation calculation below.
template<class Frequency, class EdgeFrequency, class OutermostEdge, class RegisterCosts>
bool promote_carried_loop_load(
    ManagedFunction& function, const hir::Module& hir_module, const TargetInfo& target,
    const CompilerOptions& options, const DominatorTree& dominators, const NaturalLoop& loop,
    const AccessAnalysis& analysis, const std::vector<BlockId>& order,
    const std::unordered_map<std::uint32_t, std::size_t>& position,
    const std::vector<std::vector<LoopLoadEvent>>& events, const std::vector<ValueId>& loads,
    const std::vector<SlotId>& lifetimes, const std::vector<bool>& labeled,
    const Frequency& frequency, const EdgeFrequency& edge_frequency,
    const OutermostEdge& outermost_edge, const RegisterCosts& register_costs,
    std::vector<std::pair<BlockId, BlockId>>& splits) {
    const auto header = loop.header;
    const auto entry = *loop.preheader;
    const auto& environment = options.floating_environment;
    const UseLists uses(function);
    const auto inside = [&](BlockId block) { return loop.blocks.contains(block.value); };
    const auto& test = function.blocks[header.value].terminator;
    const bool top_tested = test.kind == TerminatorKind::ConditionalBranch && test.value &&
        inside(test.successors[0]) != inside(test.successors[1]);
    const bool exit_on_true = top_tested && !inside(test.successors[0]);
    for (const auto id : loads) {
        const auto& load = function.values[id.value];
        const auto block = *uses.definition_block(id);
        const auto& type = hir_module.type(load.type);
        if ((load.kind != ValueKind::IndexedLoad && load.kind != ValueKind::PointerLoad) ||
            !outermost_edge(block, block) || load.partial_update_read || load.copy_out_read ||
            (type.kind != hir::Type::Kind::Pointer &&
             (type.kind != hir::Type::Kind::Builtin || type.builtin == BuiltinType::Void))) {
            continue;
        }
        LoopLoadAddress address(function, hir_module, environment, uses, loop);
        std::vector<ValueId> operands;
        for (const auto operand : load.operands) {
            const auto recipe = address.at_header(operand);
            if (!recipe) break;
            operands.push_back(*recipe);
        }
        if (operands.size() != load.operands.size() ||
            !std::ranges::any_of(operands, [&](ValueId root) {
                return address.has_phi(root, [&](BlockId owner) { return owner == header; });
            })) continue;

        const auto access = *analysis.access(load);
        if (std::ranges::any_of(lifetimes, [&](SlotId slot) {
                return analysis.may_touch(slot, access);
            })) continue;
        bool clobbered = false;
        for (const auto& block_events : events) {
            for (const auto& event : block_events) {
                if (event.written) {
                    const auto& written = event.written->address;
                    // A displacement comparison within one iteration says
                    // nothing about the value arriving on a different edge.
                    clobbered |= (written.base == access.address.base &&
                                  written.id == access.address.id) ||
                                 analysis.may_read_written(*event.written, access);
                } else if (event.call) {
                    clobbered |= !analysis.call_preserves(function.values[event.value.value], access);
                }
            }
        }
        if (clobbered) continue;

        const auto alignment = assumed_alignment(function, hir_module, target, load);
        const auto& pointer = hir_module.type(function.values[load.operands[0].value].type);
        const bool mapped = faultless_access(function, hir_module, target, access, alignment) ||
            (pointer.pointee && alignment <=
                hir::layout_alignment(hir_module, *pointer.pointee, target).value_or(1) &&
             faultless_indexed_load(function, hir_module, target, access));
        std::optional<ValueId> guard;
        if (!mapped) {
            // Least fixpoint: a cycle without a read, a possible trap,
            // a call, or an exit cannot establish anticipation.
            std::vector<bool> ahead(order.size()), stops(order.size());
            for (std::size_t index = 0; index < order.size(); ++index) {
                for (const auto& event : events[index]) {
                    if (event.value == id) {
                        ahead[index] = true;
                        break;
                    }
                    if (event.stops) {
                        stops[index] = true;
                        break;
                    }
                }
            }
            for (bool more = true; more;) {
                more = false;
                for (std::size_t index = order.size(); index-- > 0;) {
                    if (ahead[index] || stops[index]) continue;
                    const auto& term = function.blocks[order[index].value].terminator;
                    if (term.kind != TerminatorKind::Branch &&
                        term.kind != TerminatorKind::ConditionalBranch) continue;
                    if (!std::ranges::all_of(term.successors, [&](BlockId next) {
                            return inside(next) && ahead[position.at(next.value)];
                        })) continue;
                    ahead[index] = true;
                    more = true;
                }
            }
            if (!ahead.front()) {
                if (!top_tested || stops.front() ||
                    !ahead[position.at(test.successors[exit_on_true ? 1 : 0].value)] ||
                    function.blocks[header.value].effect != test.effect) continue;
                guard = address.at_header(*test.value);
                if (!guard) continue;
            }
        }
        const bool first_enters = guard &&
            first_test_continues(function, hir_module, dominators, entry, header,
                                 *test.value, exit_on_true);

        struct Guard {
            ValueId value;
            bool when_true;
        };
        struct Edge {
            enum class Kind { Retain, Reload, Merge, Available };
            BlockId from;
            BlockId to;
            Kind kind;
            std::vector<ValueId> operands;
            std::vector<Guard> guards;
            ValueId available{};
        };
        std::vector<Edge> plan;
        std::vector<BlockId> carry_from;
        std::vector<bool> merges(function.blocks.size());
        UInt128 added;
        const auto plan_edge = [&](auto&& self, BlockId from, BlockId to,
                                   const std::vector<ValueId>& roots, const std::vector<Guard>& tests)
            -> bool {
            if (std::count(function.blocks[from.value].terminator.successors.begin(),
                           function.blocks[from.value].terminator.successors.end(), to) != 1 ||
                plan.size() >= order.size() * 2) return false;
            std::vector<ValueId> translated;
            for (const auto root : roots) {
                const auto incoming = address.on_edge(root, from, to);
                if (!incoming) return false;
                translated.push_back(*incoming);
            }
            if (inside(from) && translated == operands) {
                plan.push_back({from, to, Edge::Kind::Retain, {}, {}});
                carry_from.push_back(from);
                return true;
            }
            // An advancing address can already have been read by the
            // latch. Reuse that load on this edge only, after translating
            // the header PHIs. Never look back through a write or a call.
            if (inside(from) && to == header && load.kind == ValueKind::PointerLoad) {
                const auto& tail = events[position.at(from.value)];
                for (auto it = tail.rbegin(); it != tail.rend(); ++it) {
                    const auto& event = *it;
                    if (event.written || event.call) break;
                    const auto& prior = function.values[event.value.value];
                    if (prior.kind != load.kind || prior.id == id || prior.type != load.type ||
                        prior.partial_update_read || prior.copy_out_read ||
                        !address.matches(translated.front(), prior.operands.front())) continue;
                    plan.push_back({from, to, Edge::Kind::Available, {}, {}, prior.id});
                    return true;
                }
            }
            std::vector<Guard> conditions;
            if (from != entry || !first_enters) {
                for (const auto& predicate : tests) {
                    const auto value = address.on_edge(predicate.value, from, to);
                    if (!value) return false;
                    conditions.push_back({*value, predicate.when_true});
                }
            }
            const auto& source = function.blocks[from.value];
            const auto& terminator = source.terminator;
            // Follow a latch's address phis through their predecessors.
            // A single-predecessor block can separate the merge from the latch.
            bool can_merge = from != header && inside(from) && outermost_edge(from, from) &&
                !merges[from.value] && (mapped || std::ranges::none_of(
                    events[position.at(from.value)], &LoopLoadEvent::stops)) &&
                std::ranges::any_of(translated, [&](ValueId root) {
                    return address.has_phi(root, [&](BlockId owner) {
                        return owner == from ||
                            (terminator.kind == TerminatorKind::Branch &&
                             source.predecessors.size() == 1 && owner != header &&
                             outermost_edge(owner, owner) && dominators.dominates(owner, from));
                    });
                });
            if (can_merge && terminator.kind != TerminatorKind::Branch) {
                can_merge = terminator.kind == TerminatorKind::ConditionalBranch &&
                    terminator.value && terminator.successors.size() == 2 &&
                    !inside(terminator.successors[terminator.successors[0] == to ? 1 : 0]);
                if (can_merge && !mapped)
                    conditions.push_back({*terminator.value, terminator.successors[0] == to});
            }
            if (can_merge) {
                merges[from.value] = true;
                for (const auto pred : source.predecessors) {
                    if (!self(self, pred, from, translated, conditions)) return false;
                }
                plan.push_back({from, to, Edge::Kind::Merge, {}, {}});
                return true;
            }
            if ((from != entry && !outermost_edge(from, to)) || labeled[from.value] ||
                !std::ranges::all_of(translated, [&](ValueId root) {
                    return address.available(root, from, dominators);
                }) || !std::ranges::all_of(conditions, [&](const Guard& predicate) {
                    return address.available(predicate.value, from, dominators);
                })) return false;
            const auto runs = edge_frequency(from, to);
            added = add(added, UInt128{runs});
            added = add(added, multiply(UInt128{runs}, UInt128{conditions.size()}));
            if (!conditions.empty() && inside(from)) carry_from.push_back(from);
            plan.push_back({from, to, Edge::Kind::Reload, std::move(translated), std::move(conditions)});
            return true;
        };

        std::vector<Guard> tests;
        if (guard) tests.push_back({*guard, !exit_on_true});
        bool feasible = true;
        for (const auto from : function.blocks[header.value].predecessors) {
            if (!plan_edge(plan_edge, from, header, operands, tests)) {
                feasible = false;
                break;
            }
        }
        const bool retains = std::ranges::any_of(plan, [](const Edge& edge) {
            return edge.kind == Edge::Kind::Retain || edge.kind == Edge::Kind::Available;
        });
        const UInt128 removed{frequency(block)};
        if (!feasible || !retains || !(added < removed)) continue;
        carry_from.push_back(block);
        register_costs(id, carry_from, added);
        if (!(added < removed)) continue;

        const auto prototype = load;
        const auto add_phi = [&](BlockId at) {
            ManagedValue phi;
            phi.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
            phi.location = prototype.location;
            phi.inline_site = prototype.inline_site;
            phi.kind = ValueKind::Phi;
            phi.type = prototype.type;
            const auto result = phi.id;
            auto& values = function.blocks[at.value].values;
            values.insert(values.begin(), result);
            function.values.push_back(std::move(phi));
            return result;
        };
        const auto carried = add_phi(header);
        std::map<std::uint32_t, ValueId> phis{{header.value, carried}};
        for (const auto& edge : plan) {
            if (edge.kind == Edge::Kind::Merge) {
                const auto phi = add_phi(edge.from);
                phis.emplace(edge.from.value, phi);
            }
        }
        const auto split = [&](BlockId from, BlockId to, BlockId after) {
            const auto inserted = insert_edge_block(function, from, to);
            splits.push_back({inserted, after});
            return inserted;
        };
        for (const auto& edge : plan) {
            auto incoming = edge.from;
            auto value = carried;
            if (edge.kind == Edge::Kind::Available) {
                value = edge.available;
            } else if (edge.kind == Edge::Kind::Merge) {
                value = phis.at(edge.from.value);
            } else if (edge.kind == Edge::Kind::Reload) {
                if (function.blocks[incoming.value].terminator.successors.size() != 1)
                    incoming = split(incoming, edge.to, edge.from);
                auto at = incoming;
                if (!edge.guards.empty()) {
                    // Only the continuing path may read. On the failing
                    // path the original header test skips every use.
                    const auto join = split(at, edge.to, edge.from);
                    at = split(at, join, edge.from);
                    auto fallback = carried;
                    if (edge.from == entry) {
                        ManagedValue zero;
                        zero.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                        zero.location = prototype.location;
                        zero.type = prototype.type;
                        zero.kind = floating_type(hir_module, prototype.type)
                            ? ValueKind::ConstantFloating : ValueKind::ConstantInteger;
                        fallback = zero.id;
                        function.blocks[incoming.value].values.push_back(fallback);
                        function.values.push_back(std::move(zero));
                    }
                    std::unordered_map<std::uint32_t, ValueId> formed;
                    const auto append_test = [&](ManagedValue condition) {
                        condition.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                        const auto result = condition.id;
                        function.blocks[incoming.value].values.push_back(result);
                        function.values.push_back(std::move(condition));
                        return result;
                    };
                    std::optional<ValueId> predicate;
                    for (const auto& condition : edge.guards) {
                        auto test_value = address.form(function, incoming, condition.value, formed);
                        ManagedValue operation;
                        operation.type = function.values[test_value.value].type;
                        operation.location = prototype.location;
                        if (!condition.when_true) {
                            operation.kind = ValueKind::Unary;
                            operation.unary = UnaryOperation::IsZero;
                            operation.operands = {test_value};
                            test_value = append_test(operation);
                        }
                        if (predicate) {
                            operation.kind = ValueKind::Binary;
                            operation.binary = BinaryOperation::BitAnd;
                            operation.operands = {*predicate, test_value};
                            test_value = append_test(std::move(operation));
                        }
                        predicate = test_value;
                    }
                    auto& term = function.blocks[incoming.value].terminator;
                    term.kind = TerminatorKind::ConditionalBranch;
                    term.value = predicate;
                    term.successors = {at, join};
                    function.blocks[join.value].predecessors.push_back(incoming);
                    auto& effect = function.effects[function.blocks[join.value].effect.value];
                    effect.incoming.push_back({incoming, term.effect});
                    const auto phi = add_phi(join);
                    function.values[phi.value].incoming.push_back({incoming, fallback});
                    value = phi;
                    incoming = join;
                }
                auto reload = prototype;
                std::unordered_map<std::uint32_t, ValueId> formed;
                for (std::size_t i = 0; i < reload.operands.size(); ++i)
                    reload.operands[i] = address.form(function, at, edge.operands[i], formed);
                const auto loaded = append_effectful_value(function, at, std::move(reload));
                if (!edge.guards.empty()) function.values[value.value].incoming.push_back({at, loaded});
                else value = loaded;
            }
            function.values[phis.at(edge.to.value).value].incoming.push_back({incoming, value});
        }
        ValueReplacements replacements;
        replacements.add(id, carried);
        replacements.apply(function);
        remove_effectful_values(function, {id.value});
        return true;
    }
    return false;
}

} // namespace

// GCC's and LLVM GVN's load PRE for loops (-ftree-pre): a scalar load of a
// loop whose address the loop does not change, and whose bytes only some
// of the loop's paths may write, keeps its value in a register across the
// loop. The location is loaded once in the preheader and again on each
// edge where a path with an unknown value joins paths with a known one.
// An exact store supplies its value in SSA and remains in the effect
// chain. The loop's loads take the value that reaches them through phis. The preheader's load needs bytes that cannot fault, or a load of
// them that the first pass runs before anything that may not return or may
// trap (loop_load_placement), and, when that load follows the loop's first
// test, a guard that enters the loop only when the test passes. A load on
// an edge needs such bytes, or every path from the edge to read them before
// it leaves the loop, calls, or may trap, or every path to it in the pass
// to have read them since its last call. No load is added inside an inner
// loop. A loop with a volatile or atomic access, a machine
// instruction, a patch value, or a labeled block keeps its loads, and so
// does a function with an irreducible cycle. A promotion must remove more
// loads than it adds, by how often their blocks run (block_frequencies),
// including spill traffic on the edges and across the calls where the
// promoted value needs an extra register. Returns whether it changed the function.
bool promote_loop_loads(ManagedFunction& function, const ManagedModule& module,
                        const hir::Module& hir_module, const Subtarget& subtarget,
                        const CompilerOptions& options, const GroupEffects* group_effects) {
    const auto& target = subtarget.target();
    const auto& environment = options.floating_environment;
    const bool speed = options.optimize_for == OptimizationGoal::Speed;
    // The blocks that split edges, each with the block it follows.
    std::vector<std::pair<BlockId, BlockId>> splits;
    std::unordered_set<std::uint32_t> done;
    bool changed = false;
    for (bool promoted = true; promoted;) {
        promoted = false;
        const DominatorTree dominators(function);
        if (!reducible_control_flow(function, dominators)) break;
        const LoopForest forest(function, dominators);
        const AccessAnalysis analysis(function, hir_module, target, group_effects);
        std::vector<bool> labeled(function.blocks.size());
        for (const auto& label : function.labels) labeled[label.block.value] = true;
        std::optional<std::vector<std::uint64_t>> frequencies;
        std::optional<std::vector<std::optional<BranchPrediction>>> predictions;
        std::optional<RegisterBudget> budget;
        BlockLiveness liveness;
        decltype(CallRegisterRoom::room) call_room;
        std::vector<std::optional<BlockId>> defined;
        const auto& loops = forest.loops();
        for (std::size_t loop_index = 0; loop_index < loops.size() && !promoted; ++loop_index) {
            const auto& loop = loops[loop_index];
            if (!loop.preheader || !done.insert(loop.header.value).second) continue;
            const auto header = loop.header;
            const auto preheader = *loop.preheader;
            const auto inside = [&](BlockId block) { return loop.blocks.contains(block.value); };
            const auto order = loop_reverse_postorder(function, loop);
            if (order.size() != loop.blocks.size() ||
                std::any_of(order.begin(), order.end(),
                            [&](BlockId block) { return labeled[block.value]; })) {
                continue;
            }
            std::unordered_map<std::uint32_t, std::size_t> position;
            for (std::size_t index = 0; index < order.size(); ++index)
                position.emplace(order[index].value, index);
            // The loop's memory operations and the operations that may stop
            // a pass, by block. Any other effect, but a lifetime marker, may
            // write anything.
            std::vector<std::vector<LoopLoadEvent>> events(order.size());
            std::vector<ValueId> loads;
            std::vector<SlotId> lifetimes;
            bool unknown = false;
            bool machine_form = false;
            for (std::size_t index = 0; index < order.size() && !unknown; ++index) {
                for (const auto id : function.blocks[order[index].value].values) {
                    const auto& value = function.values[id.value];
                    if (value.kind == ValueKind::PatchValue) unknown = true;
                    machine_form |= value.kind == ValueKind::MachineInstruction;
                    const bool stops = traps_in_place(value, function, hir_module, environment);
                    if (!value.effect_input && !value.effect_output) {
                        if (stops) events[index].push_back({id, false, true, std::nullopt});
                        continue;
                    }
                    if ((value.kind == ValueKind::LifetimeStart ||
                         value.kind == ValueKind::LifetimeEnd) && value.slot) {
                        lifetimes.push_back(*value.slot);
                    } else if (value.kind == ValueKind::Call) {
                        events[index].push_back({id, true, true, std::nullopt});
                    } else if (const auto access = analysis.access(value); !access) {
                        unknown = true;
                    } else if (value.kind == ValueKind::Store ||
                               value.kind == ValueKind::GlobalStore ||
                               value.kind == ValueKind::PointerStore) {
                        events[index].push_back({id, false, stops, access});
                    } else {
                        events[index].push_back({id, false, stops, std::nullopt});
                        loads.push_back(id);
                    }
                }
            }
            if (unknown || loads.empty()) continue;
            if (defined.empty()) {
                defined.resize(function.values.size());
                for (const auto& block : function.blocks)
                    for (const auto id : block.values) defined[id.value] = block.id;
            }
            const auto reaches_entry = [&](ValueId id) {
                return defined[id.value] && !inside(*defined[id.value]);
            };
            // Loop-invariant pointer views may still be inside the loop
            // when LICM has exhausted its across-call register budget.
            const auto invariant_address = [&](ValueId id) {
                while (!reaches_entry(id)) {
                    const auto& view = function.values[id.value];
                    if (view.kind != ValueKind::Cast || view.cast != CastOperation::Reinterpret ||
                        !pointer_type(hir_module, view.type) ||
                        !pointer_type(hir_module, function.values[view.operands[0].value].type))
                        return false;
                    id = view.operands[0];
                }
                return true;
            };
            const auto predecessors = [&](BlockId block) -> const std::vector<BlockId>& {
                return function.blocks[block.value].predecessors;
            };
            const CanonicalLoop canonical{header, preheader, loop.blocks};
            // Whether the branches before the loop decide that its first
            // test continues, or a guard can make it so.
            const auto& test = function.blocks[header.value].terminator;
            const bool tested = test.kind == TerminatorKind::ConditionalBranch && test.value &&
                test.successors.size() == 2 &&
                inside(test.successors[0]) != inside(test.successors[1]);
            const bool continues = tested &&
                first_test_continues(function, hir_module, dominators, preheader, header,
                                     *test.value, !inside(test.successors[0]));
            // Whether no loop inside this one holds the edge.
            const auto outermost_edge = [&](BlockId from, BlockId to) {
                auto at = forest.innermost_loop(from);
                while (at && !loops[*at].blocks.contains(to.value)) at = loops[*at].parent;
                return at == loop_index;
            };
            const auto load_frequencies = [&]() -> const std::vector<std::uint64_t>& {
                if (!frequencies)
                    frequencies = block_frequencies(module, function, hir_module,
                                                    std::uint64_t{1} << 20);
                return *frequencies;
            };
            // The loads it removes and adds, by how often they run; the
            // header runs at least as often as any block of the loop
            // that no inner loop holds (a profile may count its line by
            // the loop's entries).
            std::optional<std::uint64_t> header_runs;
            const auto frequency = [&](BlockId block) {
                const auto& runs = load_frequencies();
                if (block != header) return runs[block.value];
                if (!header_runs) {
                    header_runs = runs[header.value];
                    for (const auto member : order) {
                        if (forest.innermost_loop(member) == loop_index)
                            header_runs = std::max(*header_runs, runs[member.value]);
                    }
                }
                return *header_runs;
            };
            // An edge runs at most as often as its ends, and one that
            // leaves a loop at most as often as the loop is entered.
            const auto edge_frequency = [&](BlockId from, BlockId to) {
                if (function.blocks[from.value].terminator.successors.size() == 1)
                    return frequency(from);
                auto result = std::min(frequency(from), frequency(to));
                std::optional<std::size_t> left;
                for (auto at = forest.innermost_loop(from);
                     at && !loops[*at].blocks.contains(to.value); at = loops[*at].parent) {
                    left = at;
                }
                if (left) {
                    std::uint64_t entries = 0;
                    for (const auto predecessor : predecessors(loops[*left].header)) {
                        if (!loops[*left].blocks.contains(predecessor.value))
                            entries += load_frequencies()[predecessor.value];
                    }
                    result = std::min(result, entries);
                }
                return result;
            };
            const auto prepare_budget = [&] {
                if (!budget) {
                    budget.emplace(function, hir_module, subtarget, options);
                    if (budget->modeled()) {
                        liveness = block_liveness(function);
                        call_room = preserved_register_room(function, hir_module, subtarget,
                                                            options, *budget, liveness);
                    }
                }
                return budget->modeled();
            };
            const auto capacity = [&] {
                auto result = budget->capacity();
                for (auto& colors : result)
                    colors += colors * std::min(options.risc_cisc_balance, 100U) / 100U;
                return result;
            };
            const auto room_on_edge = [&](BlockId from, BlockId to, std::array<unsigned, 2> room) {
                auto live = liveness.live_in[to.value];
                // Phi operands are live only on their own edge.
                for (const auto id : function.blocks[to.value].values) {
                    const auto& phi = function.values[id.value];
                    if (phi.kind != ValueKind::Phi) continue;
                    for (const auto& incoming : phi.incoming)
                        if (incoming.predecessor == from) live.insert(incoming.value.value);
                }
                for (const auto id : live) {
                    const auto held = budget->weight(ValueId{id});
                    for (unsigned bank = 0; bank < room.size(); ++bank)
                        room[bank] -= std::min(room[bank], held[bank]);
                }
                return room;
            };
            // Each displaced color costs a store and a reload.
            const auto charge_registers = [](UInt128& added, const std::array<unsigned, 2>& units,
                                              const std::array<unsigned, 2>& room, std::uint64_t runs) {
                for (unsigned bank = 0; bank < units.size(); ++bank) {
                    for (auto color = room[bank]; color < units[bank]; ++color)
                        added = add(added, shift_left(UInt128{runs}, 1));
                }
            };
            struct Plan {
                ValueId prototype;
                // The preheader's load needs a guard that enters the loop
                // only when its first test passes.
                bool guarded{};
                std::unordered_set<std::uint32_t> group;
                std::unordered_set<std::uint32_t> kills;
                std::unordered_map<std::uint32_t, ValueId> stores;
                std::vector<BlockId> phis;
                std::vector<std::pair<BlockId, BlockId>> reloads;
                std::unordered_set<std::uint32_t> replaced;
                UInt128 saved;
            };
            std::vector<Plan> plans;
            std::unordered_set<std::uint32_t> grouped;
            for (const auto first : loads) {
                if (grouped.contains(first.value)) continue;
                const auto& load = function.values[first.value];
                const auto& type = hir_module.type(load.type);
                const auto access = *analysis.access(load);
                if ((type.kind != hir::Type::Kind::Pointer &&
                     (type.kind != hir::Type::Kind::Builtin || type.builtin == BuiltinType::Void)) ||
                    !std::all_of(load.operands.begin(), load.operands.end(), invariant_address)) {
                    continue;
                }
                Plan plan;
                plan.prototype = first;
                // Copies of the first load replace the loads of its group,
                // which must assume the alignment that it does.
                const auto alignment = assumed_alignment(function, hir_module, target, load);
                for (const auto id : loads) {
                    const auto& other = function.values[id.value];
                    if (other.type == load.type && analysis.access(other) == access &&
                        assumed_alignment(function, hir_module, target, other) == alignment) {
                        grouped.insert(id.value);
                        plan.group.insert(id.value);
                    }
                }
                for (std::size_t index = 0; index < events.size(); ++index) {
                    for (const auto& event : events[index]) {
                        if (event.written && analysis.may_read_written(*event.written, access)) {
                            if (speed && analysis.disjoint_indexed_elements(
                                    *event.written, access, dominators, order[index])) continue;
                            const auto stored = function.values[event.value.value].operands.back();
                            if (speed && event.written->address == access.address &&
                                event.written->size == access.size &&
                                function.values[stored.value].type == load.type) {
                                plan.stores.emplace(event.value.value, stored);
                            } else {
                                plan.kills.insert(event.value.value);
                            }
                        } else if (event.call) {
                            const auto& call = function.values[event.value.value];
                            if (analysis.may_read_call_written(call, access))
                                plan.kills.insert(event.value.value);
                        }
                    }
                }
                const auto forget_stores = [&] {
                    for (const auto& [id, value] : plan.stores) plan.kills.insert(id);
                    plan.stores.clear();
                };
                // Mixed exact writes and clobbers still use ordinary load
                // PRE. They would need both a carried update and edge reloads.
                if (!plan.kills.empty()) forget_stores();
                // Without a write in the loop, loop-invariant motion moves it.
                if ((plan.kills.empty() && plan.stores.empty()) ||
                    std::any_of(lifetimes.begin(), lifetimes.end(), [&](SlotId slot) {
                        return analysis.may_touch(slot, access);
                    })) {
                    continue;
                }
                const bool mapped = faultless_access(function, hir_module, target, access, alignment) ||
                    (speed && faultless_indexed_load(function, hir_module, target, access));
                // The preheader may load where a load of the group may run
                // before the loop, as loop-invariant motion places one.
                std::optional<LoadPlacement> placement;
                if (mapped) {
                    placement = LoadPlacement::Preheader;
                } else {
                    for (const auto id : plan.group) {
                        const auto block = *defined[id];
                        const auto& values = function.blocks[block.value].values;
                        const auto at = std::find(values.begin(), values.end(), ValueId{id});
                        const auto found = loop_load_placement(
                            function, hir_module, target, environment, canonical, dominators, analysis,
                            block, static_cast<std::size_t>(at - values.begin()), access);
                        if (found && (!placement || *found == LoadPlacement::Preheader)) placement = found;
                    }
                }
                if (!placement || (*placement == LoadPlacement::Entered && !tested)) continue;
                plan.guarded = *placement == LoadPlacement::Entered && !continues;
                UInt128 copies;
                if (!plan.stores.empty()) {
                    const auto& runs = load_frequencies();
                    // An updated value may need a copy into the carried
                    // register. Charge it on the write path, not on the
                    // paths that retain the already carried value.
                    for (const auto& [id, value] : plan.stores)
                        copies = add(copies, UInt128{runs[defined[id]->value]});
                    UInt128 reads;
                    for (const auto id : plan.group)
                        reads = add(reads, UInt128{runs[defined[id]->value]});
                    const auto setup = UInt128{runs[preheader.value] * (plan.guarded ? 2U : 1U)};
                    if (!(add(setup, copies) < reads)) {
                        forget_stores();
                        copies = {};
                    }
                }
                // Per block, the location's first and last event; whether it
                // is read after the last call (1) or a call follows the last
                // read (2); and whether it is read (1) or something may stop
                // the pass (2) first.
                enum class LocationEvent : std::uint8_t { None, Read, Store, Clobber };
                using Location = LocationEvent;
                const auto count = order.size();
                std::vector<Location> first_event(count), last_event(count);
                std::vector<std::uint8_t> last_check(count), first_check(count);
                for (std::size_t index = 0; index < count; ++index) {
                    for (const auto& event : events[index]) {
                        const bool read = plan.group.contains(event.value.value);
                        const auto kind = read ? Location::Read
                            : plan.stores.contains(event.value.value) ? Location::Store
                            : plan.kills.contains(event.value.value) ? Location::Clobber
                            : Location::None;
                        if (kind != Location::None) {
                            if (first_event[index] == Location::None) first_event[index] = kind;
                            last_event[index] = kind;
                        }
                        if (read) last_check[index] = 1;
                        else if (event.call) last_check[index] = 2;
                        if (first_check[index] == 0) {
                            if (read) first_check[index] = 1;
                            else if (event.stops) first_check[index] = 2;
                        }
                    }
                }
                // Whether every path from a block's start reads the location
                // before it leaves the loop or may stop (least fixpoint).
                std::vector<bool> read_ahead(count);
                for (bool more = true; more;) {
                    more = false;
                    for (std::size_t index = count; index-- > 0;) {
                        if (read_ahead[index] || first_check[index] == 2) continue;
                        bool ahead = first_check[index] == 1;
                        if (!ahead) {
                            const auto& terminator = function.blocks[order[index].value].terminator;
                            ahead = (terminator.kind == TerminatorKind::Branch ||
                                     terminator.kind == TerminatorKind::ConditionalBranch) &&
                                    std::all_of(terminator.successors.begin(),
                                                terminator.successors.end(), [&](BlockId next) {
                                                    return inside(next) &&
                                                           read_ahead[position.at(next.value)];
                                                });
                        }
                        if (ahead) {
                            read_ahead[index] = true;
                            more = true;
                        }
                    }
                }
                // Whether every path in the pass to a block's end has read
                // the location since its last call; the preheader's load
                // starts the first pass (greatest fixpoint).
                std::vector<bool> fresh(count, true);
                for (bool more = true; more;) {
                    more = false;
                    for (std::size_t index = 0; index < count; ++index) {
                        if (!fresh[index]) continue;
                        bool in = true;
                        for (const auto from : predecessors(order[index])) {
                            if (from != preheader) in = in && fresh[position.at(from.value)];
                        }
                        if (last_check[index] == 2 || (last_check[index] == 0 && !in)) {
                            fresh[index] = false;
                            more = true;
                        }
                    }
                }
                // Whether a load may be added on the edge from `from` to `to`.
                const auto reloadable = [&](BlockId from, BlockId to) {
                    const auto& successors = function.blocks[from.value].terminator.successors;
                    return outermost_edge(from, to) &&
                           std::count(successors.begin(), successors.end(), to) == 1 &&
                           (mapped || read_ahead[position.at(to.value)] ||
                            fresh[position.at(from.value)]);
                };
                // Whether the location's value is known at a block's start,
                // maybe once loads are added on the edges where it is not
                // (greatest fixpoint), and whether a path from there reads it
                // before it may be written (least fixpoint).
                std::vector<bool> known_in(count, true), known_out(count, true);
                for (bool more = true; more;) {
                    more = false;
                    for (std::size_t index = 0; index < count; ++index) {
                        const auto block = order[index];
                        const auto& from = predecessors(block);
                        bool in = true;
                        if (from.size() == 1 && block != header) {
                            in = known_out[position.at(from.front().value)];
                        } else {
                            bool some = false;
                            for (const auto predecessor : from) {
                                const bool ready = predecessor == preheader ||
                                                   known_out[position.at(predecessor.value)];
                                some = some || ready;
                                in = in && (ready || reloadable(predecessor, block));
                            }
                            in = in && some;
                        }
                        const auto last = last_event[index];
                        const bool out = last == Location::Read || last == Location::Store ||
                                         (last == Location::None && in);
                        if (known_in[index] != in || known_out[index] != out) {
                            known_in[index] = in;
                            known_out[index] = out;
                            more = true;
                        }
                    }
                }
                std::vector<bool> needed(count);
                for (bool more = true; more;) {
                    more = false;
                    for (std::size_t index = count; index-- > 0;) {
                        const auto event = first_event[index];
                        if (needed[index] || event == Location::Store || event == Location::Clobber)
                            continue;
                        bool need = event == Location::Read;
                        const auto& successors = function.blocks[order[index].value].terminator.successors;
                        for (const auto next : successors)
                            need = need || (inside(next) && needed[position.at(next.value)]);
                        if (need) {
                            needed[index] = true;
                            more = true;
                        }
                    }
                }
                if (!known_in[0] || !needed[0]) continue;
                // A phi where the value is known and needed; the loads that
                // a known value reaches; and the edges that load again,
                // where the value leaves a block unknown.
                std::vector<bool> leaves(count);
                for (std::size_t index = 0; index < count; ++index) {
                    const auto block = order[index];
                    const auto& from = predecessors(block);
                    bool current = false;
                    if (from.size() == 1 && block != header) {
                        current = leaves[position.at(from.front().value)];
                    } else if (known_in[index] && needed[index]) {
                        current = true;
                        plan.phis.push_back(block);
                    }
                    for (const auto& event : events[index]) {
                        if (plan.kills.contains(event.value.value)) {
                            current = false;
                        } else if (plan.stores.contains(event.value.value)) {
                            current = true;
                        } else if (plan.group.contains(event.value.value)) {
                            if (current) plan.replaced.insert(event.value.value);
                            current = true;
                        }
                    }
                    leaves[index] = current;
                }
                bool safe = true;
                for (const auto block : plan.phis) {
                    for (const auto predecessor : predecessors(block)) {
                        if (predecessor == preheader || leaves[position.at(predecessor.value)])
                            continue;
                        safe = safe && reloadable(predecessor, block);
                        plan.reloads.push_back({predecessor, block});
                    }
                }
                if (!safe) continue;
                UInt128 removed;
                for (const auto id : plan.replaced)
                    removed = add(removed, UInt128{frequency(*defined[id])});
                // The preheader's load, and the test of a guard.
                const auto setup = UInt128{load_frequencies()[preheader.value] * (plan.guarded ? 2U : 1U)};
                auto added = add(setup, copies);
                for (const auto& [from, to] : plan.reloads)
                    added = add(added, UInt128{edge_frequency(from, to)});
                if (!(added < removed)) continue;
                if (prepare_budget()) {
                    const auto units = budget->weight(first);
                    const auto colors = capacity();
                    const auto charge = [&](const std::array<unsigned, 2>& room,
                                            std::uint64_t executions) {
                        charge_registers(added, units, room, executions);
                    };
                    for (std::size_t index = 0; index < count; ++index) {
                        const auto block = order[index];
                        bool needed_out = false;
                        for (const auto next : function.blocks[block.value].terminator.successors) {
                            if (!leaves[index] || !inside(next) || !needed[position.at(next.value)] ||
                                !known_in[position.at(next.value)]) continue;
                            needed_out = true;
                            charge(room_on_edge(block, next, colors), edge_frequency(block, next));
                        }
                        // A kill ends the old live range. Its edge reload has
                        // already been paid for and needs no preserved color.
                        bool live = needed_out;
                        for (auto it = events[index].rbegin(); it != events[index].rend(); ++it) {
                            const auto id = it->value.value;
                            if (plan.kills.contains(id) || plan.stores.contains(id)) live = false;
                            else if (plan.group.contains(id)) live = plan.replaced.contains(id);
                            else if (it->call && live) charge(call_room.at(id), frequency(block));
                        }
                    }
                }
                if (!(added < removed)) continue;
                plan.saved = subtract(removed, added);
                plans.push_back(std::move(plan));
            }
            const auto try_carried = [&] {
                if (!speed || machine_form) return false;
                const auto register_costs = [&](ValueId value, std::vector<BlockId>& pending,
                                                UInt128& added) {
                    if (!prepare_budget()) return;
                    const auto units = budget->weight(value);
                    const auto colors = capacity();
                    std::vector<bool> seen(function.blocks.size());
                    while (!pending.empty()) {
                        const auto block = pending.back();
                        pending.pop_back();
                        if (seen[block.value]) continue;
                        seen[block.value] = true;
                        for (const auto& event : events[position.at(block.value)]) {
                            if (event.call)
                                charge_registers(added, units, call_room.at(event.value.value), frequency(block));
                        }
                        if (block == header) continue;
                        for (const auto from : predecessors(block)) {
                            const auto room = room_on_edge(from, block, colors);
                            charge_registers(added, units, room, edge_frequency(from, block));
                            pending.push_back(from);
                        }
                    }
                };
                // A conditional insertion uses the probability of its own
                // edge. Keep the frequency bounds derived from sample counts.
                const auto reload_frequency = [&](BlockId from, BlockId to) {
                    auto result = edge_frequency(from, to);
                    if (function.blocks[from.value].terminator.kind != TerminatorKind::ConditionalBranch)
                        return result;
                    if (!predictions) {
                        const auto samples = sample_block_counts(module, function, hir_module);
                        predictions = !samples.empty() && samples[function.entry.value].executions
                            ? std::vector<std::optional<BranchPrediction>>{}
                            : predict_branches(function, hir_module);
                    }
                    if (predictions->empty() || !(*predictions)[from.value]) return result;
                    const auto& prediction = *(*predictions)[from.value];
                    const auto odds = prediction.truth == to.value ? prediction.taken
                                                             : branch_certain - prediction.taken;
                    return std::min(result, apply_branch_probability(frequency(from), odds));
                };
                if (!promote_carried_loop_load(function, hir_module, target, options, dominators,
                        loop, analysis, order, position, events, loads, lifetimes, labeled,
                        frequency, reload_frequency, outermost_edge, register_costs, splits)) {
                    return false;
                }
                // Do not reconsider the reloads that this rule just placed.
                promoted = changed = true;
                return true;
            };
            if (plans.empty()) {
                (void)try_carried();
                continue;
            }
            // The most profitable location whose value fits the registers,
            // first among those that need no guard: a guard needs a header
            // that loads nothing.
            std::stable_sort(plans.begin(), plans.end(), [](const Plan& left, const Plan& right) {
                return left.guarded != right.guarded ? right.guarded : right.saved < left.saved;
            });
            auto entry = preheader;
            const Plan* chosen = nullptr;
            for (const auto& plan : plans) {
                if (plan.guarded) {
                    const auto guard = guard_loop_entry(function, hir_module, environment,
                                                        canonical, dominators);
                    if (!guard) continue;
                    entry = *guard;
                }
                chosen = &plan;
                break;
            }
            if (!chosen) {
                (void)try_carried();
                continue;
            }
            const auto& plan = *chosen;
            auto prototype = function.values[plan.prototype.value];
            prototype.effect_input.reset();
            prototype.effect_output.reset();
            for (auto& operand : prototype.operands) {
                if (!reaches_entry(operand))
                    operand = *form_address_again(function, operand, entry,
                                                  function.blocks[entry.value].values.size(),
                                                  reaches_entry);
            }
            const auto initial = append_effectful_value(function, entry, prototype);
            std::map<std::pair<std::uint32_t, std::uint32_t>, ValueId> edge_loads;
            for (const auto& [from, to] : plan.reloads) {
                auto at = from;
                if (function.blocks[from.value].terminator.successors.size() != 1) {
                    at = insert_edge_block(function, from, to);
                    splits.push_back({at, from});
                }
                edge_loads.emplace(std::pair{from.value, to.value},
                                   append_effectful_value(function, at, prototype));
            }
            std::unordered_map<std::uint32_t, ValueId> phis;
            for (const auto block : plan.phis) {
                ManagedValue phi;
                phi.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
                phi.location = prototype.location;
                phi.inline_site = prototype.inline_site;
                phi.type = prototype.type;
                phi.kind = ValueKind::Phi;
                phis.emplace(block.value, phi.id);
                auto& values = function.blocks[block.value].values;
                values.insert(values.begin(), phi.id);
                function.values.push_back(std::move(phi));
            }
            // The value that leaves each block, as the plan walked them.
            ValueReplacements replacements;
            std::unordered_set<std::uint32_t> removed;
            std::unordered_map<std::uint32_t, std::optional<ValueId>> leaving;
            for (const auto block : order) {
                std::optional<ValueId> current;
                if (const auto found = phis.find(block.value); found != phis.end()) {
                    current = found->second;
                } else if (const auto& from = predecessors(block); from.size() == 1) {
                    current = leaving[from.front().value];
                }
                for (const auto id : function.blocks[block.value].values) {
                    if (plan.kills.contains(id.value)) {
                        current.reset();
                    } else if (const auto stored = plan.stores.find(id.value); stored != plan.stores.end()) {
                        current = stored->second;
                    } else if (plan.group.contains(id.value)) {
                        if (current) {
                            replacements.add(id, *current);
                            removed.insert(id.value);
                        } else {
                            current = id;
                        }
                    }
                }
                leaving[block.value] = current;
            }
            for (const auto block : plan.phis) {
                auto& phi = function.values[phis.at(block.value).value];
                for (const auto from : predecessors(block)) {
                    // An edge's own block holds the edge's load.
                    const auto source = from == entry || inside(from)
                        ? from : predecessors(from).front();
                    const auto found = edge_loads.find({source.value, block.value});
                    const auto value = from == entry ? initial
                        : found != edge_loads.end() ? found->second
                        : *leaving.at(from.value);
                    phi.incoming.push_back({from, value});
                }
            }
            replacements.apply(function);
            remove_effectful_values(function, removed);
            done.erase(header.value);
            promoted = true;
            changed = true;
        }
    }
    // Each edge block follows its original source, including when a
    // later plan adds an edge block to a split made by an earlier plan.
    if (!splits.empty()) {
        std::vector<std::vector<BlockId>> following(function.blocks.size());
        std::vector<bool> inserted(function.blocks.size());
        for (const auto& [block, from] : splits) {
            following[from.value].push_back(block);
            inserted[block.value] = true;
        }
        std::vector<BlockId> order;
        order.reserve(function.blocks.size());
        const auto append = [&](auto&& self, BlockId block) -> void {
            order.push_back(block);
            for (const auto next : following[block.value]) self(self, next);
        };
        for (const auto& block : function.blocks) {
            if (!inserted[block.id.value]) append(append, block.id);
        }
        reorder_blocks(function, order);
    }
    return changed;
}

namespace {

// A pointer phi may still feed a store on exit. Keep that phi, but
// translate its first load onto the entry and back edges independently.
bool carry_selected_load(ManagedFunction& function, const hir::Module& module,
                         const Subtarget& subtarget, const CompilerOptions& options,
                         const ManagedValue& address, const ManagedValue& load,
                         const std::vector<std::optional<BlockId>>& definitions,
                         ManagedValue& result) {
    if (!options.if_conversion || !options.compare_select_fusion || !options.machine_combine ||
        !options.combine_addresses || address.incoming.size() != 2) return false;
    for (unsigned side : {0U, 1U}) {
        const auto back = address.incoming[side], entry = address.incoming[1 - side];
        const auto& pick = function.values[back.value.value];
        auto& latch = function.blocks[back.predecessor.value];
        if (pick.kind != ValueKind::Select || definitions[pick.id.value] != latch.id ||
            latch.terminator.kind != TerminatorKind::Branch ||
            function.blocks[entry.predecessor.value].terminator.kind != TerminatorKind::Branch ||
            carried_field_shape(function, module, subtarget, options, latch, pick.operands[0],
                                pick.operands[1], pick.operands[2], load, load.id, true) !=
                FieldLoadShape::Values) continue;
        auto read = load;
        auto choice = pick;
        read.operands.front() = entry.value;
        const auto initial = append_effectful_value(function, entry.predecessor, read);
        read.access_record.reset();
        read.access_offset.reset();
        read.type_classes = 0;
        for (auto arm : {1U, 2U}) {
            read.operands.front() = choice.operands[arm];
            choice.operands[arm] = append_effectful_value(function, latch.id, read);
        }
        choice.type = read.type;
        choice.id = {static_cast<std::uint32_t>(function.values.size())};
        result.incoming = {{entry.predecessor, initial}, {latch.id, choice.id}};
        latch.values.push_back(choice.id);
        function.values.push_back(std::move(choice));
        return true;
    }
    return false;
}

} // namespace

// Translate the index of a join's first load through its phi. A comparison
// may have read both elements before choosing the index. Keep the read on
// an uncovered edge there, after the guard that reaches it.
bool forward_indexed_phi_loads(ManagedFunction& function, const ManagedModule& managed,
                               const hir::Module& module,
                               const Subtarget& subtarget, const CompilerOptions& options) {
    if (options.optimize_for != OptimizationGoal::Speed || !options.tree_fre ||
        !options.tree_dce || !function.labels.empty()) return false;
    const auto definitions = value_definition_blocks(function);
    const auto original = function.blocks.size();
    std::unordered_set<std::uint32_t> owners;
    ValueReplacements replacements;
    std::unordered_set<std::uint32_t> removed;
    for (std::size_t i = 0; i < original; ++i) {
        const auto& join = function.blocks[i];
        if (join.predecessors.size() < 2 || join.id == function.entry) continue;
        const auto first = std::ranges::find_if(join.values, [&](ValueId id) {
            const auto& op = function.values[id.value];
            return op.kind != ValueKind::Phi && op.kind != ValueKind::IndexedAddress &&
                op.kind != ValueKind::ConstantInteger &&
                !(op.kind == ValueKind::Cast && (op.cast == CastOperation::ZeroExtend ||
                    op.cast == CastOperation::SignExtend || op.cast == CastOperation::Reinterpret));
        });
        if (first == join.values.end()) continue;
        const auto& load = function.values[first->value];
        if (load.kind != ValueKind::PointerLoad || load.is_volatile_access ||
            !integer_type(module, load.type) || load.effect_input != join.effect ||
            type_bits(module, load.type) > subtarget.selected_integer_bits()) continue;
        const auto& address = function.values[load.operands.front().value];
        ManagedValue result;
        result.kind = ValueKind::Phi;
        result.location = load.location;
        result.inline_site = load.inline_site;
        result.type = load.type;
        const auto id = join.id;
        const auto old = load.id;
        const auto replace = [&] {
            result.id = {static_cast<std::uint32_t>(function.values.size())};
            replacements.add(old, result.id);
            removed.insert(old.value);
            auto& values = function.blocks[id.value].values;
            const auto end = std::ranges::find_if(values, [&](ValueId value) {
                return function.values[value.value].kind != ValueKind::Phi;
            });
            values.insert(end, result.id);
            function.values.push_back(std::move(result));
        };
        if (address.kind == ValueKind::Phi && definitions[address.id.value] == join.id) {
            if (carry_selected_load(function, module, subtarget, options, address, load,
                                    definitions, result)) replace();
            continue;
        }
        if (address.kind != ValueKind::IndexedAddress ||
            definitions[address.operands[0].value] == join.id) continue;
        const auto& index = function.values[address.operands[1].value];
        const bool extend = index.kind == ValueKind::Cast &&
            (index.cast == CastOperation::ZeroExtend || index.cast == CastOperation::SignExtend);
        const auto& phi = extend ? function.values[index.operands[0].value] : index;
        if (phi.kind != ValueKind::Phi || definitions[phi.id.value] != join.id) continue;

        // Exact SSA base, scale, extension and edge index. Stop at any
        // other effect, including stores through a different pointer.
        const auto available = [&](PhiIncoming edge) -> std::optional<ValueId> {
            const auto* block = &function.blocks[edge.predecessor.value];
            if (block->effect == block->terminator.effect && block->predecessors.size() == 1)
                block = &function.blocks[block->predecessors.front().value];
            if (block->id == join.id) return {};
            for (auto at = block->values.rbegin(); at != block->values.rend(); ++at) {
                const auto& prior = function.values[at->value];
                if (!prior.effect_input && !prior.effect_output) continue;
                if (prior.kind != ValueKind::PointerLoad || prior.is_volatile_access) break;
                if (prior.type != load.type) continue;
                const auto& pointer = function.values[prior.operands.front().value];
                if (pointer.kind != address.kind || pointer.type != address.type ||
                    pointer.operands[0] != address.operands[0]) continue;
                const auto& offset = function.values[pointer.operands[1].value];
                if (extend ? offset.kind == ValueKind::Cast && offset.cast == index.cast &&
                                 offset.type == index.type && offset.operands.front() == edge.value
                           : offset.id == edge.value)
                    return prior.id;
            }
            return {};
        };
        std::optional<PhiIncoming> missing;
        for (const auto edge : phi.incoming) {
            if (const auto value = available(edge))
                result.incoming.push_back({edge.predecessor, *value});
            else if (missing) break;
            else missing = edge;
        }
        if (result.incoming.size() < 2 ||
            result.incoming.size() + missing.has_value() != phi.incoming.size()) continue;
        if (options.if_conversion && options.compare_select_fusion &&
            subtarget.select_cost({type_bits(module, load.type), false, false})) {
            for (const auto& edge : result.incoming)
                owners.insert(edge.predecessor.value);
        }
        if (missing) {
            const auto& term = function.blocks[missing->predecessor.value].terminator;
            if (term.kind != TerminatorKind::ConditionalBranch ||
                term.successors[0] == term.successors[1]) continue;
            const auto edge = insert_edge_block(function, missing->predecessor, id);
            const auto append = [&](ManagedValue copy, ValueId input) {
                copy.id = {static_cast<std::uint32_t>(function.values.size())};
                copy.operands.back() = input;
                function.blocks[edge.value].values.push_back(copy.id);
                function.values.push_back(std::move(copy));
                return function.values.back().id;
            };
            auto reload = load;
            auto pointer = address;
            auto translated = missing->value;
            if (extend) translated = append(index, translated);
            reload.operands.front() = append(std::move(pointer), translated);
            const auto read = append_effectful_value(function, edge, std::move(reload));
            result.incoming.push_back({edge, read});
        }
        replace();
    }
    if (removed.empty()) return false;
    replacements.apply(function);
    remove_effectful_values(function, removed);
    if (!owners.empty()) if_convert_diamonds(function, managed, module, subtarget, options, &owners);
    return true;
}

// Collect the unavailable incoming edges before a pure induction latch.
// Rebuild its incoming PHIs in the refresh block so all writers share one read.
static BlockId collect_refresh_edges(ManagedFunction& f, BlockId latch,
                                     const std::vector<BlockId>& dirty) {
    const auto refresh = insert_edge_block(f, dirty.front(), latch);
    auto& join = f.blocks[latch.value];
    auto& pad = f.blocks[refresh.value];
    const auto joins = [&](BlockId pred) {
        return pred == refresh || std::ranges::find(dirty, pred) != dirty.end();
    };
    if (dirty.size() == 1) return refresh;
    for (const auto id : join.values) {
        if (f.values[id.value].kind != ValueKind::Phi) continue;
        auto copy = f.values[id.value];
        erase_if(copy.incoming, [&](const PhiIncoming& in) { return !joins(in.predecessor); });
        for (auto& in : copy.incoming)
            if (in.predecessor == refresh) in.predecessor = dirty.front();
        auto incoming = copy.incoming.front().value;
        if (!std::ranges::all_of(copy.incoming, [&](const PhiIncoming& in) {
                return in.value == incoming;
            })) {
            copy.id = ValueId{static_cast<std::uint32_t>(f.values.size())};
            incoming = copy.id;
            pad.values.push_back(copy.id);
            f.values.push_back(std::move(copy));
        }
        auto& phi = f.values[id.value];
        erase_if(phi.incoming, [&](const PhiIncoming& in) { return joins(in.predecessor); });
        phi.incoming.push_back({refresh, incoming});
    }
    auto& pad_effect = f.effects[pad.effect.value];
    auto& join_effect = f.effects[join.effect.value];
    for (const auto pred : dirty) {
        if (pred == dirty.front()) continue;
        auto& from = f.blocks[pred.value];
        std::ranges::replace(from.terminator.successors, latch, refresh);
        std::erase(join.predecessors, pred);
        std::erase_if(join_effect.incoming, [&](const EffectIncoming& in) {
            return in.predecessor == pred;
        });
        pad.predecessors.push_back(pred);
        pad_effect.incoming.push_back({pred, from.terminator.effect});
    }
    return refresh;
}

std::optional<ManagedFunction> trial_loop_load_pre(
    const ManagedFunction& source, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options, const GroupEffects* effects) {
    if (!options.tree_pre || options.optimize_for != OptimizationGoal::Speed ||
        !options.register_allocation || !options.schedule_insns ||
        subtarget.integer_reload_latency(32).value_or(1) <= 1 ||
        !source.labels.empty() || hir_module.function(source.source).naked) return {};
    const DominatorTree dom(source);
    if (!reducible_control_flow(source, dom)) return {};
    const LoopForest forest(source, dom);
    const AccessAnalysis memory(source, hir_module, subtarget.target(), effects);
    const auto defs = value_definition_blocks(source);
    const auto plain = [&](ValueId id) {
        const auto& v = source.values[id.value];
        if (v.rare->patch_sink || v.kind == ValueKind::PatchValue || v.kind == ValueKind::Call ||
            v.kind == ValueKind::MachineInstruction || v.kind == ValueKind::Atomic ||
            v.is_volatile_access ||
            traps_where_speculated(v, source, hir_module, options.floating_environment)) return false;
        if (!v.effect_input && !v.effect_output) return true;
        return (v.kind == ValueKind::Load || v.kind == ValueKind::PointerLoad ||
                v.kind == ValueKind::IndexedLoad || v.kind == ValueKind::GlobalLoad) &&
               memory.access(v).has_value();
    };
    for (const auto& loop : forest.loops()) {
        if (!loop.preheader || loop.latches.size() != 1) continue;
        const auto entry = *loop.preheader;
        const auto latch = loop.latches.front();
        const auto head = loop.header;
        const auto& test = source.blocks[head.value];
        const auto& step = source.blocks[latch.value];
        if (test.terminator.kind != TerminatorKind::ConditionalBranch ||
            step.terminator.kind != TerminatorKind::Branch || step.predecessors.size() < 2 ||
            step.terminator.successors != std::vector<BlockId>{head}) continue;
        // Only total integer/address arithmetic may intervene between the
        // refresh and the original load. In particular, no handler can run.
        const auto pure_step = [&](ValueId id) {
            const auto& v = source.values[id.value];
            return !v.effect_input && !v.effect_output && !v.rare->patch_sink &&
                (v.kind == ValueKind::Phi || v.kind == ValueKind::ConstantInteger ||
                 v.kind == ValueKind::IndexedAddress ||
                 (v.kind == ValueKind::Cast && v.cast == CastOperation::Reinterpret) ||
                 (v.kind == ValueKind::Binary && v.binary == BinaryOperation::Add &&
                  integer_type(hir_module, v.type))) &&
                !traps_in_place(v, source, hir_module, options.floating_environment);
        };
        if (!std::ranges::all_of(step.values, pure_step)) continue;
        const auto at = std::ranges::find_if_not(test.values, pure_step);
        if (at == test.values.end()) continue;
        const auto& read = source.values[at->value];
        if ((read.kind != ValueKind::PointerLoad && read.kind != ValueKind::GlobalLoad) ||
            !memory.access(read) || read.rare->patch_sink || !integer_type(hir_module, read.type) ||
            !test.terminator.value) continue;
        const auto& condition = source.values[test.terminator.value->value];
        if (std::ranges::find(condition.operands, *at) == condition.operands.end() &&
            test.terminator.value != *at) continue;
        // Only the same address on every pass is reusable. Strip a pointer
        // view that selection erases before comparing defining blocks.
        const auto invariant = [&](ValueId id) {
            return !defs[id.value] || !loop.blocks.contains(defs[id.value]->value);
        };
        bool fixed = true;
        for (auto address : read.operands) {
            while (!invariant(address)) {
                const auto& v = source.values[address.value];
                if (v.kind != ValueKind::Cast || v.cast != CastOperation::Reinterpret ||
                    v.rare->patch_sink || v.operands.size() != 1 ||
                    !pointer_type(hir_module, v.type) ||
                    !pointer_type(hir_module, source.values[v.operands.front().value].type)) break;
                address = v.operands.front();
            }
            fixed &= invariant(address);
        }
        if (!fixed) continue;
        // A join is clean only if every way to reach it from this header
        // is clean. A nested cycle or a path without a read stays unknown.
        std::vector<bool> clean(source.blocks.size());
        for (const auto b : loop_reverse_postorder(source, loop)) {
            const auto& block = source.blocks[b.value];
            clean[b.value] = (b == head || std::ranges::all_of(block.predecessors,
                [&](BlockId p) { return clean[p.value]; })) &&
                std::ranges::all_of(block.values, plain);
        }
        std::vector<BlockId> dirty;
        for (const auto pred : step.predecessors)
            if (!clean[pred.value]) dirty.push_back(pred);
        if (dirty.empty() || dirty.size() == step.predecessors.size()) continue;
        auto trial = source;
        const auto pad = collect_refresh_edges(trial, latch, dirty);
        const auto reload = [&](BlockId b) {
            auto prototype = read;
            for (auto& address : prototype.operands)
                if (!invariant(address))
                    address = *form_address_again(trial, address, b,
                        trial.blocks[b.value].values.size(), invariant);
            return append_effectful_value(trial, b, std::move(prototype));
        };
        const auto first = reload(entry);
        const auto fresh = reload(pad);
        const auto phi = [&](BlockId b) {
            ManagedValue v;
            v.kind = ValueKind::Phi;
            v.id = ValueId{static_cast<std::uint32_t>(trial.values.size())};
            v.type = read.type;
            v.location = read.location;
            v.inline_site = read.inline_site;
            auto& ids = trial.blocks[b.value].values;
            ids.insert(ids.begin(), v.id);
            trial.values.push_back(v);
            return v.id;
        };
        const auto bound = phi(head);
        const auto next = phi(latch);
        trial.values[bound.value].incoming = {{entry, first}, {latch, next}};
        for (const auto pred : trial.blocks[latch.value].predecessors)
            trial.values[next.value].incoming.push_back({pred, pred == pad ? fresh : bound});
        ValueReplacements substitutions;
        substitutions.add(*at, bound);
        substitutions.apply(trial);
        remove_effectful_values(trial, {at->value});
        refresh_debug_bindings(trial);
        return trial;
    }
    // A conditional entry can lead into a read-only cycle without a
    // dedicated preheader. Its predicate read can move before the entry
    // branch only when both the bypass and the first iteration are safe.
    for (const auto& loop : forest.loops()) {
        if (loop.preheader || loop.latches.size() != 1 ||
            source.blocks[loop.header.value].terminator.kind != TerminatorKind::ConditionalBranch) continue;
        const auto& header = source.blocks[loop.header.value];
        std::vector<BlockId> entry;
        for (const auto pred : header.predecessors)
            if (!loop.blocks.contains(pred.value)) entry.push_back(pred);
        if (entry.size() != 1 ||
            source.blocks[entry.front().value].terminator.kind != TerminatorKind::ConditionalBranch) continue;

        if (!std::ranges::all_of(loop.blocks, [&](auto b) {
                return std::ranges::all_of(source.blocks[b].values, plain);
            })) continue;
        for (auto b : loop_reverse_postorder(source, loop)) {
            const auto& block = source.blocks[b.value];
            if (b == loop.header || !dom.dominates(b, loop.latches.front()) ||
                block.terminator.kind != TerminatorKind::ConditionalBranch || !block.terminator.value) continue;
            const auto& test = source.values[block.terminator.value->value];
            for (const auto id : block.values) {
                const auto& read = source.values[id.value];
                if (read.kind != ValueKind::GlobalLoad || !read.operands.empty() ||
                    !integer_type(hir_module, read.type) ||
                    (id != test.id && std::ranges::find(test.operands, id) == test.operands.end())) continue;
                const auto access = memory.access(read);
                if (!access || access->address.base != MemoryAddress::Base::Object ||
                    !faultless_access(source, hir_module, subtarget.target(), *access,
                                      assumed_alignment(source, hir_module, subtarget.target(), read)))
                    continue;
                const auto& object = hir_module.object(hir::ObjectId{access->address.id});
                const auto align = std::max<std::uint64_t>(object.minimum_alignment,
                    hir::layout_alignment(hir_module, object.type, subtarget.target()).value_or(1));
                if (object.is_thread_local || !access->size || align % access->size ||
                    static_cast<std::uint64_t>(access->address.offset) % access->size) continue;
                // Keep entry PHI copies off the backedge. Read after the
                // predecessor's effects, with fresh allocation on both arms.
                auto trial = source;
                insert_edge_block(trial, entry.front(), loop.header);
                const auto fresh = append_effectful_value(trial, entry.front(), read);
                ValueReplacements replacements;
                replacements.add(id, fresh);
                replacements.apply(trial);
                remove_effectful_values(trial, {id.value});
                refresh_debug_bindings(trial);
                return trial;
            }
        }
    }
    return {};
}

} // namespace cross::mir
