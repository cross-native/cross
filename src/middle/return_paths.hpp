// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cross {

// Blocks from which control can reach a normal return or an unknown exit.
// Walk backwards so that cycles without an exit need no special treatment.
// The default includes every block, for frames required to keep all saves.
class ReturnPaths {
public:
    ReturnPaths() = default;

    template<class Block, class Exit, class Successors>
    ReturnPaths(const std::vector<Block>& blocks, Exit exit, Successors successors) {
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> incoming;
        std::vector<std::uint32_t> pending;
        for (const auto& block : blocks) {
            const auto id = block.id.value;
            if (exit(block)) {
                pending.push_back(id);
                continue;
            }
            excluded_.insert(id);
            for (auto edge : successors(block)) incoming[edge.value].push_back(id);
        }
        while (!pending.empty()) {
            const auto id = pending.back();
            pending.pop_back();
            const auto parents = incoming.find(id);
            if (parents == incoming.end()) continue;
            for (auto pred : parents->second)
                if (excluded_.erase(pred)) pending.push_back(pred);
        }
    }

    [[nodiscard]] bool all() const { return excluded_.empty(); }
    [[nodiscard]] bool contains(auto id) const { return !excluded_.contains(id.value); }

private:
    std::unordered_set<std::uint32_t> excluded_;
};

} // namespace cross
