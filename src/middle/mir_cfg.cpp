// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_cfg.hpp"
#include "common/floating_semantics.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_inline.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross::mir {

std::vector<bool> reachable_blocks(
    const ManagedFunction& function,
    std::optional<BlockId> edge_owner,
    std::optional<BlockId> ignored_successor,
    bool preserve_labels) {
    std::vector<bool> reachable(function.blocks.size());
    std::vector<BlockId> pending{function.entry};
    if (preserve_labels)
        for (const auto& label : function.labels) pending.push_back(label.block);
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (id.value >= reachable.size() || reachable[id.value]) continue;
        reachable[id.value] = true;
        for (const auto successor :
             function.blocks[id.value].terminator.successors) {
            if (edge_owner == id && ignored_successor == successor) continue;
            pending.push_back(successor);
        }
    }
    return reachable;
}

void eliminate_unreachable_blocks(ManagedFunction& function) {
    // Labels are observable addresses even outside ordinary entry flow. A
    // block that no jump can enter keeps only its own address: a trap.
    std::vector<bool> stubs;
    if (!function.labels.empty() && std::ranges::none_of(function.labels, &ManagedLabel::external)) {
        stubs.resize(function.blocks.size());
        const auto entered = reachable_blocks(function);
        for (const auto& label : function.labels) {
            auto& block = function.blocks[label.block.value];
            if (entered[label.block.value] ||
                (block.values.empty() && block.terminator.kind == TerminatorKind::Trap)) continue;
            stubs[label.block.value] = true;
            block.values.clear();
            block.terminator = {TerminatorKind::Trap, block.location, std::nullopt, {}, block.effect};
        }
    }
    const bool emptied = std::ranges::find(stubs, true) != stubs.end();
    if (emptied) {
        std::erase_if(function.debug_bindings, [&](const DebugBinding& binding) {
            return stubs[binding.block.value];
        });
    }
    // Remove the detached blocks too, also after edge rewrites; skipping
    // compaction would leave stale CFG edges.
    const auto reachable = reachable_blocks(function, {}, {}, true);
    if (!emptied && std::all_of(reachable.begin(), reachable.end(),
                                [](bool value) { return value; })) {
        return;
    }
    const auto left = [&](BlockId predecessor) {
        return !reachable[predecessor.value] || (emptied && stubs[predecessor.value]);
    };
    for (auto& block : function.blocks) {
        if (!reachable[block.id.value]) continue;
        std::erase_if(block.predecessors, left);
        auto& entry_effect = function.effects[block.effect.value];
        std::erase_if(entry_effect.incoming,
                      [&](const EffectIncoming& incoming) { return left(incoming.predecessor); });
        for (const auto value_id : block.values) {
            auto& value = function.values[value_id.value];
            if (value.kind != ValueKind::Phi) continue;
            erase_if(value.incoming, [&](const PhiIncoming& incoming) { return left(incoming.predecessor); });
        }
    }

    std::vector<std::optional<BlockId>> remap(function.blocks.size());
    std::vector<ManagedBlock> blocks;
    blocks.reserve(function.blocks.size());
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        if (!reachable[index]) continue;
        const BlockId replacement{
            static_cast<std::uint32_t>(blocks.size())};
        remap[index] = replacement;
        auto block = std::move(function.blocks[index]);
        block.id = replacement;
        blocks.push_back(std::move(block));
    }
    const auto map = [&](BlockId id) { return *remap[id.value]; };
    function.entry = map(function.entry);
    for (auto& block : blocks) {
        for (auto& predecessor : block.predecessors) {
            predecessor = map(predecessor);
        }
        for (auto& successor : block.terminator.successors) {
            successor = map(successor);
        }
        auto& entry_effect = function.effects[block.effect.value];
        for (auto& incoming : entry_effect.incoming) {
            incoming.predecessor = map(incoming.predecessor);
        }
        for (const auto value_id : block.values) {
            auto& value = function.values[value_id.value];
            if (value.kind != ValueKind::Phi) continue;
            for (auto& incoming : value.incoming) {
                incoming.predecessor = map(incoming.predecessor);
            }
        }
    }
    for (auto& label : function.labels) label.block = map(label.block);
    function.blocks = std::move(blocks);
    remap_debug_blocks(function, remap);
    compact_effects(function);
    compact_managed_values(function);
}

// Expose the original FP predicate to branch selection. Inverting the
// comparison itself would change its unordered outcome. Only expose an
// adjacent compare, so fusing it cannot move an exception past another op.
bool expose_floating_branch_conditions(ManagedFunction& function,
                                       const hir::Module& module,
                                       FunctionAnalysisManager& analyses) {
    // Finish querying the original uses before removing any negations.
    std::vector<BlockId> matches;
    for (const auto& block : function.blocks) {
        const auto& branch = block.terminator;
        if (branch.kind != TerminatorKind::ConditionalBranch ||
            block.values.size() < 2 || block.values.back() != branch.value) continue;
        const auto& test = function.values[block.values.back().value];
        if (test.kind != ValueKind::Unary || test.unary != UnaryOperation::IsZero) continue;
        const auto condition = test.operands.front();
        if (condition != block.values[block.values.size() - 2]) continue;
        const auto& compare = function.values[condition.value];
        if (compare.kind != ValueKind::Binary || !comparison(compare.binary) ||
            !floating_type(module, function.values[compare.operands.front().value].type)) continue;
        const auto& uses = analyses.uses();
        if (uses.uses(test.id).size() != 1 || uses.uses(condition).size() != 1) continue;
        matches.push_back(block.id);
    }
    if (matches.empty()) return false;
    for (const auto id : matches) {
        auto& block = function.blocks[id.value];
        auto& branch = block.terminator;
        block.values.pop_back();
        branch.value = block.values.back();
        std::swap(branch.successors[0], branch.successors[1]);
    }
    compact_managed_values(function);
    return true;
}

// BLOCK always takes one of its two successors. Blocks may become unreachable.
void keep_successor(ManagedFunction& function, ManagedBlock& block, bool second) {
    auto& terminator = block.terminator;
    const auto selected = terminator.successors[second];
    auto& discarded = function.blocks[terminator.successors[!second].value];
    terminator.kind = TerminatorKind::Branch;
    terminator.value.reset();
    terminator.successors = {selected};
    const auto leaves = [&](const auto& incoming) { return incoming.predecessor == block.id; };
    std::erase(discarded.predecessors, block.id);
    std::erase_if(function.effects[discarded.effect.value].incoming, leaves);
    for (const auto id : discarded.values)
        if (auto& value = function.values[id.value]; value.kind == ValueKind::Phi)
            erase_if(value.incoming, leaves);
}

bool fold_constant_branches(ManagedFunction& function) {
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& terminator = block.terminator;
        if (terminator.kind != TerminatorKind::ConditionalBranch ||
            !terminator.value || terminator.successors.size() != 2) {
            continue;
        }
        const auto& condition = function.values[terminator.value->value];
        if (condition.kind != ValueKind::ConstantInteger) continue;

        const bool truth = condition.integer != 0 ||
                           condition.integer_high != 0;
        if (!function.labels.empty()) {
            const auto discarded = terminator.successors[truth ? 1U : 0U];
            const auto prospective = reachable_blocks(function, block.id, discarded);
            if (std::ranges::any_of(function.labels, [&](const ManagedLabel& label) {
                    return !prospective[label.block.value];
                })) continue;
        }
        keep_successor(function, block, !truth);
        changed = true;
    }
    if (changed) eliminate_unreachable_blocks(function);
    return changed;
}

// A branch on the truth of a phi of a block that does nothing else runs in
// the blocks that pass the phi its values: one that passes a constant
// branches straight to the successor the constant decides, and one that
// passes a condition, a `bool` that conversions keeping its value may widen
// (kept_integer), and ends in a jump to the block branches on the condition.
// The branch tests the phi, its negation (IsZero), or its comparison with
// zero, through such conversions. The block's other operations must die
// with it: constants, which move to the entry block, and integer operations
// that only the block reads; its phis may still feed the successors' phis,
// which then take each predecessor's value.
std::optional<ValueId> phi_value_from(const ManagedValue& phi,
                                      BlockId predecessor) {
    const auto found = std::find_if(
        phi.incoming.begin(), phi.incoming.end(),
        [&](const PhiIncoming& incoming) {
            return incoming.predecessor == predecessor;
        });
    if (found == phi.incoming.end()) return std::nullopt;
    return found->value;
}

namespace {

// A branch whose two ends meet again without doing anything, before a block
// whose phis do not tell them apart, goes, and with it the condition. That
// can leave nothing behind another branch, as in the unused `a || b`.
bool fold_idle_branches(ManagedFunction& function, const hir::Module& module,
                        const floating::Environment& environment) {
    std::vector<bool> labeled(function.blocks.size());
    for (const auto& label : function.labels) labeled[label.block.value] = true;
    bool changed = false;
    for (bool again = true; again;) {
        again = false;
        for (auto& block : function.blocks) {
            const auto ends = block.terminator.successors;
            if (block.terminator.kind != TerminatorKind::ConditionalBranch || ends[0] == ends[1]) continue;
            // The blocks that only jump on, and where they lead.
            std::array<std::vector<BlockId>, 2> passed;
            std::array<BlockId, 2> to{ends[0], ends[1]};
            for (unsigned side = 0; side < 2; ++side) {
                for (;;) {
                    const auto& next = function.blocks[to[side].value];
                    if (passed[side].size() == 8 || !next.values.empty() || !next.probes.empty() ||
                        labeled[next.id.value] || next.terminator.kind != TerminatorKind::Branch) break;
                    passed[side].push_back(next.id);
                    to[side] = next.terminator.successors.front();
                }
            }
            if (to[0] != to[1] || to[0] == block.id) continue;
            const auto from = [&](unsigned side) { return passed[side].empty() ? block.id : passed[side].back(); };
            if (from(0) != from(1) && std::ranges::any_of(function.blocks[to[0].value].values, [&](ValueId id) {
                    const auto& phi = function.values[id.value];
                    return phi.kind == ValueKind::Phi && phi_value_from(phi, from(0)) != phi_value_from(phi, from(1));
                })) continue;
            if (!function.debug_bindings.empty())
                for (const auto& blocks : passed)
                    for (const auto id : blocks) forward_debug_bindings(function, id, to[0], true);
            keep_successor(function, block, ends[1] == to[0]);
            again = changed = true;
        }
        if (!again) break;
        eliminate_unreachable_blocks(function);
        eliminate_dead_values(function, module, environment);
        labeled.assign(function.blocks.size(), false);
        for (const auto& label : function.labels) labeled[label.block.value] = true;
    }
    return changed;
}

// Whether a loop leaves by CONDITION after finitely many trips: a counter
// that steps by one meets any limit that the loop does not change, and one
// whose overflow is undefined passes it.
bool counts_to_exit(const ManagedFunction& function, const hir::Module& module, bool wraps,
                    const NaturalLoop& loop, const UseLists& uses, ValueId condition, bool exits_on_true) {
    using B = BinaryOperation;
    const auto* test = &function.values[condition.value];
    for (; test->kind == ValueKind::Unary && test->unary == UnaryOperation::IsZero; exits_on_true = !exits_on_true)
        test = &function.values[test->operands.front().value];
    if (test->kind != ValueKind::Binary || !is_comparison(test->binary)) return false;
    const auto constant = [&](ValueId id) -> std::optional<std::int64_t> {
        const auto& value = function.values[id.value];
        const auto bits = type_bits(module, value.type);
        if (value.kind != ValueKind::ConstantInteger || !bits || bits > 64) return std::nullopt;
        return static_cast<std::int64_t>(value.integer << (64U - bits)) >> (64U - bits);
    };
    // The value that ID is a constant amount away from, and the amount.
    const auto offset = [&](ValueId id) -> std::pair<ValueId, std::int64_t> {
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::IndexedAddress && value.operands.size() == 2) {
            if (const auto amount = constant(value.operands[1])) return {value.operands[0], *amount};
        } else if (value.kind == ValueKind::Binary && (value.binary == B::Add || value.binary == B::Subtract)) {
            if (const auto amount = constant(value.operands[1]))
                return {value.operands[0], value.binary == B::Add ? *amount : -*amount};
            if (const auto amount = constant(value.operands[0]); amount && value.binary == B::Add)
                return {value.operands[1], *amount};
        }
        return {id, 0};
    };
    for (const auto side : {0U, 1U}) {
        const auto limit = test->operands[1U - side];
        const auto defined = uses.definition_block(limit);
        if (!constant(limit) && (!defined || loop.blocks.contains(defined->value))) continue;
        auto counter = test->operands[side];
        if (function.values[counter.value].kind != ValueKind::Phi) counter = offset(counter).first;
        const auto& phi = function.values[counter.value];
        if (phi.kind != ValueKind::Phi || uses.definition_block(counter) != loop.header) continue;
        const bool pointer = module.type(phi.type).kind == hir::Type::Kind::Pointer;
        const auto bits = type_bits(module, phi.type);
        if (!pointer && (!integer_type(module, phi.type) || !bits || bits > 64)) continue;
        std::optional<std::int64_t> step;
        const bool steady = std::ranges::all_of(phi.incoming, [&](const PhiIncoming& edge) {
            if (!loop.blocks.contains(edge.predecessor.value)) return true;
            const auto [base, amount] = offset(edge.value);
            return base == counter && amount && step.value_or(amount) == amount && (step = amount);
        });
        if (!steady || !step) continue;
        const bool undefined = pointer || (signed_type(module, phi.type) && !wraps);
        auto goes = side ? swapped_comparison(test->binary) : test->binary;
        if (exits_on_true) goes = negated_comparison(goes);
        if (goes == B::Equal) return true;
        if (goes == B::NotEqual) return undefined || *step % 2 != 0;
        const bool up = goes == B::SignedLess || goes == B::SignedLessEqual ||
                        goes == B::UnsignedLess || goes == B::UnsignedLessEqual;
        const bool sign = goes >= B::SignedLess && goes <= B::SignedGreaterEqual;
        if (up != (*step > 0)) continue;
        if (undefined && sign != pointer) return true;
        if (*step != 1 && *step != -1) continue;
        if (goes == B::SignedLess || goes == B::SignedGreater || goes == B::UnsignedLess || goes == B::UnsignedGreater)
            return true;
        // Every value satisfies a comparison that includes the last one.
        const auto last = constant(limit);
        const auto top = sign ? std::numeric_limits<std::int64_t>::max() >> (64U - bits) : -1;
        const auto bottom = sign ? std::numeric_limits<std::int64_t>::min() >> (64U - bits) : 0;
        if (last && *last != (up ? top : bottom)) return true;
    }
    return false;
}

// A loop without an effect whose results nothing reads goes, once it is
// certain to end. What is left of its code runs once and is dead.
bool remove_idle_loops(ManagedFunction& function, const hir::Module& module, const CompilerOptions& options) {
    bool changed = false;
    for (;;) {
        std::vector<bool> idle(function.blocks.size(), true);
        for (const auto& label : function.labels) idle[label.block.value] = false;
        for (const auto& block : function.blocks) {
            const auto kind = block.terminator.kind;
            idle[block.id.value] = idle[block.id.value] && block.probes.empty() &&
                (kind == TerminatorKind::Branch || kind == TerminatorKind::ConditionalBranch) &&
                std::ranges::all_of(block.values, [&](ValueId id) {
                    const auto& value = function.values[id.value];
                    return (!is_effectful_value(value) || (load_kind(value.kind) && !value.is_volatile_access) ||
                            value.kind == ValueKind::LifetimeStart || value.kind == ValueKind::LifetimeEnd) &&
                        value.kind != ValueKind::PatchValue && value.kind != ValueKind::Call &&
                        !traps_in_place(value, function, module, options.floating_environment);
                });
        }
        // Most functions have no loop of such blocks.
        std::vector<unsigned> left(function.blocks.size());
        std::vector<BlockId> pending;
        for (const auto& block : function.blocks) {
            if (!idle[block.id.value]) continue;
            left[block.id.value] = static_cast<unsigned>(std::ranges::count_if(
                block.predecessors, [&](BlockId from) { return idle[from.value]; }));
            if (!left[block.id.value]) pending.push_back(block.id);
        }
        while (!pending.empty()) {
            const auto from = pending.back();
            pending.pop_back();
            idle[from.value] = false;
            for (const auto to : function.blocks[from.value].terminator.successors)
                if (idle[to.value] && !--left[to.value]) pending.push_back(to);
        }
        if (std::ranges::find(idle, true) == idle.end()) break;
        const DominatorTree dominators(function);
        const LoopForest forest(function, dominators);
        const UseLists uses(function);
        const auto found = std::ranges::find_if(forest.loops(), [&](const NaturalLoop& loop) {
            std::optional<std::pair<BlockId, bool>> exit;
            for (const auto id : loop.blocks) {
                const auto& block = function.blocks[id];
                if (!idle[id] || !dominators.dominates(loop.header, block.id)) return false;
                const auto& next = block.terminator.successors;
                for (std::size_t side = 0; side < next.size(); ++side) {
                    if (loop.blocks.contains(next[side].value)) continue;
                    if (std::exchange(exit, std::pair{block.id, side != 0})) return false;
                }
                // A join reads its operands at the end of the blocks before it.
                for (const auto value : block.values)
                    for (const auto& use : uses.uses(value))
                        if (!loop.blocks.contains((use.user ? *uses.definition_block(*use.user) : use.block).value))
                            return false;
            }
            // What is inside goes first, or keeps this one too.
            if (!exit || !loop.children.empty() ||
                !std::ranges::all_of(loop.latches, [&](BlockId latch) { return dominators.dominates(exit->first, latch); }) ||
                !counts_to_exit(function, module, options.wrapv, loop, uses,
                                *function.blocks[exit->first.value].terminator.value, !exit->second)) return false;
            discard_debug_values(function, [&](ValueId id) {
                const auto at = uses.definition_block(id);
                return at && loop.blocks.contains(at->value);
            });
            forget_loop_assignments(function, loop, exit->first);
            keep_successor(function, function.blocks[exit->first.value], exit->second);
            return true;
        });
        if (found == forest.loops().end()) break;
        eliminate_unreachable_blocks(function);
        changed = true;
    }
    if (changed) eliminate_dead_values(function, module, options.floating_environment);
    return changed;
}

} // namespace

bool remove_idle_code(ManagedFunction& function, const hir::Module& module, const CompilerOptions& options) {
    const bool loops = remove_idle_loops(function, module, options);
    return fold_idle_branches(function, module, options.floating_environment) || loops;
}

namespace {

// Keep the store after all earlier effects. Both continuations store their
// own constant, so the predecessor's compare can feed a branch directly.
void specialize_boolean_store(ManagedFunction& function, BlockId join, ValueId store,
                              BlockId truth, BlockId falsity) {
    const auto prototype = function.values[store.value];
    const auto type = function.values[prototype.operands.back().value].type;
    for (const auto successor : {truth, falsity}) {
        const auto edge = insert_edge_block(function, join, successor);
        ManagedValue constant;
        constant.id = {static_cast<std::uint32_t>(function.values.size())};
        constant.location = prototype.location;
        constant.inline_site = prototype.inline_site;
        constant.type = type;
        make_integer_constant(constant, UInt128{successor == truth ? 1U : 0U});
        auto copy = prototype;
        copy.operands.back() = constant.id;
        function.blocks[edge.value].values.push_back(constant.id);
        function.values.push_back(std::move(constant));
        append_effectful_value(function, edge, std::move(copy));
    }
    remove_effectful_values(function, {store.value});
}

} // namespace

bool thread_boolean_phi_branch_once(ManagedFunction& function, const ManagedModule& module,
                                    const hir::Module& hir_module, const Subtarget& subtarget,
                                    const CompilerOptions& options, bool move_phis) {
    std::optional<UseLists> uses;
    std::optional<DominatorTree> dominators;
    const auto boolean = [&](hir::TypeId type) {
        return hir_module.type(type).kind == hir::Type::Kind::Builtin &&
               hir_module.type(type).builtin == BuiltinType::Bool;
    };
    const auto integer_operation = [&](const ManagedValue& value) {
        if (is_effectful_value(value) ||
            (value.kind != ValueKind::Cast && value.kind != ValueKind::Unary &&
             value.kind != ValueKind::Binary && value.kind != ValueKind::Select)) {
            return false;
        }
        const auto scalar = [&](hir::TypeId type) {
            return integer_type(hir_module, type) || pointer_type(hir_module, type);
        };
        return scalar(value.type) &&
               std::all_of(value.operands.begin(), value.operands.end(), [&](ValueId operand) {
                   return scalar(function.values[operand.value].type);
               });
    };
    for (const auto& merge : function.blocks) {
        const auto& terminator = merge.terminator;
        const auto in_merge = [&](ValueId id) {
            return std::find(merge.values.begin(), merge.values.end(), id) !=
                   merge.values.end();
        };
        if (terminator.kind != TerminatorKind::ConditionalBranch ||
            !terminator.value || terminator.successors.size() != 2 ||
            terminator.successors[0] == terminator.successors[1] ||
            std::find(terminator.successors.begin(), terminator.successors.end(),
                      merge.id) != terminator.successors.end() ||
            merge.predecessors.size() < 2 ||
            std::find(merge.predecessors.begin(), merge.predecessors.end(),
                      merge.id) != merge.predecessors.end() ||
            std::any_of(function.labels.begin(), function.labels.end(),
                        [&](const ManagedLabel& label) {
                            return label.block == merge.id;
                        })) {
            continue;
        }
        auto tested = *terminator.value;
        bool negated = false;
        while (in_merge(tested)) {
            const auto& test = function.values[tested.value];
            if (test.kind == ValueKind::Unary && test.unary == UnaryOperation::IsZero &&
                test.operands.size() == 1) {
                negated = !negated;
                tested = test.operands[0];
            } else if (test.kind == ValueKind::Binary && test.operands.size() == 2 &&
                       (test.binary == BinaryOperation::Equal ||
                        test.binary == BinaryOperation::NotEqual) &&
                       constant_integer(function.values[test.operands[1].value], {})) {
                negated = negated != (test.binary == BinaryOperation::Equal);
                tested = test.operands[0];
            } else if (const auto source = kept_integer(function, hir_module, tested)) {
                tested = *source;
            } else {
                break;
            }
        }
        const auto condition_id = tested;
        const auto& condition = function.values[condition_id.value];
        if (condition.kind != ValueKind::Phi || !in_merge(condition_id) ||
            condition.incoming.size() != merge.predecessors.size()) {
            continue;
        }
        const auto truth = terminator.successors[negated ? 1U : 0U];
        const auto falsity = terminator.successors[negated ? 0U : 1U];
        struct Plan {
            BlockId predecessor;
            ValueId condition;
            std::optional<bool> constant;
            ValueId passed;
        };
        std::vector<Plan> plans;
        bool valid = true;
        for (const auto predecessor_id : merge.predecessors) {
            const auto incoming = std::find_if(
                condition.incoming.begin(), condition.incoming.end(),
                [&](const PhiIncoming& value) {
                    return value.predecessor == predecessor_id;
                });
            const auto& predecessor = function.blocks[predecessor_id.value];
            const auto& successors = predecessor.terminator.successors;
            if (incoming == condition.incoming.end() ||
                std::count(successors.begin(), successors.end(), merge.id) != 1) {
                valid = false;
                break;
            }
            auto passed = incoming->value;
            while (const auto source = kept_integer(function, hir_module, passed)) {
                passed = *source;
            }
            const auto& value = function.values[passed.value];
            std::optional<bool> constant;
            if (value.kind == ValueKind::ConstantInteger) {
                constant = value.integer != 0 || value.integer_high != 0;
                // An edge that already reaches the target joins this one,
                // which phis there could not tell apart.
                const auto target = *constant ? truth : falsity;
                const auto& target_values = function.blocks[target.value].values;
                if (std::find(successors.begin(), successors.end(), target) !=
                        successors.end() &&
                    std::any_of(target_values.begin(), target_values.end(), [&](ValueId id) {
                        return function.values[id.value].kind == ValueKind::Phi;
                    })) {
                    valid = false;
                    break;
                }
            } else if (!boolean(value.type) ||
                       predecessor.terminator.kind != TerminatorKind::Branch ||
                       successors.size() != 1) {
                valid = false;
                break;
            }
            plans.push_back({predecessor_id, passed, constant, incoming->value});
        }
        if (!valid) continue;
        // A successor phi can read the merged value on its incoming edge.
        // After dead code elimination, also move a companion phi to a
        // successor if all its uses are confined to that path.
        if (!uses) uses.emplace(function);
        std::vector<std::pair<ValueId, BlockId>> moved;
        std::optional<ValueId> store;
        for (const auto id : merge.values) {
            const auto& value = function.values[id.value];
            if (value.kind == ValueKind::ConstantInteger ||
                value.kind == ValueKind::ConstantFloating) {
                continue;
            }
            if ((value.kind == ValueKind::Store || value.kind == ValueKind::GlobalStore ||
                 value.kind == ValueKind::PointerStore) && !store &&
                value.effect_input == merge.effect && value.effect_output == terminator.effect &&
                boolean(condition.type) && !value.is_volatile_access && !value.rare->patch_sink &&
                (value.kind != ValueKind::PointerStore || !in_merge(value.operands.front()))) {
                auto stored = value.operands.back();
                while (const auto source = kept_integer(function, hir_module, stored)) stored = *source;
                if (stored == condition_id) {
                    store = id;
                    continue;
                }
            }
            const bool phi = value.kind == ValueKind::Phi;
            if (move_phis && phi && id != condition_id && !uses->uses(id).empty() &&
                std::ranges::none_of(uses->uses(id), [&](const ValueUse& use) {
                    return use.block == merge.id;
                })) {
                if (!dominators) dominators.emplace(function);
                const auto target = std::ranges::find_if(terminator.successors, [&](BlockId next) {
                    const auto& block = function.blocks[next.value];
                    return block.predecessors.size() == 1 && !dominators->root(next) &&
                           std::ranges::all_of(uses->uses(id), [&](const ValueUse& use) {
                               return dominators->dominates(next, use.block);
                           });
                });
                if (target != terminator.successors.end()) {
                    moved.emplace_back(id, *target);
                    continue;
                }
            }
            if ((!phi && !integer_operation(value)) ||
                std::any_of(uses->uses(id).begin(), uses->uses(id).end(),
                            [&](const ValueUse& use) {
                                return use.block != merge.id ||
                                       use.kind == UseKind::CallArgument ||
                                       (use.kind == UseKind::PhiIncoming && !phi);
                            })) {
                valid = false;
                break;
            }
        }
        if (!valid) continue;
        if (move_phis && (moved.empty() || store ||
            std::ranges::any_of(plans, [&](const Plan& plan) {
                return dominators->dominates(merge.id, plan.predecessor);
            }))) continue;

        if (store) {
            const DominatorTree dom(function);
            if (!reducible_control_flow(function, dom)) continue;
            const LoopForest loops(function, dom);
            if (std::ranges::any_of(loops.loops(), [&](const auto& loop) {
                    return loop.header == merge.id || loop.header == truth || loop.header == falsity;
                })) continue;
            const auto dynamic = std::ranges::count_if(plans, [](const Plan& p) { return !p.constant; });
            const auto copied = estimated_instructions(function, hir_module, subtarget, options, {},
                                                        std::span(&*store, 1));
            const auto bits = type_bits(hir_module, function.values[
                function.values[store->value].operands.back().value].type);
            const auto literals = subtarget.integer_constant_materialization_cost({bits, 1, 0, false}) +
                                  subtarget.integer_constant_materialization_cost({bits, 0, 0, false});
            const auto growth = copied + literals + static_cast<std::size_t>(std::max<std::ptrdiff_t>(0, dynamic - 1));
            if (growth > options.thread_jumps_limit) continue;
            const auto frequency = block_frequencies(module, function, hir_module, 1U << 20);
            if (!profitable_thread_growth(growth, frequency[merge.id.value], frequency[function.entry.value],
                                          subtarget, options)) continue;
            specialize_boolean_store(function, merge.id, *store, truth, falsity);
            return true;
        }

        // Constants materialized in the merge may feed phis or operations in
        // either successor.  Redirecting every incoming edge makes the merge
        // unreachable, so keep those definitions in the entry block where
        // they dominate every replacement edge.  The branch condition phi
        // itself remains in the merge and dies with it.
        auto& mutable_merge = function.blocks[merge.id.value];
        std::vector<ValueId> hoisted_constants;
        for (const auto id : mutable_merge.values) {
            if (id == condition_id) continue;
            const auto kind = function.values[id.value].kind;
            if (kind == ValueKind::ConstantInteger ||
                kind == ValueKind::ConstantFloating) {
                hoisted_constants.push_back(id);
            }
        }
        if (!hoisted_constants.empty()) {
            auto& entry_values =
                function.blocks[function.entry.value].values;
            entry_values.insert(entry_values.end(),
                                hoisted_constants.begin(),
                                hoisted_constants.end());
            std::erase_if(mutable_merge.values, [&](ValueId id) {
                return std::find(hoisted_constants.begin(),
                                 hoisted_constants.end(), id) !=
                       hoisted_constants.end();
            });
        }

        std::unordered_map<std::uint32_t, std::vector<BlockId>> routed;
        for (const auto& plan : plans) {
            auto& predecessor = function.blocks[plan.predecessor.value];
            // The bypassed assignments take effect on this edge. With a
            // second successor their values need not hold on both paths.
            copy_debug_bindings(function, merge.id, predecessor, predecessor.values.size(),
                [&](ValueId id) -> std::optional<ValueId> {
                    if (predecessor.terminator.successors.size() != 1) return {};
                    if (!in_merge(id)) return id;
                    return phi_value_from(function.values[id.value], plan.predecessor);
                });
            if (plan.constant) {
                const auto target = *plan.constant ? truth : falsity;
                std::replace(predecessor.terminator.successors.begin(),
                             predecessor.terminator.successors.end(),
                             merge.id, target);
                if (predecessor.terminator.kind ==
                        TerminatorKind::ConditionalBranch &&
                    predecessor.terminator.successors.size() == 2 &&
                    predecessor.terminator.successors[0] ==
                        predecessor.terminator.successors[1]) {
                    predecessor.terminator.kind = TerminatorKind::Branch;
                    predecessor.terminator.value.reset();
                    predecessor.terminator.successors.resize(1);
                }
                routed[target.value].push_back(plan.predecessor);
            } else {
                // A branch reads a plain `bool`, a phi can keep a qualified one.
                auto passed = plan.condition;
                if (const auto plain = *hir_module.builtin(BuiltinType::Bool);
                    function.values[passed.value].type != plain) {
                    auto view = make_cast(function, hir_module, plain, CastOperation::Reinterpret, passed);
                    view.id = passed = {static_cast<std::uint32_t>(function.values.size())};
                    view.location = predecessor.terminator.location;
                    predecessor.values.push_back(passed);
                    function.values.push_back(std::move(view));
                }
                predecessor.terminator.kind =
                    TerminatorKind::ConditionalBranch;
                predecessor.terminator.value = passed;
                predecessor.terminator.successors = {truth, falsity};
                routed[truth.value].push_back(plan.predecessor);
                routed[falsity.value].push_back(plan.predecessor);
            }
        }

        // A constant that only the phi read goes with it, unless the
        // successors' phis take the phi's values, so that a predecessor
        // left with a jump forwards.
        const auto& phi_uses = uses->uses(condition_id);
        const bool passed_on =
            std::any_of(phi_uses.begin(), phi_uses.end(), [](const ValueUse& use) {
                return use.kind == UseKind::PhiIncoming;
            });
        for (const auto& plan : plans) {
            if (!passed_on && plan.constant && uses->uses(plan.passed).size() == 1 &&
                uses->definition_block(plan.passed) == plan.predecessor &&
                function.values[plan.passed.value].kind == ValueKind::ConstantInteger) {
                std::erase(function.blocks[plan.predecessor.value].values, plan.passed);
            }
        }

        for (const auto target_id : {truth, falsity}) {
            auto& target = function.blocks[target_id.value];
            auto predecessors = routed[target_id.value];
            std::sort(predecessors.begin(), predecessors.end(),
                      [](BlockId left, BlockId right) {
                          return left.value < right.value;
                      });
            predecessors.erase(
                std::unique(predecessors.begin(), predecessors.end()),
                predecessors.end());
            std::erase(target.predecessors, merge.id);
            for (const auto predecessor : predecessors) {
                if (std::find(target.predecessors.begin(),
                              target.predecessors.end(), predecessor) ==
                    target.predecessors.end()) {
                    target.predecessors.push_back(predecessor);
                }
            }
            auto& effect = function.effects[target.effect.value];
            std::erase_if(effect.incoming,
                          [&](const EffectIncoming& incoming) {
                              return incoming.predecessor == merge.id;
                          });
            for (const auto predecessor : predecessors) {
                if (std::none_of(effect.incoming.begin(), effect.incoming.end(),
                                 [&](const EffectIncoming& incoming) {
                                     return incoming.predecessor == predecessor;
                                 })) {
                    effect.incoming.push_back(
                        {predecessor,
                         function.blocks[predecessor.value].terminator.effect});
                }
            }
            for (const auto id : target.values) {
                auto& value = function.values[id.value];
                if (value.kind != ValueKind::Phi) continue;
                const auto incoming = std::find_if(
                    value.incoming.begin(), value.incoming.end(),
                    [&](const PhiIncoming& edge) {
                        return edge.predecessor == merge.id;
                    });
                if (incoming == value.incoming.end()) continue;
                const auto merged_value = incoming->value;
                value.incoming.erase(incoming);
                for (const auto predecessor : predecessors) {
                    auto edge_value = merged_value;
                    const auto& merged =
                        function.values[merged_value.value];
                    if (merged.kind == ValueKind::Phi && in_merge(merged_value)) {
                        const auto source = std::find_if(
                            merged.incoming.begin(), merged.incoming.end(),
                            [&](const PhiIncoming& edge) {
                                return edge.predecessor == predecessor;
                            });
                        if (source != merged.incoming.end()) {
                            edge_value = source->value;
                        }
                    }
                    value.incoming.push_back(
                        {predecessor, edge_value});
                }
            }
        }
        // The target previously had just the merge as predecessor. Keep
        // precisely the old inputs whose edges now go there directly.
        for (const auto& [id, target] : moved) {
            auto& block = function.blocks[target.value];
            auto& phi = function.values[id.value];
            erase_if(phi.incoming, [&](const PhiIncoming& edge) {
                return std::ranges::find(block.predecessors, edge.predecessor) == block.predecessors.end();
            });
            std::erase(mutable_merge.values, id);
            block.values.insert(block.values.begin(), id);
        }
        eliminate_unreachable_blocks(function);
        return true;
    }
    return false;
}

bool thread_boolean_phi_branches(ManagedFunction& function, const ManagedModule& module,
                                 const hir::Module& hir_module, const Subtarget& subtarget,
                                 const CompilerOptions& options) {
    bool changed = false;
    while (thread_boolean_phi_branch_once(function, module, hir_module, subtarget, options))
        changed = true;
    return changed;
}

void prune_unreachable_blocks(ManagedFunction& function) {
    eliminate_unreachable_blocks(function);
}

} // namespace cross::mir
