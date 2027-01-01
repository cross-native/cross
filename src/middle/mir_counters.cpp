// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_counters.hpp"
#include "common/floating_semantics.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_invariant.hpp"
#include "middle/mir_loop_builder.hpp"
#include "middle/mir_mul_div.hpp"
#include "middle/mir_pass.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

bool select_unit_induction_exits(
    ManagedFunction& function, const hir::Module& hir_module,
    std::span<const CanonicalLoop> loops) {
    const auto definition_blocks = value_definition_blocks(function);
    bool changed = false;
    for (const auto& loop : loops) {
        if (loop.header.value >= function.blocks.size()) continue;
        auto& header = function.blocks[loop.header.value];
        if (!header.terminator.value ||
            header.terminator.value->value >= function.values.size()) {
            continue;
        }
        // Only the loop's exit test: the induction never passes a bound
        // that the loop leaves at, but it passes one that a test inside the
        // loop only branches on, as a rotated loop's header may.
        if (header.terminator.kind != TerminatorKind::ConditionalBranch ||
            header.terminator.successors.size() != 2 ||
            !loop.blocks.contains(header.terminator.successors[0].value) ||
            loop.blocks.contains(header.terminator.successors[1].value)) {
            continue;
        }
        const auto condition_id = *header.terminator.value;
        const auto& condition = function.values[condition_id.value];
        if (condition.kind != ValueKind::Binary ||
            condition.binary != BinaryOperation::UnsignedLess ||
            condition.operands.size() != 2) {
            continue;
        }
        const auto induction_id = condition.operands[0];
        const auto bound_id = condition.operands[1];
        if (induction_id.value >= function.values.size() ||
            bound_id.value >= definition_blocks.size() ||
            (definition_blocks[bound_id.value] &&
             loop.blocks.contains(
                 definition_blocks[bound_id.value]->value) &&
             function.values[bound_id.value].kind !=
                 ValueKind::ConstantInteger)) {
            continue;
        }
        const auto& induction = function.values[induction_id.value];
        if (induction.kind != ValueKind::Phi ||
            !unsigned_integer_type(hir_module, induction.type) ||
            induction.incoming.size() != 2) {
            continue;
        }
        const auto initial = phi_value_from(induction, loop.preheader);
        const auto carried = std::find_if(
            induction.incoming.begin(), induction.incoming.end(),
            [&](const PhiIncoming& incoming) {
                return incoming.predecessor != loop.preheader &&
                    loop.blocks.contains(incoming.predecessor.value);
            });
        if (!initial || carried == induction.incoming.end() ||
            initial->value >= function.values.size() ||
            carried->value.value >= function.values.size()) {
            continue;
        }
        const auto& zero = function.values[initial->value];
        const auto& update = function.values[carried->value.value];
        if (zero.kind != ValueKind::ConstantInteger || zero.integer != 0 ||
            zero.integer_high != 0 || update.kind != ValueKind::Binary ||
            update.binary != BinaryOperation::Add ||
            update.operands.size() != 2) {
            continue;
        }
        std::optional<ValueId> step_id;
        if (update.operands[0] == induction_id) {
            step_id = update.operands[1];
        } else if (update.operands[1] == induction_id) {
            step_id = update.operands[0];
        }
        if (!step_id || step_id->value >= function.values.size()) continue;
        const auto& step = function.values[step_id->value];
        if (step.kind != ValueKind::ConstantInteger || step.integer == 0 ||
            !std::has_single_bit(step.integer) || step.integer_high != 0) {
            continue;
        }
        // A wider power-of-two step reaches a bound that is a multiple of
        // it exactly, such as an unrolled loop's masked bound.
        if (step.integer != 1) {
            const auto low = UInt128{step.integer - 1U};
            const auto multiple = [&](ValueId id) {
                const auto& value = function.values[id.value];
                return value.kind == ValueKind::ConstantInteger &&
                       bit_and(UInt128{value.integer, value.integer_high},
                               low) == UInt128{};
            };
            const auto& bound = function.values[bound_id.value];
            if (!multiple(bound_id) &&
                !(bound.kind == ValueKind::Binary &&
                  bound.binary == BinaryOperation::BitAnd &&
                  (multiple(bound.operands[0]) ||
                   multiple(bound.operands[1])))) {
                continue;
            }
        }

        ManagedValue selected = condition;
        selected.id = ValueId{static_cast<std::uint32_t>(
            function.values.size())};
        selected.binary = BinaryOperation::NotEqual;
        const auto selected_id = selected.id;
        function.values.push_back(std::move(selected));
        header.values.push_back(selected_id);
        header.terminator.value = selected_id;
        changed = true;
    }
    return changed;
}

// The value and all that it forms, if none of that is ever read, or nothing.
static std::unordered_set<std::uint32_t> unread_values(
    const ManagedFunction& function, const hir::Module& hir_module,
    const floating::Environment& environment, const UseLists& uses, ValueId id) {
    std::vector<ValueId> pending{id};
    std::unordered_set<std::uint32_t> seen{id.value};
    while (!pending.empty()) {
        const auto current = pending.back();
        pending.pop_back();
        const auto& value = function.values[current.value];
        if (is_effectful_value(value) || value.kind == ValueKind::Phi ||
            traps_in_place(value, function, hir_module, environment)) return {};
        for (const auto& use : uses.uses(current)) {
            if (!use.user) return {};
            if (seen.insert(use.user->value).second) pending.push_back(*use.user);
        }
    }
    return seen;
}

// A counter that steps by one leaves its loop exactly at the bound, unless
// the loop starts past it and runs no pass. Behind a test of its own for
// that, the loop can test for equality, on which some targets branch without
// a comparison and which a count register can take over. Where neither is so,
// a count down to zero still saves the comparison: the flags of the
// subtraction tell zero, but the order only if nothing overflowed. A counter
// that nothing else reads can run there instead (count_passes_down).
bool test_counters_for_equality(ManagedFunction& function, const hir::Module& hir_module,
                                const Subtarget& subtarget, const CompilerOptions& options,
                                const LoopForest& forest) {
    const auto& costs = subtarget.target().cost_model;
    const bool any_bound = costs.equality_branch || costs.count_register;
    auto loops = forest.canonical_loops();
    std::ranges::stable_sort(loops, {}, [](const CanonicalLoop& loop) { return loop.blocks.size(); });
    auto definitions = value_definition_blocks(function);
    DominatorTree dominators(function);
    const UseLists uses(function);
    bool changed = false;
    for (const auto& loop : loops) {
        const auto test = function.blocks[loop.header.value].terminator;
        if (test.kind != TerminatorKind::ConditionalBranch || !test.value ||
            !loop.blocks.contains(test.successors[0].value) || loop.blocks.contains(test.successors[1].value))
            continue;
        const auto condition = function.values[test.value->value];
        if (condition.kind != ValueKind::Binary) continue;
        const bool less = condition.binary == BinaryOperation::SignedLess ||
                          condition.binary == BinaryOperation::UnsignedLess;
        if (!less && condition.binary != BinaryOperation::SignedGreater &&
            condition.binary != BinaryOperation::UnsignedGreater) continue;
        const unsigned side = definitions[condition.operands[0].value] == loop.header &&
                              function.values[condition.operands[0].value].kind == ValueKind::Phi ? 0 : 1;
        const bool rises = less == (side == 0);
        const auto bound = condition.operands[1 - side];
        const auto counter = function.values[condition.operands[side].value];
        const bool constant = function.values[bound.value].kind == ValueKind::ConstantInteger;
        if (counter.kind != ValueKind::Phi || definitions[counter.id.value] != loop.header ||
            counter.incoming.size() != 2 || !integer_type(hir_module, counter.type) ||
            (!constant && definitions[bound.value] && loop.blocks.contains(definitions[bound.value]->value)))
            continue;
        const unsigned entry_side = counter.incoming[0].predecessor == loop.preheader ? 0 : 1;
        const auto& carried = counter.incoming[1 - entry_side];
        const auto& step = function.values[carried.value.value];
        if (step.kind != ValueKind::Binary || step.operands[0] != counter.id ||
            (step.binary != BinaryOperation::Add && step.binary != BinaryOperation::Subtract)) continue;
        auto stride = folded_integer_constant(function, hir_module, step.operands[1]);
        const auto minus_one = mask_to(bit_not(UInt128{}), type_bits(hir_module, counter.type));
        if (!stride) continue;
        if (rises != (step.binary == BinaryOperation::Add))
            stride = mask_to(subtract(UInt128{}, *stride), type_bits(hir_module, counter.type));
        // A wider step meets the bound if both ends are multiples of it, as
        // in an unrolled loop.
        if (stride->high || !std::has_single_bit(stride->low)) continue;
        const auto multiple = [&](ValueId id) {
            return bit_and(known_bits(function, hir_module, id).may, UInt128{stride->low - 1}) == UInt128{};
        };
        if (stride->low != 1 && (!multiple(bound) || !multiple(counter.incoming[entry_side].value))) continue;
        const auto limit = folded_integer_constant(function, hir_module, bound);
        const bool to_zero = !any_bound && !rises && limit == UInt128{};
        // Behind the exit the counter is its bound.
        const auto exit = test.successors[1];
        const bool alone = function.blocks[exit.value].predecessors.size() == 1;
        const auto read_by = [&](ValueId id, std::initializer_list<ValueId> readers) {
            return std::ranges::all_of(uses.uses(id), [&](const ValueUse& use) {
                if (use.user && std::ranges::find(readers, *use.user) != readers.end()) return true;
                if (use.kind == UseKind::PhiIncoming && use.block == loop.header)
                    return definitions[use.user->value] == exit;
                return (alone && dominators.dominates(exit, use.block)) || (use.user &&
                    !unread_values(function, hir_module, options.floating_environment, uses, *use.user).empty());
            });
        };
        if (!any_bound && !to_zero &&
            (!options.compare_branch_fusion || !read_by(counter.id, {condition.id, step.id}) ||
             !read_by(step.id, {counter.id}))) continue;
        // A fixed trip count can count down to zero without a bound
        // register. Keep the immediate comparison if it needs a guard.
        const bool fixed = constant && !costs.count_register && !to_zero;
        if (fixed) {
            if (options.optimize_for != OptimizationGoal::Speed || !options.compare_branch_fusion ||
                function.values[counter.incoming[entry_side].value.value].kind != ValueKind::ConstantInteger)
                continue;
            // Tests against zero, i < 1 and i > -1 already branch
            // directly, without materializing the bound.
            if (limit == UInt128{} || limit == (rises ? UInt128{1} : minus_one)) continue;
        }
        if (!first_test_continues(function, hir_module, dominators, loop.preheader, loop.header, *test.value, false)) {
            if (fixed) continue;
            if (options.optimize_for != OptimizationGoal::Speed || !options.tree_loop_rotate) continue;
            const auto added = [&](BlockId block, BlockId from, BlockId to) {
                for (auto& outer : loops)
                    if (outer.blocks.contains(from.value) && outer.blocks.contains(to.value))
                        outer.blocks.insert(block.value);
                dominators = DominatorTree(function);
                changed = true;
            };
            // An earlier test may leave for the same exit.
            if (function.blocks[test.successors[1].value].predecessors.size() > 1)
                added(insert_edge_block(function, loop.header, test.successors[1]), loop.header, test.successors[1]);
            const auto entry = guard_loop_entry(function, hir_module, options.floating_environment, loop, dominators);
            if (!entry) continue;
            added(*entry, loop.preheader, loop.header);
            definitions = value_definition_blocks(function);
        }
        auto equality = condition;
        equality.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        equality.binary = BinaryOperation::NotEqual;
        auto& header = function.blocks[loop.header.value];
        header.values.push_back(equality.id);
        header.terminator.value = equality.id;
        header.entered = true;
        function.values.push_back(std::move(equality));
        definitions.push_back(loop.header);
        changed = true;
    }
    return changed;
}

// An induction that only counts passes (its header tests it for equality
// with an invariant bound, and nothing else reads it or its update) counts
// the remaining passes down to zero instead: `i != bound` with `i =
// phi(start, i + step)` becomes `r != 0` with an unsigned `r = phi(bound -
// start, r - step)`. Equality holds modulo the type's range, so wrapping
// changes nothing; the loop then keeps one value fewer live when the bound
// has no other reader, and the test needs no bound register.
bool count_passes_down(ManagedFunction& function,
                       const hir::Module& hir_module,
                       std::span<const CanonicalLoop> loops, bool zero_branch,
                       const floating::Environment& environment) {
    const auto definition_blocks = value_definition_blocks(function);
    // Parameters belong to no block.
    const auto invariant = [&](const CanonicalLoop& loop, ValueId id) {
        return id.value < definition_blocks.size() &&
            (function.values[id.value].kind == ValueKind::ConstantInteger ||
             !definition_blocks[id.value] ||
             !loop.blocks.contains(definition_blocks[id.value]->value));
    };
    const auto append = [&](ManagedValue value) {
        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        const auto id = value.id;
        function.values.push_back(std::move(value));
        return id;
    };
    const auto constant_of = [&](ValueId id) -> std::optional<UInt128> {
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::ConstantInteger) return std::nullopt;
        return UInt128{value.integer, value.integer_high};
    };
    std::unordered_set<std::uint32_t> removed;
    bool changed = false;
    std::optional<UseLists> uses;
    const DominatorTree dominators(function);
    for (const auto& loop : loops) {
        if (loop.header.value >= function.blocks.size() ||
            loop.preheader.value >= function.blocks.size()) {
            continue;
        }
        auto& header = function.blocks[loop.header.value];
        if (header.predecessors.size() != 2 || !header.terminator.value ||
            header.terminator.value->value >= function.values.size()) {
            continue;
        }
        const auto latch = header.predecessors[0] == loop.preheader
            ? header.predecessors[1] : header.predecessors[0];
        if (!loop.blocks.contains(latch.value)) continue;
        const auto condition_id = *header.terminator.value;
        const auto& condition = function.values[condition_id.value];
        if (condition.kind != ValueKind::Binary ||
            (condition.binary != BinaryOperation::NotEqual &&
             condition.binary != BinaryOperation::Equal) ||
            condition.operands.size() != 2) {
            continue;
        }
        // The induction is a PHI of the header on one side.
        std::optional<std::size_t> side;
        for (std::size_t index = 0; index < 2; ++index) {
            const auto operand = condition.operands[index];
            if (operand.value < definition_blocks.size() &&
                definition_blocks[operand.value] == loop.header &&
                function.values[operand.value].kind == ValueKind::Phi) {
                side = index;
            }
        }
        if (!side) continue;
        const auto induction_id = condition.operands[*side];
        const auto bound_id = condition.operands[1 - *side];
        const auto& induction = function.values[induction_id.value];
        if (!integer_type(hir_module, induction.type) || type_bits(hir_module, induction.type) > 64 ||
            induction.incoming.size() != 2 || !invariant(loop, bound_id) ||
            function.values[bound_id.value].type != induction.type) {
            continue;
        }
        const auto bound_constant = constant_of(bound_id);
        // A zero-tested recurrence already needs no bound register.
        if (bound_constant && *bound_constant == UInt128{}) continue;

        const auto start = phi_value_from(induction, loop.preheader);
        const auto update_id = phi_value_from(induction, latch);
        if (!start || !update_id ||
            update_id->value >= function.values.size()) {
            continue;
        }
        const auto& update = function.values[update_id->value];
        if (update.kind != ValueKind::Binary ||
            (update.binary != BinaryOperation::Add &&
             update.binary != BinaryOperation::Subtract) ||
            update.operands.size() != 2 || update.type != induction.type ||
            !(update.operands[0] == induction_id ||
              (update.binary == BinaryOperation::Add &&
               update.operands[1] == induction_id))) {
            continue;
        }
        const auto step_id = update.operands[0] == induction_id
            ? update.operands[1] : update.operands[0];
        if (step_id == induction_id || !invariant(loop, step_id)) continue;
        // Nothing but the test and the update reads the induction, nothing
        // but the induction reads the update, and only the header's branch
        // reads the test; values that nothing reads do not count.
        if (!uses) uses.emplace(function);
        std::unordered_set<std::uint32_t> obsolete;
        const auto dead = [&](ValueId id) {
            auto seen = unread_values(function, hir_module, environment, *uses, id);
            obsolete.merge(seen);
            return obsolete.contains(id.value);
        };
        // What the equality edge leads to can take the bound. This makes a
        // zero-test branch profitable even when the tail needs the index.
        const auto equal_exit = [&](const ValueUse& use) {
            if (!zero_branch || header.terminator.kind != TerminatorKind::ConditionalBranch ||
                header.terminator.successors.size() != 2) return false;
            const unsigned edge = condition.binary == BinaryOperation::Equal ? 0U : 1U;
            const auto exit = header.terminator.successors[edge];
            if (loop.blocks.contains(exit.value) || header.terminator.successors[1U - edge] == exit)
                return false;
            if (use.kind == UseKind::PhiIncoming && use.block == loop.header)
                return definition_blocks[use.user->value] == exit;
            return function.blocks[exit.value].predecessors.size() == 1 && dominators.dominates(exit, use.block);
        };
        const auto read_only_by = [&](ValueId id,
                                      std::initializer_list<ValueId> readers,
                                      bool branch) {
            std::size_t live = 0;
            for (const auto& use : uses->uses(id)) {
                if (!use.user ? branch && use.kind == UseKind::Terminator
                              : std::find(readers.begin(), readers.end(),
                                          *use.user) != readers.end()) {
                    ++live;
                } else if (!(id == induction_id && equal_exit(use)) && (!use.user || !dead(*use.user))) {
                    return false;
                }
            }
            return live == readers.size() + (branch ? 1U : 0U);
        };
        if (!read_only_by(induction_id, {condition_id, *update_id}, false) ||
            !read_only_by(*update_id, {induction_id}, false) ||
            !read_only_by(condition_id, {}, true)) {
            continue;
        }

        for (const auto& use : uses->uses(induction_id)) {
            if (equal_exit(use)) rewrite_recorded_use(function, use, induction_id, bound_id);
        }

        // The remaining count starts at `bound - start` in the preheader. A
        // constant may be defined in any block, so constants are copied
        // there, a difference of two folded.
        const auto bits = type_bits(hir_module, induction.type);
        const auto type = unsigned_integer_type(hir_module, induction.type) ? induction.type
            : *hir_module.builtin(bits == 8 ? BuiltinType::U8 : bits == 16 ? BuiltinType::U16
                                  : bits == 32 ? BuiltinType::U32 : BuiltinType::U64);
        // A signed counter and its step change type. Remove their
        // proven-dead readers even when general DCE is off. Compact
        // once, after all loops have consumed the original value IDs.
        if (type != induction.type) removed.merge(obsolete);
        const auto location = induction.location;
        const auto inline_site = induction.inline_site;
        const auto counts_up = update.binary == BinaryOperation::Add;
        const auto start_constant = constant_of(*start);
        auto& preheader = function.blocks[loop.preheader.value].values;
        const auto materialize = [&](UInt128 integer) {
            ManagedValue constant;
            constant.location = location;
            constant.inline_site = inline_site;
            constant.type = type;
            make_integer_constant(constant, mask_to(integer, bits));
            const auto id = append(std::move(constant));
            preheader.push_back(id);
            return id;
        };
        // The value as an operand of the count.
        const auto operand = [&](ValueId id) {
            if (function.values[id.value].type == type) return id;
            if (const auto constant = constant_of(id)) return materialize(*constant);
            auto view = make_cast(function, hir_module, type, CastOperation::Reinterpret, id);
            view.location = location;
            view.inline_site = inline_site;
            const auto cast = append(std::move(view));
            preheader.push_back(cast);
            return cast;
        };
        const auto initial = function.values[start->value];
        ValueId remaining;
        // A zero test can keep the opposite induction. Reversing such a
        // count again cancels its existing unsigned negation.
        if (zero_branch && bound_constant == UInt128{} &&
            initial.kind == ValueKind::Binary && initial.binary == BinaryOperation::Subtract &&
            constant_of(initial.operands[0]) == UInt128{}) {
            remaining = operand(initial.operands[1]);
        } else if (bound_constant && start_constant) {
            remaining =
                materialize(subtract(*bound_constant, *start_constant));
        } else if (start_constant && *start_constant == UInt128{}) {
            remaining = operand(bound_id);
        } else {
            const auto end = bound_constant ? materialize(*bound_constant) : operand(bound_id);
            const auto begin = start_constant ? materialize(*start_constant) : operand(*start);
            ManagedValue difference;
            difference.location = location;
            difference.inline_site = inline_site;
            difference.type = type;
            difference.kind = ValueKind::Binary;
            difference.binary = BinaryOperation::Subtract;
            difference.operands = {end, begin};
            remaining = append(std::move(difference));
            preheader.push_back(remaining);
        }
        const auto zero_id = materialize(UInt128{});
        const auto stride = operand(step_id);
        function.values[induction_id.value].type = type;
        for (auto& incoming : function.values[induction_id.value].incoming) {
            if (incoming.predecessor == loop.preheader) {
                incoming.value = remaining;
            }
        }
        auto& step = function.values[update_id->value];
        step.type = type;
        step.binary =
            counts_up ? BinaryOperation::Subtract : BinaryOperation::Add;
        step.operands = {induction_id, stride};
        function.values[condition_id.value].operands = {induction_id, zero_id};
        // The same SSA ids now denote the remaining count, so they can no
        // longer describe the source index or its update.
        for (auto& binding : function.debug_bindings) {
            if (binding.value == induction_id || binding.value == update_id) {
                binding.value.reset();
            }
        }
        uses.reset();
        changed = true;
    }
    remove_replaced_values(function, removed);
    return changed;
}

// A bottom-tested byte walk already counts its iterations in its pointers.
// On a target that branches directly on equality, test one of them against
// its end. With free indexed addressing but no writeback, share one negative
// index between the ends of all streams and step it towards zero instead.
bool count_byte_walks(ManagedFunction& function, const hir::Module& module,
                      const Subtarget& cpu, const CompilerOptions& options,
                      const LoopForest& forest) {
    const auto& costs = cpu.target().cost_model;
    if (options.optimize_for != OptimizationGoal::Speed || costs.count_register) return false;
    const bool indexed = costs.indexed_address && !costs.indexed_address(cpu, 1, 1) &&
        costs.cheaper_zero_branch && !(costs.address_writeback &&
            costs.address_writeback(cpu, options, 1, 0, 1));
    if (!indexed && !costs.equality_branch) return false;
    const auto word = *module.builtin(BuiltinType::Uptr);
    const auto offset = *module.builtin(BuiltinType::Iptr);
    const auto constant = [&](ValueId id, std::uint64_t n) {
        const auto& v = function.values[id.value];
        return v.kind == ValueKind::ConstantInteger && v.integer == n && !v.integer_high;
    };
    std::optional<UseLists> uses;
    bool changed = false;
    for (const auto& loop : forest.loops()) {
        if (loop.latches.size() != 1 || loop.blocks.size() > 2) continue;
        const auto latch = loop.latches.front();
        const auto& head = function.blocks[loop.header.value];
        if (head.predecessors.size() != 2 ||
            (latch != loop.header && (head.terminator.kind != TerminatorKind::Branch ||
                                      head.terminator.successors.front() != latch))) continue;
        const auto& term = function.blocks[latch.value].terminator;
        if (term.kind != TerminatorKind::ConditionalBranch || term.successors.front() != loop.header ||
            loop.blocks.contains(term.successors.back().value) || !term.value) continue;
        const auto test = *term.value;
        const auto& check = function.values[test.value];
        if (check.kind != ValueKind::Binary || check.binary != BinaryOperation::NotEqual ||
            !constant(check.operands[1], 0)) continue;
        const auto next = check.operands.front();
        const auto& sub = function.values[next.value];
        if (sub.kind != ValueKind::Binary || sub.binary != BinaryOperation::Subtract ||
            !constant(sub.operands[1], 1) || !integer_type(module, sub.type) ||
            type_bits(module, sub.type) != module.address_bits) continue;
        const auto counter = sub.operands.front();
        const auto& phi = function.values[counter.value];
        if (phi.kind != ValueKind::Phi || phi.incoming.size() != 2 || phi_value_from(phi, latch) != next) continue;
        const auto from = head.predecessors.front() == latch ? head.predecessors.back() : head.predecessors.front();
        const auto count = phi_value_from(phi, from);
        if (!count || loop.blocks.contains(from.value)) continue;
        if (!uses) uses.emplace(function);
        if (uses->definition_block(counter) != loop.header || uses->uses(counter).size() != 1 ||
            uses->uses(next).size() != 2 || uses->uses(test).size() != 1) continue;

        struct Walk { ValueId pointer, initial, step; };
        std::vector<Walk> walks;
        for (auto id : head.values) {
            const auto& pointer = function.values[id.value];
            if (pointer.kind != ValueKind::Phi || pointer.incoming.size() != 2) continue;
            const auto& type = module.type(pointer.type);
            if (type.kind != hir::Type::Kind::Pointer || !type.pointee || type.address_space ||
                storage_size(module, *type.pointee, cpu.target()) != 1)
                continue;
            const auto initial = phi_value_from(pointer, from);
            const auto step = phi_value_from(pointer, latch);
            if (!initial || !step) continue;
            const auto& add = function.values[step->value];
            if (add.kind != ValueKind::IndexedAddress || add.type != pointer.type ||
                add.operands[0] != id || !constant(add.operands[1], 1) || uses->uses(id).size() != 2) continue;
            // One memory use per iteration. An update may also supply
            // the pointer after the loop.
            if (!std::ranges::any_of(uses->uses(id), [&](const ValueUse& u) {
                    if (!u.user || !loop.blocks.contains(u.block.value) || u.index) return false;
                    const auto kind = function.values[u.user->value].kind;
                    return kind == ValueKind::PointerLoad || kind == ValueKind::PointerStore;
                })) continue;
            // The step is the end only on the exit edge, never on a
            // backedge or in the body. Phi uses are recorded at the edge.
            if (std::ranges::any_of(uses->uses(*step), [&](const ValueUse& u) {
                    if (u.kind == UseKind::PhiIncoming) {
                        const auto owner = uses->definition_block(*u.user);
                        return u.user != id && (!owner || loop.blocks.contains(owner->value));
                    }
                    return loop.blocks.contains(u.block.value);
                })) continue;
            walks.push_back({id, *initial, *step});
        }
        if (walks.size() < 2) continue;
        const auto entry = loop.preheader ? from : insert_edge_block(function, from, loop.header);
        auto& header = function.blocks[loop.header.value].values;
        detail::LoopBuilder builder{function, module, function.values[test.value].location};
        const auto distance = builder.cast(entry, offset, CastOperation::Reinterpret, *count);
        const auto end = [&](Walk w) {
            // The limit belongs to the exit test. Copying the update's
            // source position would describe a second pointer assignment.
            ManagedValue address;
            address.kind = ValueKind::IndexedAddress;
            address.type = function.values[w.pointer.value].type;
            address.inline_site = function.values[test.value].inline_site;
            address.operands = {w.initial, distance};
            const auto limit = builder.append(entry, std::move(address));
            for (const auto& use : uses->uses(w.step))
                if (use.user != w.pointer) rewrite_recorded_use(function, use, w.step, limit);
            return limit;
        };
        if (!indexed) {
            const auto walk = *std::ranges::max_element(walks, {}, [&](Walk w) {
                return uses->uses(w.step).size();
            });
            const auto limit = end(walk);
            function.values[test.value].operands = {walk.step, limit};
        } else {
            // The index can take the register of the count once the ends are formed.
            std::vector<ValueId> limits;
            for (const auto walk : walks) limits.push_back(end(walk));
            const auto zero = builder.constant(entry, word, 0);
            const auto one = builder.constant(entry, word, 1);
            ManagedValue negated;
            negated.kind = ValueKind::Unary;
            negated.unary = UnaryOperation::Negate;
            negated.type = word;
            negated.operands = {builder.cast(entry, word, CastOperation::Reinterpret, *count)};
            const auto start = builder.append(entry, std::move(negated));
            function.values[counter.value].type = word;
            for (auto& incoming : function.values[counter.value].incoming)
                if (incoming.predecessor != latch) incoming.value = start;
            auto& update = function.values[next.value];
            update.type = word;
            update.binary = BinaryOperation::Add;
            update.operands = {counter, one};
            function.values[test.value].operands[1] = zero;
            const auto index = builder.cast(loop.header, offset, CastOperation::Reinterpret, counter);
            header.pop_back();
            std::vector<ValueId> addresses{index};
            for (std::size_t i = 0; i < walks.size(); ++i) {
                const auto walk = walks[i];
                auto& address = function.values[walk.pointer.value];
                address.kind = ValueKind::IndexedAddress;
                address.incoming.clear();
                address.operands = {limits[i], index};
                std::erase(header, walk.pointer);
                addresses.push_back(walk.pointer);
            }
            const auto first = std::ranges::find_if(header, [&](ValueId id) {
                return function.values[id.value].kind != ValueKind::Phi;
            });
            header.insert(first, addresses.begin(), addresses.end());
            discard_debug_values(function, [&](ValueId id) { return id == counter || id == next; });
        }
        uses.reset();
        changed = true;
    }
    if (changed) refresh_debug_bindings(function);
    return changed;
}

void coalesce_equivalent_inductions(ManagedFunction& function,
                                    const hir::Module& hir_module,
                                    std::span<const CanonicalLoop> loops,
                                    bool compact,
                                    bool derive_scaled) {
    struct Recurrence {
        ValueId phi;
        ValueId update;
        UInt128 initial;
        UInt128 step;
        hir::TypeId type;
        bool private_update;
    };
    std::unordered_set<std::uint32_t> removed;
    std::optional<DominatorTree> dominators;
    std::vector<unsigned> update_uses;
    // Count the same operand, phi and branch reads in the sparse value table.
    const auto count_reads = [&] {
        update_uses.assign(function.values.size(), 0);
        for (const auto& value : function.values) {
            for (const auto operand : value.operands)
                if (operand.value < update_uses.size()) ++update_uses[operand.value];
            for (const auto& argument : value.call_arguments)
                if (argument.value && argument.value->value < update_uses.size()) ++update_uses[argument.value->value];
            for (const auto& incoming : value.incoming)
                if (incoming.value.value < update_uses.size()) ++update_uses[incoming.value.value];
        }
        for (const auto& block : function.blocks) {
            if (block.terminator.value) ++update_uses[block.terminator.value->value];
        }
    };
    const auto definition_blocks = value_definition_blocks(function);
    for (const auto& loop : loops) {
        auto& header = function.blocks[loop.header.value];
        if (header.predecessors.size() != 2) continue;
        const auto backedge = header.predecessors[0] == loop.preheader
            ? header.predecessors[1] : header.predecessors[0];
        std::unordered_set<std::uint32_t> condition_operands;
        if (header.terminator.value) {
            for (const auto operand :
                 function.values[header.terminator.value->value].operands) {
                condition_operands.insert(operand.value);
            }
        }
        auto ordered_values = header.values;
        std::stable_sort(
            ordered_values.begin(), ordered_values.end(),
            [&](ValueId left, ValueId right) {
                return condition_operands.contains(left.value) &&
                       !condition_operands.contains(right.value);
            });
        std::vector<Recurrence> recurrences;
        bool converted = false;
        for (const auto id : ordered_values) {
            auto& phi = function.values[id.value];
            if (phi.kind != ValueKind::Phi ||
                !integer_type(hir_module, phi.type)) {
                continue;
            }
            const auto initial_id = phi_value_from(phi, loop.preheader);
            const auto update_id = phi_value_from(phi, backedge);
            if (!initial_id || !update_id) continue;
            const auto& initial = function.values[initial_id->value];
            const auto& update = function.values[update_id->value];
            if (initial.kind != ValueKind::ConstantInteger ||
                update.kind != ValueKind::Binary ||
                update.binary != BinaryOperation::Add ||
                update.operands.size() != 2) {
                continue;
            }
            std::optional<ValueId> step_id;
            if (update.operands[0] == id) step_id = update.operands[1];
            else if (update.operands[1] == id) {
                step_id = update.operands[0];
            }
            if (!step_id) continue;
            const auto& step = function.values[step_id->value];
            if (step.kind != ValueKind::ConstantInteger) continue;

            if (update_uses.empty()) count_reads();

            const Recurrence candidate{
                id, *update_id,
                {initial.integer, initial.integer_high},
                {step.integer, step.integer_high}, phi.type,
                update_uses[update_id->value] == 1};
            const auto equivalent = std::find_if(
                recurrences.begin(), recurrences.end(),
                [&](const Recurrence& prior) {
                    return prior.initial == candidate.initial &&
                           prior.step == candidate.step &&
                           type_bits(hir_module, prior.type) ==
                               type_bits(hir_module, candidate.type);
                });
            if (equivalent == recurrences.end()) {
                const auto offset = std::find_if(
                    recurrences.begin(), recurrences.end(),
                    [&](const Recurrence& prior) {
                        const auto bits =
                            type_bits(hir_module, candidate.type);
                        return derive_scaled && prior.private_update &&
                            candidate.private_update &&
                            prior.initial == UInt128{} &&
                            candidate.initial == candidate.step &&
                            prior.step == candidate.step &&
                            candidate.initial == mask_to(
                                add(prior.initial, prior.step), bits) &&
                            type_bits(hir_module, prior.type) == bits;
                    });
                if (offset != recurrences.end()) {
                    const auto update_block =
                        definition_blocks[offset->update.value];
                    bool local_uses = update_block.has_value();
                    std::optional<std::size_t> first_use;
                    if (local_uses) {
                        for (const auto& use_block : function.blocks) {
                            for (std::size_t position = 0;
                                 position < use_block.values.size();
                                 ++position) {
                                const auto user_id =
                                    use_block.values[position];
                                if (user_id == candidate.phi ||
                                    user_id == candidate.update) {
                                    continue;
                                }
                                const auto& user =
                                    function.values[user_id.value];
                                const bool uses_candidate =
                                    std::find(user.operands.begin(),
                                              user.operands.end(),
                                              candidate.phi) !=
                                        user.operands.end() ||
                                    std::any_of(
                                        user.call_arguments.begin(),
                                        user.call_arguments.end(),
                                        [&](const CallArgument& argument) {
                                            return argument.value ==
                                                candidate.phi;
                                        }) ||
                                    std::any_of(
                                        user.incoming.begin(),
                                        user.incoming.end(),
                                        [&](const PhiIncoming& incoming) {
                                            return incoming.value ==
                                                candidate.phi;
                                        });
                                if (!uses_candidate) continue;
                                if (use_block.id != *update_block) {
                                    local_uses = false;
                                    break;
                                }
                                first_use = first_use
                                    ? std::min(*first_use, position)
                                    : position;
                            }
                            if (!local_uses) break;
                            if (use_block.terminator.value ==
                                candidate.phi) {
                                if (use_block.id != *update_block) {
                                    local_uses = false;
                                    break;
                                }
                                first_use = first_use
                                    ? std::min(*first_use,
                                               use_block.values.size())
                                    : use_block.values.size();
                            }
                        }
                    }
                    if (local_uses) {
                        // The one-step-ahead value is exactly the primary
                        // backedge update. Move that pure update before its
                        // local consumers and use it for both jobs. This
                        // removes a phi, an increment, and one loop-carried
                        // register without adding reconstruction work.
                        auto& primary_update =
                            function.values[offset->update.value];
                        for (auto& operand : primary_update.operands) {
                            if (operand != offset->phi) {
                                operand = *initial_id;
                            }
                        }
                        auto& values =
                            function.blocks[update_block->value].values;
                        std::erase(values, offset->update);
                        auto insertion = values.end();
                        if (first_use) {
                            insertion = std::find_if(
                                values.begin(), values.end(),
                                [&](ValueId user_id) {
                                    const auto& user =
                                        function.values[user_id.value];
                                    return std::find(
                                               user.operands.begin(),
                                               user.operands.end(),
                                               candidate.phi) !=
                                               user.operands.end() ||
                                        std::any_of(
                                            user.call_arguments.begin(),
                                            user.call_arguments.end(),
                                            [&](const CallArgument& argument) {
                                                return argument.value ==
                                                    candidate.phi;
                                            });
                                });
                        }
                        values.insert(insertion, offset->update);
                        replace_value_uses(function, candidate.phi,
                                           offset->update);
                        update_uses.clear();
                        removed.insert(candidate.phi.value);
                        removed.insert(candidate.update.value);
                        converted = true;
                        continue;
                    }
                }
                const auto unit = std::find_if(
                    recurrences.begin(), recurrences.end(),
                    [&](const Recurrence& prior) {
                        return derive_scaled && candidate.private_update &&
                            candidate.initial == UInt128{} &&
                            prior.initial == UInt128{} &&
                            prior.step == UInt128{1} &&
                            candidate.step != UInt128{1} &&
                            type_bits(hir_module, prior.type) ==
                                type_bits(hir_module, candidate.type);
                    });
                if (unit != recurrences.end()) {
                    // In size mode, materialize a scaled secondary induction
                    // from the loop's unit-step counter. One multiply per
                    // outer trip is normally smaller than another phi,
                    // update, edge copy, and long-lived register or spill.
                    // The step may be defined in the body, after the header,
                    // so the header gets its own copy of the constant.
                    auto factor = function.values[step_id->value];
                    factor.id = ValueId{
                        static_cast<std::uint32_t>(function.values.size())};
                    const auto factor_id = factor.id;
                    function.values.push_back(std::move(factor));
                    header.values.insert(std::find(header.values.begin(),
                                                   header.values.end(), id),
                                         factor_id);
                    auto& scaled = function.values[id.value];
                    scaled.kind = ValueKind::Binary;
                    scaled.binary = BinaryOperation::Multiply;
                    scaled.operands = {unit->phi, factor_id};
                    scaled.incoming.clear();
                    update_uses.clear();
                    removed.insert(candidate.update.value);
                    converted = true;
                    continue;
                }
                recurrences.push_back(candidate);
                continue;
            }

            // Preserve the duplicate's source type as a zero-cost SSA cast.
            // Its uses keep their original signedness/type, while the target
            // allocator can coalesce both representations into one register.
            phi.kind = ValueKind::Cast;
            phi.cast = CastOperation::Reinterpret;
            phi.operands = {equivalent->phi};
            phi.incoming.clear();
            update_uses.clear();
            converted = true;
            if (candidate.private_update) {
                removed.insert(candidate.update.value);
                continue;
            }
            // Something else reads this update. The later of the two
            // takes the value of the earlier one.
            if (!dominators) dominators.emplace(function);
            const auto precedes = [&](ValueId a, ValueId b) {
                const auto from = *definition_blocks[a.value], to = *definition_blocks[b.value];
                if (from != to) return dominators->dominates(from, to);
                const auto& values = function.blocks[from.value].values;
                return std::ranges::find(values, a) < std::ranges::find(values, b);
            };
            auto [first, second] = std::pair{candidate.update, equivalent->update};
            if (!precedes(first, second)) std::swap(first, second);
            if (!precedes(first, second)) continue;
            auto& later = function.values[second.value];
            later.kind = ValueKind::Cast;
            later.cast = CastOperation::Reinterpret;
            later.operands = {first};
        }
        if (converted) {
            // Phi definitions are edge values and may be freely ordered at
            // the start of their block. Keep every new cast after all phis so
            // coalescing a condition induction never creates a forward use.
            std::stable_partition(
                header.values.begin(), header.values.end(),
                [&](ValueId id) {
                    return function.values[id.value].kind ==
                           ValueKind::Phi;
                });
        }
    }
    if (compact) {
        remove_replaced_values(function, removed);
    } else if (!removed.empty()) {
        // Loop transforms can leave unreachable values in the sparse SSA
        // table. Compacting here would require every such stale reference to
        // have a remap entry. The final DCE pass already computes reachability
        // and compacts safely, so only detach the now-dead updates here.
        for (auto& block : function.blocks) {
            std::erase_if(block.values, [&](ValueId value) {
                return removed.contains(value.value);
            });
        }
    }
}

namespace {

bool reassociate_unit_recurrence_adds_impl(
    ManagedFunction& function, const hir::Module& hir_module,
    std::span<const CanonicalLoop> loops, const UseLists& use_lists) {
    struct Candidate {
        ValueId root;
        ValueId inner;
        ValueId base;
        std::size_t position{};
    };

    const auto add_other_operand = [&](ValueId id, ValueId operand)
        -> std::optional<ValueId> {
        if (id.value >= function.values.size()) return std::nullopt;
        const auto& value = function.values[id.value];
        if (value.kind != ValueKind::Binary ||
            value.binary != BinaryOperation::Add ||
            value.operands.size() != 2 || is_effectful_value(value)) {
            return std::nullopt;
        }
        if (value.operands[0] == operand) return value.operands[1];
        if (value.operands[1] == operand) return value.operands[0];
        return std::nullopt;
    };
    const auto unit_constant = [&](ValueId id, hir::TypeId type) {
        return id.value < function.values.size() &&
               function.values[id.value].type == type &&
               constant_integer(function.values[id.value], UInt128{1});
    };

    bool changed = false;
    std::unordered_set<std::uint32_t> rewritten_roots;
    for (const auto& loop : loops) {
        if (loop.header.value >= function.blocks.size()) continue;
        const auto& header = function.blocks[loop.header.value];
        std::vector<BlockId> backedges;
        for (const auto predecessor : header.predecessors) {
            if (loop.blocks.contains(predecessor.value)) {
                backedges.push_back(predecessor);
            }
        }
        if (backedges.size() != 1) continue;
        const auto backedge = backedges.front();
        auto& block = function.blocks[backedge.value];

        for (const auto phi_id : header.values) {
            const auto& phi = function.values[phi_id.value];
            if (phi.kind != ValueKind::Phi ||
                !unsigned_integer_type(hir_module, phi.type)) {
                continue;
            }
            const auto incoming = std::find_if(
                phi.incoming.begin(), phi.incoming.end(),
                [&](const PhiIncoming& edge) {
                    return edge.predecessor == backedge;
                });
            if (incoming == phi.incoming.end()) continue;
            const auto next_id = incoming->value;
            if (use_lists.definition_block(next_id) != backedge ||
                function.values[next_id.value].type != phi.type) {
                continue;
            }
            const auto recurrence_unit =
                add_other_operand(next_id, phi_id);
            if (!recurrence_unit ||
                !unit_constant(*recurrence_unit, phi.type)) {
                continue;
            }

            std::vector<Candidate> candidates;
            for (std::size_t position = 0; position < block.values.size();
                 ++position) {
                const auto root_id = block.values[position];
                if (rewritten_roots.contains(root_id.value)) continue;
                const auto& root = function.values[root_id.value];
                if (root.kind != ValueKind::Binary ||
                    root.binary != BinaryOperation::Add ||
                    root.type != phi.type || root.operands.size() != 2 ||
                    is_effectful_value(root)) {
                    continue;
                }

                std::optional<ValueId> inner_id;
                if (unit_constant(root.operands[0], phi.type)) {
                    inner_id = root.operands[1];
                } else if (unit_constant(root.operands[1], phi.type)) {
                    inner_id = root.operands[0];
                }
                if (!inner_id ||
                    use_lists.definition_block(*inner_id) != backedge) {
                    continue;
                }
                const auto& inner = function.values[inner_id->value];
                if (inner.type != phi.type) continue;
                const auto base = add_other_operand(*inner_id, phi_id);
                if (!base || function.values[base->value].type != phi.type) {
                    continue;
                }
                const auto& uses = use_lists.uses(*inner_id);
                if (uses.size() != 1 || !uses.front().user ||
                    *uses.front().user != root_id ||
                    uses.front().kind != UseKind::Operand) {
                    continue;
                }
                candidates.push_back(
                    {root_id, *inner_id, *base, position});
            }
            if (candidates.empty()) continue;

            const auto next_position = std::find(
                block.values.begin(), block.values.end(), next_id);
            if (next_position == block.values.end()) continue;
            const auto earliest = std::min_element(
                candidates.begin(), candidates.end(),
                [](const Candidate& left, const Candidate& right) {
                    return left.position < right.position;
                })->position;
            const auto current_next = static_cast<std::size_t>(
                std::distance(block.values.begin(), next_position));
            if (current_next > earliest) {
                bool operands_available = true;
                for (const auto operand :
                     function.values[next_id.value].operands) {
                    const auto definition =
                        use_lists.definition_block(operand);
                    if (definition != backedge) continue;
                    const auto operand_position = std::find(
                        block.values.begin(), block.values.end(), operand);
                    if (operand_position == block.values.end() ||
                        static_cast<std::size_t>(std::distance(
                            block.values.begin(), operand_position)) >=
                            earliest) {
                        operands_available = false;
                        break;
                    }
                }
                if (!operands_available) continue;
                block.values.erase(std::next(
                    block.values.begin(),
                    static_cast<std::ptrdiff_t>(current_next)));
                block.values.insert(
                    std::next(block.values.begin(),
                              static_cast<std::ptrdiff_t>(earliest)),
                    next_id);
            }

            for (const auto& candidate : candidates) {
                function.values[candidate.root.value].operands = {
                    candidate.base, next_id};
                rewritten_roots.insert(candidate.root.value);
                changed = true;
            }
        }
    }
    return changed;
}

} // namespace

// An additive recurrence, often exposed by unrolling, such as
//
//     sum = (((sum + a) + b) + c) + d
//
// retains one recurrence dependency for every cloned iteration.  For modulo
// unsigned addition, form the independent contribution first and update the
// loop-carried phi once.  Restrict flattening to single-use nodes in the
// backedge block: intermediate values observed by another expression or side
// effect keep their original evaluation graph.  Signed addition is excluded
// because reassociation could introduce overflow into a source execution that
// did not previously overflow.
bool rebalance_unsigned_add_recurrences(
    ManagedFunction& function, const hir::Module& hir_module,
    const CompilerOptions& options, const UseLists& use_lists) {
    struct Candidate {
        ValueId phi;
        std::size_t incoming_index{};
        BlockId backedge;
        hir::TypeId type;
        SourceLocation location;
        std::vector<ValueId> terms;
    };

    std::vector<Candidate> candidates;
    for (const auto& block : function.blocks) {
        for (const auto phi_id : block.values) {
            const auto& phi = function.values[phi_id.value];
            if (phi.kind != ValueKind::Phi ||
                !unsigned_integer_type(hir_module, phi.type)) {
                continue;
            }
            for (std::size_t incoming_index = 0;
                 incoming_index < phi.incoming.size(); ++incoming_index) {
                const auto& incoming = phi.incoming[incoming_index];
                const auto incoming_definition =
                    use_lists.definition_block(incoming.value);
                if (!incoming_definition ||
                    *incoming_definition != incoming.predecessor) {
                    continue;
                }
                // Store-heavy unrolled loops already keep the stored value,
                // address, and recurrence live together.  Balancing a second
                // reduction there lengthens all contribution live ranges and
                // commonly trades one dependency chain for spills.  Read-only
                // gather/reduction loops have the memory-level parallelism
                // this transform is intended to expose.
                const auto& backedge_block =
                    function.blocks[incoming.predecessor.value];
                const bool writes_memory = std::any_of(
                    backedge_block.values.begin(), backedge_block.values.end(),
                    [&](ValueId id) {
                        const auto kind = function.values[id.value].kind;
                        return kind == ValueKind::Store ||
                               kind == ValueKind::PointerStore ||
                               kind == ValueKind::GlobalStore ||
                               kind == ValueKind::Atomic;
                    });
                if (writes_memory) continue;
                // The guarded group sends its updated sum to the latch
                // PHI and to the scalar tail on separate outgoing edges.
                const bool shared_result = block.id == incoming.predecessor &&
                    backedge_block.terminator.kind == TerminatorKind::ConditionalBranch &&
                    std::ranges::all_of(use_lists.uses(incoming.value), [&](const ValueUse& use) {
                        return use.kind == UseKind::PhiIncoming &&
                            function.values[use.user->value].incoming[use.index].predecessor ==
                                incoming.predecessor;
                    });
                std::vector<ValueId> leaves;
                bool valid = true;
                const auto flatten = [&](const auto& self, ValueId id,
                                         unsigned depth) -> void {
                    if (!valid) return;
                    if (depth >= 64 || id.value >= function.values.size()) {
                        valid = false;
                        return;
                    }
                    if (id == phi_id) {
                        leaves.push_back(id);
                        return;
                    }
                    const auto& value = function.values[id.value];
                    const auto definition = use_lists.definition_block(id);
                    const bool local_single_use =
                        definition && *definition == incoming.predecessor &&
                        (use_lists.uses(id).size() == 1 || (depth == 0 && shared_result));
                    if (local_single_use && value.kind == ValueKind::Binary &&
                        value.binary == BinaryOperation::Add &&
                        value.type == phi.type && value.operands.size() == 2 &&
                        !is_effectful_value(value)) {
                        self(self, value.operands[0], depth + 1U);
                        self(self, value.operands[1], depth + 1U);
                        return;
                    }
                    leaves.push_back(id);
                };
                flatten(flatten, incoming.value, 0);
                if (!valid ||
                    std::count(leaves.begin(), leaves.end(), phi_id) != 1) {
                    continue;
                }
                std::erase(leaves, phi_id);
                if (leaves.size() < 2) continue;

                // Reassociation shortens the loop-carried dependency by one
                // add per independent term, but every term then remains live
                // until the contribution tree is complete. Blend the two
                // costs continuously: a load/store RISC endpoint prefers the
                // original short live ranges, while a CISC/OoO endpoint can
                // profit from the shallower recurrence. Wider-than-register
                // values pay proportionally more pressure.
                const auto balance =
                    std::min(options.risc_cisc_balance, 100U);
                const auto blended = [&](unsigned risc, unsigned cisc) {
                    return static_cast<std::uint64_t>(risc) *
                               (100U - balance) +
                           static_cast<std::uint64_t>(cisc) * balance;
                };
                const auto independent_terms = leaves.size() - 1U;
                const auto pressure_units = std::max(
                    1U, (type_bits(hir_module, phi.type) + 63U) / 64U);
                const auto dependency_benefit =
                    independent_terms * blended(1U, 3U);
                const auto live_range_cost = independent_terms *
                    pressure_units * blended(3U, 1U);
                if (dependency_benefit <= live_range_cost) continue;

                std::sort(leaves.begin(), leaves.end(),
                          [](ValueId left, ValueId right) {
                              return left.value < right.value;
                          });
                candidates.push_back(
                    {phi_id, incoming_index, incoming.predecessor, phi.type,
                     function.values[incoming.value.value].location,
                     std::move(leaves)});
            }
        }
    }

    for (auto& candidate : candidates) {
        const auto append_add = [&](ValueId left, ValueId right) {
            ManagedValue addition;
            addition.location = candidate.location;
            addition.type = candidate.type;
            addition.kind = ValueKind::Binary;
            addition.binary = BinaryOperation::Add;
            addition.operands = {left, right};
            const ValueId id{
                static_cast<std::uint32_t>(function.values.size())};
            addition.id = id;
            function.values.push_back(std::move(addition));
            function.blocks[candidate.backedge.value].values.push_back(id);
            return id;
        };

        const auto& latch = function.blocks[candidate.backedge.value].values;
        const auto end = latch.size();
        auto layer = std::move(candidate.terms);
        while (layer.size() > 1) {
            std::vector<ValueId> next;
            next.reserve((layer.size() + 1U) / 2U);
            for (std::size_t index = 0; index < layer.size(); index += 2U) {
                if (index + 1U == layer.size()) {
                    next.push_back(layer[index]);
                } else {
                    next.push_back(append_add(layer[index], layer[index + 1U]));
                }
            }
            layer = std::move(next);
        }
        const auto root = append_add(candidate.phi, layer.front());
        auto& edge = function.values[candidate.phi.value].incoming[candidate.incoming_index];
        const auto old = edge.value;
        if (old.value >= use_lists.value_count()) continue;
        delay_debug_assignment(function, function.blocks[candidate.backedge.value], end, old, root);
        for (const auto& use : use_lists.uses(old))
            function.values[use.user->value].incoming[use.index].value = root;
    }
    return !candidates.empty();
}

// Balance modular sums by their distance from the carried PHI. Independent
// terms combine first; shorter carried paths then meet the longer paths.
bool rebalance_recurrence_expressions(
    ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    std::span<const CanonicalLoop> loops) {
    // This is the existing recurrence pressure blend at native width:
    // dependency benefit (1, 3) must exceed live-range cost (3, 1).
    const auto balance = std::min(options.risc_cisc_balance, 100U);
    if ((100U - balance) + 3U * balance <=
        3U * (100U - balance) + balance) return false;
    std::optional<UseLists> use_lists;
    bool changed = false;
    for (const auto& loop : loops) {
        const auto header_values = function.blocks[loop.header.value].values;
        for (const auto phi_id : header_values) {
            const auto phi = function.values[phi_id.value];
            const auto domain = modular_multiply_type(hir_module, phi.type);
            const auto bits = type_bits(hir_module, phi.type);
            if (phi.kind != ValueKind::Phi || !domain ||
                (!unsigned_integer_type(hir_module, phi.type) && !options.wrapv) ||
                bits > subtarget.integer_register_bits()) continue;
            for (std::size_t edge = 0; edge < phi.incoming.size(); ++edge) {
                const auto incoming = phi.incoming[edge];
                if (!loop.blocks.contains(incoming.predecessor.value)) continue;
                if (!use_lists) use_lists.emplace(function);
                const auto initial_path = recurrence_path_values(
                    function, loop, phi_id, incoming.value, *use_lists);
                std::vector<std::uint32_t> members(loop.blocks.begin(), loop.blocks.end());
                std::sort(members.begin(), members.end());
                std::vector<ValueId> roots;
                for (const auto block : members) {
                    for (const auto id : function.blocks[block].values)
                        if (initial_path.contains(id.value)) roots.push_back(id);
                }
                for (const auto root : roots) {
                    const auto source = function.values[root.value];
                    if (source.kind != ValueKind::Binary ||
                        (source.binary != BinaryOperation::Add &&
                         source.binary != BinaryOperation::Subtract) ||
                        type_bits(hir_module, source.type) != bits ||
                        (!unsigned_integer_type(hir_module, source.type) &&
                         !options.wrapv)) continue;
                    if (!use_lists) use_lists.emplace(function);
                    const auto& uses = *use_lists;
                    const auto root_block = *uses.definition_block(root);
                    const auto path = recurrence_path_values(
                        function, loop, phi_id, incoming.value, uses);
                    if (!path.contains(root.value)) continue;
                    std::unordered_map<std::uint32_t, std::optional<unsigned>> memo;
                    const auto latency = [&](const auto& self, ValueId id)
                        -> std::optional<unsigned> {
                        if (id == phi_id || !path.contains(id.value)) return 0;
                        if (const auto found = memo.find(id.value);
                            found != memo.end()) return found->second;
                        const auto& value = function.values[id.value];
                        if (type_bits(hir_module, value.type) != bits) {
                            return memo[id.value] = std::nullopt;
                        }
                        unsigned longest = 0;
                        for (const auto operand : value.operands) {
                            const auto cost = self(self, operand);
                            if (!cost) return memo[id.value] = std::nullopt;
                            longest = std::max(longest, *cost);
                        }
                        if (value.kind == ValueKind::Cast &&
                            value.cast == CastOperation::Reinterpret) {
                            return memo[id.value] = longest;
                        }
                        std::optional<CostedIntegerOperation> operation;
                        IntegerOperationCostQuery query{bits, false};
                        if (value.kind == ValueKind::Binary) {
                            switch (value.binary) {
                            case BinaryOperation::Add:
                                operation = CostedIntegerOperation::Add;
                                break;
                            case BinaryOperation::Subtract:
                                operation = CostedIntegerOperation::Subtract;
                                break;
                            case BinaryOperation::Multiply:
                                operation = CostedIntegerOperation::Multiply;
                                query.is_signed = !unsigned_integer_type(
                                    hir_module, value.type);
                                if (options.peephole2) {
                                    for (const auto operand : value.operands) {
                                        const auto constant = folded_integer_constant(
                                            function, hir_module, operand);
                                        if (constant) query.immediate = constant->low;
                                    }
                                }
                                break;
                            case BinaryOperation::ShiftLeft: {
                                operation = CostedIntegerOperation::ShiftLeft;
                                const auto amount = folded_integer_constant(
                                    function, hir_module, value.operands[1]);
                                if (amount) query.immediate = amount->low % bits;
                                break;
                            }
                            default: break;
                            }
                        }
                        if (value.kind == ValueKind::Unary &&
                            value.unary == UnaryOperation::Negate) {
                            operation = CostedIntegerOperation::Negate;
                        }
                        if (!operation) return memo[id.value] = std::nullopt;
                        const auto cost = subtarget.integer_operation_cost(
                            *operation, query);
                        return memo[id.value] = cost
                            ? std::optional{longest + *cost} : std::nullopt;
                    };
                    const auto original_latency = latency(latency, root);
                    if (!original_latency) continue;
                    struct Node {
                        ValueId value;
                        bool subtract{};
                        bool carried{};
                        unsigned latency{};
                        std::optional<std::pair<std::size_t, std::size_t>> children;
                    };
                    std::vector<Node> nodes;
                    const auto flatten = [&](const auto& self, ValueId id,
                                             bool subtract, unsigned depth) -> void {
                        const auto& value = function.values[id.value];
                        const bool local = uses.definition_block(id) ==
                                root_block &&
                            (id == root || uses.uses(id).size() == 1) &&
                            !is_effectful_value(value) &&
                            type_bits(hir_module, value.type) == bits &&
                            (unsigned_integer_type(hir_module, value.type) ||
                             (options.wrapv && modular_multiply_type(
                                 hir_module, value.type)));
                        if (depth < 64 && local && value.kind == ValueKind::Cast &&
                            value.cast == CastOperation::Reinterpret) {
                            self(self, value.operands.front(), subtract, depth + 1U);
                        } else if (depth < 64 && local && value.kind == ValueKind::Binary &&
                                   (value.binary == BinaryOperation::Add ||
                                    value.binary == BinaryOperation::Subtract)) {
                            self(self, value.operands[0], subtract, depth + 1U);
                            self(self, value.operands[1], subtract !=
                                 (value.binary == BinaryOperation::Subtract), depth + 1U);
                        } else {
                            nodes.push_back({id, subtract, path.contains(id.value),
                                             *latency(latency, id), std::nullopt});
                        }
                    };
                    flatten(flatten, root, false, 0);
                    if (nodes.size() < 3) continue;
                    std::vector<std::size_t> layer;
                    for (std::size_t i = 0; i < nodes.size(); ++i) layer.push_back(i);
                    bool valid = true;
                    while (layer.size() > 1) {
                        std::stable_sort(layer.begin(), layer.end(),
                            [&](std::size_t a, std::size_t b) {
                                return std::pair{nodes[a].carried, nodes[a].latency} <
                                       std::pair{nodes[b].carried, nodes[b].latency};
                            });
                        auto a = layer[0];
                        auto b = layer[1];
                        const bool subtract = nodes[a].subtract == nodes[b].subtract
                            ? nodes[a].subtract : false;
                        const bool difference = nodes[a].subtract != nodes[b].subtract;
                        if (difference && nodes[a].subtract) std::swap(a, b);
                        const auto cost = subtarget.integer_operation_cost(
                            difference ? CostedIntegerOperation::Subtract
                                       : CostedIntegerOperation::Add,
                            {bits, false});
                        if (!cost) { valid = false; break; }
                        const bool carried = nodes[a].carried || nodes[b].carried;
                        nodes.push_back({{}, subtract, carried,
                            carried ? std::max(nodes[a].latency, nodes[b].latency) +
                                          *cost : 0U,
                            std::pair{a, b}});
                        layer.erase(layer.begin(), layer.begin() + 2);
                        layer.push_back(nodes.size() - 1U);
                    }
                    if (!valid || nodes.back().subtract ||
                        nodes.back().latency >= *original_latency) continue;
                    std::vector<ValueId> added;
                    const auto append = [&](ManagedValue value) {
                        value.id = {static_cast<std::uint32_t>(function.values.size())};
                        value.type = *domain;
                        value.location = source.location;
                        value.inline_site = source.inline_site;
                        function.values.push_back(std::move(value));
                        const auto id = function.values.back().id;
                        added.push_back(id);
                        return id;
                    };
                    for (auto& node : nodes) {
                        if (!node.children) {
                            if (function.values[node.value.value].type == *domain) continue;
                            node.value = append(make_cast(function, hir_module, *domain,
                                                          CastOperation::Reinterpret, node.value));
                        } else {
                            const auto [a, b] = *node.children;
                            ManagedValue sum;
                            sum.kind = ValueKind::Binary;
                            sum.binary = nodes[a].subtract != nodes[b].subtract
                                ? BinaryOperation::Subtract : BinaryOperation::Add;
                            sum.operands = {nodes[a].value, nodes[b].value};
                            if (&node == &nodes.back() && source.type == *domain) {
                                auto& replacement = function.values[root.value];
                                replacement.binary = sum.binary;
                                replacement.operands = std::move(sum.operands);
                                node.value = root;
                            } else {
                                node.value = append(std::move(sum));
                            }
                        }
                    }
                    if (source.type != *domain) {
                        auto& replacement = function.values[root.value];
                        replacement.kind = ValueKind::Cast;
                        replacement.cast = CastOperation::Reinterpret;
                        replacement.operands = {nodes.back().value};
                    }
                    auto& values = function.blocks[root_block.value].values;
                    const auto position = std::find(values.begin(), values.end(), root);
                    values.insert(position, added.begin(), added.end());
                    use_lists.reset();
                    changed = true;
                }
            }
        }
    }
    return changed;
}

namespace {

std::optional<std::uint64_t> constant_u64(
    const ManagedFunction& function, ValueId id) {
    if (id.value >= function.values.size()) return std::nullopt;
    const auto& value = function.values[id.value];
    if (value.kind != ValueKind::ConstantInteger ||
        value.integer_high != 0) {
        return std::nullopt;
    }
    return value.integer;
}

} // namespace

std::optional<std::uint64_t> affine_phi_offset(
    const ManagedFunction& function, ValueId value_id, ValueId phi,
    std::uint64_t maximum_offset) {
    if (value_id == phi) return 0;
    if (value_id.value >= function.values.size()) return std::nullopt;
    const auto& value = function.values[value_id.value];
    if (value.kind != ValueKind::Binary ||
        value.binary != BinaryOperation::Add ||
        value.operands.size() != 2) {
        return std::nullopt;
    }
    std::optional<ValueId> constant;
    if (value.operands[0] == phi) constant = value.operands[1];
    else if (value.operands[1] == phi) constant = value.operands[0];
    if (!constant) return std::nullopt;
    const auto offset = constant_u64(function, *constant);
    if (!offset || *offset > maximum_offset) return std::nullopt;
    return offset;
}

namespace {

bool value_used_outside(
    const ManagedFunction& function, ValueId sought,
    const std::unordered_set<std::uint32_t>& ignored_users) {
    for (const auto& value : function.values) {
        if (ignored_users.contains(value.id.value)) continue;
        if (std::find(value.operands.begin(), value.operands.end(), sought) !=
                value.operands.end() ||
            std::any_of(
                value.call_arguments.begin(), value.call_arguments.end(),
                [&](const CallArgument& argument) {
                    return argument.value == sought;
                }) ||
            std::any_of(
                value.incoming.begin(), value.incoming.end(),
                [&](const PhiIncoming& incoming) {
                    return incoming.value == sought;
                })) {
            return true;
        }
    }
    return std::any_of(
        function.blocks.begin(), function.blocks.end(),
        [&](const ManagedBlock& block) {
            return block.terminator.value == sought;
        });
}

bool promote_native_induction_views(
    ManagedFunction& function, const hir::Module& hir_module,
    unsigned native_integer_bits, std::span<const CanonicalLoop> loops) {
    const auto native_kind = [&]() -> std::optional<BuiltinType> {
        switch (native_integer_bits) {
        case 32: return BuiltinType::U32;
        case 64: return BuiltinType::U64;
        case 128: return BuiltinType::U128;
        default: return std::nullopt;
        }
    }();
    if (!native_kind) return false;
    const auto native_type = hir_module.builtin(*native_kind);
    if (!native_type) return false;

    const auto definitions = value_definition_blocks(function);
    std::unordered_set<std::uint32_t> removed;
    std::vector<ValueId> possibly_dead_affine_values;
    bool changed = false;

    const auto append = [&](BlockId block, ManagedValue value,
                            std::optional<ValueId> before = std::nullopt,
                            bool phi_position = false) {
        const ValueId id{
            static_cast<std::uint32_t>(function.values.size())};
        value.id = id;
        function.values.push_back(std::move(value));
        auto& values = function.blocks[block.value].values;
        auto position = values.end();
        if (before) position = std::find(values.begin(), values.end(), *before);
        else if (phi_position) {
            position = std::find_if(
                values.begin(), values.end(), [&](ValueId candidate) {
                    return function.values[candidate.value].kind !=
                           ValueKind::Phi;
                });
        }
        values.insert(position, id);
        return id;
    };

    struct View {
        ValueId cast;
        ValueId source;
        BlockId block;
        std::uint64_t offset{};
    };

    for (const auto& loop : loops) {
        if (loop.header.value >= function.blocks.size() ||
            loop.preheader.value >= function.blocks.size()) {
            continue;
        }
        const auto& header = function.blocks[loop.header.value];
        if (header.predecessors.size() != 2 ||
            header.terminator.kind != TerminatorKind::ConditionalBranch ||
            !header.terminator.value ||
            !loop.blocks.contains(header.terminator.successors[0].value) ||
            loop.blocks.contains(header.terminator.successors[1].value)) {
            continue;
        }
        const auto condition_id = *header.terminator.value;
        if (condition_id.value >= function.values.size()) continue;
        const auto condition = function.values[condition_id.value];

        std::vector<ValueId> phis;
        for (const auto id : header.values) {
            if (function.values[id.value].kind == ValueKind::Phi) {
                phis.push_back(id);
            }
        }
        for (const auto phi_id : phis) {
            const auto& phi = function.values[phi_id.value];
            const auto source_bits = type_bits(hir_module, phi.type);
            if (!unsigned_integer_type(hir_module, phi.type) ||
                source_bits == 0 || source_bits >= native_integer_bits ||
                phi.incoming.size() != 2 ||
                condition.kind != ValueKind::Binary ||
                (condition.binary != BinaryOperation::UnsignedLess &&
                 condition.binary != BinaryOperation::NotEqual) ||
                condition.operands.size() != 2 ||
                condition.operands[0] != phi_id) {
                continue;
            }

            const auto outside = std::find_if(
                phi.incoming.begin(), phi.incoming.end(),
                [&](const PhiIncoming& incoming) {
                    return incoming.predecessor == loop.preheader;
                });
            const auto inside = std::find_if(
                phi.incoming.begin(), phi.incoming.end(),
                [&](const PhiIncoming& incoming) {
                    return loop.blocks.contains(incoming.predecessor.value) &&
                           incoming.predecessor != loop.preheader;
                });
            if (outside == phi.incoming.end() ||
                inside == phi.incoming.end() ||
                outside == inside || inside->value.value >= function.values.size() ||
                inside->value.value >= definitions.size() ||
                definitions[inside->value.value] != inside->predecessor) {
                continue;
            }
            const auto initial = constant_u64(function, outside->value);
            if (!initial || *initial != 0) continue;

            const auto& update = function.values[inside->value.value];
            if (update.kind != ValueKind::Binary ||
                update.binary != BinaryOperation::Add ||
                update.operands.size() != 2) {
                continue;
            }
            std::optional<ValueId> step_id;
            if (update.operands[0] == phi_id) step_id = update.operands[1];
            else if (update.operands[1] == phi_id) step_id = update.operands[0];
            if (!step_id) continue;
            const auto step = constant_u64(function, *step_id);
            if (!step || *step == 0 || *step >
                    (source_bits == 64
                         ? std::numeric_limits<std::uint64_t>::max()
                         : (std::uint64_t{1} << source_bits) - 1U)) {
                continue;
            }

            // A unit recurrence guarded by phi < bound, or by phi != bound
            // for a bound fixed before the loop, stays at least one step
            // below the bound in every pass. For an unrolled power-of-two
            // recurrence, require the loop limit to have the corresponding
            // low bits cleared. Only the continuing edge proves that
            // phi + step still fits. In the header, phi is a multiple
            // of step, so smaller offsets fit even on the exit test.
            if (condition.binary == BinaryOperation::NotEqual) {
                const auto bound_id = condition.operands[1];
                if (bound_id.value >= definitions.size()) continue;
                const auto defined = definitions[bound_id.value];
                if (!constant_u64(function, bound_id) &&
                    (!defined || loop.blocks.contains(defined->value))) {
                    continue;
                }
            }
            if (*step > 1) {
                if (!std::has_single_bit(*step)) continue;
                const auto bound_id = condition.operands[1];
                if (bound_id.value >= function.values.size()) continue;
                const auto& bound = function.values[bound_id.value];
                if (bound.kind != ValueKind::Binary ||
                    bound.binary != BinaryOperation::BitAnd ||
                    bound.operands.size() != 2) {
                    continue;
                }
                std::optional<std::uint64_t> mask;
                if (const auto left = constant_u64(
                        function, bound.operands[0])) mask = left;
                if (!mask) {
                    if (const auto right = constant_u64(
                            function, bound.operands[1])) mask = right;
                }
                if (!mask || (*mask & (*step - 1U)) != 0) continue;
            }

            std::vector<View> views;
            std::optional<hir::TypeId> view_type;
            for (const auto block_value : loop.blocks) {
                if (block_value >= function.blocks.size()) continue;
                for (const auto id : function.blocks[block_value].values) {
                    const auto& value = function.values[id.value];
                    if (value.kind != ValueKind::Cast ||
                        value.cast != CastOperation::ZeroExtend ||
                        type_bits(hir_module, value.type) !=
                            native_integer_bits ||
                        !unsigned_integer_type(hir_module, value.type) ||
                        value.operands.size() != 1) {
                        continue;
                    }
                    if (view_type && value.type != *view_type) continue;
                    const auto offset = affine_phi_offset(
                        function, value.operands[0], phi_id, *step);
                    if (!offset || (block_value == loop.header.value && *offset == *step)) continue;
                    if (!view_type) view_type = value.type;
                    views.push_back(
                        {id, value.operands[0], BlockId{block_value}, *offset});
                }
            }
            if (views.empty()) continue;

            const auto phi_location = phi.location;
            const auto update_location = update.location;
            const auto backedge = inside->predecessor;

            ManagedValue zero;
            zero.location = phi_location;
            zero.type = *view_type;
            zero.kind = ValueKind::ConstantInteger;
            const auto wide_initial = append(loop.preheader, std::move(zero));

            ManagedValue wide_step;
            wide_step.location = update_location;
            wide_step.type = *view_type;
            wide_step.kind = ValueKind::ConstantInteger;
            wide_step.integer = *step;
            const auto wide_step_id =
                append(loop.preheader, std::move(wide_step));

            ManagedValue wide_phi;
            wide_phi.location = phi_location;
            wide_phi.type = *view_type;
            wide_phi.kind = ValueKind::Phi;
            wide_phi.incoming = {
                {loop.preheader, wide_initial},
                {backedge, ValueId{}}};
            const auto wide_phi_id =
                append(loop.header, std::move(wide_phi), std::nullopt, true);

            ManagedValue wide_update;
            wide_update.location = update_location;
            wide_update.type = *view_type;
            wide_update.kind = ValueKind::Binary;
            wide_update.binary = BinaryOperation::Add;
            wide_update.operands = {wide_phi_id, wide_step_id};
            const auto wide_update_id =
                append(backedge, std::move(wide_update));
            function.values[wide_phi_id.value].incoming[1].value =
                wide_update_id;

            std::unordered_map<std::uint64_t, ValueId> offsets;
            for (const auto& view : views) {
                auto replacement = wide_phi_id;
                if (view.offset != 0) {
                    auto constant = offsets.find(view.offset);
                    if (constant == offsets.end()) {
                        ManagedValue offset;
                        offset.location =
                            function.values[view.cast.value].location;
                        offset.type = *view_type;
                        offset.kind = ValueKind::ConstantInteger;
                        offset.integer = view.offset;
                        constant = offsets.emplace(
                            view.offset,
                            append(loop.preheader, std::move(offset))).first;
                    }
                    ManagedValue derived;
                    derived.location =
                        function.values[view.cast.value].location;
                    derived.type = *view_type;
                    derived.kind = ValueKind::Binary;
                    derived.binary = BinaryOperation::Add;
                    derived.operands = {wide_phi_id, constant->second};
                    replacement = append(
                        view.block, std::move(derived), view.cast);
                }
                replace_value_uses(function, view.cast, replacement);
                removed.insert(view.cast.value);
                if (view.source != phi_id) {
                    possibly_dead_affine_values.push_back(view.source);
                }
            }
            changed = true;
        }
    }

    if (!changed) return false;
    for (const auto candidate : possibly_dead_affine_values) {
        if (!value_used_outside(function, candidate, removed)) {
            removed.insert(candidate.value);
        }
    }
    for (auto& block : function.blocks) {
        std::erase_if(block.values, [&](ValueId id) {
            return removed.contains(id.value);
        });
    }
    compact_managed_values(function);
    return true;
}

} // namespace

bool reassociate_unit_recurrence_adds(
    ManagedFunction& function, const hir::Module& hir_module,
    std::span<const CanonicalLoop> loops, const UseLists& use_lists) {
    return reassociate_unit_recurrence_adds_impl(
        function, hir_module, loops, use_lists);
}

bool promote_native_induction_views(ManagedModule& module,
                                    const hir::Module& hir_module,
                                    unsigned native_integer_bits, unsigned jobs) {
    FunctionPassManager pipeline;
    pipeline.add(
        PassId::NativeInductionViewPromotion,
        [&](ManagedFunction& function, FunctionAnalysisManager& analyses) {
            const auto bits = function.target_override
                ? function.target_override->selected_integer_bits() : native_integer_bits;
            if (bits <= hir_module.address_bits) return PassResult::unchanged();
            const bool changed = promote_native_induction_views(
                function, hir_module, bits, analyses.loops().canonical_loops());
            return changed ? PassResult::changed_values()
                           : PassResult::unchanged();
        });
    return pipeline.run(module, {}, jobs);
}

} // namespace cross::mir
