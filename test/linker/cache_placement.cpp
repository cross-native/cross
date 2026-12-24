// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/cache_placement.hpp"

#include <algorithm>
#include <array>
#include <iostream>

using namespace cross::linker::cache;

namespace {

unsigned misses(Geometry g, const Window& trace, std::span<const Address> positions) {
    std::vector<std::vector<Address>> sets(g.sets);
    unsigned score = 0;
    for (auto [offset, unit] : trace.visits) {
        const auto line = ((unit == fixed ? 0 : positions[unit]) + offset) / g.line;
        auto& set = sets[line % g.sets];
        auto it = std::ranges::find(set, line);
        if (it == set.end()) ++score;
        else set.erase(it);
        set.insert(set.begin(), line);
        if (set.size() > g.ways) set.pop_back();
    }
    return score;
}

bool exhaustive(unsigned ways) {
    const Geometry g{16, 4, ways};
    const std::array regions{Region{0, 64}};
    std::vector<Unit> units;
    std::vector<Address> layout;
    Window trace;
    for (unsigned i = 0; i < 4; ++i) {
        units.push_back({16 * i, 16, 4, 0});
        layout.push_back(16 * i);
        for (unsigned n = 0; n < 10; ++n) {
            trace.visits.push_back({0, i});
            for (unsigned set = 0; set < 4; ++set) {
                const auto count = (i + 1) % 4 == set ? ways - 1 : ways;
                for (unsigned way = 0; way < count; ++way)
                    trace.visits.push_back({64 * (way + 1) + 16 * set, fixed});
            }
        }
    }
    const auto windows = std::span(&trace, 1);
    const auto count = [&](std::span<const Address> positions) { return misses(g, trace, positions); };
    auto actual = place(g, regions, units, windows, count);
    if (place(g, regions, units, windows, count) != actual) return false;
    const auto score = misses(g, trace, actual);
    std::ranges::sort(actual);
    if (actual != layout) return false;
    auto best = misses(g, trace, layout);
    do best = std::min(best, misses(g, trace, layout)); while (std::next_permutation(layout.begin(), layout.end()));
    return score == best;
}

bool sharing() {
    const std::array regions{Region{0, 32}, Region{48, 80}};
    const std::array units{Unit{0, 8, 8, 0}, Unit{8, 16, 8, 0}, Unit{24, 8, 4, 0}, Unit{48, 16, 16, 1},
                           Unit{64, 16, 16, 1}};
    const std::array windows{Window{{{0, 0}, {0, 2}, {0, 0}, {0, 2}, {0, 3}, {112, fixed}, {0, 3}}}};
    const Geometry g{16, 4, 1};
    const auto p = place(g, regions, units, windows, [&](auto positions) { return misses(g, windows[0], positions); });
    return p[0] / 16 == p[2] / 16 && p[0] != p[2] && p[1] / 16 != p[0] / 16 && p[3] == 64 && p[4] == 48;
}

// A region that ends at a fixed address: the last unit grew over an
// unvisited one, which moves below the others.
bool downwards() {
    const std::array units{KeptUnit{0x140, 96, 16, 2}, KeptUnit{0x180, 32, 16, 0}, KeptUnit{0x1a0, 96, 16, 1}};
    if (keep({0, 0x200}, true, 128, units, 0) != std::vector<Address>{0x140, 0x120, 0x1a0}) return false;
    // The end moved by a period and a half. One period keeps every set, and
    // what no longer fits goes below without a gap that nothing could fill.
    return keep({0, 0x140}, true, 128, units, 0) == std::vector<Address>{0xc0, 0x120, 0x60};
}

// Room that was open in front of the units stays open. Other room does not,
// since what stood there has shrunk: units without visits fill it.
bool opened() {
    const std::array units{KeptUnit{0x140, 32, 16, 1}, KeptUnit{0x160, 32, 16, 0}};
    const std::vector<Address> same{0x140, 0x160}, filled{0x140, 0x100};
    return keep({0x100, 0x300}, false, 128, units, 0x40) == same &&
           keep({0x100, 0x300}, false, 128, units, 0x30) == filled;
}

} // namespace

int main() {
    for (auto ways : {1U, 2U, 4U}) {
        if (!exhaustive(ways)) {
            std::cerr << "missed best " << ways << "-way placement\n";
            return 1;
        }
    }
    return sharing() && downwards() && opened() ? 0 : 1;
}
