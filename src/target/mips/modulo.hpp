// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace cross::mips::detail {

enum class PassPipe : std::uint8_t { None, Vector, Scalar };

// Operations of a loop's pass that start at fixed distances: one alone, or a
// sum that keeps the accumulator.
struct PassGroup {
    struct Word {
        std::size_t op{};
        int at{};
        PassPipe pipe{};
        int length{1};
        // The units that the word reads or writes.
        unsigned units{};
        bool load{}, store{};
    };
    // No other word may use the unit after the clock `from` and before `to`.
    struct Hold { unsigned unit{}; int from{}, to{}; };
    std::vector<Word> words;
    std::vector<Hold> holds;
    int length{1};
    // It may run in a pass before the one that it belongs to.
    bool early{};
    // The branch at the end of the pass reads its result.
    bool tested{};
};

// `to` starts at least `clocks` after `from` of `passes` passes before.
struct PassLink {
    std::size_t from{}, to{};
    int clocks{}, passes{};
};

// A value of a pass in a register: the clock and the group of the word that
// defines it and of those that read it, so many passes later.
struct PassValue {
    struct Place { std::size_t group{}; int at{}, passes{}; };
    Place definition;
    std::vector<Place> readers;
    bool vector{};
};

// The most scalars and vectors in registers at once in a schedule.
std::array<unsigned, 2> pass_pressure(std::span<const PassValue> values, std::span<const int> start, int interval);

// Looks for the clock at which each group starts when two pipes begin a pass
// every `interval` clocks and a pass lasts `stages` of them. Groups take
// their places in the order of the room they have, and others give way, as in
// iterative and slack modulo scheduling (Rau; Huff).
class ModuloScheduler {
public:
    // No store runs exactly `load_distance` clocks after a load, if not zero.
    ModuloScheduler(std::span<const PassGroup> groups, std::span<const PassLink> links, int interval, int stages,
                    int load_distance);

    // One attempt; each variant decides ties differently.
    std::optional<std::vector<int>> attempt(unsigned variant);

private:
    static constexpr int none = -1;
    static constexpr unsigned units = 8;
    struct Cell {
        std::array<int, 2> words{none, none};
        std::array<int, units> held{none, none, none, none, none, none, none, none};
        unsigned uses{};
        bool load{}, store{};
    };

    int& between(std::size_t from, std::size_t to) { return least_[from * groups_.size() + to]; }
    bool conflicts(std::size_t group, int at, std::vector<int>& found) const;
    void mark(std::size_t group, int as);
    void place(std::size_t group, int at);
    void remove(std::size_t group);
    void narrow(std::size_t group, std::size_t by);

    std::span<const PassGroup> groups_;
    std::span<const PassLink> links_;
    int interval_, load_distance_;
    bool feasible_{true};
    // The least distance between two groups along all links.
    std::vector<int> least_;
    std::vector<int> first_, last_;
    // The state of an attempt: the clock of each group, and the room that
    // those with a clock leave it, with the two that bound it.
    std::vector<Cell> cells_;
    std::vector<int> start_, low_, high_;
    std::vector<std::size_t> below_, above_;
};

} // namespace cross::mips::detail
