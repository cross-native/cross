// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_vector.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_if_conversion.hpp"
#include "middle/mir_inline.hpp"
#include "middle/mir_loop_memory.hpp"
#include "middle/mir_loop_vectorize.hpp"
#include "middle/mir_peel.hpp"
#include "middle/mir_simplify.hpp"
#include "middle/mir_slp_group.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

unsigned preferred_vector_bits(const Subtarget& subtarget,
                               const CompilerOptions& options,
                               bool floating, unsigned element_bits) {
    unsigned cap = std::numeric_limits<unsigned>::max();
    const auto preference =
        resolved_text(options, "m.prefer-vector-width", "none");
    if (preference != "none") {
        unsigned parsed{};
        const auto converted = std::from_chars(
            preference.data(), preference.data() + preference.size(), parsed);
        if (converted.ec == std::errc{}) cap = parsed;
    }
    unsigned result{};
    for (const auto& width : subtarget.vector_widths()) {
        if (width.bits > cap || width.bits % element_bits != 0 || width.bits / element_bits < 2 ||
            !width.supports(subtarget, floating, element_bits)) continue;
        result = std::max(result, width.bits);
    }
    return result;
}

unsigned register_lane_bytes(const Subtarget& subtarget, unsigned bytes) {
    const auto select = subtarget.target().select_vector;
    for (unsigned lane = 8; select && bytes != 0 && lane != 0; lane /= 2)
        if (select(subtarget, lane * 8U, bytes / lane, false)) return lane;
    return 0;
}

TransferVector transfer_vector(const Subtarget& subtarget, const CompilerOptions& options, bool fill) {
    TransferVector vector;
    for (unsigned lane = 64; lane >= 8 && vector.bytes == 0; lane /= 2)
        vector.bytes = preferred_vector_bits(subtarget, options, false, lane) / 8U;
    const auto lane = register_lane_bytes(subtarget, vector.bytes);
    if (fill && !lane) return {};
    vector.in_register = lane != 0;
    if (lane) vector.lane_bytes = lane;
    return vector;
}

VectorHome vector_home(const hir::Module& module, const Subtarget& subtarget, hir::TypeId vector) {
    const auto& type = module.type(vector);
    const auto select = subtarget.target().select_vector;
    if (!select || !select(subtarget, type_bits(module, *type.element), type.lanes,
                           floating_type(module, *type.element))) return VectorHome::Divided;
    const auto bits = type_bits(module, vector);
    const bool fits = type.lanes >= 2 && std::has_single_bit(bits) &&
        std::ranges::any_of(subtarget.vector_widths(), [&](const VectorWidthEntry& width) {
            return width.bits >= bits && (width.integer_feature.empty() || width.floating_feature.empty() ||
                subtarget.has_feature(width.integer_feature) || subtarget.has_feature(width.floating_feature));
        });
    return fits ? VectorHome::Register : VectorHome::Registers;
}

bool vectors_convert(const hir::Module& module, const Subtarget& subtarget, hir::TypeId left, hir::TypeId right) {
    const auto& a = module.type(left);
    const auto& b = module.type(right);
    if (type_bits(module, left) != type_bits(module, right)) return false;
    if (a.lanes == b.lanes && module.type(*a.element).builtin == module.type(*b.element).builtin) return true;
    const auto home = vector_home(module, subtarget, left);
    return home != VectorHome::Registers && home == vector_home(module, subtarget, right);
}

namespace {

// The map matchers require a cycle of straight-line code with a single
// conditional test, whose first edge stays in the loop. Merging branch
// chains cannot remove a second test. A cycle through the call can also
// get its only test from the callee.
bool possible_map_cycle(const ManagedFunction& f, BlockId start) {
    auto id = start;
    bool tested = false;
    for (auto left = f.blocks.size(); left; --left) {
        const auto& term = f.blocks[id.value].terminator;
        if (term.kind == TerminatorKind::ConditionalBranch && !tested) tested = true;
        else if (term.kind != TerminatorKind::Branch) return false;
        id = term.successors.front();
        if (id == start) return true;
    }
    return false;
}

bool possible_inline_slp(const ManagedFunction& caller, BlockId block,
                         const ManagedFunction& callee, const hir::Module& module) {
    // Only arithmetic and the optional final conversions carry the
    // source inline site into an SLP vector.
    const ManagedValue* single = nullptr;
    for (const auto& v : callee.values) {
        if (v.kind == ValueKind::Cast && (v.cast == CastOperation::FloatToSignedInteger ||
                                         v.cast == CastOperation::FloatToUnsignedInteger)) return true;
        if (!slp_operation(v, module)) continue;
        if (single) return true;
        single = &v;
    }
    if (!single) return false;

    // A lone operation needs a matching lane from the caller. Include
    // adjacent blocks that cleanup may merge into the call's block.
    const auto& site = caller.blocks[block.value];
    if (std::ranges::any_of(site.predecessors, [&](BlockId pred) {
            return caller.blocks[pred.value].terminator.kind == TerminatorKind::Branch;
        })) return true;
    for (auto left = caller.blocks.size(); left; --left) {
        const auto& bb = caller.blocks[block.value];
        for (auto id : bb.values)
            if (same_slp_operation(*single, caller.values[id.value])) return true;
        if (bb.terminator.kind != TerminatorKind::Branch) break;
        block = bb.terminator.successors.front();
    }
    return false;
}

} // namespace

bool inline_enables_pack(const ManagedFunction& caller, BlockId block, std::size_t position,
                         const ManagedFunction& callee, hir::Module& module,
                         const Subtarget& subtarget, const CompilerOptions& options) {
    // A map either spans the call site or has a loop, including
    // its output store, wholly inside the callee.
    const bool map = options.tree_loop_vectorize && (possible_map_cycle(caller, block) ||
        std::ranges::any_of(callee.blocks, [&](const ManagedBlock& bb) {
            return std::ranges::any_of(bb.values, [&](ValueId id) {
                // Byte maps and records write bytes, other maps write words.
                const auto& v = callee.values[id.value];
                if (v.kind != ValueKind::PointerStore) return false;
                const auto bits = type_bits(module, callee.values[v.operands[1].value].type);
                return bits == 8 || bits == 32;
            }) && possible_map_cycle(callee, bb.id);
        }));
    if (!map && (!options.tree_slp_vectorize || !possible_inline_slp(caller, block, callee, module)))
        return false;

    // Ask the enabled vectorizers about the actual arguments and memory
    // accesses after substitution. A pack elsewhere cannot justify this call.
    auto trial = caller;
    const auto first = trial.inline_sites.size();
    (void)inline_call(trial, block, position, callee, module);
    prune_unreachable_blocks(trial);
    compact_effects(trial);
    compact_managed_values(trial);
    if (promotes_slots(options)) promote_scalar_slots(trial, module);
    if (options.tree_cfg_cleanup) (void)merge_block_chains(trial);
    if (options.tree_copy_prop) propagate_trivial_copies(trial, module);
    if (options.tree_ccp) {
        (void)fold_constants(trial, module, options.floating_environment, subtarget.nan_encoding());
        simplify_integer_operations(trial, module, subtarget, options, false);
    }
    if (options.tree_dce) eliminate_dead_values(trial, module, options.floating_environment);

    const auto from_call = [&](ValueId id) {
        const auto site = trial.values[id.value].inline_site;
        return site && site->value >= first;
    };
    FunctionAnalysisManager analyses(trial);
    const auto& forest = analyses.loops();
    if (options.tree_loop_vectorize) {
        for (const auto& loop : forest.canonical_loops()) {
            if (std::ranges::none_of(loop.blocks, [&](auto index) {
                    return std::ranges::any_of(trial.blocks[index].values, from_call);
                })) continue;
            if (vectorize_interleaved_loops(trial, module, subtarget, options,
                                             std::span(&loop, 1), analyses.uses())) return true;
        }
    }
    if (!options.tree_slp_vectorize) return false;
    const bool native = options.emit == EmitKind::Assembly || options.emit == EmitKind::Object ||
                        options.emit == EmitKind::Link;
    for (const auto& bb : trial.blocks) {
        if (std::ranges::none_of(bb.values, from_call)) continue;
        const auto before = trial.values.size();
        if (!vectorize_slp(trial, module, subtarget, forest, options, native, bb.id)) continue;
        for (auto id : bb.values)
            if (id.value >= before && from_call(id) &&
                module.type(trial.values[id.value].type).kind == hir::Type::Kind::Vector) return true;
    }
    return false;
}

// Bound the trial by one native pack, and commit the peeled CFG only
// with its actual SLP tree.
bool peel_packed_loop(ManagedFunction& function, hir::Module& module,
                      const Subtarget& subtarget, const CompilerOptions& options,
                      const ConstantObjects* objects, const BytePointers& byte_pointers,
                      const LoopForest& forest, const DominatorTree& dominators,
                      bool native) {
    const auto* width = slp_width(subtarget);
    if (!width) return false;
    const auto definitions = value_definition_blocks(function);
    DominatingEdgeIndex edges;
    for (const auto& loop : forest.canonical_loops()) {
        const auto lanes = packed_peel_lanes(function, module, loop, *width);
        if (lanes < 2) continue;
        const auto peel = plan_complete_peel(function, module, subtarget, options,
            objects, true, options.tree_fre, dominators, definitions, loop,
            options.peel_limit * lanes, std::min(lanes, options.peel_times), false, edges);
        if (!peel || !packed_peel_shape(function, *peel)) continue;

        auto trial = function;
        const auto [first, count] = peel_completely(trial, module, *peel, nullptr, nullptr, true);
        if (count < 2) continue;
        if (options.tree_copy_prop) propagate_trivial_copies(trial, module);
        for (unsigned pass = 0; pass < std::max(1U, options.ccp_rounds); ++pass) {
            bool folded = fold_constants(trial, module, options.floating_environment, subtarget.nan_encoding());
            if (objects && fold_constant_object_reads(trial, module, *objects, subtarget.target())) folded = true;
            if (!folded) break;
        }
        const auto remaining = trial.blocks.size() - count + 1;
        (void)merge_block_chains(trial, ChainMerge::All, std::span(trial.blocks).subspan(first, count));
        if (trial.blocks.size() != remaining) continue;
        const BlockId packed{first};
        if (options.tree_fre) {
            eliminate_fully_redundant_expressions(trial, module, subtarget, options, byte_pointers);
            const auto room = call_register_room(trial, module, subtarget, options);
            if (forward_memory_values(trial, module, subtarget, nullptr, &room))
                eliminate_fully_redundant_expressions(trial, module, subtarget, options, byte_pointers);
        }
        eliminate_dead_values(trial, module, options.floating_environment);
        const DominatorTree trial_dom(trial);
        const LoopForest trial_forest(trial, trial_dom);
        if (!vectorize_slp(trial, module, subtarget, trial_forest, options, native, packed)) continue;
        eliminate_dead_values(trial, module, options.floating_environment);
        const auto& values = trial.blocks[first].values;
        std::vector<ValueId> rolled_values;
        for (const auto block : peel->blocks) {
            const auto& original = function.blocks[block.value].values;
            rolled_values.insert(rolled_values.end(), original.begin(), original.end());
        }
        const auto rolled_cost = estimated_instructions(function, module, subtarget, options, {}, rolled_values);
        const auto packed_cost = estimated_instructions(trial, module, subtarget, options, {}, values);
        // Compare one execution of the fixed-trip loop with the actual
        // packed body. Charge the increase in static instructions against
        // the peel allowance and the instructions saved on this visit.
        const auto rolled_work = rolled_cost * peel->backedges;
        if (values.empty() || packed_cost >= rolled_work ||
            packed_cost > rolled_cost + options.peel_limit + (rolled_work - packed_cost))
            continue;
        function = std::move(trial);
        return true;
    }
    return false;
}

// Test converted diamonds against the same costed recipes used to
// transform the loop. Scale speculative work by the lanes actually
// available, as in GCC tree-if-conv and LLVM loop predication.
bool if_convert_vectorizable_loops(ManagedFunction& function, const ManagedModule& managed,
                                   const hir::Module& hir_module,
                                   const Subtarget& subtarget,
                                   const CompilerOptions& options) {
    if (options.optimize_for != OptimizationGoal::Speed) return false;
    unsigned widest = 0;
    for (unsigned bits : {8U, 16U, 32U, 64U}) {
        widest = std::max(widest, preferred_vector_bits(subtarget, options, false, bits) / bits);
        if (bits >= 32)
            widest = std::max(widest, preferred_vector_bits(subtarget, options, true, bits) / bits);
    }
    if (widest < 2) return false;
    bool changed = false;
    // Loops already tried, by the value of their header's exit test, which
    // also identifies the loop in the copy.
    std::unordered_set<std::uint32_t> tried;
    for (bool retry = true; retry;) {
        retry = false;
        const DominatorTree dominators(function);
        const LoopForest forest(function, dominators);
        for (const auto& loop : forest.canonical_loops()) {
            const auto& header = function.blocks[loop.header.value];
            const bool innermost = std::all_of(
                forest.loops().begin(), forest.loops().end(),
                [&](const NaturalLoop& natural) {
                    return natural.header == loop.header ||
                           !loop.blocks.contains(natural.header.value);
                });
            if (loop.blocks.size() <= 3 || !innermost ||
                header.terminator.kind != TerminatorKind::ConditionalBranch ||
                !header.terminator.value ||
                !tried.insert(header.terminator.value->value).second) {
                continue;
            }
            const auto marker = *header.terminator.value;
            for (auto lanes = widest; lanes;) {
                auto trial = function;
                auto budget = options;
                budget.if_conversion_limit *= lanes;
                budget.if_conversion_memory_limit *= lanes;
                // Packed selects never branch.
                budget.if_conversion_limit_explicit = true;
                budget.if_conversion_memory_limit_explicit = true;
                if (!if_convert_diamonds(trial, managed, hir_module, subtarget, budget,
                                         &loop.blocks, false, false, true)) {
                    break;
                }
                if (options.tree_copy_prop) propagate_trivial_copies(trial, hir_module);
                const DominatorTree trial_dominators(trial);
                const LoopForest trial_forest(trial, trial_dominators);
                const auto converted = std::find_if(
                    trial_forest.canonical_loops().begin(),
                    trial_forest.canonical_loops().end(),
                    [&](const CanonicalLoop& candidate) {
                        return trial.blocks[candidate.header.value]
                                   .terminator.value == marker;
                    });
                if (converted == trial_forest.canonical_loops().end()) break;
                const auto planned = planned_map_lanes(
                    trial, hir_module, subtarget, options, *converted, managed);
                if (!planned) break;
                // A wider element has fewer lanes to share the arms.
                if (planned < lanes) {
                    lanes = planned;
                    continue;
                }
                function = std::move(trial);
                changed = retry = true;
                break;
            }
            if (retry) break;
        }
    }
    return changed;
}

std::optional<ManagedFunction> narrow_vector_expressions(
    const ManagedFunction& source, const hir::Module& module, unsigned minimum_vector_bits) {
    std::optional<ManagedFunction> rewritten;
    std::optional<UseLists> uses;

    for (const auto& root : source.values) {
        if (root.kind != ValueKind::Cast || root.cast != CastOperation::Truncate ||
            !vector_integer_type(module, root.type)) continue;
        const auto& type = module.type(root.type);
        const auto width = type_bits(module, root.type);
        const auto bits = type_bits(module, *type.element);
        if (width < minimum_vector_bits || (bits != 8 && bits != 16)) continue;
        const auto input = root.operands.front();
        if (source.values[input.value].kind != ValueKind::Binary &&
            source.values[input.value].kind != ValueKind::Unary) continue;
        if (!uses) uses.emplace(source);

        // Every intermediate must be observed only through this truncation.
        // Repeated operands within that expression may share their extension.
        std::vector<ValueId> pending{input};
        std::unordered_set<std::uint32_t> members;
        std::vector<ValueId> plan;
        std::optional<BinaryOperation> comparison;
        bool valid = true;
        while (!pending.empty() && valid) {
            const auto id = pending.back();
            pending.pop_back();
            if (!members.insert(id.value).second) continue;
            const auto& value = source.values[id.value];
            if (!vector_integer_type(module, value.type) || module.type(value.type).lanes != type.lanes) {
                valid = false;
                break;
            }
            plan.push_back(id);
            switch (value.kind) {
            case ValueKind::Binary:
                switch (value.binary) {
                case BinaryOperation::Add: case BinaryOperation::Subtract:
                case BinaryOperation::Multiply: case BinaryOperation::BitAnd:
                case BinaryOperation::BitOr: case BinaryOperation::BitXor:
                // For a defined promoted shift the count fits in a byte.
                // Native lane shifts discard every bit for counts >= bits.
                case BinaryOperation::ShiftLeft: break;
                default: {
                    // Equal extensions preserve the order of narrow lanes.
                    // A signed comparison of two zero extensions is unsigned.
                    const auto& a = source.values[value.operands[0].value];
                    const auto& b = source.values[value.operands[1].value];
                    if (value.binary < BinaryOperation::Equal || a.kind != ValueKind::Cast ||
                        b.kind != ValueKind::Cast || a.cast != b.cast ||
                        (a.cast != CastOperation::SignExtend && a.cast != CastOperation::ZeroExtend) ||
                        id != input) {
                        valid = false;
                        break;
                    }
                    comparison = value.binary;
                    if (a.cast == CastOperation::ZeroExtend) {
                        switch (value.binary) {
                        case BinaryOperation::SignedLess: comparison = BinaryOperation::UnsignedLess; break;
                        case BinaryOperation::SignedLessEqual: comparison = BinaryOperation::UnsignedLessEqual; break;
                        case BinaryOperation::SignedGreater: comparison = BinaryOperation::UnsignedGreater; break;
                        case BinaryOperation::SignedGreaterEqual: comparison = BinaryOperation::UnsignedGreaterEqual; break;
                        default: break;
                        }
                    }
                    break;
                }
                }
                pending.insert(pending.end(), value.operands.begin(), value.operands.end());
                break;
            case ValueKind::Unary:
                valid = value.unary == UnaryOperation::BitNot || value.unary == UnaryOperation::Negate;
                pending.push_back(value.operands.front());
                break;
            case ValueKind::Cast: {
                const auto from = source.values[value.operands.front().value].type;
                valid = (value.cast == CastOperation::ZeroExtend || value.cast == CastOperation::SignExtend) &&
                        vector_integer_type(module, from) && module.type(from).lanes == type.lanes &&
                        type_bits(module, from) == width;
                break;
            }
            case ValueKind::Splat: break;
            default: valid = false; break;
            }
        }
        if (!valid || !std::ranges::all_of(plan, [&](ValueId id) {
                return std::ranges::all_of(uses->uses(id), [&](const ValueUse& use) {
                    return use.user && (*use.user == root.id || members.contains(use.user->value));
                });
            })) continue;
        if (!rewritten) rewritten = source;
        if (comparison) rewritten->values[input.value].binary = *comparison;
        for (const auto id : plan) {
            auto& value = rewritten->values[id.value];
            value.type = root.type;
            if (value.kind == ValueKind::Cast) value.cast = CastOperation::Reinterpret;
            if (value.kind != ValueKind::Splat) continue;
            const auto scalar_id = value.operands.front();
            auto lane = make_cast(source, module, *type.element,
                                  CastOperation::Truncate, scalar_id);
            lane.id = {static_cast<std::uint32_t>(rewritten->values.size())};
            lane.location = value.location;
            lane.inline_site = value.inline_site;
            value.operands[0] = lane.id;
            auto& block = rewritten->blocks[uses->definition_block(id)->value];
            block.values.insert(std::ranges::find(block.values, id), lane.id);
            rewritten->values.push_back(std::move(lane));
        }
        rewritten->values[root.id.value].cast = CastOperation::Reinterpret;
    }
    if (rewritten) {
        discard_debug_values(*rewritten, [&](ValueId id) {
            return rewritten->values[id.value].type != source.values[id.value].type;
        });
    }
    return rewritten;
}

} // namespace cross::mir
