// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_loop_rotation.hpp"
#include "common/sample_profile.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_counters.hpp"
#include "middle/mir_loop_bases.hpp"
#include "middle/mir_loop_memory.hpp"
#include "middle/mir_pass.hpp"
#include "middle/mir_peel.hpp"
#include "middle/mir_pressure.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "middle/mir_unroll.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

bool profitable_loop_rotation(const ManagedFunction& function,
                              const ManagedModule& module, const hir::Module& hir_module,
                              const Subtarget& subtarget, const CompilerOptions& options,
                              const NaturalLoop& loop, std::span<const ValueId> guard,
                              unsigned live_outs, unsigned carried_copies) {
    if (options.optimize_for != OptimizationGoal::Speed || guard.empty()) return false;
    const auto latch = loop.latches.front();
    auto join = latch;
    // Passes overlap only in a loop of one block, which has its test behind
    // the body.
    const auto overlaps = subtarget.target().overlaps_passes;
    const bool falls = options.reorder_blocks && !(options.modulo_sched && overlaps && overlaps(subtarget));
    if (falls) {
        // A straight-line body can fall through into its top test. Look
        // through a separate update block for paths that have to rejoin.
        while (function.blocks[join.value].predecessors.size() == 1) {
            const auto previous = function.blocks[join.value].predecessors.front();
            if (previous == loop.header ||
                function.blocks[previous.value].terminator.kind != TerminatorKind::Branch)
                return false;
            join = previous;
        }
    }
    std::vector<sample::BlockCount> counts;
    std::uint64_t entries = 1, trips = static_loop_iterations;
    if (module.sample_profile) {
        if (!sample_record(module, function, hir_module)) return false;
        counts = sample_block_counts(module, function, hir_module, true);
        if (counts.empty()) return false;
        entries = counts[loop.preheader->value].executions;
        trips = counts[latch.value].executions;
        if (!entries || !trips) return false;
    }
    auto saved_visits = trips;
    if (falls) {
        // One unconditional incoming edge can fall through. A predecessor
        // with its own conditional test already transfers control. Credit
        // only unconditional paths besides the most frequent one.
        const auto& incoming = function.blocks[join.value].predecessors;
        if (incoming.size() < 2) return false;
        std::uint64_t hottest = 0;
        saved_visits = 0;
        for (const auto pred : incoming) {
            if (function.blocks[pred.value].terminator.kind != TerminatorKind::Branch) continue;
            const auto weight = counts.empty() ? std::uint64_t{1} : counts[pred.value].executions;
            saved_visits += std::min({weight, hottest, UINT64_MAX - saved_visits});
            hottest = std::max(weight, hottest);
        }
        saved_visits = counts.empty() ? trips * saved_visits / incoming.size()
                                      : std::min(trips, saved_visits);
        if (!saved_visits) return false;
    }
    const auto branch = subtarget.target().cost_model.conditional_branch;
    const auto transfer = branch && subtarget.has_instruction(*branch)
        ? std::max(1U, subtarget.instruction_cost(*branch).issue) : 1U;
    // A recurrence taking another header phi on the backedge can need a
    // parallel copy on every trip. Live-outs can need copies at the guard.
    // The canonical header can maintain a native-width induction view.
    // A bottom test can leave each consumer extending the narrow IV again.
    const auto native_bits = subtarget.integer_register_bits();
    if (options.ivopts && native_bits > hir_module.address_bits) {
        const auto& test = function.values[guard.back().value];
        for (const auto operand : test.operands) {
            if (function.values[operand.value].kind != ValueKind::Phi) continue;
            for (const auto block : loop.blocks) {
                for (const auto id : function.blocks[block].values) {
                    const auto& view = function.values[id.value];
                    if (view.kind == ValueKind::Cast && view.cast == CastOperation::ZeroExtend &&
                        type_bits(hir_module, view.type) == native_bits &&
                        affine_phi_offset(function, view.operands.front(), operand, UINT64_MAX)) {
                        ++carried_copies;
                    }
                }
            }
        }
    }
    if (carried_copies >= transfer) return false;
    std::uint64_t entry_cost = std::uint64_t{transfer} + live_outs;
    for (const auto id : guard) {
        const auto& op = function.values[id.value];
        // Charge an issue slot for a simple scalar operation. Other
        // sequences need a target price before we can duplicate them.
        if (op.kind == ValueKind::Cast) {
            const auto convert = subtarget.target().cost_model.scalar_conversion_instructions;
            if (!convert) return false;
            entry_cost += convert(subtarget, op.cast,
                type_bits(hir_module, function.values[op.operands[0].value].type),
                type_bits(hir_module, op.type));
        } else if (op.kind == ValueKind::Binary) {
            const auto type = function.values[op.operands[0].value].type;
            const auto bits = type_bits(hir_module, type);
            // Address induction can replace the index limit with an end pointer.
            const bool address_test = pointer_type(hir_module, type) && comparison(op.binary);
            if ((!integer_type(hir_module, type) && !address_test) || bits > native_bits)
                return false;
            switch (op.binary) {
            case BinaryOperation::Multiply:
            case BinaryOperation::SignedDivide:
            case BinaryOperation::UnsignedDivide:
            case BinaryOperation::SignedRemainder:
            case BinaryOperation::UnsignedRemainder: {
                const auto multiply = op.binary == BinaryOperation::Multiply;
                const auto cost = subtarget.integer_operation_cost(
                    multiply ? CostedIntegerOperation::Multiply : CostedIntegerOperation::Divide,
                    {bits, op.binary == BinaryOperation::SignedDivide ||
                           op.binary == BinaryOperation::SignedRemainder});
                if (!cost) return false;
                entry_cost += *cost;
                break;
            }
            default: ++entry_cost; break;
            }
        } else {
            return false;
        }
    }
    const auto cost = add(multiply(entries, entry_cost), multiply(trips, carried_copies));
    if (!(cost < multiply(saved_visits, transfer))) return false;

    const RegisterBudget budget(function, hir_module, subtarget, options);
    if (!budget.modeled()) return false;
    const auto pressure = loop_pressure(function, budget, block_liveness(function), loop.blocks);
    const auto capacity = budget.capacity();
    const auto calls = loop_call_abis(function, hir_module, subtarget.target(), loop.blocks);
    const auto preserved = budget.capacity(calls);
    // The copied scalar predicate can overlap the latch's last operation.
    return pressure.peak[0] < capacity[0] && pressure.peak[1] <= capacity[1] &&
           (calls.empty() || (pressure.across[0] < preserved[0] &&
                              pressure.across[1] <= preserved[1]));
}

// Try a first-test copy only when an exit rereads the same storage as a
// load feeding the condition. Memory forwarding proves the precise byte
// address and the absence of an intervening write on every reaching path.
bool copy_loaded_loop_test(ManagedFunction& function, const ManagedModule& module,
                                  const hir::Module& hir_module, const Subtarget& subtarget,
                                  const CompilerOptions& options, const BytePointers& byte_pointers,
                                  const GroupEffects* effects) {
    if (options.optimize_for != OptimizationGoal::Speed || !options.tree_fre ||
        !options.tree_ccp || !options.tree_copy_prop || !function.labels.empty()) return false;
    const DominatorTree dom(function);
    const LoopForest forest(function, dom);
    const auto& target = subtarget.target();
    std::optional<AccessAnalysis> memory;
    for (const auto& loop : forest.loops()) {
        if (!loop.children.empty() || !loop.preheader) continue;
        const auto& header = function.blocks[loop.header.value];
        const auto& term = header.terminator;
        const bool guarded = term.kind == TerminatorKind::ConditionalBranch;
        if (!guarded && (term.kind != TerminatorKind::Branch || term.effect != header.effect)) continue;
        auto test = loop.header;
        if (term.effect == header.effect) {
            test = term.successors.front();
            if (guarded) {
                const bool exit_on_true = !loop.blocks.contains(test.value);
                if (loop.blocks.contains(term.successors.back().value) != exit_on_true) continue;
                if (exit_on_true) test = term.successors.back();
            }
            const auto& next = function.blocks[test.value];
            if (test == loop.header || next.predecessors != std::vector<BlockId>{loop.header} ||
                next.terminator.kind != TerminatorKind::ConditionalBranch ||
                next.terminator.effect == next.effect) continue;
        }
        const auto& loaded = function.blocks[test.value];
        const auto& edges = loaded.terminator.successors;
        if (loop.blocks.contains(edges.front().value) == loop.blocks.contains(edges.back().value)) continue;
        // The reload latency model is for scalar general-register loads.
        if (std::ranges::any_of(loaded.values, [&](ValueId id) {
                const auto& op = function.values[id.value];
                return ordinary_load_kind(op.kind) &&
                       ((!integer_type(hir_module, op.type) && !pointer_type(hir_module, op.type)) ||
                        type_bits(hir_module, op.type) > subtarget.integer_register_bits());
            })) continue;
        std::unordered_set<std::uint32_t> needed{loaded.terminator.value->value};
        std::vector<MemoryAccess> reads;
        for (auto it = loaded.values.rbegin(); it != loaded.values.rend(); ++it) {
            const auto id = *it;
            if (!needed.contains(id.value)) continue;
            const auto& op = function.values[id.value];
            for (const auto operand : op.operands) needed.insert(operand.value);
            if (!ordinary_load_kind(op.kind) || op.is_volatile_access) continue;
            if (!memory) memory.emplace(function, hir_module, target, effects);
            if (const auto access = memory->access(op)) reads.push_back(*access);
        }
        if (reads.empty()) continue;
        auto exit = edges[loop.blocks.contains(edges.front().value) ? 1 : 0];
        std::vector<BlockId> exits;
        bool reread = false;
        while (!loop.blocks.contains(exit.value) && std::ranges::find(exits, exit) == exits.end()) {
            const auto& block = function.blocks[exit.value];
            exits.push_back(exit);
            for (const auto id : block.values) {
                const auto& op = function.values[id.value];
                if (!ordinary_load_kind(op.kind)) continue;
                const auto access = memory->access(op);
                reread |= access && std::ranges::any_of(reads, [&](const MemoryAccess& first) {
                    return first.size == access->size && first.address.base == access->address.base &&
                           first.address.id == access->address.id;
                });
            }
            if (block.terminator.kind != TerminatorKind::Branch) break;
            exit = block.terminator.successors.front();
        }
        if (!reread ||
            (test != loop.header && guarded &&
             !first_test_continues(function, hir_module, dom, *loop.preheader, loop.header,
                                   *term.value, test != term.successors.front())) ||
            !reducible_control_flow(function, dom) ||
            std::ranges::any_of(loop.blocks, [&](unsigned b) {
                return std::ranges::any_of(function.blocks[b].values, [&](ValueId v) {
                    const auto& op = function.values[v.value];
                    return op.kind == ValueKind::Call || op.kind == ValueKind::Atomic ||
                           op.is_volatile_access || op.rare->patch_sink;
                });
            })) continue;
        ManagedFunction trial;
        const auto copy = copy_loop_entry_test(function, hir_module, loop, test, trial);
        if (!copy) continue;
        propagate_trivial_copies(trial, hir_module);
        (void)fold_constants(trial, hir_module, options.floating_environment, subtarget.nan_encoding());
        simplify_integer_operations(trial, hir_module, subtarget, options, false);
        if (options.tree_reassoc) {
            fold_copy_index_offsets(trial, hir_module, *copy);
            (void)split_constant_address_indices(trial, hir_module, options, *copy);
        }
        eliminate_fully_redundant_expressions(trial, hir_module, subtarget, options, byte_pointers);
        const auto delay = [&](const ManagedValue& op) {
            const auto latency = subtarget.integer_reload_latency(type_bits(hir_module, op.type));
            return std::max(1U, latency.value_or(1U)) - 1U;
        };
        std::vector<std::pair<BlockId, std::size_t>> served;
        const auto forwarded = [&](BlockId b, ValueId load, ValueId reaching) {
            const auto& values = trial.blocks[copy->value].values;
            if (std::ranges::find(values, reaching) == values.end() ||
                !ordinary_load_kind(trial.values[reaching.value].kind) ||
                std::ranges::find(exits, b) == exits.end()) return;
            const auto issue = estimated_sequence_instructions(trial, hir_module, subtarget,
                                                               options, std::span(&load, 1));
            served.emplace_back(b, issue + delay(trial.values[load.value]));
        };
        const auto room = call_register_room(trial, hir_module, subtarget, options);
        (void)forward_memory_values(trial, hir_module, subtarget, effects, &room, nullptr, forwarded);
        if (served.empty()) continue;
        if (options.tree_dce) eliminate_dead_values(trial, hir_module, options.floating_environment);
        const auto frequency = block_frequencies(module, function, hir_module, 1U << 20);
        const auto entries = frequency[loop.preheader->value];
        if (!entries) continue;
        const auto branch = target.cost_model.conditional_branch;
        const auto transfer = branch && subtarget.has_instruction(*branch)
            ? std::max(1U, subtarget.instruction_cost(*branch).issue) : 1U;
        const auto issue = [&](const ManagedFunction& f, const ManagedBlock& block) {
            return estimated_sequence_instructions(f, hir_module, subtarget, options, block.values);
        };
        const auto price = [&](const ManagedFunction& f, const ManagedBlock& block) {
            auto cycles = issue(f, block);
            for (const auto id : block.values) {
                const auto& op = f.values[id.value];
                if (ordinary_load_kind(op.kind)) cycles += delay(op);
            }
            return cycles;
        };
        // The first evaluation substitutes for a visit to the original
        // test. Count that visit and the specialized entry once each.
        auto old_cost = price(function, loaded);
        auto new_cost = price(trial, trial.blocks[copy->value]);
        auto growth = issue(trial, trial.blocks[copy->value]) + transfer;
        if (test != loop.header) {
            old_cost += price(function, header) + (guarded ? transfer : 0U);
            const auto& guard = trial.blocks[trial.blocks[copy->value].predecessors.front().value];
            new_cost += price(trial, guard);
            growth += issue(trial, guard);
        }
        // Charge the extra code once per function entry. Frequency also
        // caps the benefit of a shared exit at the loop's entry count.
        auto saved = multiply(UInt128{entries}, UInt128{old_cost});
        for (const auto& [b, read_cost] : served) {
            const auto visits = std::min(entries, frequency[b.value]);
            saved = add(saved, multiply(UInt128{visits}, UInt128{read_cost}));
        }
        const auto cost = add(multiply(UInt128{entries}, UInt128{new_cost}),
                              multiply(UInt128{frequency[function.entry.value]}, UInt128{growth}));
        if (!(cost < saved)) continue;
        function = std::move(trial);
        return true;
    }
    return false;
}

void simplify_rotated_loop(ManagedFunction& function,
                                 const hir::Module& hir_module,
                                 const Subtarget& subtarget,
                                 const CompilerOptions& options, bool size_goal) {
    // Rotation clones the continuation predicate after the
    // ordinary scalar simplification rounds. Re-canonicalize
    // boolean cast/compare chains so machine compare-branch
    // fusion sees the same direct predicate at both tests,
    // and fold a guard that tests constant initial values,
    // which reach it through single-input phis.
    if (options.tree_copy_prop) {
        propagate_trivial_copies(function, hir_module);
    }
    if (options.tree_ccp) {
        (void)fold_constants(function, hir_module,
                             options.floating_environment,
                             subtarget.nan_encoding());
        simplify_integer_operations(function, hir_module, subtarget, options, size_goal);
        (void)fold_constant_branches(function);
        if (options.tree_copy_prop) {
            propagate_trivial_copies(function, hir_module);
        }
    }
}

bool schedule_loop_test_loads(ManagedModule& module, hir::Module& hir_module,
                              const Subtarget& subtarget, const CompilerOptions& options) {
    // The late rotation and forwarding can remove a reload on paths
    // that need no fresh memory value, the same opportunity load PRE sees.
    if (!options.tree_loop_rotate || !options.tree_pre ||
        options.optimize_for != OptimizationGoal::Speed ||
        !options.schedule_insns || !options.register_allocation ||
        subtarget.integer_reload_latency(32).value_or(1) <= 1) {
        return false;
    }

    std::optional<GroupEffects> effects;
    FunctionPassManager pipeline(options);
    pipeline.add(PassId::LoopRotation,
        [&](ManagedFunction& function, FunctionAnalysisManager&) {
            const auto& cpu = function.processor(subtarget);
            if (!rotate_guarded_loops(function, hir_module, false,
                                      options.floating_environment, true)) {
                return PassResult::unchanged();
            }
            // The repeat test now sees the latch's incoming memory by itself.
            if (options.tree_fre) {
                if (options.ipa_modref && !effects)
                    effects = infer_group_effects(module, hir_module,
                                                  subtarget.target(), options);
                const auto room = call_register_room(function, hir_module,
                                                     cpu, options);
                (void)forward_memory_values(function, hir_module, subtarget,
                                            effects ? &*effects : nullptr, &room);
            }
            simplify_rotated_loop(function, hir_module, cpu, options, false);
            if (options.tree_cfg_cleanup) (void)eliminate_forwarding_blocks(function);
            if (options.tree_dce)
                eliminate_dead_values(function, hir_module, options.floating_environment);
            return PassResult::changed_cfg();
        });
    return pipeline.run(module);
}

} // namespace cross::mir
