// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_loop_builder.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <functional>
#include <unordered_map>
#include <unordered_set>

namespace cross::mir {
namespace {

using detail::integer_bits;
using detail::incoming_from;
using detail::LoopBuilder;

bool bitwise(BinaryOperation operation) {
    return operation == BinaryOperation::BitAnd ||
           operation == BinaryOperation::BitOr ||
           operation == BinaryOperation::BitXor;
}

struct MemoryLoop {
    CanonicalLoop loop;
    BlockId body;
    BlockId latch;
    ValueId index;
    ValueId initial;
    ValueId bound;
    ValueId store;
    ValueId destination;
    unsigned element_bits{};
    std::unordered_set<std::uint32_t> values;
    std::unordered_set<std::uint32_t> expression;
    std::vector<ValueId> sources;
    unsigned alignment{1};
    bool countdown{};
    bool pointer_end{};
    std::vector<std::pair<ValueId, ValueId>> pointers;
};

// A top-tested unit induction, one store stream, and loads/bitwise expressions
// whose lanes do not communicate. Other effects and carried state stay scalar.
std::optional<MemoryLoop> memory_loop(const ManagedFunction& function,
                                      const hir::Module& module,
                                      const TargetInfo& target,
                                      const CanonicalLoop& loop, bool packed, bool fill = false) {
    if (loop.blocks.size() < 2 || loop.blocks.size() > 3) return std::nullopt;
    for (const auto& label : function.labels)
        if (loop.blocks.contains(label.block.value)) return std::nullopt;
    const auto& header = function.blocks[loop.header.value];
    const auto& term = header.terminator;
    if (term.kind != TerminatorKind::ConditionalBranch || !term.value ||
        term.successors.size() != 2 ||
        !loop.blocks.contains(term.successors[0].value) ||
        term.successors[0] == loop.header ||
        loop.blocks.contains(term.successors[1].value)) return std::nullopt;
    const auto& condition = function.values[term.value->value];
    const auto constant = [&](ValueId id, std::uint64_t integer) {
        const auto& value = function.values[id.value];
        return value.kind == ValueKind::ConstantInteger && value.integer == integer &&
               value.integer_high == 0;
    };
    if (condition.kind != ValueKind::Binary || condition.operands.size() != 2) return std::nullopt;
    auto index = condition.operands[0];
    auto limit = condition.operands[1];
    const bool pointer_end = packed &&
        module.type(function.values[index.value].type).kind == hir::Type::Kind::Pointer;
    const bool countdown = !pointer_end && packed && condition.binary == BinaryOperation::NotEqual &&
                           constant(limit, 0);
    if (pointer_end) {
        const bool reversed = function.values[index.value].kind != ValueKind::Phi;
        if (reversed) std::swap(index, limit);
        if (condition.binary != BinaryOperation::NotEqual && condition.binary !=
            (reversed ? BinaryOperation::UnsignedGreater : BinaryOperation::UnsignedLess))
            return std::nullopt;
    } else if (!countdown && condition.binary != BinaryOperation::UnsignedLess &&
               condition.binary != BinaryOperation::SignedLess &&
               !(fill && (condition.binary == BinaryOperation::UnsignedLessEqual ||
                          condition.binary == BinaryOperation::SignedLessEqual ||
                          condition.binary == BinaryOperation::NotEqual))) return std::nullopt;
    const auto& induction = function.values[index.value];
    const auto bits = integer_bits(module, induction.type);
    if (induction.kind != ValueKind::Phi || (!pointer_end && (!bits || bits > module.address_bits)))
        return std::nullopt;
    const auto body = term.successors[0];
    auto latch = body;
    const auto& body_block = function.blocks[body.value];
    if (body_block.predecessors != std::vector<BlockId>{loop.header} ||
        body_block.terminator.kind != TerminatorKind::Branch ||
        body_block.terminator.successors.size() != 1) return std::nullopt;
    if (body_block.terminator.successors[0] != loop.header) {
        latch = body_block.terminator.successors[0];
        if (loop.blocks.size() != 3 || !loop.blocks.contains(latch.value) ||
            function.blocks[latch.value].predecessors != std::vector<BlockId>{body} ||
            function.blocks[latch.value].terminator.kind != TerminatorKind::Branch ||
            function.blocks[latch.value].terminator.successors !=
                std::vector<BlockId>{loop.header}) return std::nullopt;
    } else if (loop.blocks.size() != 2) return std::nullopt;
    const auto initial = incoming_from(induction, loop.preheader);
    const auto next = incoming_from(induction, latch);
    if (!initial || !next) return std::nullopt;
    const auto& start = function.values[initial->value];
    const auto& update = function.values[next->value];
    if ((!pointer_end && update.kind != ValueKind::Binary) || update.operands.size() != 2)
        return std::nullopt;
    if (countdown) {
        if (update.operands[0] != index) return std::nullopt;
        const auto minus_one = UINT64_MAX >> (64 - bits);
        if (!(update.binary == BinaryOperation::Subtract && constant(update.operands[1], 1)) &&
            !(update.binary == BinaryOperation::Add && constant(update.operands[1], minus_one)))
            return std::nullopt;
    } else if (!pointer_end) {
        if (start.kind != ValueKind::ConstantInteger || (!fill && !constant(*initial, 0)) ||
            update.binary != BinaryOperation::Add) return std::nullopt;
        const auto step = update.operands[0] == index ? update.operands[1]
            : update.operands[1] == index ? update.operands[0] : *next;
        if (!constant(step, 1)) return std::nullopt;
    }

    MemoryLoop result{loop, body, latch, index, *initial, countdown ? *initial : limit,
                      {}, {}, 0, {}, {}, {}, 1, countdown, pointer_end, {}};
    for (const auto block : loop.blocks)
        for (const auto id : function.blocks[block].values) result.values.insert(id.value);
    for (const auto block : loop.blocks) {
        for (const auto id : function.blocks[block].values) {
            const auto& value = function.values[id.value];
            const auto floating = [&](hir::TypeId type) {
                const auto& t = module.type(type);
                return t.kind == hir::Type::Kind::Builtin &&
                    (t.builtin == BuiltinType::F32 || t.builtin == BuiltinType::F64 || t.builtin == BuiltinType::F80 ||
                     t.builtin == BuiltinType::F128);
            };
            if (floating(value.type) || std::any_of(value.operands.begin(), value.operands.end(),
                [&](ValueId operand) { return floating(function.values[operand.value].type); }))
                return std::nullopt;
        }
    }
    const std::function<bool(ValueId)> invariant = [&](ValueId id) {
        if (!result.values.contains(id.value)) return true;
        const auto& value = function.values[id.value];
        if (value.effect_input || value.effect_output) return false;
        if (value.kind == ValueKind::GlobalAddress || value.kind == ValueKind::SlotAddress)
            return true;
        if (integer_bits(module, value.type) == 0 &&
            module.type(value.type).kind != hir::Type::Kind::Pointer) return false;
        if (value.kind == ValueKind::ConstantInteger) return true;
        if (value.kind != ValueKind::Cast && value.kind != ValueKind::IndexedAddress &&
            !(value.kind == ValueKind::Binary &&
              (bitwise(value.binary) || value.binary == BinaryOperation::Add ||
               value.binary == BinaryOperation::Subtract ||
               value.binary == BinaryOperation::Multiply))) return false;
        return std::all_of(value.operands.begin(), value.operands.end(), invariant);
    };
    if (!invariant(result.bound)) return std::nullopt;
    for (const auto id : header.values) {
        const auto& value = function.values[id.value];
        if (value.effect_input || value.effect_output) return std::nullopt;
        if (value.kind != ValueKind::Phi || (!pointer_end && id == index)) continue;
        if (!packed || module.type(value.type).kind != hir::Type::Kind::Pointer)
            return std::nullopt;
        const auto base = incoming_from(value, loop.preheader);
        const auto carried = incoming_from(value, latch);
        if (!base || !carried || !invariant(*base)) return std::nullopt;
        const auto& advance = function.values[carried->value];
        if (advance.kind != ValueKind::IndexedAddress || advance.operands.size() != 2 ||
            advance.operands[0] != id || !constant(advance.operands[1], 1))
            return std::nullopt;
        result.pointers.emplace_back(id, *base);
    }
    std::optional<ValueId> store_id;
    for (const auto id : body_block.values) {
        const auto& value = function.values[id.value];
        if (value.kind == ValueKind::PointerStore) {
            if (store_id || value.is_volatile_access || value.bit_field_region ||
                value.operands.size() != 2) return std::nullopt;
            store_id = id;
        }
    }
    if (!store_id) return std::nullopt;
    result.store = *store_id;
    const auto& store = function.values[store_id->value];
    result.element_bits = integer_bits(module, function.values[store.operands[1].value].type);
    if (result.element_bits != 8 && result.element_bits != 16 &&
        !(packed && (result.element_bits == 32 || result.element_bits == 64))) return std::nullopt;
    result.alignment = store.memory_alignment ? store.memory_alignment : result.element_bits / 8;
    const auto address_base = [&](ValueId id) -> std::optional<ValueId> {
        for (const auto& [phi, base] : result.pointers) {
            if (phi != id) continue;
            const auto& pointer = module.type(function.values[phi.value].type);
            if (pointer.address_space != 0 || !pointer.pointee ||
                integer_bits(module, *pointer.pointee) != result.element_bits ||
                hir::layout_size(module, *pointer.pointee, target) != result.element_bits / 8)
                return std::nullopt;
            return base;
        }
        if (countdown || pointer_end) return std::nullopt;
        const auto& address = function.values[id.value];
        if (address.kind != ValueKind::IndexedAddress || address.operands.size() != 2 ||
            !invariant(address.operands[0])) return std::nullopt;
        const auto& pointer = module.type(function.values[address.operands[0].value].type);
        if (pointer.kind != hir::Type::Kind::Pointer || pointer.address_space != 0 ||
            !pointer.pointee || integer_bits(module, *pointer.pointee) != result.element_bits ||
            hir::layout_size(module, *pointer.pointee, target).value_or(0) != result.element_bits / 8)
            return std::nullopt;
        auto subscript = address.operands[1];
        const auto& extension = function.values[subscript.value];
        if (packed && extension.kind == ValueKind::Cast && extension.cast == CastOperation::SignExtend &&
            condition.binary == BinaryOperation::UnsignedLess) return std::nullopt;
        if (extension.kind == ValueKind::Cast && extension.operands.size() == 1 &&
            (extension.cast == CastOperation::ZeroExtend ||
             extension.cast == CastOperation::SignExtend)) subscript = extension.operands[0];
        return subscript == index ? std::optional{address.operands[0]} : std::nullopt;
    };
    const auto destination = address_base(store.operands[0]);
    if (!destination) return std::nullopt;
    result.destination = *destination;
    const std::function<bool(ValueId)> expression = [&](ValueId id) {
        if (integer_bits(module, function.values[id.value].type) < result.element_bits)
            return false;
        if (invariant(id)) return true;
        if (!result.expression.insert(id.value).second) return true;
        const auto& value = function.values[id.value];
        if (packed && integer_bits(module, value.type) != result.element_bits) return false;
        if (value.kind == ValueKind::PointerLoad && value.operands.size() == 1 &&
            !value.is_volatile_access && !value.bit_field_region) {
            const auto base = address_base(value.operands[0]);
            if (!base) return false;
            result.alignment = std::min(result.alignment,
                value.memory_alignment ? value.memory_alignment : result.element_bits / 8);
            result.sources.push_back(*base);
            return true;
        }
        if (value.kind == ValueKind::IndexedLoad && value.operands.size() == 2 &&
            !value.is_volatile_access && !value.bit_field_region) {
            const auto& pointer = module.type(function.values[value.operands[0].value].type);
            auto subscript = value.operands[1];
            const auto& extension = function.values[subscript.value];
            if (packed && extension.kind == ValueKind::Cast && extension.cast == CastOperation::SignExtend &&
                condition.binary == BinaryOperation::UnsignedLess) return false;
            if (extension.kind == ValueKind::Cast && extension.operands.size() == 1 &&
                (extension.cast == CastOperation::ZeroExtend ||
                 extension.cast == CastOperation::SignExtend)) subscript = extension.operands[0];
            if (countdown || pointer_end || subscript != index || !invariant(value.operands[0]) ||
                pointer.kind != hir::Type::Kind::Pointer || pointer.address_space != 0 ||
                !pointer.pointee || integer_bits(module, *pointer.pointee) != result.element_bits ||
                hir::layout_size(module, *pointer.pointee, target).value_or(0) != result.element_bits / 8)
                return false;
            result.sources.push_back(value.operands[0]);
            result.alignment = std::min(result.alignment,
                value.memory_alignment ? value.memory_alignment : result.element_bits / 8);
            return true;
        }
        if (packed) {
            // Dropping a pointee qualification after a load preserves its bits.
            return value.kind == ValueKind::Cast && value.cast == CastOperation::Reinterpret &&
                   value.operands.size() == 1 &&
                   integer_bits(module, function.values[value.operands[0].value].type) == result.element_bits &&
                   expression(value.operands[0]);
        }
        if (value.kind == ValueKind::Binary && bitwise(value.binary))
            return std::all_of(value.operands.begin(), value.operands.end(), expression);
        if (value.kind == ValueKind::Unary && value.unary == UnaryOperation::BitNot)
            return expression(value.operands[0]);
        // The low lane bits of promoted integer bitwise expressions do not
        // depend on their extensions or truncations.
        if (value.kind == ValueKind::Cast &&
            (value.cast == CastOperation::Reinterpret || value.cast == CastOperation::Truncate ||
             value.cast == CastOperation::ZeroExtend || value.cast == CastOperation::SignExtend))
            return expression(value.operands[0]);
        return false;
    };
    if (!expression(store.operands[1])) return std::nullopt;
    if (packed) {
        // Only stream pointers represented in the wide loop may advance.
        for (const auto& [phi, base] : result.pointers) {
            const auto& pointer = module.type(function.values[phi.value].type);
            if (!pointer.pointee || pointer.address_space != 0 ||
                hir::layout_size(module, *pointer.pointee, target) != result.element_bits / 8)
                return std::nullopt;
            if (base != result.destination &&
                std::find(result.sources.begin(), result.sources.end(), base) == result.sources.end())
                return std::nullopt;
        }
    }
    bool stored = false;
    for (const auto block : {body, latch}) {
        if (block == body && latch == body && stored) continue;
        for (const auto id : function.blocks[block.value].values) {
            const auto& value = function.values[id.value];
            if (id == *store_id) { stored = true; continue; }
            if (value.effect_input || value.effect_output) {
                if (block != body || stored || !result.expression.contains(id.value) ||
                    (value.kind != ValueKind::PointerLoad && value.kind != ValueKind::IndexedLoad))
                    return std::nullopt;
            } else if (value.kind != ValueKind::ConstantInteger && value.kind != ValueKind::Binary &&
                       value.kind != ValueKind::Unary && value.kind != ValueKind::Cast &&
                       value.kind != ValueKind::IndexedAddress) return std::nullopt;
        }
        if (latch == body) break;
    }
    // The scalar tail resumes each induction at the first unprocessed element,
    // including when the last wide group reaches the exit.
    const auto escapes = [&](ValueId id) {
        return id != index && result.values.contains(id.value) &&
            std::none_of(result.pointers.begin(), result.pointers.end(),
                         [&](const auto& pointer) { return pointer.first == id; });
    };
    for (const auto& block : function.blocks) {
        if (loop.blocks.contains(block.id.value)) continue;
        for (const auto id : block.values) {
            const auto& value = function.values[id.value];
            if (std::any_of(value.operands.begin(), value.operands.end(), escapes)) return std::nullopt;
            for (const auto& edge : value.incoming) if (escapes(edge.value)) return std::nullopt;
            for (const auto& argument : value.call_arguments)
                if (argument.value && escapes(*argument.value)) return std::nullopt;
        }
        if (block.terminator.value && escapes(*block.terminator.value)) return std::nullopt;
    }
    return result;
}

void widen_memory_loop(ManagedFunction& function, hir::Module& module,
                       const Subtarget& subtarget, const MemoryLoop& pattern,
                       unsigned bytes, bool peel, bool scalar_preheader) {
    LoopBuilder b{function, module, function.blocks[pattern.loop.header.value].location};
    const auto pre = pattern.loop.preheader;
    const auto header = pattern.loop.header;
    const auto address_type = *module.builtin(BuiltinType::Uptr);
    const auto index_type = function.values[pattern.index.value].type;
    const auto bool_type = *module.builtin(BuiltinType::Bool);
    const auto unit_type = memory_unit_type(module, {0, bytes, false});
    const auto lanes = bytes * 8 / pattern.element_bits;
    const auto guard = b.block();
    const auto peel_header = b.block();
    const auto peel_body = b.block();
    const auto setup = b.block();
    const auto unit_header = b.block();
    const auto unit_body = b.block();

    std::unordered_map<std::uint32_t, ValueId> hoisted;
    const std::function<ValueId(ValueId)> invariant = [&](ValueId id) -> ValueId {
        if (!pattern.values.contains(id.value)) return id;
        if (const auto found = hoisted.find(id.value); found != hoisted.end()) return found->second;
        auto value = function.values[id.value];
        for (auto& operand : value.operands) operand = invariant(operand);
        const auto copy = b.append(pre, std::move(value));
        hoisted.emplace(id.value, copy);
        return copy;
    };
    auto bound = invariant(pattern.bound);
    const auto zero = b.constant(pre, index_type, 0);
    const auto one = b.constant(pre, index_type, 1);
    const auto lane_shift = b.constant(pre, index_type, static_cast<unsigned>(std::countr_zero(lanes)));
    const auto lane_mask = b.constant(pre, index_type, lanes - 1);
    const auto byte_mask = b.constant(pre, address_type, bytes - 1);
    const auto address_zero = b.constant(pre, address_type, 0);
    const auto unit_bytes = b.constant(pre, address_type, bytes);
    if (function.values[function.blocks[header.value].terminator.value->value].binary ==
        BinaryOperation::SignedLess) {
        const auto positive = b.binary(pre, bool_type, BinaryOperation::SignedGreater, bound, zero);
        ManagedValue clamp;
        clamp.kind = ValueKind::Select;
        clamp.type = index_type;
        clamp.operands = {positive, bound, zero};
        bound = b.append(pre, std::move(clamp));
    }
    const auto destination = invariant(pattern.destination);
    const auto destination_int = b.cast(pre, address_type, CastOperation::Reinterpret, destination);
    std::optional<ValueId> safe;
    const auto require = [&](ValueId condition) {
        safe = safe ? b.binary(guard, bool_type, BinaryOperation::BitAnd, *safe, condition) : condition;
    };
    for (const auto source : pattern.sources) {
        const auto source_int = b.cast(pre, address_type, CastOperation::Reinterpret, invariant(source));
        const auto delta = b.binary(guard, address_type, BinaryOperation::Subtract, destination_int, source_int);
        const auto distant = b.binary(guard, bool_type, BinaryOperation::UnsignedGreaterEqual, delta, unit_bytes);
        const auto same = b.binary(guard, bool_type, BinaryOperation::Equal, delta, address_zero);
        require(b.binary(guard, bool_type, BinaryOperation::BitOr, distant, same));
        if (peel) {
            const auto difference = b.binary(guard, address_type, BinaryOperation::BitXor, destination_int, source_int);
            const auto low = b.binary(guard, address_type, BinaryOperation::BitAnd, difference, byte_mask);
            require(b.binary(guard, bool_type, BinaryOperation::Equal, low, address_zero));
        }
    }
    ValueId peel_count = zero;
    if (peel) {
        // Even an under-aligned typed pointer must be able to reach unit
        // alignment by whole elements before using aligned memory operations.
        if (pattern.element_bits > 8) {
            const auto element_mask = b.constant(pre, address_type, pattern.element_bits / 8 - 1);
            const auto low = b.binary(guard, address_type, BinaryOperation::BitAnd, destination_int, element_mask);
            require(b.binary(guard, bool_type, BinaryOperation::Equal, low, address_zero));
        }
        const auto negative = b.binary(pre, address_type, BinaryOperation::Subtract, address_zero, destination_int);
        peel_count = b.binary(pre, address_type, BinaryOperation::BitAnd, negative, byte_mask);
        if (pattern.element_bits > 8)
            peel_count = b.binary(pre, address_type, BinaryOperation::ShiftRightLogical, peel_count,
                                 b.constant(pre, address_type,
                                            static_cast<unsigned>(std::countr_zero(pattern.element_bits / 8))));
        peel_count = b.cast(pre, index_type,
            integer_bits(module, index_type) < module.address_bits
                ? CastOperation::Truncate : CastOperation::Reinterpret, peel_count);
    }

    const auto short_prefix = b.binary(pre, bool_type, BinaryOperation::UnsignedLess, bound, peel_count);
    ManagedValue prefix_limit;
    prefix_limit.kind = ValueKind::Select;
    prefix_limit.type = index_type;
    prefix_limit.operands = {short_prefix, bound, peel_count};
    const auto peel_limit = b.append(pre, std::move(prefix_limit));
    const auto peel_entry = b.block();
    const auto peeled_index = b.phi(peel_header, index_type, {{peel_entry, zero}, {peel_body, {}}});
    const auto peeling = b.binary(peel_header, bool_type, BinaryOperation::UnsignedLess, peeled_index, peel_limit);
    std::unordered_map<std::uint32_t, ValueId> copies{{pattern.index.value, peeled_index}};
    auto peel_effect = function.blocks[peel_body.value].effect;
    const auto scalar_copy = [&](ValueId id) -> std::optional<ValueId> {
        if (const auto at = copies.find(id.value); at != copies.end()) return at->second;
        if (const auto at = hoisted.find(id.value); at != hoisted.end()) return at->second;
        if (pattern.values.contains(id.value)) return {};
        return id;
    };
    copy_debug_bindings(function, header, function.blocks[peel_header.value], 0, scalar_copy);
    for (const auto original : {pattern.body, pattern.latch}) {
        const auto first = function.blocks[peel_body.value].values.size();
        for (const auto id : function.blocks[original.value].values) {
            auto value = function.values[id.value];
            for (auto& operand : value.operands) {
                if (const auto found = copies.find(operand.value); found != copies.end()) operand = found->second;
                else if (pattern.values.contains(operand.value)) operand = invariant(operand);
            }
            const auto effectful = value.effect_output.has_value();
            value.effect_input.reset();
            value.effect_output.reset();
            copies.emplace(id.value, effectful ? b.operation(peel_body, std::move(value), peel_effect)
                                              : b.append(peel_body, std::move(value)));
        }
        copy_debug_bindings(function, original, function.blocks[peel_body.value], first, scalar_copy);
        if (pattern.latch == pattern.body) break;
    }
    kill_packed_debug_bindings(function, pattern.loop, unit_header);
    const auto peel_next = b.binary(peel_body, index_type, BinaryOperation::Add, peeled_index, one);
    function.values[peeled_index.value].incoming[1].value = peel_next;

    // Subtraction is nonnegative here; rounding the remaining count cannot
    // wrap the induction, including at its maximum representable bound.
    const auto remaining = b.binary(setup, index_type, BinaryOperation::Subtract, bound, peeled_index);
    const auto remainder = b.binary(setup, index_type, BinaryOperation::BitAnd, remaining, lane_mask);
    const auto limit = b.binary(setup, index_type, BinaryOperation::Subtract, bound, remainder);
    // Unit indices start at zero and advance by one, like source loops.
    // Keep the peeled offset in the bases so ordinary unrolling and address
    // induction can share their loop overhead and form pointer recurrences.
    const auto units = b.binary(setup, index_type, BinaryOperation::ShiftRightLogical, remaining, lane_shift);
    const auto unit_index = b.phi(unit_header, index_type, {{setup, zero}, {unit_body, {}}});
    const auto continuing = b.binary(unit_header, bool_type, BinaryOperation::UnsignedLess, unit_index, units);
    auto wide_index = unit_index;
    if (integer_bits(module, index_type) < module.address_bits)
        wide_index = b.cast(unit_body, address_type, CastOperation::ZeroExtend, unit_index);
    std::unordered_map<std::uint32_t, ValueId> unit_bases;
    const auto address = [&](ValueId base) {
        auto found = unit_bases.find(base.value);
        if (found == unit_bases.end()) {
            auto offset = peeled_index;
            if (integer_bits(module, index_type) < module.address_bits)
                offset = b.cast(setup, address_type, CastOperation::ZeroExtend, offset);
            ManagedValue start;
            start.kind = ValueKind::IndexedAddress;
            start.type = function.values[base.value].type;
            start.operands = {invariant(base), offset};
            const auto pointer = b.append(setup, std::move(start));
            const auto unit_base = b.cast(setup, module.pointer_to(unit_type),
                                          CastOperation::Reinterpret, pointer);
            found = unit_bases.emplace(base.value, unit_base).first;
        }
        ManagedValue value;
        value.kind = ValueKind::IndexedAddress;
        value.type = module.pointer_to(unit_type);
        value.operands = {found->second, wide_index};
        return b.append(unit_body, std::move(value));
    };
    std::unordered_map<std::uint32_t, ValueId> packed;
    auto unit_effect = function.blocks[unit_body.value].effect;
    const std::function<ValueId(ValueId)> widen = [&](ValueId id) -> ValueId {
        if (const auto found = packed.find(id.value); found != packed.end()) return found->second;
        auto value = function.values[id.value];
        ValueId result;
        if (!pattern.expression.contains(id.value)) {
            auto scalar = invariant(id);
            const auto lane_type = *module.builtin(pattern.element_bits == 8 ? BuiltinType::U8 : BuiltinType::U16);
            scalar = b.cast(pre, lane_type,
                            integer_bits(module, value.type) > pattern.element_bits
                                ? CastOperation::Truncate : CastOperation::Reinterpret, scalar);
            auto splat = b.cast(pre, unit_type, CastOperation::ZeroExtend, scalar);
            const auto shift_cost = subtarget.integer_operation_cost(
                CostedIntegerOperation::ShiftLeft, {bytes * 8, false}).value_or(1);
            const auto multiply_cost = subtarget.integer_operation_cost(
                CostedIntegerOperation::Multiply, {bytes * 8, false});
            std::uint64_t multiplier{};
            for (unsigned bit = 0; bit < bytes * 8; bit += pattern.element_bits)
                multiplier |= std::uint64_t{1} << bit;
            const auto materialize = subtarget.integer_constant_materialization_cost(
                {bytes * 8, multiplier, 0, false});
            const auto shifts = static_cast<unsigned>(std::countr_zero(lanes));
            if (multiply_cost && *multiply_cost + materialize < shifts * (shift_cost + 1)) {
                splat = b.binary(pre, unit_type, BinaryOperation::Multiply, splat,
                                b.constant(pre, unit_type, multiplier));
            } else {
                for (unsigned shift = pattern.element_bits; shift < bytes * 8; shift *= 2) {
                    const auto moved = b.binary(pre, unit_type, BinaryOperation::ShiftLeft, splat,
                                               b.constant(pre, unit_type, shift));
                    splat = b.binary(pre, unit_type, BinaryOperation::BitOr, splat, moved);
                }
            }
            result = splat;
        } else if (value.kind == ValueKind::PointerLoad || value.kind == ValueKind::IndexedLoad) {
            const auto base = value.kind == ValueKind::IndexedLoad ? value.operands[0]
                : function.values[value.operands[0].value].operands[0];
            value.kind = ValueKind::PointerLoad;
            value.type = unit_type;
            value.operands = {address(base)};
            value.access_offset.reset();
            value.memory_alignment = peel ? bytes : pattern.alignment;
            value.effect_input.reset();
            value.effect_output.reset();
            result = b.operation(unit_body, std::move(value), unit_effect);
        } else if (value.kind == ValueKind::Cast) {
            result = widen(value.operands[0]);
        } else {
            for (auto& operand : value.operands) operand = widen(operand);
            value.type = unit_type;
            result = b.append(unit_body, std::move(value));
        }
        packed.emplace(id.value, result);
        return result;
    };
    const auto stored = widen(function.values[pattern.store.value].operands[1]);
    auto store = function.values[pattern.store.value];
    store.operands = {address(pattern.destination), stored};
    store.access_offset.reset();
    store.memory_alignment = peel ? bytes : pattern.alignment;
    store.effect_input.reset();
    store.effect_output.reset();
    b.operation(unit_body, std::move(store), unit_effect);
    const auto next = b.binary(unit_body, index_type, BinaryOperation::Add, unit_index, one);
    function.values[unit_index.value].incoming[1].value = next;

    // Remove the old outside edge before adding the guarded scalar fallback
    // and the packed loop's scalar tail.
    auto& old_header = function.blocks[header.value];
    std::erase(old_header.predecessors, pre);
    std::erase_if(function.effects[old_header.effect.value].incoming,
                  [&](const EffectIncoming& edge) { return edge.predecessor == pre; });
    auto& incoming = function.values[pattern.index.value].incoming;
    std::erase_if(incoming, [&](const PhiIncoming& edge) { return edge.predecessor == pre; });
    auto scalar = header;
    if (scalar_preheader && safe) {
        // On a target that must compute each indexed address, let address
        // induction consider the scalar loop reached by both entry paths.
        // The alignment fallback can run the entire original trip count.
        scalar = b.block();
        const auto initial = b.phi(scalar, index_type, {{guard, pattern.initial}, {unit_header, limit}});
        function.values[pattern.index.value].incoming.push_back({scalar, initial});
        b.branch(scalar, {header}, function.blocks[scalar.value].effect);
    } else {
        if (safe) incoming.push_back({guard, pattern.initial});
        incoming.push_back({unit_header, limit});
    }
    auto& pre_term = function.blocks[pre.value].terminator;
    pre_term.successors = {guard};
    b.branch(pre, {guard}, pre_term.effect);
    b.branch(guard, safe ? std::vector{peel_entry, scalar} : std::vector{peel_entry},
             function.blocks[guard.value].effect, safe);
    b.branch(peel_entry, {peel_header}, function.blocks[peel_entry.value].effect);
    b.branch(peel_header, {peel_body, setup}, function.blocks[peel_header.value].effect, peeling);
    b.branch(peel_body, {peel_header}, peel_effect);
    b.branch(setup, {unit_header}, function.blocks[setup.value].effect);
    b.branch(unit_header, {unit_body, scalar}, function.blocks[unit_header.value].effect, continuing);
    b.branch(unit_body, {unit_header}, unit_effect);
}

// Move entire groups before entering the original scalar loop. A forward
// copy may read a group ahead when the destination is below the source or
// at least one group above it. A closer forward dependence stays scalar.
bool pack_stream(ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
                 const CompilerOptions& options, const MemoryLoop& pattern, unsigned bytes) {
    const auto pre = pattern.loop.preheader;
    const auto header = pattern.loop.header;
    const auto element = pattern.element_bits / 8;
    const auto address_type = *module.builtin(BuiltinType::Uptr);
    const auto index_type = pattern.pointer_end ? address_type : function.values[pattern.index.value].type;
    const auto truth = *module.builtin(BuiltinType::Bool);
    const auto stored = function.values[pattern.store.value].operands[1];
    const auto scalar = module.unqualified(function.values[stored.value].type);
    const bool copy = !pattern.sources.empty();
    if (function.blocks[pre.value].terminator.successors != std::vector{header}) return false;
    const auto count_bits = integer_bits(module, index_type);
    const auto significant = pattern.pointer_end ? count_bits :
        count_bits - known_leading_zeros(function, module, pattern.bound);
    const auto maximum = UINT64_MAX >> (64 - std::max(significant, 1U));
    const auto group = bytes * 2 / element;
    const auto access_cost = [&](unsigned width, bool vector, unsigned count) {
        const auto cost = [&](bool store) {
            return subtarget.memory_access_instructions(options,
                {width, pattern.alignment, store, vector, false, count});
        };
        const auto load = copy ? cost(false) : 0U;
        const auto store = cost(true);
        return store && (!copy || load) ? store + load : 0U;
    };
    const auto pair_cost = access_cost(bytes, true, 2);
    // Require a native pair at the proven alignment. A strict target can
    // decline, including when only bytewise vector accesses are legal.
    if (!pair_cost || pair_cost >= 2 * access_cost(bytes, true, 1)) return false;
    const auto tail_width = bytes / 2;
    const bool use_pairs = maximum >= group;
    const bool use_tail = tail_width > element && maximum >= tail_width / element &&
        access_cost(tail_width, true, 1) > 0 &&
        access_cost(tail_width, true, 1) <= access_cost(element, false, tail_width / element);
    if (!use_pairs && !use_tail) return false;

    bool guard = false;
    if (copy && pattern.sources.front() != pattern.destination) {
        const AccessAnalysis accesses(function, module, subtarget.target());
        const auto dst = accesses.decompose(pattern.destination);
        const auto src = accesses.decompose(pattern.sources.front());
        guard = dst.base == MemoryAddress::Base::Value || src.base == MemoryAddress::Base::Value ||
                (dst.base == src.base && dst.id == src.id);
    }
    const auto condition = function.values[function.blocks[header.value].terminator.value->value].binary;
    const auto subtract_cost = subtarget.integer_operation_instructions(
        CostedIntegerOperation::Subtract, {module.address_bits, false, {}, true}).value_or(group);
    const auto guard_cost = guard ? 2 + subtract_cost : 0;
    const auto distance_cost = pattern.pointer_end ?
        subtract_cost + (element > 1 ? 1U : 0U) + (condition != BinaryOperation::NotEqual ? 2U : 0U) : 0U;
    const auto wide_cost = use_pairs ? pair_cost : access_cost(tail_width, true, 1);
    const auto scalar_cost = access_cost(element, false, use_pairs ? group : tail_width / element);
    // End-pointer loops pay to compute the distance once. Require the
    // first two groups to cover all setup, even for an unknown trip count.
    const auto groups = pattern.pointer_end ? 2U : 1U;
    if (groups * wide_cost + guard_cost + distance_cost >= groups * scalar_cost)
        return false;

    LoopBuilder b{function, module, function.blocks[header.value].location};
    std::unordered_map<std::uint32_t, ValueId> hoisted;
    const std::function<ValueId(ValueId)> invariant = [&](ValueId id) {
        if (!pattern.values.contains(id.value)) return id;
        if (const auto it = hoisted.find(id.value); it != hoisted.end()) return it->second;
        auto value = function.values[id.value];
        for (auto& op : value.operands) op = invariant(op);
        const auto result = b.append(pre, std::move(value));
        hoisted.emplace(id.value, result);
        return result;
    };
    const auto bound = invariant(pattern.bound);
    auto count = bound;
    const auto clamp = [&](ValueId positive, ValueId zero) {
        ManagedValue value;
        value.kind = ValueKind::Select;
        value.type = index_type;
        value.operands = {positive, count, zero};
        count = b.append(pre, std::move(value));
    };
    if (pattern.pointer_end) {
        const auto start = b.cast(pre, address_type, CastOperation::Reinterpret, pattern.initial);
        const auto end = b.cast(pre, address_type, CastOperation::Reinterpret, bound);
        // Whole elements up to the end pointer are safe to advance. The
        // original scalar test decides any remaining iteration.
        count = b.binary(pre, address_type, BinaryOperation::Subtract, end, start);
        if (element > 1)
            count = b.binary(pre, address_type, BinaryOperation::ShiftRightLogical, count,
                             b.constant(pre, address_type, static_cast<unsigned>(std::countr_zero(element))));
        if (condition != BinaryOperation::NotEqual) {
            const auto zero = b.constant(pre, address_type, 0);
            clamp(b.binary(pre, truth, BinaryOperation::UnsignedLess, start, end), zero);
        }
    } else if (condition == BinaryOperation::SignedLess) {
        const auto zero = b.constant(pre, index_type, 0);
        clamp(b.binary(pre, truth, BinaryOperation::SignedGreater, bound, zero), zero);
    }
    const auto total = count;
    std::vector<ValueId> bases{invariant(pattern.destination)};
    if (copy) bases.push_back(invariant(pattern.sources.front()));
    const auto indexed = [&](BlockId block, ValueId pointer, ValueId offset) {
        ManagedValue address;
        address.kind = ValueKind::IndexedAddress;
        address.type = function.values[pointer.value].type;
        address.operands = {pointer, offset};
        return b.append(block, std::move(address));
    };
    std::optional<ValueId> safe;
    if (guard) {
        const auto dst = b.cast(pre, address_type, CastOperation::Reinterpret, bases[0]);
        const auto src = b.cast(pre, address_type, CastOperation::Reinterpret, bases[1]);
        const auto delta = b.binary(pre, address_type, BinaryOperation::Subtract, dst, src);
        safe = b.binary(pre, truth, BinaryOperation::UnsignedGreaterEqual, delta,
                        b.constant(pre, address_type, use_pairs ? 2 * bytes : tail_width));
    }
    auto& old_header = function.blocks[header.value];
    std::erase(old_header.predecessors, pre);
    std::erase_if(function.effects[old_header.effect.value].incoming,
                  [&](const EffectIncoming& edge) { return edge.predecessor == pre; });
    auto entry = pre;
    auto effect = function.blocks[pre.value].terminator.effect;
    // Each stage advances the stream pointers and carries the exact number
    // of remaining elements into the next stage.
    const auto stage = [&](unsigned width, unsigned units) {
        const auto test = b.block();
        const auto body = b.block();
        b.branch(entry, safe ? std::vector{test, header} : std::vector{test}, effect, safe);
        safe.reset();
        const auto lanes = width / element;
        const auto step = b.constant(pre, index_type, lanes * units);
        const auto remaining = b.phi(test, index_type, {{entry, count}, {body, {}}});
        const auto packed_type = module.vector_of(scalar, lanes);
        const auto pointer_type = module.pointer_to(packed_type);
        std::vector<ValueId> pointers;
        for (const auto base : bases) {
            const auto address = b.cast(entry, pointer_type, CastOperation::Reinterpret, base);
            pointers.push_back(b.phi(test, pointer_type, {{entry, address}, {body, {}}}));
        }
        const auto enough = b.binary(test, truth, BinaryOperation::UnsignedGreaterEqual, remaining, step);
        // The false edge is connected once the next stage is known.
        const auto done = b.block();
        b.branch(test, {body, done}, function.blocks[test.value].effect, enough);
        auto current = function.blocks[body.value].effect;
        std::vector<ValueId> values;
        const auto second = b.constant(pre, address_type, 1);
        if (copy) {
            for (unsigned i = 0; i < units; ++i) {
                ManagedValue load;
                load.kind = ValueKind::PointerLoad;
                load.type = packed_type;
                load.memory_alignment = pattern.alignment;
                load.operands = {i ? indexed(body, pointers[1], second) : pointers[1]};
                values.push_back(b.operation(body, std::move(load), current));
            }
        } else {
            // A splat needs the unqualified lane type even for a may_alias store.
            auto fill = invariant(stored);
            if (function.values[fill.value].type != scalar)
                fill = b.cast(pre, scalar, CastOperation::Reinterpret, fill);
            ManagedValue splat;
            splat.kind = ValueKind::Splat;
            splat.type = packed_type;
            splat.operands = {fill};
            values.assign(units, b.append(pre, std::move(splat)));
        }
        for (unsigned i = 0; i < units; ++i) {
            ManagedValue store;
            store.kind = ValueKind::PointerStore;
            store.type = function.values[pattern.store.value].type;
            store.memory_alignment = pattern.alignment;
            store.operands = {i ? indexed(body, pointers[0], second) : pointers[0], values[i]};
            b.operation(body, std::move(store), current);
        }
        const auto advance = b.constant(pre, address_type, units);
        for (std::size_t i = 0; i < pointers.size(); ++i) {
            const auto next = indexed(body, pointers[i], advance);
            function.values[pointers[i].value].incoming[1].value = next;
            bases[i] = b.cast(done, function.values[bases[i].value].type,
                              CastOperation::Reinterpret, pointers[i]);
        }
        const auto next = b.binary(body, index_type, BinaryOperation::Subtract, remaining, step);
        function.values[remaining.value].incoming[1].value = next;
        b.branch(body, {test}, current);
        kill_packed_debug_bindings(function, pattern.loop, test);
        count = remaining;
        entry = done;
        effect = function.blocks[done.value].effect;
    };
    if (use_pairs) stage(bytes, 2);
    if (use_tail) stage(tail_width, 1);
    b.branch(entry, {header}, effect);
    const auto resume = [&](ValueId phi, ValueId value) {
        auto& incoming = function.values[phi.value].incoming;
        if (!guard) std::erase_if(incoming, [&](const PhiIncoming& edge) { return edge.predecessor == pre; });
        incoming.push_back({entry, value});
    };
    if (!pattern.pointer_end)
        resume(pattern.index, pattern.countdown ? count :
               b.binary(entry, index_type, BinaryOperation::Subtract, total, count));
    for (const auto& [phi, base] : pattern.pointers)
        resume(phi, bases[base == pattern.destination ? 0 : 1]);
    return true;
}

} // namespace

// Reuse the scalar loop's first address and effect. The back edge becomes
// the exit, so the original store runs exactly once with the full extent.
bool form_loop_fills(ManagedFunction& function, hir::Module& module,
                     const Subtarget& subtarget, const CompilerOptions& options,
                     std::span<const CanonicalLoop> loops, const UseLists& uses) {
    if (options.optimize_for != OptimizationGoal::Speed ||
        module.function(function.source).temperature == hir::FunctionTemperature::Cold)
        return false;

    bool changed = false;
    for (const auto& loop : loops) {
        const auto pattern = memory_loop(function, module, subtarget.target(), loop, true, true);
        if (!pattern || !pattern->expression.empty() || !pattern->pointers.empty() ||
            pattern->countdown || pattern->pointer_end) continue;
        if (std::ranges::any_of(uses.uses(pattern->index), [&](const ValueUse& use) {
                return !loop.blocks.contains(use.block.value);
            })) continue;
        if (std::ranges::any_of(pattern->values, [&](auto id) {
                return function.values[id].patch_sink.has_value();
            })) continue;

        auto& header = function.blocks[loop.header.value];
        const auto& bound = function.values[pattern->bound.value];
        if (bound.kind != ValueKind::ConstantInteger || bound.integer_high) continue;
        const auto comparison = function.values[header.terminator.value->value].binary;
        const bool inclusive = comparison == BinaryOperation::SignedLessEqual ||
                               comparison == BinaryOperation::UnsignedLessEqual;
        // Stay in the nonnegative signed range even for unsigned tests.
        // Thus neither the increment nor a signed index extension can wrap.
        const auto& first = function.values[pattern->initial.value];
        const auto bits = integer_bits(module, function.values[pattern->index.value].type);
        const auto maximum = UINT64_MAX >> (65 - bits);
        if (first.integer_high || bound.integer > maximum - inclusive ||
            first.integer > bound.integer) continue;
        const auto count = bound.integer - first.integer + inclusive;
        const auto bytes = pattern->element_bits / 8;
        const auto widest = std::max(subtarget.integer_register_bits() / 8U,
            preferred_vector_bits(subtarget, options, false, 64) / 8U);
        const auto limit = straight_unit_limit(options);
        if (count < 2 || count > limit * widest / bytes || pattern->alignment < bytes)
            continue;
        const auto size = count * bytes;
        if (plan_memory_units(size, std::nullopt, bytes, subtarget, options).size() > limit)
            continue;

        const auto data = function.values[pattern->store.value].operands[1];
        const auto& value = function.values[data.value];
        LoopBuilder builder{function, module, value.location};
        auto byte = data;
        if (bytes > 1) {
            if (value.kind != ValueKind::ConstantInteger) continue;
            const auto low = value.integer & 255U;
            const auto mask = UINT64_MAX >> (64 - pattern->element_bits);
            if (((low * 0x0101010101010101ULL ^ value.integer) & mask) != 0) continue;
            byte = builder.constant(loop.header, *module.builtin(BuiltinType::U8), low);
        }
        const auto length = builder.constant(loop.header, *module.builtin(BuiltinType::Uptr), size);
        auto& store = function.values[pattern->store.value];
        store.kind = ValueKind::Intrinsic;
        store.type = *module.builtin(BuiltinType::Void);
        store.intrinsic = IntrinsicOperation::Memset;
        store.operands[1] = byte;
        store.operands.push_back(length);

        auto& latch = function.blocks[pattern->latch.value];
        auto& exit = function.blocks[header.terminator.successors[1].value];
        header.terminator.kind = TerminatorKind::Branch;
        header.terminator.value.reset();
        header.terminator.successors.resize(1);
        latch.terminator.successors.front() = exit.id;
        std::erase(header.predecessors, latch.id);
        std::erase_if(function.effects[header.effect.value].incoming,
                      [&](const auto& edge) { return edge.predecessor == latch.id; });
        std::erase_if(function.values[pattern->index.value].incoming,
                      [&](const auto& edge) { return edge.predecessor == latch.id; });
        std::replace(exit.predecessors.begin(), exit.predecessors.end(), header.id, latch.id);
        for (auto& edge : function.effects[exit.effect.value].incoming)
            if (edge.predecessor == header.id) edge = {latch.id, latch.terminator.effect};
        for (const auto id : exit.values)
            for (auto& edge : function.values[id.value].incoming)
                if (edge.predecessor == header.id) edge.predecessor = latch.id;
        changed = true;
    }
    return changed;
}

bool vectorize_memory_loops(ManagedFunction& function, hir::Module& module,
                            const Subtarget& subtarget, const CompilerOptions& options,
                            std::span<const CanonicalLoop> loops) {
    if (options.optimize_for != OptimizationGoal::Speed) return false;
    const auto bytes = subtarget.integer_register_bits() / 8;
    if (bytes != 4 && bytes != 8) return false;
    // Prefer a native vector when its memory throughput is at least as good.
    const auto vector_bytes = preferred_vector_bits(subtarget, options, false, 8) / 8;
    const auto unit_cost = subtarget.memory_access_instructions(options, {bytes, bytes, true, false});
    if (unit_cost == 0) return false;
    bool packed = false;
    if (vector_bytes > bytes) {
        const auto cost = subtarget.memory_access_instructions(options, {vector_bytes, vector_bytes, true, true});
        if (cost == 0) return false;
        if (cost * bytes <= unit_cost * vector_bytes) {
            const auto pair = subtarget.memory_access_instructions(
                options, {vector_bytes, vector_bytes, true, true, false, 2});
            if (pair == 0 || pair >= cost * 2) return false;
            packed = true;
        }
    }
    const auto& target = subtarget.target();
    const bool has_indexed_addresses = target.cost_model.indexed_address ||
        std::ranges::any_of(target.instruction_address_modes, [](const auto& mode) {
            return !mode.index_scales.empty();
        });
    bool changed = false;
    for (const auto& loop : loops) {
        const auto pattern = memory_loop(function, module, target, loop, packed);
        if (!pattern) continue;
        if (packed) {
            changed |= pack_stream(function, module, subtarget, options, *pattern, vector_bytes);
            continue;
        }
        const auto element_bytes = pattern->element_bits / 8;
        const auto lanes = bytes / element_bytes;
        const auto& bound = function.values[pattern->bound.value];
        if (bound.kind == ValueKind::ConstantInteger && bound.integer_high == 0 &&
            bound.integer < lanes * 2) continue;
        const auto bound_bits = integer_bits(module, bound.type);
        if (bound_bits - known_leading_zeros(function, module, pattern->bound) <
            static_cast<unsigned>(std::bit_width(lanes))) continue;
        const auto scalar_store = subtarget.memory_access_instructions(options, {element_bytes, element_bytes, true, false});
        const auto scalar_load = subtarget.memory_access_instructions(options, {element_bytes, element_bytes, false, false});
        const auto unit_load = subtarget.memory_access_instructions(options, {bytes, bytes, false, false});
        const auto loads = static_cast<unsigned>(pattern->sources.size());
        if (scalar_store == 0 || (loads && (unit_load == 0 || scalar_load == 0)) ||
            unit_cost + loads * unit_load >= lanes * (scalar_store + loads * scalar_load)) continue;
        const auto unaligned_store = subtarget.memory_access_instructions(options, {bytes, pattern->alignment, true, false});
        const auto unaligned_load = subtarget.memory_access_instructions(options, {bytes, pattern->alignment, false, false});
        const bool peel = unaligned_store == 0 || unaligned_store > unit_cost ||
            (loads && (unaligned_load == 0 || unaligned_load > unit_load));
        const bool scalar_preheader = peel && options.ivopts && !has_indexed_addresses &&
            std::ranges::any_of(pattern->sources, [&](ValueId source) { return source != pattern->destination; });
        widen_memory_loop(function, module, subtarget, *pattern, bytes, peel, scalar_preheader);
        changed = true;
    }
    return changed;
}

} // namespace cross::mir
