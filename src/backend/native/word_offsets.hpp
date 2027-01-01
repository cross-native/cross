// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/function_selector.hpp"

#include <type_traits>

namespace cross::native {

// Collect byte displacements on an address, modulo its width.
// Targets supply the plain, nonrelocatable forms that accept a new offset.
template<class Word = std::uint32_t, class Delta, class Displaced, class Fits>
bool fold_word_offsets(machine::Function& f, Delta delta, Displaced displaced, Fits fits) {
    struct OffsetSum {
        machine::Register base;
        Word offset;
    };
    std::vector<std::optional<OffsetSum>> sums(f.virtual_registers.size());
    bool changed = false;
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        if (i.defs.size() == 1 && i.uses.size() == 1 &&
            i.defs[0].kind == machine::RegisterKind::Virtual && i.uses[0].kind == machine::RegisterKind::Virtual) {
            if (auto step = delta(i)) {
                auto a = sums[i.uses[0].id].value_or(OffsetSum{i.uses[0], 0});
                a.offset += *step;
                sums[i.defs[0].id] = a;
            }
        }
        if (!displaced(i)) continue;
        const auto base = i.may_store ? 1U : 0U;
        const auto r = i.uses[base];
        if (r.kind != machine::RegisterKind::Virtual || !sums[r.id]) continue;
        const auto& a = *sums[r.id];
        const auto offset = static_cast<std::make_signed_t<Word>>(a.offset +
            static_cast<Word>(std::get<machine::ImmediateOperand>(i.operands[base + 1]).value));
        if (!fits(i, offset)) continue;
        i.uses[base] = a.base;
        i.operands[base] = register_operand(a.base);
        i.operands[base + 1] = immediate_operand(static_cast<std::uint64_t>(offset), true);
        changed = true;
    }
    return changed;
}

} // namespace cross::native
