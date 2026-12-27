// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace cross::mir {

class SlotSet {
public:
    explicit SlotSet(std::size_t count = 0) : words_((count + 63) / 64) {}
    void insert(std::size_t index) { words_[index / 64] |= std::uint64_t{1} << (index % 64); }
    void erase(std::size_t index) { words_[index / 64] &= ~(std::uint64_t{1} << (index % 64)); }
    bool contains(std::size_t index) const {
        return (words_[index / 64] & (std::uint64_t{1} << (index % 64))) != 0;
    }
    bool empty() const { return std::ranges::all_of(words_, [](auto word) { return word == 0; }); }
    void join(const SlotSet& other) {
        for (std::size_t word = 0; word < words_.size(); ++word) words_[word] |= other.words_[word];
    }
    // The members that `other` lacks.
    [[nodiscard]] SlotSet without(const SlotSet& other) const {
        auto result = *this;
        for (std::size_t word = 0; word < words_.size(); ++word) result.words_[word] &= ~other.words_[word];
        return result;
    }
    template <typename Visit>
    void each(Visit visit) const {
        for (std::size_t word = 0; word < words_.size(); ++word) {
            for (auto bits = words_[word]; bits != 0; bits &= bits - 1)
                visit(word * 64 + static_cast<std::size_t>(std::countr_zero(bits)));
        }
    }
    friend bool operator==(const SlotSet&, const SlotSet&) = default;

private:
    std::vector<std::uint64_t> words_;
};

// Transfer updates the exit set in place to the set needed on entry.
// Once the sets converge, visit each block with its final exit set.
template <typename Transfer>
void visit_slot_liveness(const ManagedFunction& function, Transfer transfer) {
    const auto count = function.slots.size();
    SlotSet on_return(count);
    for (std::size_t i = 0; i < count; ++i)
        if (function.slots[i].live_on_return) on_return.insert(i);

    std::vector<SlotSet> live_in(function.blocks.size(), SlotSet(count));
    const auto live_out = [&](const ManagedBlock& block) {
        SlotSet live = block.terminator.kind == TerminatorKind::Return ? on_return : SlotSet(count);
        for (const auto successor : block.terminator.successors) live.join(live_in[successor.value]);
        return live;
    };
    // Start in reverse layout order. Only predecessors of a changed
    // entry can see a new exit set, including the block itself on a loop.
    std::vector<BlockId> pending;
    pending.reserve(function.blocks.size());
    for (const auto& block : function.blocks) pending.push_back(block.id);
    std::vector<bool> queued(function.blocks.size(), true);
    while (!pending.empty()) {
        const auto id = pending.back().value;
        pending.pop_back();
        queued[id] = false;
        const auto& block = function.blocks[id];
        auto live = live_out(block);
        transfer(block, live, false);
        if (live == live_in[id]) continue;
        live_in[id] = std::move(live);
        for (const auto pred : block.predecessors) {
            if (queued[pred.value]) continue;
            queued[pred.value] = true;
            pending.push_back(pred);
        }
    }
    for (const auto& block : function.blocks) {
        auto live = live_out(block);
        transfer(block, live, true);
    }
}

} // namespace cross::mir
