// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir.hpp"
#include "middle/mir_scan.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_cfg.hpp"
#include "middle/mir_cleanup.hpp"
#include "middle/mir_loop_builder.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_types.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace cross::mir {

namespace {

// An access indexes by the induction or its extension to address width.
// A sign extension also needs the caller's nonnegative-induction proof.
bool is_scan_index(const ManagedFunction& function, ValueId candidate, ValueId index) {
    if (candidate == index) return true;
    const auto& value = function.values[candidate.value];
    return value.kind == ValueKind::Cast &&
           (value.cast == CastOperation::ZeroExtend ||
            value.cast == CastOperation::SignExtend) &&
           value.operands.size() == 1 && value.operands.front() == index;
}

} // namespace

std::optional<ZeroScan> find_zero_scan(
    const ManagedFunction& function, const hir::Module& hir_module,
    const CanonicalLoop& loop,
    const std::vector<std::optional<BlockId>>& definitions,
    const UseLists& uses) {
    if (loop.blocks.size() != 3 ||
        std::any_of(function.labels.begin(), function.labels.end(),
                    [&](const ManagedLabel& label) {
                        return loop.blocks.contains(label.block.value);
                    })) {
        return std::nullopt;
    }
    const auto& header = function.blocks[loop.header.value];
    if (header.predecessors.size() != 2 ||
        header.terminator.kind != TerminatorKind::ConditionalBranch ||
        !header.terminator.value ||
        header.terminator.successors.size() != 2) {
        return std::nullopt;
    }
    const auto& range = function.values[header.terminator.value->value];
    const bool down = range.binary == BinaryOperation::SignedGreater || range.binary == BinaryOperation::UnsignedGreater;
    if (range.kind != ValueKind::Binary ||
        (!down && range.binary != BinaryOperation::UnsignedLess &&
         range.binary != BinaryOperation::SignedLess) ||
        range.operands.size() != 2) {
        return std::nullopt;
    }
    const auto index_id = range.operands.front();
    const auto& index = function.values[index_id.value];
    if (index.kind != ValueKind::Phi || index.incoming.size() != 2 ||
        !integer_type(hir_module, index.type)) {
        return std::nullopt;
    }
    for (const auto id : header.values) {
        if (id != index_id &&
            function.values[id.value].kind == ValueKind::Phi) {
            return std::nullopt;
        }
    }
    const auto initial_index = phi_value_from(index, loop.preheader);
    const auto backedge = std::find_if(
        index.incoming.begin(), index.incoming.end(),
        [&](const PhiIncoming& incoming) {
            return incoming.predecessor != loop.preheader;
        });
    if (!initial_index || backedge == index.incoming.end() ||
        !loop.blocks.contains(backedge->predecessor.value)) {
        return std::nullopt;
    }
    const auto& initial = function.values[initial_index->value];
    if (initial.kind != ValueKind::ConstantInteger ||
        initial.integer_high != 0) {
        return std::nullopt;
    }

    const auto test_id = header.terminator.successors.front();
    const auto exit_id = header.terminator.successors.back();
    const auto latch_id = backedge->predecessor;
    if (!loop.blocks.contains(test_id.value) || test_id == loop.header ||
        !loop.blocks.contains(latch_id.value) || latch_id == loop.header ||
        latch_id == test_id || loop.blocks.contains(exit_id.value)) {
        return std::nullopt;
    }
    const auto& test = function.blocks[test_id.value];
    const auto& latch = function.blocks[latch_id.value];
    const bool flipped = test.terminator.successors.size() == 2 &&
                         test.terminator.successors.back() == latch_id;
    if (test.predecessors.size() != 1 ||
        test.predecessors.front() != loop.header ||
        test.terminator.kind != TerminatorKind::ConditionalBranch ||
        !test.terminator.value || test.terminator.successors.size() != 2 ||
        test.terminator.successors[flipped] != latch_id ||
        loop.blocks.contains(test.terminator.successors[!flipped].value) ||
        latch.predecessors.size() != 1 ||
        latch.predecessors.front() != test_id ||
        latch.terminator.kind != TerminatorKind::Branch ||
        latch.terminator.successors.size() != 1 ||
        latch.terminator.successors.front() != loop.header) {
        return std::nullopt;
    }
    const auto index_next = backedge->value;
    const auto& next = function.values[index_next.value];
    if (next.kind != ValueKind::Binary ||
        next.binary != (down ? BinaryOperation::Subtract : BinaryOperation::Add) || next.operands.size() != 2) {
        return std::nullopt;
    }
    std::optional<ValueId> step;
    if (next.operands[0] == index_id) step = next.operands[1];
    else if (!down && next.operands[1] == index_id) step = next.operands[0];
    if (!step) return std::nullopt;
    const auto& step_value = function.values[step->value];
    if (step_value.kind != ValueKind::ConstantInteger ||
        step_value.integer != 1 || step_value.rare->patch_sink || step_value.integer_high != 0) {
        return std::nullopt;
    }

    const auto comparison_id = *test.terminator.value;
    const auto& condition = function.values[comparison_id.value];
    if (condition.kind != ValueKind::Binary ||
        condition.binary != (flipped ? BinaryOperation::NotEqual : BinaryOperation::Equal) ||
        condition.operands.size() != 2) {
        return std::nullopt;
    }
    std::optional<ValueId> load_id;
    std::optional<ValueId> compared_load_id;
    bool load_on_left = false;
    for (unsigned operand = 0; operand < 2; ++operand) {
        auto candidate = condition.operands[operand];
        const auto compared = candidate;
        const auto* candidate_value = &function.values[candidate.value];
        // Both integer extensions preserve a test against zero.
        if (candidate_value->kind == ValueKind::Cast &&
            (candidate_value->cast == CastOperation::SignExtend ||
             candidate_value->cast == CastOperation::ZeroExtend)) {
            candidate = candidate_value->operands.front();
            candidate_value = &function.values[candidate.value];
        }
        while (candidate_value->kind == ValueKind::Cast &&
               candidate_value->cast == CastOperation::Reinterpret &&
               candidate_value->operands.size() == 1 &&
               integer_type(hir_module, candidate_value->type) &&
               integer_type(
                   hir_module,
                   function.values[candidate_value->operands.front().value]
                       .type) &&
               type_bits(hir_module, candidate_value->type) ==
                   type_bits(
                       hir_module,
                       function.values[candidate_value->operands.front().value]
                           .type)) {
            candidate = candidate_value->operands.front();
            candidate_value = &function.values[candidate.value];
        }
        const auto kind = candidate_value->kind;
        if (kind != ValueKind::PointerLoad &&
            kind != ValueKind::IndexedLoad) {
            continue;
        }
        if (load_id) return std::nullopt;
        load_id = candidate;
        compared_load_id = compared;
        load_on_left = operand == 0;
    }
    if (!load_id || !compared_load_id) return std::nullopt;
    const auto invariant = condition.operands[load_on_left ? 1U : 0U];
    const auto& load = function.values[load_id->value];
    const auto compared_type =
        function.values[compared_load_id->value].type;
    const auto element_bits = type_bits(hir_module, compared_type);
    if (!integer_type(hir_module, load.type) ||
        !integer_type(hir_module, compared_type) ||
        element_bits < 8 ||
        element_bits > 64 || !std::has_single_bit(element_bits) ||
        load.is_volatile_access || !load.effect_input ||
        !load.effect_output ||
        function.values[invariant.value].type != compared_type) {
        return std::nullopt;
    }
    std::optional<ValueId> base;
    if (load.kind == ValueKind::IndexedLoad && load.operands.size() == 2 &&
        is_scan_index(function, load.operands[1], index_id)) {
        base = load.operands[0];
    } else if (load.kind == ValueKind::PointerLoad &&
               load.operands.size() == 1) {
        const auto address_id = load.operands.front();
        const auto& address = function.values[address_id.value];
        if (address.kind == ValueKind::IndexedAddress &&
            address.operands.size() == 2 &&
            is_scan_index(function, address.operands[1], index_id)) {
            base = address.operands[0];
        }
    }
    if (!base) return std::nullopt;
    const auto base_definition = definitions[base->value];
    if (base_definition && loop.blocks.contains(base_definition->value)) {
        return std::nullopt;
    }

    for (const auto id : test.values) {
        const auto& value = function.values[id.value];
        if (is_effectful_value(value) && id != *load_id) {
            return std::nullopt;
        }
        if (std::any_of(uses.uses(id).begin(), uses.uses(id).end(),
                        [&](const ValueUse& use) {
                            return use.block != test_id;
                        })) {
            return std::nullopt;
        }
    }
    for (const auto id : header.values) {
        if (is_effectful_value(function.values[id.value])) {
            return std::nullopt;
        }
    }
    for (const auto id : latch.values) {
        const auto& value = function.values[id.value];
        if (is_effectful_value(value) ||
            (id != index_next && value.kind != ValueKind::ConstantInteger)) {
            return std::nullopt;
        }
    }
    return ZeroScan{loop, index_id, *initial_index, range.operands[1], index_next, *base, *load_id, invariant};
}

// Skip whole groups of zeros. The original loop decides both exits, including
// which element stopped a group. All speculative reads must be in bounds.
bool widen_zero_scan(ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
                     const CompilerOptions& options, const ZeroScan& p) {
    using B = BinaryOperation;
    const auto pre = p.loop.preheader;
    const auto head = p.loop.header;
    const auto& first = function.values[p.initial_index.value];
    const auto& bound = function.values[p.bound.value];
    const auto& zero = function.values[p.invariant.value];
    const auto& load = function.values[p.load.value];
    for (const auto block : p.loop.blocks)
        for (const auto id : function.blocks[block].values)
            if (function.values[id.value].rare->patch_sink) return false;
    if (zero.kind != ValueKind::ConstantInteger || zero.integer ||
        zero.integer_high || zero.rare->patch_sink || first.rare->patch_sink || bound.rare->patch_sink ||
        bound.kind != ValueKind::ConstantInteger || bound.integer_high ||
        load.bit_field_region || load.rare->patch_sink || load.partial_update_read) return false;
    const auto index_type = first.type;
    const auto bits = detail::integer_bits(module, index_type);
    const auto base_type = function.values[p.base.value].type;
    const auto& pointer = module.type(base_type);
    const auto element = detail::integer_bits(module, load.type) / 8U;
    const auto bytes = std::min(subtarget.integer_register_bits(), subtarget.selected_integer_bits()) / 8U;
    if (bits < 8 || bits > module.address_bits || !element || bytes <= element ||
        !pointer.pointee || pointer.address_space || !std::has_single_bit(element) ||
        detail::integer_bits(module, *pointer.pointee) != element * 8) return false;
    const auto alignment = static_cast<unsigned>(std::min<std::uint64_t>(
        element, assumed_alignment(function, module, subtarget.target(), load)));
    if (subtarget.memory_access_instructions(options, {bytes, alignment, false, false}) != 1)
        return false;

    // A pair of words shares one test. Keep all subscripts in the positive
    // signed range so either extension to address width agrees.
    const auto group = 2 * bytes / element;
    const bool down = function.values[p.index_next.value].binary == B::Subtract;
    const auto high = down ? first.integer : bound.integer;
    const auto low = down ? bound.integer : first.integer;
    if (high <= low || high - low < 2 * group || high > (UINT64_MAX >> (65 - bits)) ||
        high >= (UINT64_MAX >> (65 - module.address_bits)) / element) return false;
    if (readable_extent(function, module, subtarget.target(), p.base, alignment) <
        (high + down) * element) return false;

    const auto count = (high - low) / group * group;
    const auto end = down ? first.integer - count : first.integer + count;
    const auto word = memory_unit_type(module, {0, bytes, false});
    const auto word_pointer = module.pointer_to(word);
    const auto address_type = *module.builtin(BuiltinType::Uptr);
    const auto boolean = *module.builtin(BuiltinType::Bool);
    detail::LoopBuilder b{function, module, load.location};
    const auto test = b.block();
    const auto body = b.block();
    const auto resume = b.block();
    const auto stop = b.constant(pre, index_type, end);
    const auto step = b.constant(pre, index_type, group);
    const auto current = b.phi(test, index_type, {{pre, p.initial_index}, {body, {}}});
    const auto more = b.binary(test, boolean, B::NotEqual, current, stop);
    auto effect = function.blocks[body.value].effect;
    auto index = current;
    if (down) {
        const auto delta = b.constant(pre, index_type, group - 1);
        index = b.binary(body, index_type, B::Subtract, index, delta);
    }
    if (index_type != address_type)
        index = b.cast(body, address_type, bits < module.address_bits ? CastOperation::ZeroExtend
                                                                    : CastOperation::Reinterpret, index);
    ManagedValue address;
    address.kind = ValueKind::IndexedAddress;
    address.type = base_type;
    address.operands = {p.base, index};
    const auto at = b.append(body, std::move(address));
    const auto ptr = b.cast(body, word_pointer, CastOperation::Reinterpret, at);
    const auto read = [&](unsigned offset) {
        ManagedValue value;
        value.kind = ValueKind::IndexedLoad;
        value.type = word;
        value.memory_alignment = alignment;
        const auto displacement = b.constant(pre, address_type, offset);
        value.operands = {ptr, displacement};
        return b.operation(body, std::move(value), effect);
    };
    const auto a = read(0);
    const auto c = read(1);
    const auto both = b.binary(body, word, B::BitOr, a, c);
    const auto literal = b.constant(pre, word, 0);
    const auto empty = b.binary(body, boolean, B::Equal, both, literal);
    const auto next = b.binary(body, index_type, down ? B::Subtract : B::Add, current, step);
    function.values[current.value].incoming.back().value = next;

    auto& header = function.blocks[head.value];
    std::erase(header.predecessors, pre);
    std::erase_if(function.effects[header.effect.value].incoming,
                  [&](const auto& edge) { return edge.predecessor == pre; });
    for (auto& edge : function.values[p.index.value].incoming)
        if (edge.predecessor == pre) edge = {resume, current};
    b.branch(pre, {test}, function.blocks[pre.value].terminator.effect);
    b.branch(test, {body, resume}, function.blocks[test.value].effect, more);
    b.branch(body, {test, resume}, effect, empty);
    b.branch(resume, {head}, function.blocks[resume.value].effect);
    kill_packed_debug_bindings(function, p.loop, body);
    return true;
}

} // namespace cross::mir
