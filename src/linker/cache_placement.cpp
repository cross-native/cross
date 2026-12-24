// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "linker/cache_placement.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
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
    // How many lines blocks may take, and the block on each of them now.
    Id room{};
    std::vector<Id> lines;
    std::vector<Id> cold;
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

    std::vector<Address> run(std::span<const Window> windows, const Score& score);

private:
    void measure(std::span<const Window> windows);
    void drop_rare();
    void pack(Id region, const std::vector<Id>& order);
    void build(std::span<const Window> windows);
    void compact();
    void charge(const Reuse& reuse, Id block);
    void price(Id block);
    void put(Id block, Id position);
    double choose(Id block);
    [[nodiscard]] bool large(Id block) const { return blocks_[block].length > g_.sets * g_.ways / 16; }
    [[nodiscard]] bool chained(std::size_t large_blocks) const;
    void chain(Id region, std::uint32_t seed);
    bool make_room(Id block);
    void arrange(Id region, std::uint32_t seed);
    void improve();
    [[nodiscard]] std::optional<Address> overflow(Id region, std::vector<Address>& result) const;
    bool tighten(Id region, Address excess);

    Geometry g_;
    std::span<const Region> regions_;
    std::span<const Unit> units_;
    std::vector<Space> spaces_;
    std::vector<Address> offsets_;
    std::vector<Id> owner_;
    std::vector<double> heat_;
    std::vector<std::map<Id, double>> nearby_;
    std::vector<Block> blocks_;
    // The blocks of each region: large ones first, then by heat per byte.
    std::vector<std::vector<Id>> order_;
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

// Units that share the last thousandth of the visits only fill gaps.
void Placement::drop_rare() {
    auto sorted = heat_;
    std::ranges::sort(sorted);
    auto spent = std::accumulate(sorted.begin(), sorted.end(), 0.0) / 1000;
    double rare = 0;
    for (const auto heat : sorted) {
        if (heat > spent) break;
        spent -= heat;
        rare = heat;
    }
    for (auto& heat : heat_) if (heat <= rare) heat = 0;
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
            const auto room = (tail - space.base) / g_.line;
            const auto spare = std::min<Address>(g_.sets * 2, (bounds.end - tail) / (g_.line * 4) + 1);
            space.room = static_cast<Id>(
                std::min({room + spare, needed + g_.sets * 3, (bounds.end - space.base) / g_.line}));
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
    // A line can outlast as many others as the cache holds when none of
    // them shares its set.
    const std::size_t reach = std::size_t{g_.sets} * g_.ways * 3 / 2;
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
                if (recent.size() == reach) recent.pop_back();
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
    std::fill_n(space.lines.begin() + start, b.length, position == fixed ? fixed : block);
    const auto set = static_cast<Id>((space.base / g_.line + start) % g_.sets);
    for (Id i = 0; i < b.length; ++i) set_[b.first + i] = position == fixed ? fixed : (set + i) % g_.sets;
    b.position = position;
}

double Placement::choose(Id block) {
    auto& b = blocks_[block];
    const auto& space = spaces_[b.region];
    const auto old = b.position;
    if (old != fixed) put(block, fixed);
    price(block);
    const auto phase = space.base / g_.line;
    Id best = old;
    double score = old == fixed ? std::numeric_limits<double>::infinity() : costs_[(phase + old) % g_.sets];
    const auto before = score;
    Id free = 0;
    for (Id i = 0; i < space.lines.size(); ++i) {
        free = space.lines[i] != fixed ? 0 : free + 1;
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

bool Placement::chained(std::size_t large_blocks) const {
    return large_blocks && g_.ways == 1 && large_blocks * large_blocks * g_.sets <= 4000000;
}

// Orders the large blocks from the end of the region down, with gaps that
// the smaller ones can use. The cost of every distance between two of them
// is known, so that many orders can be tried: a worse one is accepted too,
// but less and less so.
void Placement::chain(Id region, std::uint32_t seed) {
    std::vector<Id> order;
    std::ranges::copy_if(order_[region], std::back_inserter(order), [&](Id b) { return large(b); });
    if (!chained(order.size())) {
        for (auto b : order) choose(b);
        return;
    }
    const auto& space = spaces_[region];
    const auto size = static_cast<Id>(space.lines.size());
    const auto n = order.size();
    const auto sets = g_.sets;
    std::ranges::stable_sort(order, std::greater{}, [&](Id b) { return blocks_[b].length; });
    Id remaining = size;
    std::vector<Id> index(blocks_.size(), fixed);
    for (Id i = 0; i < n; ++i) {
        index[order[i]] = i;
        remaining -= blocks_[order[i]].length;
    }
    // The cost of block k at each set, and of k that far behind each j < k.
    std::vector<std::vector<float>> cost(n * n);
    for (Id k = 0; k < n; ++k) {
        const auto& b = blocks_[order[k]];
        price(order[k]);
        cost[k * n + k].assign(costs_.begin(), costs_.end());
        for (Id j = 0; j < k; ++j) cost[k * n + j].resize(sets);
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
    struct Chain {
        std::vector<Id> sequence;
        std::vector<Id> gaps;
    };
    constexpr auto impossible = std::numeric_limits<double>::infinity();
    std::vector<Id> position(n), offsets(n);
    const auto evaluate = [&](const Chain& chain) {
        auto at = size;
        double score = 0;
        for (Id i = 0; i < n; ++i) {
            const auto k = chain.sequence[i];
            const auto& b = blocks_[order[k]];
            const auto length = b.length + chain.gaps[i];
            if (length > at) return impossible;
            at -= length;
            if (b.alignment > g_.line) {
                const auto pad = (space.base / g_.line + at) % (b.alignment / g_.line);
                if (pad > at) return impossible;
                at -= static_cast<Id>(pad);
            }
            position[k] = at;
            offsets[k] = static_cast<Id>((space.base / g_.line + at) % sets);
            score += cost[k * n + k][offsets[k]];
        }
        if (at < remaining / 3) return impossible;
        for (Id k = 1; k < n; ++k)
            for (Id j = 0; j < k; ++j)
                score += cost[k * n + j][(offsets[k] + sets - offsets[j]) % sets];
        return score;
    };
    Chain chain{std::vector<Id>(n), std::vector<Id>(n)};
    std::iota(chain.sequence.begin(), chain.sequence.end(), 0U);
    auto current = evaluate(chain);
    if (current == impossible) return;
    auto best = chain;
    auto least = current;
    std::minstd_rand random(seed + 1);
    // Simulated annealing. A series stands in for exp(), whose last digit
    // depends on the host's library.
    const auto trials = std::min<std::size_t>(200000, 300000000 / (n * n));
    const auto accept = [&](double change, double temperature) {
        const auto x = change / temperature;
        const auto chance = static_cast<double>(random()) / static_cast<double>(std::minstd_rand::max());
        return chance * (1 + x * (1 + x * (0.5 + x / 6))) < 1;
    };
    auto temperature = current / 25;
    const auto cooling = 1 - 7 / static_cast<double>(trials);
    for (std::size_t trial = 0; trial < trials; ++trial, temperature *= cooling) {
        const auto a = random() % n, b = random() % n;
        auto next = chain;
        switch (random() % 4) {
        case 0: next.gaps[a] = static_cast<Id>(random() % (std::min(remaining, sets) + 1)); break;
        case 1: std::swap(next.sequence[a], next.sequence[b]); break;
        case 2: {
            const auto moved = next.sequence[a];
            next.sequence.erase(next.sequence.begin() + static_cast<std::ptrdiff_t>(a));
            next.sequence.insert(next.sequence.begin() + static_cast<std::ptrdiff_t>(b), moved);
            break;
        }
        default: {
            const auto moved = std::min<Id>(next.gaps[a], 1 + random() % 32);
            next.gaps[a] -= moved;
            next.gaps[b] += moved;
        }
        }
        const auto score = evaluate(next);
        if (score > current && (score == impossible || !accept(score - current, temperature))) continue;
        chain = std::move(next);
        current = score;
        if (score < least) {
            least = score;
            best = chain;
        }
    }
    evaluate(best);
    for (Id i = 0; i < n; ++i) put(order[i], position[i]);
}

// Moves the fewest lines of small blocks out of the way of one that finds
// no free place.
bool Placement::make_room(Id block) {
    const auto length = blocks_[block].length;
    const auto alignment = blocks_[block].alignment;
    const auto& space = spaces_[blocks_[block].region];
    Id best = fixed, least = fixed;
    for (Id start = 0; start + length <= space.lines.size(); ++start) {
        if (alignment > g_.line && (space.base + start * g_.line) % alignment) continue;
        Id moved = 0;
        for (Id i = start; i < start + length && moved < least; ++i) {
            const auto b = space.lines[i];
            if (b == fixed || (i > start && b == space.lines[i - 1])) continue;
            moved = large(b) ? fixed : moved + blocks_[b].length;
        }
        if (moved < least) {
            least = moved;
            best = start;
        }
    }
    if (best == fixed) return false;
    std::vector<Id> moved;
    for (Id i = best; i < best + length; ++i) {
        const auto b = space.lines[i];
        if (b == fixed) continue;
        put(b, fixed);
        moved.push_back(b);
    }
    put(block, best);
    std::ranges::stable_sort(moved, std::greater{}, [&](Id b) { return blocks_[b].length; });
    return std::ranges::all_of(moved, [&](Id b) {
        choose(b);
        return blocks_[b].position != fixed;
    });
}

// Gives every block of a region a place. In a room without any spare
// lines, they stand in a row.
void Placement::arrange(Id region, std::uint32_t seed) {
    auto& space = spaces_[region];
    for (auto b : order_[region]) {
        if (blocks_[b].position != fixed) put(b, fixed);
    }
    space.lines.assign(space.room, fixed);
    chain(region, seed);
    if (std::ranges::all_of(order_[region], [&](Id b) {
            if (blocks_[b].position == fixed) choose(b);
            return blocks_[b].position != fixed || make_room(b);
        })) return;
    for (auto b : order_[region]) if (blocks_[b].position != fixed) put(b, fixed);
    Id at = 0;
    for (auto b : order_[region]) {
        put(b, at);
        at += blocks_[b].length;
    }
}

// Takes each block out and puts it back at its cheapest place until that
// gains nothing more.
void Placement::improve() {
    std::vector<Id> order;
    for (const auto& blocks : order_) order.insert(order.end(), blocks.begin(), blocks.end());
    std::ranges::stable_sort(order, std::greater{}, [&](Id b) {
        return std::pair(large(b), blocks_[b].heat / static_cast<double>(blocks_[b].size));
    });
    double threshold = 0;
    for (unsigned pass = 0; pass < 8; ++pass) {
        double gain = 0;
        for (auto b : order) gain += choose(b);
        if (gain <= threshold) break;
        if (!pass) threshold = gain * 0.01;
        std::ranges::reverse(order);
    }
}

// Writes the addresses of a region's units. Units outside of blocks fill
// the gaps, large ones first, and the rest follows in input order. Returns
// by how much this exceeds the region, or nothing if it fits.
std::optional<Address> Placement::overflow(Id region, std::vector<Address>& result) const {
    const auto& space = spaces_[region];
    std::vector<Region> gaps;
    Address at = regions_[region].start;
    for (std::size_t i = 0; i < space.lines.size(); ++i) {
        if (space.lines[i] == fixed) continue;
        const auto next = space.base + i * g_.line;
        if (at < next) gaps.push_back({at, next});
        at = next + g_.line;
    }
    std::vector<Id> tail;
    for (auto i : space.cold) {
        const auto& unit = units_[i];
        const auto it = std::ranges::find_if(gaps, [&](const Region& gap) {
            return align(gap.start, unit.alignment) + unit.size <= gap.end;
        });
        if (it == gaps.end()) {
            tail.push_back(i);
            continue;
        }
        result[i] = align(it->start, unit.alignment);
        it->start = result[i] + unit.size;
    }
    std::ranges::sort(tail);
    for (auto i : tail) {
        result[i] = align(at, units_[i].alignment);
        at = result[i] + units_[i].size;
    }
    for (auto b : order_[region])
        for (auto i : blocks_[b].members) result[i] = space.base + blocks_[b].position * g_.line + offsets_[i];
    if (at <= regions_[region].end) return std::nullopt;
    return at - regions_[region].end;
}

// Gives the blocks of a region fewer lines after it exceeded its end, and
// returns whether there were any to take.
bool Placement::tighten(Id region, Address excess) {
    auto& space = spaces_[region];
    auto spare = space.room;
    for (auto b : order_[region]) spare -= blocks_[b].length;
    if (!spare) return false;
    space.room -= static_cast<Id>(std::min<Address>(spare, std::max<Address>(excess / g_.line + 1, spare / 4)));
    return true;
}

std::vector<Address> Placement::run(std::span<const Window> windows, const Score& score) {
    measure(windows);
    drop_rare();
    std::vector<std::vector<Id>> groups(regions_.size());
    std::vector<Address> best;
    for (Id i = 0; i < units_.size(); ++i) {
        groups[units_[i].region].push_back(i);
        best.push_back(units_[i].address);
    }
    for (Id r = 0; r < regions_.size(); ++r) {
        std::ranges::stable_sort(groups[r], std::greater{}, [&](Id i) {
            return heat_[i] / static_cast<double>(units_[i].size);
        });
        pack(r, groups[r]);
    }
    if (blocks_.empty()) return best;
    build(windows);
    order_.resize(regions_.size());
    for (Id b = 0; b < blocks_.size(); ++b) order_[blocks_[b].region].push_back(b);
    bool varies = false;
    for (auto& order : order_) {
        std::ranges::stable_sort(order, std::greater{}, [&](Id b) {
            return std::pair(large(b), blocks_[b].heat / static_cast<double>(blocks_[b].size));
        });
        varies |= chained(static_cast<std::size_t>(std::ranges::count_if(order, [&](Id b) { return large(b); })));
    }
    const auto start = best;
    auto least = score(best);
    std::uint32_t seed = 0;
    for (unsigned found = 0; found < (varies ? 8U : 1U);) {
        for (auto& block : blocks_) if (block.position != fixed) put(static_cast<Id>(&block - blocks_.data()), fixed);
        for (Id r = 0; r < regions_.size(); ++r) if (!order_[r].empty()) arrange(r, seed);
        ++seed;
        improve();
        auto result = start;
        bool fits = true;
        for (Id r = 0; r < regions_.size(); ++r) {
            const auto excess = order_[r].empty() ? std::nullopt : overflow(r, result);
            if (!excess) continue;
            // Even a row of blocks can leave too little for the alignment
            // of the other units.
            if (tighten(r, *excess)) fits = false;
            else for (auto i : groups[r]) result[i] = start[i];
        }
        if (!fits) continue;
        ++found;
        if (const auto misses = score(result); misses < least) {
            least = misses;
            best = std::move(result);
        }
    }
    return best;
}

} // namespace

std::vector<Address> place(Geometry geometry, std::span<const Region> regions, std::span<const Unit> units,
                           std::span<const Window> windows, const Score& score) {
    return Placement(geometry, regions, units).run(windows, score);
}

std::vector<Address> keep(Region region, bool down, Address period, std::span<const KeptUnit> units, Address opening) {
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
    if (displaced.empty() && hole <= std::max(opening, period / 64)) {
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
