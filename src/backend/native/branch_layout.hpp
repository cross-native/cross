// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace cross::native {

// Positions in bytes. A target describes only its local PC-relative edges.
// Site identifies the transfer in the target's final instruction stream.
template<class Label>
class BranchLayout {
public:
    struct Position {
        unsigned part;
        std::int64_t offset;
    };
    struct Edge {
        std::size_t site;
        Position pc;
        Label target;
        std::int64_t lower, upper;
        bool section_relocation;
    };

    void bind(Label label, Position at) { labels_.emplace(label, at); }
    void branch(std::size_t site, Position pc, Label target, std::int64_t lower, std::int64_t upper,
                bool section_relocation = false) {
        edges_.push_back({site, pc, target, lower, upper, section_relocation});
    }

    std::vector<std::size_t> overflows() const {
        std::vector<std::size_t> result;
        for (const auto& edge : edges_) {
            const auto target = labels_.find(edge.target);
            if (target == labels_.end()) continue; // External relocation.
            const auto distance = target->second.offset - edge.pc.offset;
            if (target->second.part != edge.pc.part ? !edge.section_relocation :
                distance < edge.lower || distance >= edge.upper)
                result.push_back(edge.site);
        }
        return result;
    }

private:
    std::unordered_map<Label, Position> labels_;
    std::vector<Edge> edges_;
};

template<class Measure, class Expand>
void relax_branches(Measure measure, Expand expand) {
    for (;;) {
        auto sites = measure();
        if (sites.empty()) return;
        expand(sites);
    }
}

} // namespace cross::native
