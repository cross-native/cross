// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "target/subtarget.hpp"

#include <algorithm>
#include <array>

namespace cross::mir {

using LaneMask = std::array<std::uint8_t, 32>;

inline bool is_permutation(const ManagedValue& v) {
    return v.kind == ValueKind::Intrinsic && v.intrinsic == IntrinsicOperation::PermuteLanes;
}

inline LaneMask permutation_mask(const ManagedValue& v) {
    LaneMask mask;
    const std::array words{v.integer, v.integer_high, v.rare->lanes16, v.rare->lanes24};
    for (unsigned i = 0; i < mask.size(); ++i)
        mask[i] = static_cast<std::uint8_t>(words[i / 8] >> (8 * (i % 8)));
    return mask;
}

inline bool valid_permutation(const ManagedFunction& f, const hir::Module& m, const ManagedValue& v) {
    const auto& type = m.type(v.type);
    if (type.kind != hir::Type::Kind::Vector || !type.element || type.scalable ||
        (type.lanes != 2 && type.lanes != 4 && type.lanes != 8 && type.lanes != 16 && type.lanes != 32) ||
        v.operands.empty() || v.operands.size() > 2) return false;
    const auto& element = m.type(*type.element);
    const auto bits = hir::type_bits(m, *type.element);
    if (element.kind != hir::Type::Kind::Builtin || element.builtin == BuiltinType::Label ||
        element.builtin == BuiltinType::Bool || (bits != 8 && bits != 16 && bits != 32 && bits != 64))
        return false;
    for (auto id : v.operands)
        if (id.value >= f.values.size() || f.values[id.value].type != v.type) return false;
    const auto mask = permutation_mask(v);
    for (unsigned i = 0; i < mask.size(); ++i)
        if (i < type.lanes ? mask[i] >= type.lanes * v.operands.size() : mask[i] != 0) return false;
    return true;
}

// Fold at construction so both planners get the same composition rules.
// Reindex by first use, discarding duplicate and unreferenced inputs. Only
// look through another permutation when the composed form is no dearer.
template<class Emit>
ValueId permute_lanes(const ManagedFunction& f, const Subtarget& target, const LanePermutation& q,
                      std::span<const ValueId> inputs, Emit emit, bool compose_inputs = true) {
    const auto n = q.count();
    const auto get = [&](ValueId id) -> const ManagedValue& { return f.values[id.value]; };
    struct Form {
        std::vector<ValueId> sources;
        LaneMask mask{};
    };
    const auto fold = [&](bool compose) {
        Form form;
        for (unsigned i = 0; i < n; ++i) {
            auto id = inputs[q.lanes[i] / n];
            auto lane = q.lanes[i] % n;
            if (compose && is_permutation(get(id))) {
                const auto& inner = get(id);
                const auto from = permutation_mask(inner)[lane];
                id = inner.operands[from / n];
                lane = from % n;
            }
            const auto at = std::ranges::find(form.sources, id);
            const auto source = at - form.sources.begin();
            if (at == form.sources.end()) form.sources.push_back(id);
            // A structure transfer needs the original column indices,
            // even when a broadcast made its lanes interchangeable.
            if (compose_inputs && get(id).kind == ValueKind::Splat) lane = i;
            form.mask[i] = static_cast<std::uint8_t>(source * n + lane);
        }
        return form;
    };
    auto form = fold(false);
    const auto price = [&](const Form& x) {
        return target.lane_permutation({q.element_bits, q.floating, {x.mask.data(), n}});
    };
    auto recipe = price(form);
    if (compose_inputs && std::ranges::any_of(form.sources, [&](ValueId id) { return is_permutation(get(id)); })) {
        auto composed = fold(true);
        if (composed.sources.size() <= 2) {
            auto next = price(composed);
            if (next && (!recipe || next->issue <= recipe->issue)) {
                form = std::move(composed);
                recipe = std::move(next);
            }
        }
    }
    if (!recipe) {
        form.sources.assign(inputs.begin(), inputs.end());
        std::ranges::copy(q.lanes, form.mask.begin());
    }
    if (recipe && recipe->steps.empty()) return form.sources.front();
    ManagedValue v;
    v.kind = ValueKind::Intrinsic;
    v.intrinsic = IntrinsicOperation::PermuteLanes;
    v.type = get(form.sources.front()).type;
    v.operands = std::move(form.sources);
    for (unsigned i = 0; i < n; ++i)
        (i < 8 ? v.integer : i < 16 ? v.integer_high : i < 24 ? v.rare.edit().lanes16 : v.rare.edit().lanes24)
            |= std::uint64_t{form.mask[i]} << (8 * (i % 8));
    return emit(std::move(v));
}

} // namespace cross::mir
