// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_transform.hpp"
#include "common/control_flow.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// Sample profiles record blocks. Use the same flow inference as the
// profile loader to recover edge counts, including edges into joins.
EdgeCounts profiled_edges(const machine::Function& function) {
    EdgeCounts edges;
    if (std::ranges::none_of(function.blocks, [](const auto& block) {
            return block.count.has_value();
        })) return edges;
    std::vector<std::optional<std::uint64_t>> counts;
    for (const auto& block : function.blocks) counts.push_back(block.sampled_executions());
    infer_block_counts(function.blocks.size(), [&](auto id) -> const auto& {
        return function.blocks[id].successors;
    }, counts, &edges);
    return edges;
}

double edge_probability(const EdgeCounts& edges, const machine::Block& source,
                        machine::BlockId target) {
    if (source.successors.size() < 2) return 1;
    if (source.id.value < edges.size()) {
        double total = 0;
        std::uint64_t selected = 0;
        for (const auto& [id, hits] : edges[source.id.value]) {
            total += static_cast<double>(hits);
            if (id == target.value) selected = hits;
        }
        if (total > 0) return static_cast<double>(selected) / total;
    }
    return 1.0 / static_cast<double>(source.successors.size());
}

bool MachineLowerer::layout_blocks(machine::Function& function) {
    if (!options_.reorder_blocks) return false;
    std::optional<bool> frameless;
    native::SkippedCode skipped;
    skipped.operations = [&](const machine::Block& block) {
        return static_cast<std::size_t>(std::ranges::count_if(block.instructions, [&](const auto& op) {
            return op.kind != machine::InstructionKind::Branch && !phi_instruction(op) &&
                !frame_schedule_silent(function, op);
        }));
    };
    for (const auto& cache : subtarget_.caches()) {
        if (cache.level == 1 && cache.kind == CacheKind::Instruction)
            skipped.line = static_cast<std::size_t>(cache.line / 4);
    }
    const bool naked = hir_.function(function.source).naked;
    return native::schedule_block_layout(function, options_.optimize_for, {
        .keeps_place = [&](machine::BlockId block) {
            return naked && std::any_of(
                function.labels.begin(), function.labels.end(),
                [&](const machine::Function::LocalLabel& label) {
                    return label.block == block;
                });
        },
        .late_conditional_back_edges = true,
        .preferred_fallthrough = [&](const machine::Block& source, const EdgeCounts& odds) {
            return slot_fallthrough(function, source, odds);
        },
        .price_fallthroughs = [&](const auto& source, const auto& arm, const auto& join, auto& gain) {
            price_join_slots(function, source, arm, join, gain, frameless);
        },
        .skipped = skipped,
    });
}

void MachineLowerer::price_join_slots(const machine::Function& function, const machine::Block& source,
                      const machine::Block& arm, const machine::Block& join,
                      native::GuardedArmFallthroughs& gain, std::optional<bool>& frameless) const {
    using Kind = machine::InstructionKind;
    if (!options_.delayed_branch || !subtarget_.has_feature(Feature::BranchLikely) || naked_ ||
        arm.instructions.empty() || source.instructions.empty() || join.instructions.empty() ||
        arm.instructions.back().kind != Kind::Branch || function.frame.begins_at(arm.id))
        return;
    const auto& branch = source.instructions.back();
    if (branch.kind != Kind::ConditionalBranch || branch.condition_predicate == Opcode::Machine ||
        branch.delay_slot) return;
    const auto silent = [&](const auto& op) { return frame_schedule_silent(function, op); };
    const auto donor = std::ranges::find_if_not(arm.instructions, silent);
    if (donor == arm.instructions.end() || (!donor->may_load && !donor->may_store) ||
        donor->frame_effect || !slot_candidate(*donor, !branch.has_side_effects)) return;

    // Forwarding the entire arm also requires a copy-free exit.
    // A join PHI can become a move in the out-of-line jump's slot.
    const auto last = join.instructions.end() - 1;
    const auto no_word = [&](const auto& op) { return phi_instruction(op) || silent(op); };
    const auto first = std::find_if_not(join.instructions.begin(), last, no_word);
    const bool one_word = first != last && std::all_of(first + 1, last, no_word);
    const bool return_body = last->kind == Kind::Return &&
        (first == last || (one_word && first->kind == Kind::Copy && first->defs.size() == 1 &&
         std::ranges::find(last->uses, first->defs.front()) != last->uses.end()));
    // A shared epilogue with a frame restore cannot be duplicated as
    // a bare return. At this stage even an ordinary call can require
    // saving the return address. Check once for all joins in the function.
    if (return_body && !frameless.has_value()) {
        frameless = !function.frame.dynamic_stack && !function.frame.local_size &&
            std::ranges::none_of(function.blocks, [](const auto& block) {
                return std::ranges::any_of(block.instructions, [](const auto& op) {
                    return op.kind == Kind::Call && !op.tail_transfer;
                });
            });
    }
    const bool returns = return_body && *frameless;
    const bool forwards = std::all_of(donor + 1, arm.instructions.end() - 1, silent) &&
        std::none_of(join.instructions.begin(), last, phi_instruction);
    if (!forwards && !returns) return;
    // In the other orientation the bypass can lend the join's first
    // operation. A lone word before a return can fill its own slot,
    // and a result copy can coalesce without issuing a word at all.
    if (first != last && !(one_word && last->kind == Kind::Return) &&
        slot_candidate(*first, !branch.has_side_effects)) return;

    // A guarded memory access can run in the taken slot alone. Check
    // whether the ordinary branch could issue an independent word in
    // its place. A local memory operation cannot cross a conflicting
    // access or a reader of its result.
    const bool empty = slot_needs_operation(source, [&](const auto& op) {
        if (!slot_candidate(op, !branch.has_side_effects)) return false;
        if (op.opcode == Opcode::Constant && !op.operands.empty()) {
            const auto* imm = std::get_if<machine::ImmediateOperand>(&op.operands.front());
            if (imm && !imm->value) return false; // An edge can use $zero.
        }
        return std::none_of(&op + 1, &branch, [&](const auto& next) {
            const bool conflict = (op.may_store && (next.may_load || next.may_store)) ||
                (op.may_load && next.may_store);
            return (conflict && (!op.memory || !next.memory || mir::may_alias(*op.memory, *next.memory))) ||
                next.kind == Kind::Call ||
                std::ranges::any_of(op.defs, [&](auto def) {
                    return std::ranges::find(next.uses, def) != next.uses.end();
                });
        });
    });
    // Displacing the donor from an otherwise empty slot costs its
    // edge's frequency. A one-word arm also forwards its jump.
    if (empty) {
        gain.entry = 0;
        if (forwards) gain.exit = 0;
    }
    // An out-of-line arm can emit a bare return directly.
    if (returns) gain.exit = 0;
}

// Estimate which arm can supply the slot before allocation. The late
// planner still checks assigned registers, frames, copies and hazards.
std::optional<machine::BlockId> MachineLowerer::slot_fallthrough(
    const machine::Function& function, const machine::Block& source,
    const EdgeCounts& odds) const {
    using Kind = machine::InstructionKind;
    if (!options_.delayed_branch || options_.optimize_for != OptimizationGoal::Speed ||
        !subtarget_.has_feature(Feature::BranchLikely) || naked_ ||
        source.instructions.empty() || source.successors.size() != 2) return std::nullopt;
    const auto& branch = source.instructions.back();
    if (branch.kind != Kind::ConditionalBranch || branch.condition_predicate == Opcode::Machine ||
        branch.delay_slot) return std::nullopt;
    const bool sampled = source.sampled_executions().value_or(0) != 0;
    const auto yes = source.successors[0], no = source.successors[1];
    using Offer = std::pair<machine::BlockId, const machine::Instruction*>;
    const auto head = [&](machine::BlockId id) -> Offer {
        for (unsigned hop = 0; hop < 2; ++hop) {
            const auto& block = function.blocks[id.value];
            if (id == source.id || id == function.entry || block.cold != source.cold ||
                function.frame.begins_at(id)) break;
            const auto first = std::ranges::find_if_not(block.instructions, [&](const auto& op) {
                return (sampled && phi_instruction(op)) || frame_schedule_silent(function, op);
            });
            if (first == block.instructions.end()) break;
            if (sampled && first->kind == Kind::Branch && block.successors.size() == 1) {
                id = block.successors.front();
                continue;
            }
            if (slot_candidate(*first, !branch.has_side_effects) && !first->frame_effect)
                return {id, &*first};
            break;
        }
        return {id, nullptr};
    };
    const auto reads = [](const machine::Instruction& op, machine::Register reg) {
        return std::ranges::find(op.uses, reg) != op.uses.end();
    };
    const auto benefit = [&](machine::BlockId id, Offer offer) {
        const auto [donor, op] = offer;
        if (!op) return std::int64_t{0};
        const auto other = id == yes ? no : yes;
        const auto& arm = function.blocks[id.value];
        const auto& alternative = function.blocks[other.value];
        if (sampled && arm.predecessors.size() == 1 &&
            arm.cold == alternative.cold) {
            if (id == donor && op->kind == Kind::Target &&
                arm.successors.size() == 1 &&
                arm.successors.front() == other &&
                alternative.predecessors.size() == 2 &&
                arm.instructions.back().kind == Kind::Branch &&
                std::none_of(arm.instructions.begin(), arm.instructions.end(),
                             [](const auto& word) { return word.kind == Kind::Call; }) &&
                std::any_of(op + 1, arm.instructions.data() + arm.instructions.size() - 1,
                            [&](const auto& word) {
                                return !frame_schedule_silent(function, word);
                            })) {
                // An out-of-line arm that cannot forward pays for a
                // jump on every visit, at least what its slot saves.
                return std::int64_t{0};
            }
            if (donor != id && op->opcode == Opcode::Constant &&
                alternative.predecessors.size() == 2 &&
                !alternative.instructions.empty() &&
                alternative.instructions.back().kind == Kind::Return) {
                // Leave the return available to the other predecessor.
                // A taken initializer would save at most one word.
                return std::int64_t{0};
            }
        }
        const auto probability = native::edge_probability(odds, source.id.value, id.value);
        if (op->may_load && (!sampled || probability < 3 * branch_certain / 4)) {
            auto gap = load_gap(subtarget_, *op, &function);
            const auto& code = function.blocks[donor.value].instructions;
            for (auto next = op + 1; gap && next != code.data() + code.size(); ++next) {
                if (frame_schedule_silent(function, *next)) continue;
                // A load with an exposed latency needs a stronger
                // bias to pay for choosing a different fallthrough.
                if (reads(*next, op->defs.front())) return std::int64_t{0};
                --gap;
            }
        }
        return likely_slot_gain(probability);
    };
    const auto left = head(yes);
    const auto right = head(no);
    const auto fills_gap = [&](machine::BlockId id, Offer offer) {
        const auto [donor, op] = offer;
        if (donor != id || !op || !carried_operation(function, *op) ||
            function.blocks[id.value].predecessors.size() != 1 || source.instructions.size() < 2) return false;
        const auto& load = source.instructions[source.instructions.size() - 2];
        return load.may_load && load.defs.size() == 1 &&
            load_latency(subtarget_, load, &function) > 1 &&
            reads(branch, load.defs.front()) && !reads(*op, load.defs.front());
    };
    // A pure operation on the fallthrough can fill a branch input
    // gap before the test. The same word in an annulled slot follows
    // the test too late to cover the load.
    const auto prefer_left = fills_gap(yes, left);
    const auto prefer_right = fills_gap(no, right);
    if (prefer_left != prefer_right) return prefer_left ? yes : no;
    // A fused floating test also needs a word between the compare
    // and branch. That word cannot fill the branch's own slot.
    const unsigned compare_gap =
        sampled && floating_predicate(decode_opcode(branch.condition_predicate));
    if (!slot_needs_operation(source, [&](const auto& op) {
            // Do not assume a store can cross loads that feed the
            // compare. The allocated scheduler checks their addresses.
            const auto end = source.instructions.data() + source.instructions.size();
            const bool after_loads = !compare_gap || !op.may_store ||
                std::none_of(&op + 1, end, [](const auto& next) { return next.may_load; });
            return slot_candidate(op, !branch.has_side_effects && after_loads);
        }, compare_gap)) return std::nullopt;
    const auto left_gain = benefit(yes, left), right_gain = benefit(no, right);
    // A hot edge with an eligible annulled slot often saves an issued
    // instruction. Do not override layout for a cold or tied offer.
    if (left_gain > 0 && left_gain > right_gain) return no;
    if (right_gain > 0 && right_gain > left_gain) return yes;
    return std::nullopt;
}

// A loop's test, and what else its latch computes, joins the block
// that falls into it when that block waits for HI or LO, or loads and
// the latch branches back to its loop's header, so that they may run
// during the wait (speed goals, -fschedule-insns). On the RSP every latch
// joins, since its words run beside vector operations in any order.
bool MachineLowerer::merge_tails(machine::Function& function) {
    const bool pairs = subtarget_.has_feature(Feature::Rsp);
    if ((!options_.schedule_insns && !pairs) || release6(subtarget_) ||
        options_.optimize_for != OptimizationGoal::Speed) {
        return false;
    }
    native::BranchTailPolicy policy;
    policy.is_phi = phi_instruction;
    policy.is_addressable = [&](machine::BlockId block) {
        return std::any_of(
            function.labels.begin(), function.labels.end(),
            [&](const machine::Function::LocalLabel& label) {
                return label.block == block;
            });
    };
    const auto headers = native::innermost_loop_headers(function);
    policy.joins = [&](const machine::Block& head, const machine::Block& tail) {
        const auto header = headers[tail.id.value];
        const bool latch =
            header && std::any_of(tail.successors.begin(), tail.successors.end(),
                                  [&](machine::BlockId successor) {
                                      return successor.value == *header;
                                  });
        return (latch && pairs) || std::any_of(
            head.instructions.begin(), head.instructions.end(),
            [&](const machine::Instruction& value) {
                return (latch && value.may_load) || hilo_split(value).has_value();
            });
    };
    return native::merge_branch_tails(function, policy);
}

bool MachineLowerer::copy_rotations(machine::Function& function) {
    if (!options_.schedule_insns || !options_.register_allocation ||
        naked_) {
        return false;
    }
    return native::copy_rotating_phis(
        function, phi_instruction,
        [this](machine::Function& target, const machine::Register& like) {
            auto copy = create_integer_temporary(target, like.mode, {},
                                                 "rotated");
            target.virtual_register_classes[copy.id] =
                target.virtual_register_classes[like.id];
            return copy;
        });
}

bool MachineLowerer::carry_operations(machine::Function& function) {
    if (!options_.schedule_insns2 ||
        !options_.register_allocation || naked_) {
        return false;
    }
    native::CarriedOperationPolicy policy;
    policy.is_phi = phi_instruction;
    policy.emits_nothing = [](const machine::Instruction& value) {
        const auto opcode = decode_opcode(value.opcode);
        return value.kind == machine::InstructionKind::Target &&
            (opcode == Opcode::LifetimeStart ||
             opcode == Opcode::LifetimeEnd ||
             opcode == Opcode::IntrinsicNoop);
    };
    policy.is_movable = [&](const machine::Instruction& value) {
        return carried_operation(function, value);
    };
    policy.slot_empty = [](const machine::Block& block) {
        return slot_needs_operation(block);
    };
    policy.phi_opcode = Opcode::Phi;
    policy.clone_register = [this](machine::Function& target,
                                   const machine::Register& like) {
        return create_integer_temporary(target, like.mode, {},
                                        "carried");
    };
    return native::carry_loop_operations(function, policy);
}

} // namespace detail

} // namespace cross::mips
