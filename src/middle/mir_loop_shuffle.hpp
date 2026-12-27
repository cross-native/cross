// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_loop_builder.hpp"

#include <array>
#include <algorithm>

namespace cross::mir::detail {

// Describe a permutation in bytes, even when its elements are wider.
// Each piece contributes disjoint bytes from one 16-byte table. Index
// 255 zeros a byte on both table-lookup and byte-shuffle machines.
struct RecordShuffle {
    static constexpr unsigned bytes = 16;
    using Mask = std::array<unsigned char, bytes>;
    struct Piece {
        unsigned source;
        Mask indices;
        bool identity;
    };
    std::vector<std::vector<Piece>> outputs{};
    unsigned lookups{}, merges{};

    template<class Source>
    void plan(unsigned fields, unsigned element, const Source& source) {
        const auto lanes = bytes / element;
        for (unsigned i = 0; i < fields; ++i) {
            auto& pieces = outputs.emplace_back();
            for (unsigned j = 0; j < fields; ++j) {
                Mask indices;
                indices.fill(255);
                bool used = false, identity = true;
                for (unsigned k = 0; k < lanes; ++k) {
                    const unsigned item = source(i, k, lanes);
                    if (item / lanes != j) continue;
                    const auto at = item % lanes;
                    used = true;
                    for (unsigned b = 0; b < element; ++b)
                        indices[k * element + b] = static_cast<unsigned char>(at * element + b);
                    identity &= at == k;
                }
                if (!used) continue;
                identity &= std::ranges::find(indices, 255) == indices.end();
                pieces.push_back({j, indices, identity});
                lookups += !identity;
            }
            merges += static_cast<unsigned>(pieces.size()) - 1;
        }
    }
};

// Reuse a constant table across groups, including the packed cleanup.
struct ShuffleBuilder {
    LoopBuilder& b;
    hir::Module& m;
    BlockId pre;
    std::vector<std::pair<RecordShuffle::Mask, ValueId>> masks{};

    ValueId literal(const RecordShuffle::Mask& indices, hir::TypeId type) {
        for (const auto& [mask, value] : masks)
            if (mask == indices) return value;
        const auto byte = *m.builtin(BuiltinType::U8);
        const auto word = *m.builtin(BuiltinType::Uptr);
        ManagedValue v;
        v.kind = ValueKind::Splat;
        v.type = type;
        v.operands = {b.constant(pre, byte, indices[0])};
        auto id = b.append(pre, v);
        v.kind = ValueKind::InsertElement;
        for (unsigned i = 1; i < indices.size(); ++i) {
            if (indices[i] == indices[0]) continue;
            v.operands = {id, b.constant(pre, word, i), b.constant(pre, byte, indices[i])};
            id = b.append(pre, v);
        }
        masks.emplace_back(indices, id);
        return id;
    }

    std::vector<ValueId> emit(const RecordShuffle& plan, BlockId body, hir::TypeId packed,
                              std::span<const ValueId> inputs) {
        const auto type = m.vector_of(*m.builtin(BuiltinType::U8), RecordShuffle::bytes);
        std::vector<ValueId> result;
        for (const auto& pieces : plan.outputs) {
            std::optional<ValueId> combined;
            for (const auto& p : pieces) {
                auto x = inputs[p.source];
                if (type != packed) x = b.cast(body, type, CastOperation::Reinterpret, x);
                if (!p.identity) {
                    ManagedValue v;
                    v.kind = ValueKind::Intrinsic;
                    v.type = type;
                    v.intrinsic = IntrinsicOperation::ShuffleBytes;
                    v.operands = {x, literal(p.indices, type)};
                    x = b.append(body, std::move(v));
                }
                combined = combined ? b.binary(body, type, BinaryOperation::BitOr, *combined, x) : x;
            }
            result.push_back(type == packed ? *combined : b.cast(body, packed, CastOperation::Reinterpret, *combined));
        }
        return result;
    }
};

} // namespace cross::mir::detail
