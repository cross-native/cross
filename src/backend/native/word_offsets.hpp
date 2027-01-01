// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/function_selector.hpp"

#include <ranges>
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

// A step that starts at a sum nothing else reads starts at the base of that
// sum instead, as along the pointers of an unrolled loop. `restate` gives
// the instruction another base and displacement where a word can hold it.
template<class Word = std::uint32_t, class Delta, class Restate>
bool join_word_steps(machine::Function& f, Delta delta, Restate restate) {
    const auto virt = [](auto r) { return r.kind == machine::RegisterKind::Virtual; };
    const auto step = [&](const auto& i) -> std::optional<Word> {
        if (i.defs.size() != 1 || i.uses.size() != 1 || !virt(i.defs[0]) || !virt(i.uses[0])) return {};
        return delta(i);
    };
    std::vector<unsigned> reads(f.virtual_registers.size());
    machine::for_each_instruction(f, [&](const auto& i) {
        for (const auto r : i.uses) if (virt(r)) ++reads[r.id];
    });
    // Folded displacements leave sums without a reader behind.
    for (auto& block : std::views::reverse(f.blocks)) for (auto& i : std::views::reverse(block.instructions))
        if (step(i) && !reads[i.defs[0].id]) --reads[i.uses[0].id];
    std::vector<std::optional<std::pair<machine::Register, Word>>> sums(reads.size());
    bool changed = false;
    for (auto& block : f.blocks) for (auto& i : block.instructions) {
        const auto amount = step(i);
        if (!amount) continue;
        const auto from = i.uses[0];
        auto& sum = sums[i.defs[0].id];
        sum = {from, *amount};
        if (!sums[from.id] || reads[from.id] != 1 || !reads[i.defs[0].id]) continue;
        const auto [base, offset] = *sums[from.id];
        if (!restate(i, base, static_cast<Word>(offset + *amount))) continue;
        sum = {base, static_cast<Word>(offset + *amount)};
        --reads[from.id];
        ++reads[base.id];
        changed = true;
    }
    return changed;
}

} // namespace cross::native
