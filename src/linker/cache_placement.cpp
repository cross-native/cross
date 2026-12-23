// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/cache_placement.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <numeric>
#include <random>
#include <tuple>

namespace cross::linker::cache {
namespace {

using Id = std::uint32_t;

Address align(Address n, Address alignment) {
    return n + (alignment - n % alignment) % alignment;
}

struct Block {
    Id region;
    Address size{};
    Address alignment{};
    double heat{};
    std::vector<Id> members;
    Id first{};
    Id length{};
    Id position{fixed};
};

struct Space {
    Address base{};
    std::vector<unsigned char> occupied;
    std::vector<Id> cold;
    bool failed{};
};

struct Relation {
    Id peer;
    float weight;
};

// For associative caches the intervening lines of a revisit must be
// considered together. The first line is the one revisited.
struct Reuse {
    std::vector<Id> lines;
    double weight;
};

class Placement {
public:
    Placement(Geometry g, std::span<const Region> regions, std::span<const Unit> units)
        : g_(g), regions_(regions), units_(units), spaces_(regions.size()), offsets_(units.size()),
          owner_(units.size(), fixed), heat_(units.size()), nearby_(units.size()), costs_(g.sets),
          counts_(g.sets) {}

    std::vector<Address> run(std::span<const Window> windows);

private:
    void measure(std::span<const Window> windows);
    void pack(Id region, const std::vector<Id>& order);
    void build(std::span<const Window> windows);
    void compact();
    void charge(const Reuse& reuse, Id block);
    void price(Id block);
    void put(Id block, Id position);
    double choose(Id block);
    void chain(Id region, std::vector<Id>& order);
    void search();
    bool fill(Id region, std::vector<Address>& result);

    Geometry g_;
    std::span<const Region> regions_;
    std::span<const Unit> units_;
    std::vector<Space> spaces_;
    std::vector<Address> offsets_;
    std::vector<Id> owner_;
    std::vector<double> heat_;
    std::vector<std::map<Id, double>> nearby_;
    std::vector<Block> blocks_;
    std::vector<Id> block_of_, set_;
    std::vector<std::vector<Relation>> edges_;
    std::vector<Reuse> reuses_;
    std::vector<std::vector<Id>> incident_;
    std::vector<double> costs_;
    std::vector<Id> counts_, touched_;
};

void Placement::measure(std::span<const Window> windows) {
    for (const auto& window : windows) {
        std::vector<Id> recent;
        for (const auto& visit : window.visits) {
            const auto i = visit.unit;
            if (i == fixed) continue;
            heat_[i] += window.weight;
            if (units_[i].size >= g_.line) continue;
            for (auto j : recent) {
                if (j != i && units_[i].region == units_[j].region) {
                    nearby_[i][j] += window.weight;
                    nearby_[j][i] += window.weight;
                }
            }
            if (recent.size() == 8) recent.erase(recent.begin());
            recent.push_back(i);
        }
    }
}

void Placement::pack(Id region, const std::vector<Id>& order) {
    auto& space = spaces_[region];
    const auto bounds = regions_[region];
    space.base = align(bounds.start, g_.line);
    if (space.base < bounds.start || space.base >= bounds.end) return;
    const auto first = blocks_.size();
    auto count = std::ranges::count_if(order, [&](Id i) { return heat_[i] > 0; });
    // If line alignment costs more space than the region has, leave the
    // least active units for filling holes.
    while (count > 0) {
        blocks_.resize(first);
        space.cold.clear();
        for (auto i : order) owner_[i] = fixed;
        const auto hot = std::span(order).first(static_cast<std::size_t>(count));
        const auto add = [&](Block& b, Id i) {
            owner_[i] = static_cast<Id>(&b - blocks_.data());
            offsets_[i] = align(b.size, units_[i].alignment);
            b.size = offsets_[i] + units_[i].size;
            b.alignment = std::max(b.alignment, units_[i].alignment);
            b.heat += heat_[i];
            b.members.push_back(i);
        };
        for (auto i : hot) {
            if (owner_[i] != fixed) continue;
            auto& b = blocks_.emplace_back();
            b.region = region;
            add(b, i);
            while (b.size < g_.line) {
                Id best = fixed;
                double score = -1;
                for (auto j : hot) {
                    const auto& u = units_[j];
                    if (owner_[j] != fixed || align(b.size, u.alignment) + u.size > g_.line) continue;
                    double weight = 0;
                    for (auto member : b.members) {
                        auto it = nearby_[member].find(j);
                        if (it != nearby_[member].end()) weight += it->second;
                    }
                    if (weight > score) {
                        best = j;
                        score = weight;
                    }
                }
                if (best == fixed) break;
                add(b, best);
            }
        }
        auto blocks = std::span(blocks_).subspan(first);
        std::vector<Id> cold(order.begin() + count, order.end());
        std::ranges::sort(cold);
        std::ranges::stable_sort(cold, std::greater{}, [&](Id i) { return units_[i].size; });
        for (auto i : cold) {
            const auto& u = units_[i];
            Block* best = nullptr;
            Address gap = g_.line;
            if (u.size < g_.line) {
                for (auto& b : blocks) {
                    const auto end = align(b.size, g_.line);
                    const auto next = align(b.size, u.alignment) + u.size;
                    if (next <= end && end - next < gap) {
                        gap = end - next;
                        best = &b;
                        if (!gap) break;
                    }
                }
            }
            if (best) add(*best, i);
            else space.cold.push_back(i);
        }
        Address needed = 0;
        for (auto& b : blocks) {
            b.length = static_cast<Id>((b.size + g_.line - 1) / g_.line);
            needed += b.length;
        }
        // Leave a contiguous tail for cold inputs that won't fit the gaps.
        auto tail = bounds.end;
        for (auto i : space.cold) {
            const auto& u = units_[i];
            if (tail < u.size) {
                tail = 0;
                break;
            }
            tail -= u.size;
            tail -= tail % u.alignment;
        }
        if (tail >= space.base && needed <= (tail - space.base) / g_.line) {
            auto room = (tail - space.base) / g_.line;
            const auto spare = std::min<Address>(g_.sets * 2, (bounds.end - tail) / (g_.line * 4) + 1);
            room = std::min({room + spare, needed + g_.sets * 3, (bounds.end - space.base) / g_.line});
            space.occupied.resize(static_cast<std::size_t>(room));
            return;
        }
        count -= std::max<std::ptrdiff_t>(1, count / 8);
    }
    blocks_.resize(first);
    for (auto i : order) owner_[i] = fixed;
}

void Placement::compact() {
    std::vector<float> sums(set_.size());
    for (auto& row : edges_) {
        if (row.empty()) continue;
        std::size_t n = 0;
        for (auto edge : row) {
            if (sums[edge.peer] == 0) row[n++].peer = edge.peer;
            sums[edge.peer] += edge.weight;
        }
        row.resize(n);
        for (auto& edge : row) {
            edge.weight = sums[edge.peer];
            sums[edge.peer] = 0;
        }
    }
}

void Placement::build(std::span<const Window> windows) {
    for (Id b = 0; b < blocks_.size(); ++b) {
        auto& block = blocks_[b];
        block.first = static_cast<Id>(block_of_.size());
        block_of_.insert(block_of_.end(), block.length, b);
    }
    const auto movable = static_cast<Id>(block_of_.size());
    set_.resize(movable, fixed);
    edges_.resize(movable);
    incident_.resize(blocks_.size());
    for (Id i = 0; i < g_.sets; ++i) set_.push_back(i);
    std::size_t pending = 0;
    for (const auto& window : windows) {
        // Fixed lines keep distinct identities in history. Only the set
        // matters once a relation is recorded.
        std::vector<Address> recent;
        const auto index = [&](Address line) {
            return line < movable ? static_cast<Id>(line) : movable + static_cast<Id>((line - movable) % g_.sets);
        };
        for (const auto& visit : window.visits) {
            const auto i = visit.unit;
            const auto b = i == fixed ? fixed : owner_[i];
            const Address line = b == fixed
                ? movable + ((i == fixed ? 0 : units_[i].address) + visit.offset) / g_.line
                : blocks_[b].first + (offsets_[i] + visit.offset) / g_.line;
            if (!recent.empty() && line == recent.front()) continue;
            auto pos = std::ranges::find(recent, line);
            if (pos == recent.end()) {
                if (recent.size() == g_.sets * g_.ways) recent.pop_back();
                recent.insert(recent.begin(), line);
                continue;
            }
            if (g_.ways == 1) {
                const auto weight = static_cast<float>(window.weight);
                const auto a = index(line);
                for (auto it = recent.begin(); it != pos; ++it) {
                    if (a >= movable && *it >= movable) continue;
                    const auto c = index(*it);
                    if (a < movable && c < movable && block_of_[a] == block_of_[c]) continue;
                    edges_[std::min(a, c)].push_back({std::max(a, c), weight});
                    ++pending;
                }
            } else if (pos - recent.begin() >= g_.ways) {
                const auto id = static_cast<Id>(reuses_.size());
                Reuse reuse{{index(line)}, window.weight};
                for (auto it = recent.begin(); it != pos; ++it) reuse.lines.push_back(index(*it));
                bool used = false;
                for (auto l : reuse.lines) {
                    if (l >= movable) continue;
                    auto& list = incident_[block_of_[l]];
                    if (list.empty() || list.back() != id) list.push_back(id);
                    used = true;
                }
                if (used) reuses_.push_back(std::move(reuse));
            }
            std::move_backward(recent.begin(), pos, pos + 1);
            recent.front() = line;
        }
        if (pending > 8000000) {
            compact();
            pending = 0;
        }
    }
    compact();
    for (Id i = 0; i < movable; ++i)
        for (auto edge : edges_[i])
            if (edge.peer < movable && edge.peer > i) edges_[edge.peer].push_back({i, edge.weight});
}

void Placement::charge(const Reuse& reuse, Id block) {
    const auto& b = blocks_[block];
    const auto local = [&](Id line) { return line >= b.first && line - b.first < b.length; };
    const auto center = reuse.lines.front();
    const bool moves = local(center);
    if (!moves && set_[center] == fixed) return;
    Id common = 0;
    for (auto line : std::span(reuse.lines).subspan(1)) {
        if (local(line) == moves) {
            if (moves ? (line % g_.sets == center % g_.sets) : (set_[line] == set_[center])) ++common;
        } else {
            const auto peer = moves ? set_[line] : set_[center];
            const auto offset = (moves ? center : line) - b.first;
            if (peer == fixed) continue;
            const auto start = (peer + g_.sets - offset % g_.sets) % g_.sets;
            if (!counts_[start]++) touched_.push_back(start);
        }
    }
    for (auto s : touched_) {
        if (common < g_.ways && counts_[s] + common >= g_.ways) costs_[s] += reuse.weight;
        counts_[s] = 0;
    }
    touched_.clear();
}

void Placement::price(Id block) {
    std::ranges::fill(costs_, 0);
    const auto& b = blocks_[block];
    for (Id i = 0; i < b.length; ++i) {
        const auto shift = g_.sets - i % g_.sets;
        for (auto [peer, weight] : edges_[b.first + i]) {
            const auto set = set_[peer];
            if (set != fixed) costs_[(set + shift) % g_.sets] += weight;
        }
    }
    for (auto id : incident_[block]) charge(reuses_[id], block);
}

void Placement::put(Id block, Id position) {
    auto& b = blocks_[block];
    auto& space = spaces_[b.region];
    const auto start = position == fixed ? b.position : position;
    std::fill_n(space.occupied.begin() + start, b.length, position != fixed);
    auto set = static_cast<Id>((space.base / g_.line + start) % g_.sets);
    for (Id i = 0; i < b.length; ++i) set_[b.first + i] = position == fixed ? fixed : (set + i) % g_.sets;
    b.position = position;
}

double Placement::choose(Id block) {
    auto& b = blocks_[block];
    auto& space = spaces_[b.region];
    const auto old = b.position;
    if (old != fixed) put(block, fixed);
    price(block);
    const auto phase = space.base / g_.line;
    Id best = old;
    double score = old == fixed ? std::numeric_limits<double>::infinity() : costs_[(phase + old) % g_.sets];
    const auto before = score;
    Id free = 0;
    for (Id i = 0; i < space.occupied.size(); ++i) {
        free = space.occupied[i] ? 0 : free + 1;
        if (free < b.length) continue;
        const Id start = i + 1 - b.length;
        if (b.alignment > g_.line && (space.base + start * g_.line) % b.alignment) continue;
        const auto cost = costs_[(phase + start) % g_.sets];
        if (cost < score) {
            best = start;
            score = cost;
            if (cost == 0) break;
        }
    }
    if (best != fixed) put(block, best);
    return before - score;
}

// Price relative starts once, then vary both the order of the large
// blocks and the gaps left between them for the smaller ones.
void Placement::chain(Id region, std::vector<Id>& order) {
    if (order.empty()) return;
    const auto& space = spaces_[region];
    const auto size = static_cast<Id>(space.occupied.size());
    const auto n = order.size();
    std::ranges::stable_sort(order, std::greater{}, [&](Id b) { return blocks_[b].length; });
    Id remaining = size;
    std::vector<Id> index(blocks_.size(), fixed);
    for (Id i = 0; i < n; ++i) {
        index[order[i]] = i;
        remaining -= blocks_[order[i]].length;
    }
    const auto sets = g_.sets;
    if (g_.ways > 1 || n * n * sets > 4000000) {
        for (auto b : order) choose(b);
        return;
    }
    std::vector<std::vector<double>> cost(n * n, std::vector<double>(sets));
    for (Id k = 0; k < n; ++k) {
        const auto& b = blocks_[order[k]];
        price(order[k]);
        cost[k * n + k] = costs_;
        for (Id i = 0; i < b.length; ++i) {
            for (auto [peer, weight] : edges_[b.first + i]) {
                if (peer >= block_of_.size()) continue;
                const auto other = block_of_[peer];
                const auto j = index[other];
                if (j >= k) continue;
                const auto shift = (peer - blocks_[other].first + sets - i % sets) % sets;
                cost[k * n + j][shift] += weight;
            }
        }
    }
    std::vector<Id> position(n), offsets(n);
    const auto evaluate = [&](const std::vector<Id>& sequence, const std::vector<Id>& gaps) {
        auto at = size;
        double score = 0;
        for (Id i = 0; i < n; ++i) {
            const auto k = sequence[i];
            const auto& b = blocks_[order[k]];
            const auto length = b.length + gaps[i];
            if (length > at) return std::numeric_limits<double>::infinity();
            at -= length;
            if (b.alignment > g_.line) {
                const auto pad = (space.base / g_.line + at) % (b.alignment / g_.line);
                if (pad > at) return std::numeric_limits<double>::infinity();
                at -= static_cast<Id>(pad);
            }
            position[k] = at;
            offsets[k] = static_cast<Id>((space.base / g_.line + at) % sets);
            score += cost[k * n + k][offsets[k]];
        }
        if (at < remaining / 3) return std::numeric_limits<double>::infinity();
        for (Id k = 1; k < n; ++k)
            for (Id j = 0; j < k; ++j)
                score += cost[k * n + j][(offsets[k] + sets - offsets[j]) % sets];
        return score;
    };
    std::vector<Id> sequence(n), gaps(n);
    std::iota(sequence.begin(), sequence.end(), 0U);
    auto best = evaluate(sequence, gaps);
    std::minstd_rand random(42);
    const auto trials = std::min<std::size_t>(6000, 8000000 / (n * n));
    for (std::size_t trial = 0; trial < trials; ++trial) {
        const auto a = random() % n, b = random() % n;
        const auto old = gaps[a];
        const bool move_gap = random() % 3 == 0;
        if (move_gap) gaps[a] = static_cast<Id>(random() % (std::min(remaining, sets) + 1));
        else std::swap(sequence[a], sequence[b]);
        const auto score = evaluate(sequence, gaps);
        if (score < best) best = score;
        else if (move_gap) gaps[a] = old;
        else std::swap(sequence[a], sequence[b]);
    }
    if (evaluate(sequence, gaps) < std::numeric_limits<double>::infinity())
        for (Id i = 0; i < n; ++i) put(order[i], position[i]);
}

void Placement::search() {
    std::vector<Id> order(blocks_.size());
    std::iota(order.begin(), order.end(), 0U);
    const auto large = [&](Id b) { return blocks_[b].length > g_.sets * g_.ways / 16; };
    std::ranges::stable_sort(order, std::greater{}, [&](Id b) {
        return std::pair(large(b), blocks_[b].heat / static_cast<double>(blocks_[b].size));
    });
    std::vector<std::vector<Id>> big(spaces_.size());
    for (auto b : order) if (large(b)) big[blocks_[b].region].push_back(b);
    for (Id r = 0; r < spaces_.size(); ++r) chain(r, big[r]);
    for (auto b : order) {
        if (blocks_[b].position == fixed) choose(b);
        if (blocks_[b].position == fixed) spaces_[blocks_[b].region].failed = true;
    }
    double threshold = 0;
    for (unsigned pass = 0; pass < 8; ++pass) {
        double gain = 0;
        for (auto b : order) if (blocks_[b].position != fixed) gain += choose(b);
        if (gain <= threshold) break;
        if (!pass) threshold = gain * 0.01;
        std::ranges::reverse(order);
    }
}

bool Placement::fill(Id region, std::vector<Address>& result) {
    const auto& space = spaces_[region];
    if (space.failed || space.occupied.empty()) return false;
    std::vector<Region> gaps;
    Address at = regions_[region].start;
    for (std::size_t i = 0; i < space.occupied.size(); ++i) {
        if (!space.occupied[i]) continue;
        const auto next = space.base + i * g_.line;
        if (at < next) gaps.push_back({at, next});
        at = next + g_.line;
    }
    std::vector<Id> tail;
    for (auto i : space.cold) {
        const auto& unit = units_[i];
        auto it = std::ranges::find_if(gaps, [&](const Region& gap) {
            return align(gap.start, unit.alignment) + unit.size <= gap.end;
        });
        if (it == gaps.end()) tail.push_back(i);
        else {
            result[i] = align(it->start, unit.alignment);
            it->start = result[i] + unit.size;
        }
    }
    std::ranges::sort(tail);
    for (auto i : tail) {
        result[i] = align(at, units_[i].alignment);
        at = result[i] + units_[i].size;
    }
    if (at > regions_[region].end) return false;
    for (const auto& b : blocks_) {
        if (b.region != region) continue;
        for (auto i : b.members) result[i] = space.base + b.position * g_.line + offsets_[i];
    }
    return true;
}

std::vector<Address> Placement::run(std::span<const Window> windows) {
    measure(windows);
    std::vector<std::vector<Id>> groups(regions_.size());
    std::vector<Address> result(units_.size());
    for (Id i = 0; i < units_.size(); ++i) groups[units_[i].region].push_back(i);
    for (Id r = 0; r < regions_.size(); ++r) {
        std::ranges::stable_sort(groups[r], std::greater{}, [&](Id i) {
            return heat_[i] / static_cast<double>(units_[i].size);
        });
        pack(r, groups[r]);
    }
    if (blocks_.empty()) {
        for (Id i = 0; i < units_.size(); ++i) result[i] = units_[i].address;
        return result;
    }
    build(windows);
    search();
    for (Id r = 0; r < regions_.size(); ++r)
        if (!fill(r, result))
            for (auto i : groups[r]) result[i] = units_[i].address;
    return result;
}

} // namespace

std::vector<Address> place(Geometry geometry, std::span<const Region> regions, std::span<const Unit> units,
                           std::span<const Window> windows) {
    return Placement(geometry, regions, units).run(windows);
}

std::vector<Address> keep(Region region, bool down, Address period, std::span<const KeptUnit> units) {
    Address low = nowhere, high = 0, filler = 0;
    std::vector<Id> visited, others;
    for (Id i = 0; i < units.size(); ++i) {
        const auto& unit = units[i];
        if (unit.address != nowhere) {
            low = std::min(low, unit.address);
            high = std::max(high, unit.address + unit.size);
        }
        (unit.visits > 0 ? visited : others).push_back(i);
        if (unit.visits <= 0) filler += unit.size;
    }
    const auto moved = static_cast<std::int64_t>(down ? region.end - high : region.start - low);
    const auto shift = static_cast<Address>(moved - moved % static_cast<std::int64_t>(period));

    std::vector<Address> result(units.size(), nowhere);
    std::map<Address, Address> gaps{{region.start, region.end}};
    const auto open = [&](const std::pair<const Address, Address>& gap) {
        return down ? gap.first == region.start : gap.second == region.end;
    };
    const auto take = [&](Id i, Address at) {
        const auto end = at + units[i].size;
        const auto gap = std::prev(gaps.upper_bound(at));
        const auto rest = gap->second;
        if (gap->first == at) gaps.erase(gap);
        else gap->second = at;
        if (end != rest) gaps.emplace(end, rest);
        result[i] = at;
    };
    const auto stay = [&](Id i) {
        const auto& unit = units[i];
        if (unit.address == nowhere) return false;
        const auto at = unit.address + shift;
        const auto gap = gaps.upper_bound(at);
        if (at % unit.alignment || gap == gaps.begin() || at > std::prev(gap)->second ||
            std::prev(gap)->second - at < unit.size) return false;
        take(i, at);
        return true;
    };
    // The place next to the units that are there already.
    const auto within = [&](const std::pair<const Address, Address>& gap, const KeptUnit& unit) {
        if (gap.second - gap.first < unit.size) return nowhere;
        if (down && open(gap)) {
            const auto at = (gap.second - unit.size) / unit.alignment * unit.alignment;
            return at < gap.first ? nowhere : at;
        }
        const auto at = align(gap.first, unit.alignment);
        return at > gap.second - unit.size ? nowhere : at;
    };
    const auto first_gap = [&](const KeptUnit& unit, bool inner) {
        for (const auto& gap : gaps) {
            if (open(gap) == inner) continue;
            if (const auto at = within(gap, unit); at != nowhere) return at;
        }
        return nowhere;
    };

    // The densest first, in case two of them overlap now.
    std::ranges::stable_sort(visited, std::greater{}, [&](Id i) {
        return units[i].visits / static_cast<double>(units[i].size);
    });
    std::vector<Id> displaced;
    for (auto i : visited) if (!stay(i)) displaced.push_back(i);
    const auto hole = down ? region.end - (high + shift) : low + shift - region.start;
    if (displaced.empty() && hole <= period / 64) {
        const auto earlier = std::pair{result, gaps};
        if (std::ranges::all_of(others, stay)) return result;
        std::tie(result, gaps) = earlier;
    }
    for (auto i : displaced) {
        const auto& unit = units[i];
        Address best = nowhere;
        for (const auto& gap : gaps) {
            auto at = within(gap, unit);
            if (at == nowhere) continue;
            // Unvisited units have to fill what the same sets leave open.
            auto distance = (unit.address % period + period - at % period) % period;
            if (down && open(gap)) {
                distance = (period - distance) % period;
                if (distance > std::min(filler, at - gap.first)) continue;
                at -= distance;
            } else {
                if (distance > gap.second - unit.size - at || (open(gap) && distance > filler)) continue;
                at += distance;
            }
            if (at % unit.alignment) continue;
            best = at;
            if (!open(gap)) break;
        }
        if (best == nowhere) best = first_gap(unit, true);
        if (best == nowhere) best = first_gap(unit, false);
        if (best == nowhere) return {};
        take(i, best);
    }

    // Unvisited units between the visited ones stay too. The others fill
    // the gaps, and what is left follows in its earlier order.
    Address edge = down ? nowhere : 0;
    for (auto i : visited) edge = down ? std::min(edge, result[i]) : std::max(edge, result[i]);
    std::vector<Id> rest;
    for (auto i : others) {
        const auto at = units[i].address + shift;
        const bool inside = units[i].address != nowhere && !visited.empty() && (down ? at > edge : at < edge);
        if (!inside || !stay(i)) rest.push_back(i);
    }
    std::ranges::stable_sort(rest, std::greater{}, [&](Id i) { return units[i].size; });
    std::erase_if(rest, [&](Id i) {
        const auto at = first_gap(units[i], true);
        if (at != nowhere) take(i, at);
        return at != nowhere;
    });
    std::ranges::sort(rest);
    std::ranges::stable_sort(rest, {}, [&](Id i) { return down ? ~units[i].address : units[i].address; });
    if (down) std::ranges::rotate(rest, std::ranges::find_if(rest, [&](Id i) { return units[i].address != nowhere; }));
    for (auto i : rest) {
        const auto at = first_gap(units[i], false);
        if (at == nowhere) return {};
        take(i, at);
    }
    return result;
}

} // namespace cross::linker::cache
