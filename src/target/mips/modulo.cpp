// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/modulo.hpp"

#include <algorithm>
#include <limits>

namespace cross::mips::detail {

namespace {
constexpr int never = std::numeric_limits<int>::min() / 4;
}

std::array<unsigned, 2> pass_pressure(std::span<const PassValue> values, std::span<const int> start, int interval) {
    std::array<std::vector<unsigned>, 2> live;
    for (auto& bank : live) bank.resize(static_cast<std::size_t>(interval));
    for (const auto& value : values) {
        const auto from = start[value.definition.group] + value.definition.at;
        auto to = from;
        for (const auto& reader : value.readers)
            to = std::max(to, start[reader.group] + reader.at + interval * reader.passes);
        for (int clock = from; clock < to; ++clock) ++live[value.vector][static_cast<std::size_t>(clock % interval)];
    }
    return {std::ranges::max(live[0]), std::ranges::max(live[1])};
}

ModuloScheduler::ModuloScheduler(std::span<const PassGroup> groups, std::span<const PassLink> links, int interval, int stages,
                                 int load_distance)
    : groups_(groups), links_(links), interval_(interval), load_distance_(load_distance),
      least_(groups.size() * groups.size(), never) {
    const auto count = groups.size();
    for (const auto& link : links)
        between(link.from, link.to) = std::max(between(link.from, link.to), link.clocks - interval * link.passes);
    for (std::size_t k = 0; k < count; ++k) for (std::size_t i = 0; i < count; ++i) {
        const auto first = between(i, k);
        if (first == never) continue;
        for (std::size_t j = 0; j < count; ++j)
            if (between(k, j) != never) between(i, j) = std::max(between(i, j), first + between(k, j));
    }
    // What cannot run ahead belongs to the last stage.
    const auto earliest = [&](std::size_t i) { return groups[i].early ? 0 : interval * (stages - 1); };
    const auto latest = [&](std::size_t i) { return interval * stages - std::max(1, groups[i].length); };
    for (std::size_t i = 0; i < count; ++i) {
        first_.push_back(earliest(i));
        last_.push_back(latest(i));
        feasible_ &= between(i, i) <= 0;
    }
    for (std::size_t i = 0; i < count; ++i) for (std::size_t j = 0; j < count; ++j) {
        if (i == j || between(i, j) == never) continue;
        first_[j] = std::max(first_[j], earliest(i) + between(i, j));
        last_[i] = std::min(last_[i], latest(j) - between(i, j));
    }
    for (std::size_t i = 0; i < count; ++i) feasible_ &= first_[i] <= last_[i];
}

// Puts the groups in the way of `group` at clock `at` into `found`; false if
// it cannot run there whatever gives way. The first clock of a pass follows
// the taken branch; the last two are those of the branch and its slot.
bool ModuloScheduler::conflicts(std::size_t group, int at, std::vector<int>& found) const {
    found.clear();
    const auto& g = groups_[group];
    if (!g.length) return true;
    const int place = at % interval_;
    if (place == 0 || place + g.length > interval_ - (g.tested ? 2 : 0)) return false;
    const auto add = [&](int other) {
        if (other != none && std::ranges::find(found, other) == found.end()) found.push_back(other);
    };
    for (const auto& word : g.words) {
        if (word.pipe == PassPipe::None) continue;
        for (int clock = place + word.at; clock < place + word.at + word.length; ++clock) {
            if (word.pipe == PassPipe::Scalar && clock == interval_ - 2) return false;
            const auto& cell = cells_[static_cast<std::size_t>(clock)];
            add(cell.words[word.pipe == PassPipe::Vector]);
            if (clock == interval_ - 1) add(cell.words[word.pipe != PassPipe::Vector]);
            for (unsigned unit = 0; unit < units; ++unit) if (word.units >> unit & 1) add(cell.held[unit]);
            if (!load_distance_) continue;
            constexpr auto memory = static_cast<std::size_t>(PassPipe::Vector) - 1; // the scalar pipe
            if (word.store)
                if (const auto& other = cells_[static_cast<std::size_t>((clock + interval_ - load_distance_) % interval_)]; other.load)
                    add(other.words[memory]);
            if (word.load)
                if (const auto& other = cells_[static_cast<std::size_t>((clock + load_distance_) % interval_)]; other.store)
                    add(other.words[memory]);
        }
    }
    for (const auto& hold : g.holds) for (int clock = place + hold.from + 1; clock < place + hold.to; ++clock) {
        const auto& cell = cells_[static_cast<std::size_t>(clock)];
        if (cell.uses >> hold.unit & 1) for (const auto other : cell.words) add(other);
    }
    return true;
}

void ModuloScheduler::mark(std::size_t group, int as) {
    const int place = start_[group] % interval_;
    for (const auto& word : groups_[group].words) {
        if (word.pipe == PassPipe::None) continue;
        for (int clock = place + word.at; clock < place + word.at + word.length; ++clock) {
            auto& cell = cells_[static_cast<std::size_t>(clock)];
            cell.words[word.pipe == PassPipe::Vector] = as;
            cell.uses = as == none ? cell.uses & ~word.units : cell.uses | word.units;
            if (word.load) cell.load = as != none;
            if (word.store) cell.store = as != none;
        }
    }
    for (const auto& hold : groups_[group].holds)
        for (int clock = place + hold.from + 1; clock < place + hold.to; ++clock)
            cells_[static_cast<std::size_t>(clock)].held[hold.unit] = as;
}

void ModuloScheduler::narrow(std::size_t group, std::size_t by) {
    if (const auto distance = between(by, group); distance != never && start_[by] + distance > low_[group]) {
        low_[group] = start_[by] + distance;
        below_[group] = by;
    }
    if (const auto distance = between(group, by); distance != never && start_[by] - distance < high_[group]) {
        high_[group] = start_[by] - distance;
        above_[group] = by;
    }
}

void ModuloScheduler::place(std::size_t group, int at) {
    start_[group] = at;
    mark(group, static_cast<int>(group));
    for (std::size_t i = 0; i < groups_.size(); ++i) if (i != group) narrow(i, group);
}

void ModuloScheduler::remove(std::size_t group) {
    mark(group, none);
    start_[group] = none;
    for (std::size_t i = 0; i < groups_.size(); ++i) {
        if (i == group || (below_[i] != group && above_[i] != group)) continue;
        low_[i] = first_[i];
        high_[i] = last_[i];
        below_[i] = above_[i] = groups_.size();
        for (std::size_t j = 0; j < groups_.size(); ++j) if (j != i && start_[j] != none) narrow(i, j);
    }
}

std::optional<std::vector<int>> ModuloScheduler::attempt(unsigned variant) {
    if (!feasible_) return std::nullopt;
    const auto count = groups_.size();
    std::uint32_t random = 2463534242U + variant * 2654435761U;
    const auto draw = [&](unsigned range) {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return static_cast<int>(random % range);
    };
    cells_.assign(static_cast<std::size_t>(interval_), {});
    start_.assign(count, none);
    low_ = first_;
    high_ = last_;
    below_.assign(count, count);
    above_.assign(count, count);
    std::vector<int> moved(count), found, kept;
    std::size_t left = count;
    // Many short attempts find more than a few long ones.
    const int weight = variant & 1 ? 12 : 24;
    const unsigned noise = variant & 2 ? 80 : 40;
    for (std::size_t budget = 2 * count; left && budget; --budget) {
        // The group with the least room is next, a long one before others.
        std::size_t next = count;
        int least = 0;
        for (std::size_t i = 0; i < count; ++i) {
            if (start_[i] != none) continue;
            const int room = (high_[i] - low_[i]) * 4 - groups_[i].length * weight + draw(noise);
            if (next == count || room < least) {
                next = i;
                least = room;
            }
        }
        // It goes near the groups that it is linked to, where the least has
        // to give way.
        int pull = 0;
        for (const auto& link : links_) {
            if (link.from == next && link.to != next && start_[link.to] != none) ++pull;
            if (link.to == next && link.from != next && start_[link.from] != none) --pull;
        }
        const bool late = (pull > 0) != (draw(4) == 0);
        int at = none, price = std::numeric_limits<int>::max();
        for (int n = 0; n < std::min(interval_, high_[next] - low_[next] + 1) && price; ++n) {
            const int clock = late ? high_[next] - n : low_[next] + n;
            if (!conflicts(next, clock, found)) continue;
            int cost = 0;
            for (const auto other : found)
                cost += 4 * groups_[static_cast<std::size_t>(other)].length + 16 * moved[static_cast<std::size_t>(other)];
            if (cost) cost += draw(16);
            if (cost < price) {
                price = cost;
                at = clock;
                kept = found;
            }
        }
        if (at == none) {
            // No clock within reach will do: those that bound it give way.
            for (int n = 0; n < 2 * interval_ && at == none; ++n) {
                const int clock = first_[next] + draw(static_cast<unsigned>(last_[next] - first_[next] + 1));
                if (!conflicts(next, clock, found)) continue;
                at = clock;
                kept = found;
            }
            if (at == none) return std::nullopt;
            for (std::size_t j = 0; j < count; ++j) {
                if (start_[j] == none || j == next) continue;
                const auto before = between(j, next), after = between(next, j);
                if (((before != never && at < start_[j] + before) || (after != never && at > start_[j] - after)) &&
                    std::ranges::find(kept, static_cast<int>(j)) == kept.end()) kept.push_back(static_cast<int>(j));
            }
        }
        for (const auto other : kept) {
            remove(static_cast<std::size_t>(other));
            ++moved[static_cast<std::size_t>(other)];
            ++left;
        }
        place(next, at);
        --left;
    }
    if (left) return std::nullopt;
    return start_;
}

} // namespace cross::mips::detail
