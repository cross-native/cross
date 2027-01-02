// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/features.hpp"
#include "target/mips/issue.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <map>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace cross::mips::detail {

// The accumulator and the flags hold one value at a time. Where a value is
// read, no other writer may stand between its writer and its last reader;
// a result that nothing reads goes wherever no such value lives. Most sums
// clear the carry, each as the one before: those share one value, which a
// carry interrupts if its last reader clears it again.
class ImplicitValues {
public:
    // `after` holds what the code behind the region reads, `clear_before` the
    // units known to be clear where it starts.
    ImplicitValues(std::span<const ValueIssue> ops, unsigned after, unsigned clear_before)
        : ops_(ops), held_(ops.size()), made_(ops.size()) {
        std::vector<std::pair<std::size_t, std::size_t>> copies;
        for (unsigned unit = 0; unit < rsp_resources.size(); ++unit) {
            const auto bit = 1U << unit;
            auto current = add(unit, {});
            bool clear = clear_before & bit;
            auto shared = clear ? std::optional{current} : std::nullopt;
            values_[current].shared = clear;
            for (std::size_t i = 0; i < ops.size(); ++i) {
                const bool clears = ops[i].clears & bit;
                if ((ops[i].reads & bit) || (clear && clears)) {
                    values_[current].readers.push_back(i);
                    held_[i].push_back(current);
                }
                if (ops[i].spoils & bit) copies.emplace_back(i, current);
                if (!(ops[i].writes & bit) || (clear && clears)) continue;
                if (shared && clears && !clear && (ops[i].reads & bit)) {
                    values_[current].brief = true;
                    current = *shared;
                } else {
                    // A carry that no reader clears ends the shared value.
                    const bool carried = !clear && values_[current].writer;
                    current = add(unit, i);
                    if (clears) shared = current;
                    else if (carried) shared.reset();
                    values_[current].shared = clears;
                }
                clear = clears;
                made_[i].push_back(current);
            }
            values_[current].outlives = after & bit;
        }
        // A copy between two readers of a value keeps it at its own cost.
        for (const auto [i, current] : copies) {
            const auto& value = values_[current];
            if (!value.outlives && std::ranges::none_of(value.readers, [i](auto reader) { return reader > i; }))
                made_[i].push_back(add(value.unit, i));
            else kept_.push_back(i);
        }
    }

    // The copies that must keep what a unit holds.
    const std::vector<std::size_t>& kept() const { return kept_; }

    // Adds the order that these values impose whatever the schedule.
    template <typename Edge>
    void order(std::vector<std::vector<std::size_t>>& successors, Edge edge) const {
        for (const auto& value : values_) for (const auto reader : value.readers) {
            if (value.writer) edge(*value.writer, reader);
            // Of the readers the one that writes the next value comes last.
            if (std::ranges::any_of(made_[reader], [&](auto v) {
                    return values_[v].unit == value.unit && !(value.shared && values_[v].brief); }))
                for (const auto other : value.readers) if (other != reader) edge(other, reader);
        }
        // What a unit holds from the start ends with its readers, and so
        // does the shared value where a carry stays.
        for (const auto& value : values_) for (const auto& other : values_) {
            if (value.unit != other.unit || !other.writer) continue;
            const bool ends = value.shared ? !other.brief && !other.shared && (!value.writer || *value.writer < *other.writer)
                                           : !value.writer;
            if (ends) for (const auto reader : value.readers) if (reader != *other.writer) edge(reader, *other.writer);
        }
        // Another writer in front of a value whose reader needs its result,
        // or behind one that it needs, must not wait for the other's end.
        for (bool changed = true; changed;) {
            changed = false;
            const auto reach = closure(successors);
            const auto precede = [&](std::size_t a, std::size_t b) {
                if (a == b || reach[a][b]) return;
                edge(a, b);
                changed = true;
            };
            for (const auto& value : values_) {
                if (!value.writer || (value.readers.empty() && !value.outlives)) continue;
                const auto w = *value.writer;
                for (const auto& other : values_) {
                    if (other.unit != value.unit || (other.writer ? other.writer == w : !other.shared)) continue;
                    if (value.shared && other.brief) continue;
                    if (!other.writer) {
                        // Clear from the start.
                    } else if (const auto x = *other.writer; x < w) {
                        if (value.outlives || std::ranges::any_of(value.readers, [&](auto r) { return reach[x][r]; }))
                            precede(x, w);
                    } else if (reach[w][x] || std::ranges::any_of(value.readers, [&](auto r) { return reach[r][x]; })) {
                        for (const auto r : value.readers) precede(r, x);
                    }
                    if (!value.brief || !other.shared) continue;
                    for (const auto reader : other.readers) {
                        if (std::ranges::find(value.readers, reader) != value.readers.end() || reader == w) continue;
                        if (std::ranges::any_of(value.readers, [&](auto r) { return reach[reader][r]; })) precede(reader, w);
                        else if (reach[w][reader] || std::ranges::any_of(value.readers, [&](auto r) { return reach[r][reader]; }))
                            for (const auto r : value.readers) precede(r, reader);
                    }
                }
            }
        }
    }

    // The sums that pass through the accumulator: what each operation of one
    // adds to the clock of the first. None starts before all that it reads
    // has started, so that it does not wait with the accumulator in use.
    struct Sum { std::size_t first{}; std::vector<std::pair<std::size_t, unsigned>> steps; };
    std::vector<Sum> sums() const {
        std::vector<std::size_t> first(ops_.size());
        std::iota(first.begin(), first.end(), 0U);
        for (std::size_t i = 0; i < ops_.size(); ++i) for (const auto v : held_[i])
            if (values_[v].unit < 3 && values_[v].writer) first[i] = std::min(first[i], first[*values_[v].writer]);
        std::map<std::size_t, Sum> result;
        std::vector<unsigned> at(ops_.size());
        for (std::size_t i = 0; i < ops_.size(); ++i) {
            if (first[i] == i) continue;
            for (const auto v : held_[i])
                if (values_[v].unit < 3 && values_[v].writer) at[i] = std::max(at[i], at[*values_[v].writer] + 1);
            for (const auto input : ops_[i].inputs)
                if (first[input] == first[i]) at[i] = std::max(at[i], at[input] + ops_[input].latency);
            auto& sum = result[first[i]];
            sum.first = first[i];
            sum.steps.emplace_back(i, at[i]);
        }
        std::vector<Sum> sums;
        for (auto& [start, sum] : result) sums.push_back(std::move(sum));
        return sums;
    }

    // Each value that one operation leaves in a unit for others, from the
    // writer to its last reader. No operation between them may use the unit.
    struct Hold { unsigned unit{}; std::size_t from{}; std::vector<std::size_t> readers; };
    std::vector<Hold> holds() const {
        std::vector<Hold> result;
        for (const auto& value : values_)
            if (value.writer && !value.shared && !value.readers.empty())
                result.push_back({value.unit, *value.writer, value.readers});
        return result;
    }

    static std::vector<std::vector<bool>> closure(const std::vector<std::vector<std::size_t>>& successors) {
        std::vector<std::vector<bool>> reach(successors.size(), std::vector<bool>(successors.size()));
        for (std::size_t i = successors.size(); i-- > 0;) for (const auto next : successors[i]) {
            reach[i][next] = true;
            for (std::size_t n = 0; n < reach.size(); ++n) if (reach[next][n]) reach[i][n] = true;
        }
        return reach;
    }

    // What each unit holds while a schedule is built, and the reads to come
    // of each value.
    struct State { std::array<std::size_t, rsp_resources.size()> value{}; std::vector<std::size_t> left; };
    State start() const {
        State state;
        for (std::size_t v = values_.size(); v-- > 0;) if (!values_[v].writer) state.value[values_[v].unit] = v;
        for (const auto& value : values_) state.left.push_back(value.readers.size());
        return state;
    }
    bool blocked(const State& state, std::size_t i) const {
        return std::ranges::any_of(held_[i], [&](auto v) { return values_[v].shared && state.value[values_[v].unit] != v; }) ||
            std::ranges::any_of(made_[i], [&](auto v) {
                const auto now = state.value[values_[v].unit];
                if (values_[now].shared && values_[v].brief) return false;
                const bool last = std::ranges::find(held_[i], now) != held_[i].end();
                return state.left[now] > (last ? 1U : 0U);
            });
    }
    void issue(State& state, std::size_t i) const {
        for (const auto v : held_[i]) --state.left[v];
        for (const auto v : made_[i]) state.value[values_[v].unit] = v;
    }

private:
    struct Value {
        unsigned unit{};
        std::optional<std::size_t> writer;
        std::vector<std::size_t> readers;
        bool outlives{}, shared{}, brief{};
    };

    std::size_t add(unsigned unit, std::optional<std::size_t> writer) {
        auto& value = values_.emplace_back();
        value.unit = unit;
        value.writer = writer;
        return values_.size() - 1;
    }

    std::span<const ValueIssue> ops_;
    std::vector<Value> values_;
    std::vector<std::vector<std::size_t>> held_, made_;
    std::vector<std::size_t> kept_;
};

} // namespace cross::mips::detail
