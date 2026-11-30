// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "middle/mir_transform.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <bit>
#include <functional>
#include <unordered_map>
#include <unordered_set>

namespace cross::mir {
namespace {

unsigned integer_bits(const hir::Module& module, hir::TypeId id) {
    const auto& type = module.type(id);
    if (type.kind != hir::Type::Kind::Builtin || type.is_atomic) return 0;
    switch (type.builtin) {
    case BuiltinType::U8: case BuiltinType::I8: return 8;
    case BuiltinType::U16: case BuiltinType::I16: return 16;
    case BuiltinType::U32: case BuiltinType::I32: return 32;
    case BuiltinType::U64: case BuiltinType::I64: return 64;
    case BuiltinType::Uptr: case BuiltinType::Iptr: return module.address_bits;
    default: return 0;
    }
}

std::optional<ValueId> incoming_from(const ManagedValue& value, BlockId block) {
    for (const auto& edge : value.incoming)
        if (edge.predecessor == block) return edge.value;
    return std::nullopt;
}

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
};

// A top-tested unit induction, one store stream, and loads/bitwise expressions
// whose lanes do not communicate. Other effects and carried state stay scalar.
std::optional<MemoryLoop> memory_loop(const ManagedFunction& function,
                                      const hir::Module& module,
                                      const TargetInfo& target,
                                      const CanonicalLoop& loop) {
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
    if (condition.kind != ValueKind::Binary || condition.operands.size() != 2 ||
        (condition.binary != BinaryOperation::UnsignedLess &&
         condition.binary != BinaryOperation::SignedLess)) return std::nullopt;
    const auto index = condition.operands[0];
    const auto& phi = function.values[index.value];
    if (phi.kind != ValueKind::Phi || integer_bits(module, phi.type) == 0 ||
        integer_bits(module, phi.type) > module.address_bits) return std::nullopt;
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
    const auto initial = incoming_from(phi, loop.preheader);
    const auto next = incoming_from(phi, latch);
    if (!initial || !next) return std::nullopt;
    const auto& start = function.values[initial->value];
    const auto& update = function.values[next->value];
    if (start.kind != ValueKind::ConstantInteger || start.integer != 0 ||
        start.integer_high != 0 || update.kind != ValueKind::Binary ||
        update.binary != BinaryOperation::Add || update.operands.size() != 2)
        return std::nullopt;
    const auto step = update.operands[0] == index ? update.operands[1]
        : update.operands[1] == index ? update.operands[0] : *next;
    const auto& increment = function.values[step.value];
    if (increment.kind != ValueKind::ConstantInteger || increment.integer != 1 ||
        increment.integer_high != 0) return std::nullopt;

    MemoryLoop result{loop, body, latch, index, *initial, condition.operands[1],
                      {}, {}, 0, {}, {}, {}};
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
        if ((value.kind == ValueKind::Phi && id != index) ||
            value.effect_input || value.effect_output) return std::nullopt;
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
    if (result.element_bits != 8 && result.element_bits != 16) return std::nullopt;
    result.alignment = store.memory_alignment ? store.memory_alignment : result.element_bits / 8;
    const auto address_base = [&](ValueId id) -> std::optional<ValueId> {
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
            if (extension.kind == ValueKind::Cast && extension.operands.size() == 1 &&
                (extension.cast == CastOperation::ZeroExtend ||
                 extension.cast == CastOperation::SignExtend)) subscript = extension.operands[0];
            if (subscript != index || !invariant(value.operands[0]) ||
                pointer.kind != hir::Type::Kind::Pointer || pointer.address_space != 0 ||
                !pointer.pointee || integer_bits(module, *pointer.pointee) != result.element_bits ||
                hir::layout_size(module, *pointer.pointee, target).value_or(0) != result.element_bits / 8)
                return false;
            result.sources.push_back(value.operands[0]);
            result.alignment = std::min(result.alignment,
                value.memory_alignment ? value.memory_alignment : result.element_bits / 8);
            return true;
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
    // Only the induction can escape: the unchanged scalar tail defines its
    // final value even when it executes no iterations.
    const auto escapes = [&](ValueId id) {
        return id != index && result.values.contains(id.value);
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

class LoopBuilder {
public:
    ManagedFunction& function;
    SourceLocation location;
    ValueId append(BlockId block, ManagedValue value) {
        value.id = ValueId{static_cast<std::uint32_t>(function.values.size())};
        if (!value.location.valid()) value.location = location;
        function.values.push_back(std::move(value));
        const auto id = function.values.back().id;
        function.blocks[block.value].values.push_back(id);
        return id;
    }
    ValueId constant(BlockId block, hir::TypeId type, std::uint64_t integer) {
        ManagedValue value;
        value.type = type;
        value.integer = integer;
        return append(block, std::move(value));
    }
    ValueId binary(BlockId block, hir::TypeId type, BinaryOperation op, ValueId a, ValueId b) {
        ManagedValue value;
        value.kind = ValueKind::Binary;
        value.type = type;
        value.binary = op;
        value.operands = {a, b};
        return append(block, std::move(value));
    }
    ValueId cast(BlockId block, hir::TypeId type, CastOperation op, ValueId operand) {
        ManagedValue value;
        value.kind = ValueKind::Cast;
        value.type = type;
        value.cast = op;
        value.operands = {operand};
        return append(block, std::move(value));
    }
    ValueId phi(BlockId block, hir::TypeId type, std::vector<PhiIncoming> incoming) {
        ManagedValue value;
        value.kind = ValueKind::Phi;
        value.type = type;
        value.incoming = std::move(incoming);
        return append(block, std::move(value));
    }
    EffectId effect_phi(std::vector<EffectIncoming> incoming) {
        ManagedEffect effect;
        effect.id = EffectId{static_cast<std::uint32_t>(function.effects.size())};
        effect.kind = EffectKind::Phi;
        effect.location = location;
        effect.incoming = std::move(incoming);
        function.effects.push_back(std::move(effect));
        return function.effects.back().id;
    }
    BlockId block() {
        ManagedBlock block;
        block.id = BlockId{static_cast<std::uint32_t>(function.blocks.size())};
        block.location = location;
        block.effect = effect_phi({});
        function.blocks.push_back(std::move(block));
        return function.blocks.back().id;
    }
    void branch(BlockId block, std::vector<BlockId> successors, EffectId effect,
                std::optional<ValueId> condition = {}) {
        auto& term = function.blocks[block.value].terminator;
        term.kind = condition ? TerminatorKind::ConditionalBranch : TerminatorKind::Branch;
        term.location = location;
        term.value = condition;
        term.successors = successors;
        term.effect = effect;
        for (const auto target : successors) {
            function.blocks[target.value].predecessors.push_back(block);
            function.effects[function.blocks[target.value].effect.value].incoming.push_back({block, effect});
        }
    }
    ValueId operation(BlockId block, ManagedValue value, EffectId& current) {
        ManagedEffect effect;
        effect.id = EffectId{static_cast<std::uint32_t>(function.effects.size())};
        effect.kind = EffectKind::Operation;
        effect.location = location;
        effect.input = current;
        value.effect_input = current;
        value.effect_output = effect.id;
        const auto id = append(block, std::move(value));
        effect.operation = id;
        function.effects.push_back(std::move(effect));
        current = function.effects.back().id;
        return id;
    }
};

void widen_memory_loop(ManagedFunction& function, hir::Module& module,
                       const Subtarget& subtarget, const MemoryLoop& pattern,
                       unsigned bytes, bool peel) {
    LoopBuilder b{function, function.blocks[pattern.loop.header.value].location};
    const auto pre = pattern.loop.preheader;
    const auto header = pattern.loop.header;
    const auto index_type = function.values[pattern.index.value].type;
    const auto address_type = *module.builtin(BuiltinType::Uptr);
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
    if (safe) incoming.push_back({guard, pattern.initial});
    incoming.push_back({unit_header, limit});
    auto& pre_term = function.blocks[pre.value].terminator;
    pre_term.successors = {guard};
    b.branch(pre, {guard}, pre_term.effect);
    b.branch(guard, safe ? std::vector{peel_entry, header} : std::vector{peel_entry},
             function.blocks[guard.value].effect, safe);
    b.branch(peel_entry, {peel_header}, function.blocks[peel_entry.value].effect);
    b.branch(peel_header, {peel_body, setup}, function.blocks[peel_header.value].effect, peeling);
    b.branch(peel_body, {peel_header}, peel_effect);
    b.branch(setup, {unit_header}, function.blocks[setup.value].effect);
    b.branch(unit_header, {unit_body, header}, function.blocks[unit_header.value].effect, continuing);
    b.branch(unit_body, {unit_header}, unit_effect);
}

} // namespace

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
    if (vector_bytes > bytes) {
        const auto cost = subtarget.memory_access_instructions(options, {vector_bytes, vector_bytes, true, true});
        if (cost == 0 || cost * bytes <= unit_cost * vector_bytes) return false;
    }
    bool changed = false;
    for (const auto& loop : loops) {
        const auto pattern = memory_loop(function, module, subtarget.target(), loop);
        if (!pattern) continue;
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
        widen_memory_loop(function, module, subtarget, *pattern, bytes, peel);
        changed = true;
    }
    return changed;
}

} // namespace cross::mir
