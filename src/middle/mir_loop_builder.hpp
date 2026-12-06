// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "middle/mir_transform.hpp"

namespace cross::mir::detail {

inline unsigned integer_bits(const hir::Module& module, hir::TypeId id) {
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

inline std::optional<ValueId> incoming_from(const ManagedValue& value, BlockId block) {
    for (const auto& edge : value.incoming)
        if (edge.predecessor == block) return edge.value;
    return std::nullopt;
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

} // namespace cross::mir::detail
