// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_invariant.hpp"
#include "common/floating_semantics.hpp"
#include "common/sample_profile.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_comparisons.hpp"
#include "middle/mir_definitions.hpp"
#include "middle/mir_fold.hpp"
#include "middle/mir_pressure.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

namespace {

bool divides_integers(BinaryOperation operation) {
    return operation == BinaryOperation::SignedDivide || operation == BinaryOperation::UnsignedDivide ||
           operation == BinaryOperation::SignedRemainder || operation == BinaryOperation::UnsignedRemainder;
}

bool safely_loop_invariant(const ManagedValue& value,
                           const hir::Module& hir_module,
                           const Subtarget& subtarget) {
    if (value.effect_input || value.effect_output ||
        value.is_volatile_access || value.rare->patch_sink) {
        return false;
    }
    switch (value.kind) {
    // Keep immediate-like values close to their uses, but hoist constants
    // that the resolved target says are expensive to rematerialize.  The
    // target owns encoding and ISA-feature details; MIR owns LICM policy.
    case ValueKind::ConstantInteger: {
        const auto bits = type_bits(hir_module, value.type);
        return subtarget.integer_constant_materialization_cost(
                   {bits, value.integer, value.integer_high,
                    signed_type(hir_module, value.type)}) > 1;
    }
    // A nonzero f32/f64 literal otherwise costs a GPR materialization plus a
    // transfer to SIMD on every trip. Hoist it once; zero remains a cheap
    // xor-zero idiom and wide formats retain their addressable loop home.
    case ValueKind::ConstantFloating: {
        const auto bits = type_bits(hir_module, value.type);
        return (bits == 32 || bits == 64) &&
               !floating_zero(value, bits);
    }
    case ValueKind::LabelAddress:
    case ValueKind::SlotAddress:
    case ValueKind::GlobalAddress:
        return true;
    case ValueKind::IndexedAddress:
        return true;
    case ValueKind::Unary:
        // An addition or a fused product takes the sign for nothing.
        return !floating_type(hir_module, value.type);
    case ValueKind::Binary:
        // An integer division by zero stops the program on some targets.
        return !divides_integers(value.binary) || floating_type(hir_module, value.type);
    case ValueKind::Cast:
    case ValueKind::Select:
    case ValueKind::Splat:
    case ValueKind::InsertElement:
        return true;
    case ValueKind::Intrinsic:
        return value.intrinsic == IntrinsicOperation::Expect ||
               bit_intrinsic_operation(value.intrinsic) ||
               value.intrinsic == IntrinsicOperation::Sqrt ||
               value.intrinsic == IntrinsicOperation::Fmin ||
               value.intrinsic == IntrinsicOperation::Fmax;
    default:
        return false;
    }
}

bool supports_loop_invariant(const ManagedValue& value,
                             const hir::Module& hir_module,
                             const Subtarget& subtarget) {
    if (safely_loop_invariant(value, hir_module, subtarget)) return true;
    // Small integer literals and floating literals are deliberately
    // rematerialized in ordinary loop bodies, but they must still
    // participate in the invariant closure. Otherwise a cheap literal such
    // as the mask in `bound & -16`, or a lane of a packed constant, pins the
    // entire derived expression inside an enclosing loop. Only move such a
    // literal when a genuinely hoistable expression depends on it.
    return (value.kind == ValueKind::ConstantInteger ||
            value.kind == ValueKind::ConstantFloating) &&
           !value.effect_input && !value.effect_output &&
           !value.is_volatile_access && !value.rare->patch_sink;
}

// Whether an invariant costs about as much to compute again in each pass
// as to reload: a literal or an address that the target forms from
// literals and the frame, or a cast or constant offset of one.
bool rematerializable_invariant(const ManagedFunction& function, ValueId id) {
    for (unsigned depth = 0; depth < 8; ++depth) {
        const auto& value = function.values[id.value];
        switch (value.kind) {
        case ValueKind::ConstantInteger:
        case ValueKind::ConstantFloating:
        case ValueKind::LabelAddress:
        case ValueKind::FunctionAddress:
        case ValueKind::SlotAddress:
        case ValueKind::GlobalAddress:
            return true;
        case ValueKind::Cast:
            if (value.cast != CastOperation::Reinterpret || value.operands.size() != 1)
                return false;
            id = value.operands[0];
            continue;
        case ValueKind::IndexedAddress:
            if (value.operands.size() != 2 ||
                function.values[value.operands[1].value].kind != ValueKind::ConstantInteger)
                return false;
            id = value.operands[0];
            continue;
        default: return false;
        }
    }
    return false;
}

// Whether a branch makes this comparison as cheaply as it would test the
// comparison's stored result.
bool branch_compares(const ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
                     const ManagedValue& value) {
    if (value.kind != ValueKind::Binary || !is_comparison(value.binary)) return false;
    const auto type = function.values[value.operands[0].value].type;
    if (!integer_type(module, type) && !pointer_type(module, type)) return false;
    const bool equality = value.binary == BinaryOperation::Equal || value.binary == BinaryOperation::NotEqual;
    const bool rises = value.binary == BinaryOperation::SignedLess ||
                       value.binary == BinaryOperation::SignedGreaterEqual;
    const bool falls = value.binary == BinaryOperation::SignedGreater ||
                       value.binary == BinaryOperation::SignedLessEqual;
    const auto zero = [&](unsigned side) {
        return folded_integer_constant(function, module, value.operands[side]) == UInt128{};
    };
    const auto& costs = subtarget.target().cost_model;
    if (costs.equality_branch) return equality || ((rises || falls) && (zero(0) || zero(1)));
    if (costs.cheaper_zero_branch) return (equality && (zero(0) || zero(1))) || (rises ? zero(1) : falls && zero(0));
    return true;
}

// Whether only branches read this value and need no copy of it: they make
// the comparison themselves, or test the bits that it masks.
bool tested_in_place(const ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
                     const UseLists& uses, ValueId id) {
    const auto& value = function.values[id.value];
    if (branch_compares(function, module, subtarget, value))
        return std::ranges::all_of(uses.uses(id), [](const ValueUse& use) { return use.kind == UseKind::Terminator; });
    if (value.kind != ValueKind::Binary || value.binary != BinaryOperation::BitAnd) return false;
    const auto mask = folded_integer_constant(function, module, value.operands[1]);
    const auto& costs = subtarget.target().cost_model;
    if (!mask || mask->high != 0 ||
        !((costs.immediate_mask_test && costs.immediate_mask_test(type_bits(module, value.type), mask->low)) ||
          (costs.bit_test_branch && std::has_single_bit(mask->low)))) return false;
    return std::ranges::all_of(uses.uses(id), [&](const ValueUse& use) {
        if (!use.user) return false;
        const auto& test = function.values[use.user->value];
        return test.kind == ValueKind::Binary &&
               (test.binary == BinaryOperation::Equal || test.binary == BinaryOperation::NotEqual) &&
               folded_integer_constant(function, module, test.operands[1]) == UInt128{} &&
               tested_in_place(function, module, subtarget, uses, test.id);
    });
}

// A field beyond displacement range needs a separate addition. Charge
// the target's cost of forming the byte offset, including element size.
std::optional<std::int64_t> expensive_field_offset(
    const ManagedFunction& function, const ManagedValue& value,
    const hir::Module& module, const Subtarget& cpu) {
    if (value.kind != ValueKind::IndexedAddress) return std::nullopt;
    const auto& index = function.values[value.operands[1].value];
    const auto& target = cpu.target();
    const auto bits = module.address_bits;
    if (index.kind != ValueKind::ConstantInteger || !index.integer ||
        !target.cost_model.base_displacement || (bits != 32 && bits != 64) ||
        type_bits(module, index.type) != bits) return std::nullopt;
    const auto& pointer = module.type(value.type);
    if (!pointer.pointee) return std::nullopt;
    const auto stride = storage_size(module, *pointer.pointee, target);
    const auto bytes = stride * index.integer;
    const auto offset = bits == 32 ? static_cast<std::int32_t>(bytes)
                                   : static_cast<std::int64_t>(bytes);
    if (target.cost_model.base_displacement(stride, offset) ||
        cpu.integer_constant_materialization_cost({bits, bytes, 0, true}) <= 1)
        return std::nullopt;
    return offset;
}

} // namespace

// A conditional entry has nowhere to keep a shared base. Give the
// invariant mover a preheader when the loop computes the same expensive
// address more than once. Collect edges before canonicalizing the latches.
std::vector<std::pair<BlockId, BlockId>> field_base_entries(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& cpu, const LoopForest& forest, const DominatorTree& dom) {
    std::vector<std::pair<BlockId, BlockId>> entries;
    std::vector<std::optional<BlockId>> definitions;
    for (const auto& loop : forest.loops()) {
        if (loop.preheader || dom.root(loop.header)) continue;
        const auto& preds = function.blocks[loop.header.value].predecessors;
        const auto outside = [&](BlockId pred) { return !loop.blocks.contains(pred.value); };
        const auto from = std::ranges::find_if(preds, outside);
        if (from == preds.end() || std::ranges::count_if(preds, outside) != 1 ||
            function.blocks[from->value].terminator.kind != TerminatorKind::ConditionalBranch) continue;
        std::set<std::pair<std::uint32_t, std::int64_t>> bases;
        const auto repeats = [&](ValueId id) {
            const auto& value = function.values[id.value];
            const auto offset = expensive_field_offset(function, value, module, cpu);
            if (!offset || value.keep_in_loop) return false;
            const auto base = value.operands.front().value;
            if (definitions.empty()) definitions = value_definition_blocks(function);
            if (!definitions[base] || loop.blocks.contains(definitions[base]->value)) return false;
            return !bases.emplace(base, *offset).second;
        };
        if (std::ranges::any_of(loop.blocks, [&](auto b) {
                return std::ranges::any_of(function.blocks[b].values, repeats);
            })) entries.emplace_back(*from, loop.header);
    }
    return entries;
}

namespace {

// Whether computing an invariant again in each pass costs more than
// reloading it from the frame: a multiply, a select, a bit operation, a
// floating literal, which a general register forms and transfers, or an
// integer literal whose instructions, one cycle each, take longer than the
// target's reload (more than one instruction where it does not say).
bool costlier_than_reload(const ManagedValue& value, const hir::Module& hir_module,
                          const Subtarget& subtarget) {
    switch (value.kind) {
    case ValueKind::ConstantFloating:
        return true;
    case ValueKind::Binary:
        return value.binary == BinaryOperation::Multiply ||
               value.binary == BinaryOperation::UnsignedMultiplyHigh ||
               value.binary == BinaryOperation::SignedMultiplyHigh ||
               floating_type(hir_module, value.type);
    case ValueKind::Intrinsic:
        return value.intrinsic != IntrinsicOperation::Expect;
    case ValueKind::Cast:
        return value.cast != CastOperation::SignExtend && value.cast != CastOperation::ZeroExtend &&
               value.cast != CastOperation::Truncate && value.cast != CastOperation::Reinterpret;
    case ValueKind::Select:
    case ValueKind::Splat:
    case ValueKind::InsertElement:
        return true;
    case ValueKind::ConstantInteger: {
        const auto bits = type_bits(hir_module, value.type);
        return subtarget.integer_constant_materialization_cost(
                   {bits, value.integer, value.integer_high,
                    signed_type(hir_module, value.type)}) >
               subtarget.integer_reload_latency(bits).value_or(1U);
    }
    default: return false;
    }
}

} // namespace

// Makes the loop's preheader run only when the loop's first test continues:
// it computes that test from the values the header's phis enter with and
// leaves for the loop's exit when the test fails, through which the header's
// values reach their uses after the loop in new phis. Returns the new
// preheader, which runs only when the loop's body does. The header may hold
// no operation with an effect other than the loads in `loaded`, whose first
// values the preheader has, and its exit must be its own.
std::optional<BlockId> guard_loop_entry(ManagedFunction& function,
                                        const hir::Module& hir_module,
                                        const floating::Environment& environment,
                                        const CanonicalLoop& loop,
                                        const DominatorTree& dominators,
                                        const std::unordered_map<std::uint32_t, ValueId>& loaded) {
    const UseLists uses(function);
    const auto header_id = loop.header;
    const auto preheader_id = loop.preheader;
    const auto& header = function.blocks[header_id.value];
    const auto& terminator = header.terminator;
    if (terminator.kind != TerminatorKind::ConditionalBranch || !terminator.value ||
        terminator.successors.size() != 2 ||
        loop.blocks.contains(terminator.successors[0].value) ==
            loop.blocks.contains(terminator.successors[1].value)) {
        return std::nullopt;
    }
    const auto exit_id = loop.blocks.contains(terminator.successors[0].value)
        ? terminator.successors[1] : terminator.successors[0];
    const auto& exit = function.blocks[exit_id.value];
    const auto labeled = [&](BlockId block) {
        return std::any_of(function.labels.begin(), function.labels.end(),
                           [&](const ManagedLabel& label) { return label.block == block; });
    };
    if (exit.predecessors != std::vector<BlockId>{header_id} || labeled(exit_id) ||
        labeled(header_id) || function.effects[exit.effect.value].kind != EffectKind::Phi ||
        function.effects[header.effect.value].kind != EffectKind::Phi ||
        std::any_of(exit.values.begin(), exit.values.end(), [&](ValueId id) {
            return function.values[id.value].kind == ValueKind::Phi;
        })) {
        return std::nullopt;
    }
    // The test's operations in the header, in order, which the guard
    // repeats with the values the phis enter with.
    std::unordered_map<std::uint32_t, ValueId> entering;
    std::unordered_set<std::uint32_t> chain;
    for (const auto id : header.values) {
        const auto& value = function.values[id.value];
        if (const auto first = loaded.find(id.value); first != loaded.end()) {
            entering.insert(*first);
            continue;
        }
        if (value.effect_input || value.effect_output) return std::nullopt;
        if (value.kind != ValueKind::Phi) continue;
        for (const auto& incoming : value.incoming) {
            if (incoming.predecessor == preheader_id) entering.emplace(id.value, incoming.value);
        }
    }
    std::vector<ValueId> pending{*terminator.value};
    while (!pending.empty()) {
        const auto id = pending.back();
        pending.pop_back();
        if (entering.contains(id.value) || chain.contains(id.value) ||
            uses.definition_block(id) != header_id) {
            continue;
        }
        const auto& value = function.values[id.value];
        if (!value.call_arguments.empty() || !value.incoming.empty() || value.slot ||
            value.object || value.callee || value.label || value.rare->patch_sink ||
            value.is_volatile_access ||
            traps_where_speculated(value, function, hir_module, environment)) {
            return std::nullopt;
        }
        switch (value.kind) {
        case ValueKind::ConstantInteger:
        case ValueKind::ConstantFloating:
        case ValueKind::Unary:
        case ValueKind::Binary:
        case ValueKind::Cast:
        case ValueKind::Select:
            break;
        default: return std::nullopt;
        }
        chain.insert(id.value);
        pending.insert(pending.end(), value.operands.begin(), value.operands.end());
    }
    // The blocks a path that leaves through the guard reaches.
    std::vector<bool> reached(function.blocks.size());
    pending.clear();
    std::vector<BlockId> blocks{exit_id};
    reached[exit_id.value] = true;
    while (!blocks.empty()) {
        const auto block = blocks.back();
        blocks.pop_back();
        for (const auto next : function.blocks[block.value].terminator.successors) {
            if (!reached[next.value]) {
                reached[next.value] = true;
                blocks.push_back(next);
            }
        }
    }
    // Each header value that a block after the guard's exit reads takes a
    // phi there; a block that the exit reaches without dominating it
    // cannot read one.
    struct Outside {
        ValueId value;
        ValueUse use;
    };
    std::vector<Outside> outside;
    std::vector<ValueId> leaving;
    for (const auto id : header.values) {
        bool read = false;
        for (const auto& use : uses.uses(id)) {
            auto block = use.block;
            if (use.kind == UseKind::PhiIncoming) {
                block = function.values[use.user->value].incoming[use.index].predecessor;
            }
            if (loop.blocks.contains(block.value) || !reached[block.value]) continue;
            if (!dominators.dominates(exit_id, block) ||
                (!entering.contains(id.value) && !chain.contains(id.value))) {
                return std::nullopt;
            }
            outside.push_back({id, use});
            read = true;
        }
        if (read) leaving.push_back(id);
    }

    const auto append = [&](ManagedValue value, std::vector<ValueId>& into) {
        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        const auto id = value.id;
        function.values.push_back(std::move(value));
        into.push_back(id);
        return id;
    };
    std::unordered_map<std::uint32_t, ValueId> repeated;
    const auto entered_value = [&](ValueId id) {
        if (const auto found = entering.find(id.value); found != entering.end()) {
            return found->second;
        }
        const auto found = repeated.find(id.value);
        return found == repeated.end() ? id : found->second;
    };
    std::vector<ValueId> guard;
    for (const auto id : function.blocks[header_id.value].values) {
        if (!chain.contains(id.value)) continue;
        auto clone = function.values[id.value];
        for (auto& operand : clone.operands) operand = entered_value(operand);
        repeated.emplace(id.value, append(std::move(clone), guard));
    }
    const auto test = entered_value(*terminator.value);
    std::vector<ValueId> exit_phis;
    std::unordered_map<std::uint32_t, ValueId> replacement;
    for (const auto id : leaving) {
        ManagedValue phi;
        phi.location = function.values[id.value].location;
        phi.inline_site = function.values[id.value].inline_site;
        phi.type = function.values[id.value].type;
        phi.kind = ValueKind::Phi;
        phi.incoming = {{header_id, id}, {preheader_id, entered_value(id)}};
        replacement.emplace(id.value, append(std::move(phi), exit_phis));
    }
    for (const auto& [value, use] : outside) {
        const auto to = replacement.at(value.value);
        switch (use.kind) {
        case UseKind::Operand:
            function.values[use.user->value].operands[use.index] = to;
            break;
        case UseKind::CallArgument:
            function.values[use.user->value].call_arguments[use.index].value = to;
            break;
        case UseKind::PhiIncoming:
            function.values[use.user->value].incoming[use.index].value = to;
            break;
        case UseKind::Terminator:
            function.blocks[use.block.value].terminator.value = to;
            break;
        }
    }
    for (auto& binding : function.debug_bindings) {
        if (!binding.value || !reached[binding.block.value] ||
            loop.blocks.contains(binding.block.value)) {
            continue;
        }
        const auto found = replacement.find(binding.value->value);
        if (found != replacement.end() && dominators.dominates(exit_id, binding.block)) {
            binding.value = found->second;
        } else if (found != replacement.end() ||
                   uses.definition_block(*binding.value) == header_id) {
            binding.value.reset();
        }
    }

    const BlockId entry_id{static_cast<std::uint32_t>(function.blocks.size())};
    auto& preheader = function.blocks[preheader_id.value];
    preheader.values.insert(preheader.values.end(), guard.begin(), guard.end());
    const auto preheader_effect = preheader.terminator.effect;
    const bool continue_on_true = loop.blocks.contains(terminator.successors[0].value);
    preheader.terminator.kind = TerminatorKind::ConditionalBranch;
    preheader.terminator.value = test;
    preheader.terminator.successors = continue_on_true
        ? std::vector<BlockId>{entry_id, exit_id}
        : std::vector<BlockId>{exit_id, entry_id};

    ManagedEffect entry_effect;
    entry_effect.id = EffectId{static_cast<std::uint32_t>(function.effects.size())};
    entry_effect.location = function.blocks[header_id.value].location;
    entry_effect.kind = EffectKind::Phi;
    entry_effect.incoming = {{preheader_id, preheader_effect}};
    ManagedBlock entry;
    entry.id = entry_id;
    entry.location = entry_effect.location;
    entry.predecessors = {preheader_id};
    entry.effect = entry_effect.id;
    entry.terminator = {TerminatorKind::Branch, entry.location, std::nullopt, {header_id},
                        entry_effect.id};
    function.effects.push_back(std::move(entry_effect));

    auto& mutable_header = function.blocks[header_id.value];
    std::replace(mutable_header.predecessors.begin(), mutable_header.predecessors.end(),
                 preheader_id, entry_id);
    for (const auto id : mutable_header.values) {
        for (auto& incoming : function.values[id.value].incoming) {
            if (incoming.predecessor == preheader_id) incoming.predecessor = entry_id;
        }
    }
    for (auto& incoming : function.effects[mutable_header.effect.value].incoming) {
        if (incoming.predecessor == preheader_id) incoming = {entry_id, entry.effect};
    }
    auto& mutable_exit = function.blocks[exit_id.value];
    mutable_exit.predecessors.push_back(preheader_id);
    mutable_exit.values.insert(mutable_exit.values.begin(), exit_phis.begin(), exit_phis.end());
    function.effects[mutable_exit.effect.value].incoming.push_back(
        {preheader_id, preheader_effect});
    function.blocks.push_back(std::move(entry));
    return entry_id;
}

namespace {

// Appends `moved` to `block`, which ends by branching to `successor` only,
// and links the loads among them into its effect chain in order.
void append_to_preheader(ManagedFunction& function, BlockId block_id,
                         BlockId successor, std::span<const ValueId> moved) {
    auto& block = function.blocks[block_id.value];
    auto effect = block.terminator.effect;
    for (const auto id : moved) {
        block.values.push_back(id);
        auto& value = function.values[id.value];
        value.location.moved = true;
        if (!value.effect_output) continue;
        value.effect_input = effect;
        function.effects[value.effect_output->value].input = effect;
        effect = *value.effect_output;
    }
    block.terminator.effect = effect;
    for (auto& incoming : function.effects[function.blocks[successor.value].effect.value].incoming) {
        if (incoming.predecessor == block_id) incoming.effect = effect;
    }
}

} // namespace

// Moves the invariant values of each loop, innermost first, to its
// preheader: the pure values that safely_loop_invariant admits, the literals
// they need, and the loads invariant_loop_loads admits. A load that runs in
// the loop's body but not before its first test leaves when that test
// passes whenever the loop is entered, or, for speed, once a guard makes it
// so. Where the values live across a loop with these would outgrow the
// target's registers (only those calls preserve, when it calls), the loads
// and the invariants that are about as cheap to compute again as to reload
// leave only while they fit. Returns whether the CFG changed.
bool move_loop_invariants(ManagedFunction& function,
                          const ManagedModule& module,
                          const hir::Module& hir_module,
                          const Subtarget& subtarget,
                          const CompilerOptions& options,
                          std::span<const CanonicalLoop> input_loops,
                          const GroupEffects* group_effects) {
    if (function.blocks.size() < 2) return false;
    const auto& environment = options.floating_environment;
    const auto& target = subtarget.target();
    std::vector<CanonicalLoop> loops(input_loops.begin(), input_loops.end());
    std::vector<std::optional<BlockId>> definition_block(
        function.values.size());
    const auto define = [&](const ManagedBlock& block) {
        definition_block.resize(function.values.size());
        for (const auto value : block.values) definition_block[value.value] = block.id;
    };
    for (const auto& block : function.blocks) define(block);
    // Rebuilt once a guard changes the CFG.
    std::optional<DominatorTree> dominators;
    std::optional<AccessAnalysis> analysis;
    std::optional<UseLists> uses;
    std::optional<BlockLiveness> liveness;
    std::unordered_set<std::uint32_t> stale_liveness;
    std::optional<RegisterBudget> budget;
    std::optional<std::vector<std::uint64_t>> frequencies;
    std::optional<std::vector<sample::BlockCount>> speculation_counts;
    std::vector<bool> rare;
    // A guard costs a test where its loop is entered.
    const bool guards = options.optimize_for == OptimizationGoal::Speed;
    bool cfg_changed = false;
    for (auto& loop : loops) {
        if (!dominators) dominators.emplace(function);
        if (!analysis) analysis.emplace(function, hir_module, target, group_effects);
        auto loads = invariant_loop_loads(function, hir_module, target, options,
                                          loop, *dominators, *analysis, definition_block);
        // A newly speculatable read still costs a load on every entry. A
        // measured cold read should keep its old placement if it cannot
        // save more reads than that entry load costs.
        if (module.sample_profile && options.optimize_for == OptimizationGoal::Speed) {
            for (auto next = loads.begin(); next != loads.end();) {
                const auto found = next++;
                if (found->second != LoadPlacement::Preheader) continue;
                const auto id = ValueId{found->first};
                const auto access = analysis->access(function.values[id.value]);
                if (!access || !faultless_indexed_load(function, hir_module, target, *access)) continue;
                if (!speculation_counts)
                    speculation_counts = sample_block_counts(module, function, hir_module);
                if (speculation_counts->empty()) break;
                const auto block = *definition_block[id.value];
                const auto& counts = *speculation_counts;
                if (counts[block.value].executions > counts[loop.preheader.value].executions) continue;
                const auto& values = function.blocks[block.value].values;
                const auto position = std::ranges::find(values, id) - values.begin();
                const auto placement = loop_load_placement(
                    function, hir_module, target, environment, loop, *dominators, *analysis,
                    block, static_cast<std::size_t>(position), *access);
                if (placement) found->second = *placement;
                else loads.erase(found);
            }
        }
        // An integer division whose divisor may be zero moves like a load
        // that may fault.
        std::unordered_map<std::uint32_t, LoadPlacement> divisions;
        for (const auto member : loop.blocks) {
            const auto& values = function.blocks[member].values;
            for (std::size_t position = 0; position < values.size(); ++position) {
                const auto& value = function.values[values[position].value];
                if (value.kind != ValueKind::Binary || !divides_integers(value.binary) ||
                    floating_type(hir_module, value.type) || value.rare->patch_sink) continue;
                const auto& divisor = function.values[value.operands[1].value];
                const bool constant = divisor.kind == ValueKind::ConstantInteger && !divisor.rare->patch_sink &&
                    (divisor.integer || divisor.integer_high) &&
                    (divisor.integer & (divisor.integer + 1));
                const auto placement = constant ? std::optional{LoadPlacement::Preheader} : first_pass_placement(
                    function, hir_module, environment, loop, *dominators, *analysis, BlockId{member}, position);
                if (placement) divisions.emplace(value.id.value, *placement);
            }
        }
        const auto placed = [&](ValueId id) -> std::optional<LoadPlacement> {
            for (const auto* places : {&loads, &divisions})
                if (const auto found = places->find(id.value); found != places->end()) return found->second;
            return std::nullopt;
        };
        const auto& terminator = function.blocks[loop.header.value].terminator;
        const bool tested = terminator.kind == TerminatorKind::ConditionalBranch &&
            terminator.value && terminator.successors.size() == 2 &&
            loop.blocks.contains(terminator.successors[0].value) !=
                loop.blocks.contains(terminator.successors[1].value);
        const auto needs_entry = [](const auto& place) { return place.second == LoadPlacement::Entered; };
        const bool entered = tested &&
            (std::ranges::any_of(loads, needs_entry) || std::ranges::any_of(divisions, needs_entry)) &&
            first_test_continues(function, hir_module, *dominators, loop.preheader,
                                 loop.header, *terminator.value,
                                 !loop.blocks.contains(terminator.successors[0].value));
        // The invariant values in an order that defines each before its
        // users, with the loads that need the loop entered only when its
        // body runs when `guarded`.
        const auto collect = [&](bool guarded) {
            std::unordered_set<std::uint32_t> invariant;
            std::vector<ValueId> moved;
            bool changed = true;
            while (changed) {
                changed = false;
                for (const auto block_id : loop.blocks) {
                    const auto& block = function.blocks[block_id];
                    for (const auto id : block.values) {
                        if (invariant.contains(id.value)) continue;
                        const auto& value = function.values[id.value];
                        if (value.keep_in_loop) continue;
                        const auto place = placed(id);
                        const bool movable = place && (*place == LoadPlacement::Preheader || guarded);
                        // A floating operation that may trap leaves only the
                        // header, which runs whenever the preheader does.
                        if (!movable &&
                            (!supports_loop_invariant(value, hir_module, subtarget) ||
                             (block_id != loop.header.value &&
                              traps_where_speculated(value, function, hir_module,
                                                     environment)))) {
                            continue;
                        }
                        const bool operands_invariant = std::all_of(
                            value.operands.begin(), value.operands.end(),
                            [&](ValueId operand) {
                                if (!definition_block[operand.value]) {
                                    return false;
                                }
                                return !loop.blocks.contains(
                                           definition_block[operand.value]
                                               ->value) ||
                                       invariant.contains(operand.value);
                            });
                        if (!operands_invariant) continue;
                        invariant.insert(id.value);
                        moved.push_back(id);
                        changed = true;
                    }
                }
            }
            return std::pair{std::move(invariant), std::move(moved)};
        };
        auto [invariant, moved] = collect(entered || guards);
        // Support-only literals are not roots: retain ordinary loop
        // rematerialization unless a profitable invariant expression needs
        // them. Walk operands backwards from the chosen roots to select the
        // minimal dependency subset to move.
        const auto close = [&](std::span<const ValueId> roots) {
            std::unordered_set<std::uint32_t> required;
            std::vector<ValueId> pending;
            for (const auto id : roots) {
                if (required.insert(id.value).second) pending.push_back(id);
            }
            while (!pending.empty()) {
                const auto id = pending.back();
                pending.pop_back();
                for (const auto operand : function.values[id.value].operands) {
                    if (invariant.contains(operand.value) &&
                        required.insert(operand.value).second) {
                        pending.push_back(operand);
                    }
                }
            }
            return required;
        };
        std::vector<ValueId> roots;
        std::vector<ValueId> optional_roots;
        const auto calls = loop_call_abis(function, hir_module, target, loop.blocks);
        // Equal literals in different arms can share one preheader formation.
        // Count their old formations together. A literal used only to form
        // another hoisted value follows that value through close() regardless.
        const auto literal = [](const ManagedValue& value) {
            return value.kind == ValueKind::ConstantInteger ||
                   value.kind == ValueKind::ConstantFloating;
        };
        // Without a limit on registers the address of a symbol has a price as
        // well, two instructions, also after a cast or a constant offset.
        const auto symbol = [&](ValueId id) -> const ManagedValue* {
            if (!rematerializable_invariant(function, id)) return nullptr;
            if (!budget) budget.emplace(function, hir_module, subtarget, options);
            if (budget->modeled() && !budget->spills_around_loops()) return nullptr;
            const auto* root = &function.values[id.value];
            while (!root->operands.empty()) root = &function.values[root->operands[0].value];
            return root->kind == ValueKind::GlobalAddress || root->kind == ValueKind::FunctionAddress ? root : nullptr;
        };
        // An argument takes a move from the preserved register anyway.
        const auto passed = [&](const auto& self, ValueId id) -> bool {
            if (!uses) uses.emplace(function);
            return std::ranges::all_of(uses->uses(id), [&](const ValueUse& use) {
                return use.user && (function.values[use.user->value].kind == ValueKind::Call ||
                                    (symbol(*use.user) && self(self, *use.user)));
            });
        };
        const auto key = [](const ManagedValue& value) {
            return std::tuple{value.type.value, value.integer, value.integer_high, value.kind,
                              value.object ? value.object->value : 0U, value.callee ? value.callee->value : 0U};
        };
        std::map<decltype(key(ManagedValue{})), UInt128> formations;
        if (!calls.empty() && options.optimize_for == OptimizationGoal::Speed) {
            for (const auto id : moved) {
                const auto& value = function.values[id.value];
                if ((!literal(value) && symbol(id) != &value) ||
                    !safely_loop_invariant(value, hir_module, subtarget)) continue;
                if (!frequencies) {
                    const auto* record = sample_record(module, function, hir_module);
                    const auto head = record ? record->head : 0;
                    frequencies = block_frequencies(module, function, hir_module,
                                                    head ? head : 1U << 20);
                    // A line moved from the loop can carry its trip count to
                    // entry. Each block on the unconditional entry path runs
                    // once per invocation, as counted by the function head.
                    if (head) {
                        auto block = function.entry;
                        for (;;) {
                            (*frequencies)[block.value] = head;
                            const auto& next = function.blocks[block.value].terminator.successors;
                            if (next.size() != 1 || next.front() == function.entry ||
                                function.blocks[next.front().value].predecessors.size() != 1) break;
                            block = next.front();
                        }
                    }
                }
                auto& formed = formations[key(value)];
                formed = add(formed, (*frequencies)[definition_block[id.value]->value]);
            }
        }
        // An immediate or a displacement can stay in the instruction
        // using it. Moving it to the preheader adds a definition and
        // lengthens its live range for no reduction in static work.
        // A moved expression can still take these operands through close().
        const bool keep_literals = options.risc_cisc_balance > 50 &&
            (options.optimize_for == OptimizationGoal::Size ||
             options.optimize_for == OptimizationGoal::MinimumSize);
        if (guards && !module.sample_profile && !moved.empty() && rare.empty())
            rare = rare_blocks(function, hir_module);
        for (const auto id : moved) {
            if (keep_literals && rematerializable_invariant(function, id)) continue;
            // A loop need not amortize work on a path it usually skips.
            if (!rare.empty() && rare[definition_block[id.value]->value] && !rare[loop.preheader.value]) {
                if (!frequencies) frequencies = block_frequencies(module, function, hir_module, branch_certain);
                if ((*frequencies)[definition_block[id.value]->value] <= (*frequencies)[loop.preheader.value])
                    continue;
            }
            const auto& value = function.values[id.value];
            const auto* const root = literal(value) ? &value : symbol(id);
            const auto formed = root ? formations.find(key(*root)) : formations.end();
            if (formed != formations.end()) {
                const auto entries = (*frequencies)[loop.preheader.value];
                const auto saved = std::min(entries, (*frequencies)[function.entry.value]);
                const bool floating = value.kind == ValueKind::ConstantFloating;
                const auto cost = !literal(value) ? 2U : subtarget.integer_constant_materialization_cost(
                    {type_bits(hir_module, value.type), value.integer, value.integer_high,
                     !floating && signed_type(hir_module, value.type)}) + unsigned(floating);
                const auto saving = cost - unsigned(!literal(value) && passed(passed, id));
                // A call-preserved home adds a save and restore. A frame
                // confined to this region need only pay when it is entered.
                const auto setup = multiply(entries, cost);
                const auto held = add(setup, multiply(saved, 2));
                if (!(held < multiply(formed->second, saving))) continue;
            }
            if (loads.contains(id.value)) {
                // Where the loop forms the address as well, a pass costs no
                // less than reading the value back from the frame.
                const auto forms_address = [&] {
                    if (std::ranges::any_of(value.operands, [&](ValueId operand) {
                            return invariant.contains(operand.value) && !literal(function.values[operand.value]);
                        })) return true;
                    if (value.kind != ValueKind::IndexedLoad || literal(function.values[value.operands[1].value])) return false;
                    const auto& costs = target.cost_model;
                    const auto bytes = storage_size(hir_module, value.type, target);
                    return !(costs.indexed_address &&
                             costs.indexed_address(subtarget, bytes, static_cast<unsigned>(bytes)) == 0) &&
                        !(costs.indexed_displacement && costs.indexed_displacement(bytes, 0));
                };
                // A multiply or its bias can leave the loop with a loaded
                // coefficient even where the address itself is free.
                const auto coefficient = [&] {
                    if (!options.ivopts || !options.tree_slsr || (value.kind != ValueKind::IndexedLoad &&
                        (value.kind != ValueKind::PointerLoad ||
                         function.values[value.operands[0].value].kind != ValueKind::IndexedAddress)) ||
                        !integer_type(hir_module, value.type)) return false;
                    if (!uses) uses.emplace(function);
                    for (const auto& use : uses->uses(id)) {
                        if (!use.user || !loop.blocks.contains(use.block.value)) continue;
                        const auto& expr = function.values[use.user->value];
                        if (expr.kind != ValueKind::Binary) continue;
                        const auto& term = expr.binary == BinaryOperation::Add
                            ? function.values[expr.operands[expr.operands[0] == id ? 1 : 0].value] : expr;
                        if (term.kind != ValueKind::Binary || term.binary != BinaryOperation::Multiply) continue;
                        for (const auto input : term.operands)
                            if (definition_block[input.value] == loop.header &&
                                function.values[input.value].kind == ValueKind::Phi) return true;
                    }
                    return false;
                };
                (guards && (forms_address() || coefficient()) ? roots : optional_roots).push_back(id);
            } else if (divisions.contains(id.value)) {
                roots.push_back(id);
            } else if (safely_loop_invariant(value, hir_module, subtarget)) {
                if (!uses) uses.emplace(function);
                if (tested_in_place(function, hir_module, subtarget, *uses, id)) continue;
                const bool expensive = costlier_than_reload(value, hir_module, subtarget) ||
                    (guards && expensive_field_offset(function, value, hir_module, subtarget));
                (expensive ? roots : optional_roots).push_back(id);
            }
        }
        // Loads first, then the other values, then those as cheap to form
        // again as any operation, each while the loop's live values fit the
        // target's registers.
        std::stable_partition(optional_roots.begin(), optional_roots.end(),
                              [&](ValueId id) { return loads.contains(id.value); });
        std::stable_partition(optional_roots.begin(), optional_roots.end(),
                              [&](ValueId id) {
                                  return loads.contains(id.value) ||
                                         !rematerializable_invariant(function, id);
                              });
        if (!budget && !optional_roots.empty()) {
            budget.emplace(function, hir_module, subtarget, options);
        }
        auto required = close(roots);
        if (!budget || !budget->modeled()) {
            roots.insert(roots.end(), optional_roots.begin(), optional_roots.end());
            required = close(roots);
        } else if (!optional_roots.empty()) {
            if (!uses) uses.emplace(function);
            if (!liveness || std::any_of(loop.blocks.begin(), loop.blocks.end(),
                    [&](auto block) { return stale_liveness.contains(block); })) {
                liveness = block_liveness(function);
                stale_liveness.clear();
            }
            // Toward CISC a spilled value is a memory operand, about as
            // cheap to use as a register: tolerate up to twice the colors.
            auto capacity = budget->capacity();
            auto preserved = budget->capacity(calls);
            for (unsigned bank = 0; bank < capacity.size(); ++bank) {
                const auto balance = std::min(options.risc_cisc_balance, 100U);
                capacity[bank] += capacity[bank] * balance / 100U;
                preserved[bank] += preserved[bank] * balance / 100U;
            }
            const bool price_interlocks =
                !loads.empty() &&
                (budget->loop_load_interlock(0) != 0 || budget->loop_load_interlock(1) != 0);
            const auto samples = price_interlocks
                ? sample_block_counts(module, function, hir_module)
                : std::vector<sample::BlockCount>{};
            std::vector<std::array<unsigned, 2>> block_peaks(samples.size());
            const auto [peak, across] =
                loop_pressure(function, *budget, *liveness, loop.blocks, block_peaks);
            // A moved value that the loop still reads is live at each of
            // its points.
            std::vector<BlockId> exits;
            for (const auto block : loop.blocks)
                for (const auto next : function.blocks[block].terminator.successors)
                    if (!loop.blocks.contains(next.value)) exits.push_back(next);
            const auto registers_added = [&](const std::unordered_set<std::uint32_t>& set, bool exchange = true) {
                std::array<unsigned, 2> added{};
                for (const auto id : set) {
                    const auto& reads = uses->uses(ValueId{id});
                    if (std::none_of(reads.begin(), reads.end(), [&](const ValueUse& use) {
                            return !use.user || !set.contains(use.user->value);
                        })) {
                        continue;
                    }
                    const auto units = budget->weight(ValueId{id});
                    for (unsigned bank = 0; bank < added.size(); ++bank) {
                        if (units[bank] == 1) ++added[bank];
                    }
                }
                // A value from outside that only the moved ones read leaves
                // the loop and gives them its register.
                std::unordered_set<std::uint32_t> freed;
                if (exchange) for (const auto id : set) {
                    for (const auto operand : function.values[id].operands) {
                        if (set.contains(operand.value) || !definition_block[operand.value] ||
                            loop.blocks.contains(definition_block[operand.value]->value) ||
                            !freed.insert(operand.value).second ||
                            std::ranges::any_of(uses->uses(operand), [&](const ValueUse& use) {
                                return loop.blocks.contains(use.block.value) &&
                                       (!use.user || !set.contains(use.user->value));
                            }) || std::ranges::any_of(exits, [&](BlockId exit) {
                                return liveness->live_in[exit.value].contains(operand.value);
                            })) continue;
                        const auto units = budget->weight(operand);
                        for (unsigned bank = 0; bank < added.size(); ++bank)
                            if (units[bank] == 1 && added[bank] != 0) --added[bank];
                    }
                }
                return added;
            };
            // A wide parameter or operation outside a loop can restrict
            // the function-wide palette to registers usable in pairs.
            // For a bound read by the header, ask for the narrow palette
            // when no part of the loop forms or holds a pair and it makes
            // no calls. The load has already passed the memory and
            // first-read checks.
            const auto narrow_bound_palette = [&](ValueId root) {
                const auto load = loads.find(root.value);
                if (options.optimize_for != OptimizationGoal::Speed ||
                    !calls.empty() || !tested || load == loads.end() ||
                    load->second != LoadPlacement::Preheader ||
                    definition_block[root.value] != loop.header ||
                    budget->weight(root)[0] != 1) return false;
                const auto& test = function.values[terminator.value->value];
                if (test.kind != ValueKind::Binary || !comparison(test.binary)) return false;
                return std::ranges::any_of(test.operands, [&](ValueId id) {
                    while (id != root) {
                        const auto& value = function.values[id.value];
                        if (value.kind != ValueKind::Cast || value.operands.size() != 1 ||
                            (value.cast != CastOperation::Reinterpret &&
                             value.cast != CastOperation::ZeroExtend &&
                             value.cast != CastOperation::SignExtend)) return false;
                        id = value.operands[0];
                    }
                    return true;
                });
            };
            std::optional<unsigned> narrow_capacity;
            const auto narrow_colors = [&] {
                if (narrow_capacity) return *narrow_capacity;
                narrow_capacity = capacity[0];
                if (loop_uses_integer_pairs(function, *budget, *liveness, loop.blocks)) {
                    return *narrow_capacity;
                }
                const RegisterBudget local(function, hir_module, subtarget, options,
                                           0, subtarget.integer_register_bits());
                const auto colors = local.capacity().front();
                narrow_capacity = colors + colors * std::min(options.risc_cisc_balance, 100U) / 100U;
                return *narrow_capacity;
            };
            auto accepted = registers_added(required);
            const auto fits = [&](ValueId root, const std::array<unsigned, 2>& added) {
                auto cap = capacity;
                if (added[0] != 0 && peak[0] + added[0] > cap[0]) {
                    if (narrow_bound_palette(root)) {
                        const auto colors = narrow_colors();
                        if (peak[0] + added[0] < colors) cap[0] = colors;
                    } else if (narrow_capacity && added[0] <= accepted[0] &&
                               peak[0] + added[0] < *narrow_capacity) {
                        // A cast of an accepted load can take its place in
                        // the same register instead of executing in the loop.
                        cap[0] = *narrow_capacity;
                    }
                }
                for (unsigned bank = 0; bank < added.size(); ++bank) {
                    if (added[bank] == 0) continue;
                    if (peak[bank] + added[bank] > cap[bank] ||
                        (!calls.empty() && across[bank] + added[bank] > preserved[bank])) {
                        return false;
                    }
                }
                if (!price_interlocks || !loads.contains(root.value)) return true;
                const auto bank = budget->weight(root)[1] != 0 ? 1U : 0U;
                const auto interlock = budget->loop_load_interlock(bank);
                if (interlock == 0 || added[bank] <= accepted[bank] ||
                    peak[bank] + added[bank] < cap[bank]) {
                    return true;
                }

                // A held value in the last color leaves no room to start
                // another load early. The hoist saves one load on each
                // original execution, less the new preheader load. Charge
                // one interlock at each block that reaches the limit.
                if (samples.empty()) return false;
                const auto source = definition_block[root.value]->value;
                const auto original = samples[source].executions;
                const auto entries = samples[loop.preheader.value].executions;
                if (original <= entries) return false;
                auto saved = original - entries;
                for (const auto block : loop.blocks) {
                    if (block_peaks[block][bank] + added[bank] < cap[bank]) continue;
                    const auto count = samples[block].executions;
                    if (count > (saved - 1) / interlock) return false;
                    saved -= count * interlock;
                }
                return true;
            };
            // Without a register it costs a load at each read, no more than
            // forming it, but it may push out what other passes read. One in
            // eight should need it then, unlike the arms of a long switch.
            const auto steady = [&](ValueId id) {
                if (!budget->spills_around_loops() || options.optimize_for != OptimizationGoal::Speed) return false;
                if (!frequencies) frequencies = block_frequencies(module, function, hir_module, branch_certain);
                return (*frequencies)[definition_block[id.value]->value] >= (*frequencies)[loop.header.value] / 8;
            };
            for (const auto id : optional_roots) {
                roots.push_back(id);
                auto trial = close(roots);
                // A branch compares the operands of a comparison itself, so
                // the exchange would gain nothing.
                const bool exchange = !branch_compares(function, hir_module, subtarget, function.values[id.value]);
                const auto added = registers_added(trial, exchange);
                if ((exchange && added[0] <= accepted[0] && added[1] <= accepted[1]) || fits(id, added) || steady(id)) {
                    accepted = added;
                    required = std::move(trial);
                } else {
                    roots.pop_back();
                }
            }
        }
        std::erase_if(moved, [&](ValueId id) {
            return !required.contains(id.value);
        });
        if (moved.empty()) continue;
        // The values that an operation needing the loop's guard leads to.
        std::unordered_set<std::uint32_t> guarded;
        if (!entered) {
            for (const auto id : moved) {
                const auto& value = function.values[id.value];
                if (placed(id) == LoadPlacement::Entered ||
                    std::any_of(value.operands.begin(), value.operands.end(),
                                [&](ValueId operand) { return guarded.contains(operand.value); })) {
                    guarded.insert(id.value);
                }
            }
        }
        std::vector<ValueId> early;
        std::vector<ValueId> late;
        for (const auto id : moved) (guarded.contains(id.value) ? late : early).push_back(id);
        std::unordered_map<std::uint32_t, EffectId> forwarded;
        const auto take = [&](std::span<const ValueId> values) {
            std::unordered_set<std::uint32_t> taken;
            for (const auto id : values) {
                taken.insert(id.value);
                const auto& value = function.values[id.value];
                if (value.effect_output) forwarded[value.effect_output->value] = *value.effect_input;
            }
            for (const auto block_id : loop.blocks) {
                std::erase_if(function.blocks[block_id].values, [&](ValueId id) {
                    return taken.contains(id.value);
                });
            }
            if (!forwarded.empty()) forward_effects(function, forwarded);
            forwarded.clear();
        };
        take(early);
        append_to_preheader(function, loop.preheader, loop.header, early);
        for (const auto id : early) definition_block[id.value] = loop.preheader;
        // Moving definitions and their reads to the unique preheader only
        // changes live-out sets between that preheader and their old sites.
        if (liveness && !early.empty()) {
            stale_liveness.insert(loop.preheader.value);
            stale_liveness.insert(loop.blocks.begin(), loop.blocks.end());
        }
        if (late.empty()) continue;
        const auto entry = guard_loop_entry(function, hir_module, environment, loop,
                                            *dominators);
        if (!entry) continue;
        take(late);
        append_to_preheader(function, *entry, loop.header, late);
        cfg_changed = true;
        const auto preheader = loop.preheader;
        for (auto& other : loops) {
            if (other.blocks.contains(preheader.value)) other.blocks.insert(entry->value);
        }
        loop.preheader = *entry;
        for (const auto& block : function.blocks) define(block);
        dominators.reset();
        analysis.reset();
        uses.reset();
        liveness.reset();
        frequencies.reset();
        speculation_counts.reset();
        rare.clear();
    }
    return cfg_changed;
}

} // namespace cross::mir
