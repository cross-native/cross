// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/temporal_profile.hpp"
#include "common/uint128.hpp"
#include "linker/link.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <map>
#include <numeric>
#include <random>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <tuple>
#include <unordered_set>

namespace cross::linker {
namespace {

// lld's cluster limit, for code without cache facts.
constexpr std::uint64_t unbounded_cluster = 1U << 20;
// lld's C3 rules: a caller takes a callee only through an edge that carries
// more than a tenth of the callee's calls, and only while the cluster keeps
// more than an eighth of its density.
constexpr double likely_share = 10;
constexpr double density_degradation = 8;

std::uint64_t align_up(std::uint64_t value, std::uint64_t alignment) {
    return alignment > 1 ? (value + alignment - 1) / alignment * alignment : value;
}

std::uint64_t alignment_padding(std::uint64_t value, std::uint64_t alignment) {
    const auto remainder = value % alignment;
    return remainder ? alignment - remainder : 0;
}

bool code(const InputSection& section) {
    return section.included() && section.alloc() && (section.flags & elf::shf_execinstr) != 0 && !section.nobits() &&
           section.size != 0;
}

auto input_file_order(const InputSection* section) {
    return std::tie(section->file->path, section->file->member);
}

// A code section of the ordered input section description: the samples
// and calls of its functions, and the share of the calls that the
// profile's call targets explain.
struct Node {
    InputSection* section{};
    double samples{};
    double calls{};
    double explained{};
    const Placement* overlay{};
    [[nodiscard]] double density() const { return samples / static_cast<double>(section->size); }
};

// The counts of a code section's functions.
struct Counts {
    double samples{};
    double calls{};
    // Call targets, by callee link name.
    std::map<std::string_view, double> targets;
};

void add_targets(const sample::Record& record, std::map<std::string_view, double>& targets) {
    for (const auto& [line, calls] : record.calls)
        for (const auto& [callee, count] : calls) targets[callee] += static_cast<double>(count);
    // Only the root's versioned identity is available in ordinary objects.
    if (record.identity.empty())
        for (const auto& inlined : record.inlined) add_targets(inlined, targets);
}

struct Edge {
    std::size_t from{};
    std::size_t to{};
    double weight{};
};

using Affinities = std::vector<std::map<std::size_t, double>>;

Affinities interference(const std::vector<Node>& nodes, std::span<const Edge> edges,
                        std::size_t recorded_count, const std::vector<double>& inflow) {
    Affinities weights(nodes.size());
    const auto add = [&](std::size_t a, std::size_t b, double weight) {
        weights[a][b] += weight;
        weights[b][a] += weight;
    };
    std::vector<std::vector<const Edge*>> callees(nodes.size());
    for (const auto& edge : edges) {
        if (edge.weight == 0) continue;
        add(edge.from, edge.to, edge.weight);
        callees[edge.from].push_back(&edge);
    }
    for (const auto& list : callees) {
        for (std::size_t a = 0; a < list.size(); ++a) {
            for (std::size_t b = a + 1; b < list.size(); ++b) {
                add(list[a]->to, list[b]->to, std::min(list[a]->weight, list[b]->weight));
            }
        }
    }

    // Propagate calls only along observed edges. A path accounts for a
    // fraction of the intermediate function's entries and can carry at most
    // as many calls as reached it. Keep shortest paths to avoid feeding a
    // recursive call back into the estimate.
    constexpr unsigned max_depth = 4;
    // Every extra hop adds uncertainty about reuse in the ancestor's body.
    constexpr double depth_discount = 3;
    // A single intervening callee can still evict the caller's lines before
    // it resumes. Give two-hop caller-to-callee overlap more weight than
    // the weaker evidence used for longer paths and cross-branch reuse.
    constexpr double two_hop_affinity = 4;
    callees.assign(nodes.size(), {});
    for (const auto& edge : edges.first(recorded_count)) {
        if (edge.weight > 0) callees[edge.from].push_back(&edge);
    }
    Affinities related(nodes.size());
    for (std::size_t root = 0; root < nodes.size(); ++root) {
        if (callees[root].empty()) continue;
        std::vector<bool> seen(nodes.size());
        seen[root] = true;
        std::map<std::size_t, double> layer;
        for (const auto* edge : callees[root]) {
            seen[edge->to] = true;
            layer.emplace(edge->to, edge->weight);
        }
        for (unsigned depth = 2; depth <= max_depth && !layer.empty(); ++depth) {
            std::map<std::size_t, double> next;
            for (const auto& [from, calls] : layer) {
                const auto entries = std::max(nodes[from].calls, inflow[from]);
                for (const auto* edge : callees[from]) {
                    const auto to = edge->to;
                    if (seen[to]) continue;
                    next[to] += calls * std::min(edge->weight / entries, 1.0) / depth_discount;
                }
            }
            for (const auto& [to, calls] : next) {
                seen[to] = true;
                add(root, to, depth == 2 ? calls * two_hop_affinity : calls);
                // A direct callee may run between visits to a different
                // branch of the same ancestor. Use the strongest such
                // witness when multiple ancestors see the same pair.
                for (const auto* edge : callees[root]) {
                    const auto a = std::min(edge->to, to), b = std::max(edge->to, to);
                    auto& weight = related[a][b];
                    weight = std::max(weight, std::min(edge->weight, calls));
                }
            }
            layer = std::move(next);
        }
    }
    for (std::size_t a = 0; a < nodes.size(); ++a) {
        for (const auto& [b, weight] : related[a]) {
            if (!weights[a].contains(b)) add(a, b, weight);
        }
    }
    return weights;
}

// Call-chain clustering (C3, lld's CallGraphSort with sample weights): the
// hot nodes' clusters, densest first, each a list of nodes.
std::vector<std::vector<std::size_t>> cluster(const std::vector<Node>& nodes, const std::vector<std::size_t>& hot,
                                              const std::vector<Edge>& edges, std::uint64_t limit) {
    const auto count = nodes.size();
    std::vector<std::size_t> leader(count), next(count), previous(count);
    std::vector<std::uint64_t> size(count);
    std::vector<double> weight(count);
    std::vector<const Edge*> best(count);
    for (const auto index : hot) {
        leader[index] = next[index] = previous[index] = index;
        size[index] = nodes[index].section->size;
        weight[index] = nodes[index].samples;
    }
    for (const auto& edge : edges) {
        auto& entry = best[edge.to];
        if (!entry || edge.weight > entry->weight) entry = &edge;
    }
    const auto find = [&](std::size_t index) {
        while (leader[index] != index) index = leader[index] = leader[leader[index]];
        return index;
    };
    const auto density = [&](std::size_t index) { return weight[index] / static_cast<double>(size[index]); };
    auto sorted = hot;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [&](std::size_t a, std::size_t b) { return nodes[a].density() > nodes[b].density(); });
    for (const auto index : sorted) {
        const auto* edge = best[index];
        if (!edge || edge->weight * likely_share <= nodes[index].calls) continue;
        const auto into = find(edge->from);
        if (into == index || size[into] + size[index] > limit) continue;
        if ((weight[into] + weight[index]) / static_cast<double>(size[into] + size[index]) <
            density(into) / density_degradation) {
            continue;
        }
        // The callee's cluster goes after the caller's.
        const auto tail = previous[into];
        const auto last = previous[index];
        next[tail] = index;
        previous[index] = tail;
        next[last] = into;
        previous[into] = last;
        size[into] += size[index];
        weight[into] += weight[index];
        leader[index] = into;
    }
    std::vector<std::size_t> leaders;
    for (const auto index : hot) {
        if (leader[index] == index) leaders.push_back(index);
    }
    std::stable_sort(leaders.begin(), leaders.end(),
                     [&](std::size_t a, std::size_t b) { return density(a) > density(b); });
    std::vector<std::vector<std::size_t>> result;
    for (const auto first : leaders) {
        auto& members = result.emplace_back();
        auto index = first;
        do {
            members.push_back(index);
            index = next[index];
        } while (index != first);
    }
    return result;
}

constexpr auto no_piece = std::numeric_limits<std::size_t>::max();

struct TemporalGraph {
    struct Range {
        std::uint64_t start, end;
        std::size_t piece;
    };
    std::unordered_map<const InputSection*, std::vector<Range>> sections;
    std::vector<sample::TemporalProfile::Neighbors> weights;
    std::unordered_map<const InputSection*, double> visits;
    std::unordered_map<const InputSection*, double> pressure;
    std::unordered_map<const InputSection*, std::uint64_t> projected_growth;

    TemporalGraph(sample::TemporalProfile& profile, const std::vector<std::unique_ptr<InputFile>>& files)
        : weights(std::move(profile.edges)) {
        struct Definition { const InputSection* section; std::uint64_t start, size; };
        std::unordered_map<std::string_view, Definition> functions;
        for (const auto& file : files) {
            for (const auto& sym : file->symbols) {
                if (sym.type != elf::stt_func || !sym.shndx || sym.shndx >= file->sections.size()) continue;
                const auto* section = file->sections[sym.shndx].get();
                if (!section || !code(*section) || (sym.global && sym.global->section != section) ||
                    !sym.size || sym.value > section->size || sym.size > section->size - sym.value) continue;
                auto [it, fresh] = functions.emplace(sym.name, Definition{section, sym.value, sym.size});
                if (!fresh && (it->second.section != section || it->second.start != sym.value ||
                               it->second.size != sym.size)) it->second.section = nullptr;
            }
        }
        for (std::size_t id = 0; id < profile.pieces.size(); ++id) {
            const auto& piece = profile.pieces[id];
            const auto def = functions.find(piece.function);
            if (def == functions.end() || !def->second.section) continue;
            const auto [section, start, size] = def->second;
            bool matched = false;
            if (piece.ranges.empty() && !piece.line) {
                sections[section].push_back({start, start + size, id});
                matched = true;
            }
            for (const auto& r : piece.ranges) {
                auto lo = r.offset, hi = lo + r.length;
                if (r.body_size != size) {
                    if (!r.relative) continue;
                    // Floor both ends so adjacent intervals still partition the body.
                    const auto project = [&](std::uint64_t offset) {
                        const auto product = multiply(UInt128{offset}, UInt128{size});
                        return divide(product, UInt128{r.body_size}).first.low;
                    };
                    lo = project(lo);
                    hi = project(hi);
                    if (lo == hi) continue;
                    if (size > r.body_size) {
                        auto& growth = projected_growth[section];
                        growth = std::max(growth, size - r.body_size);
                    }
                }
                sections[section].push_back({start + lo, start + hi, id});
                matched = true;
            }
            if (matched) visits[section] += static_cast<double>(piece.visits);
        }
        for (auto& [section, ranges] : sections) {
            std::ranges::sort(ranges, {}, &Range::start);
            // Aliased functions can bind independent profile keys to the same bytes.
            if (std::adjacent_find(ranges.begin(), ranges.end(), [](auto a, auto b) {
                    return a.end > b.start;
                }) != ranges.end()) {
                ranges.clear();
                visits.erase(section);
                projected_growth.erase(section);
            }
        }
        std::vector<const InputSection*> owners(profile.pieces.size());
        for (const auto& [section, ranges] : sections)
            for (const auto& r : ranges) owners[r.piece] = section;
        for (std::size_t id = 0; id < owners.size(); ++id) {
            if (!owners[id]) continue;
            for (const auto& [peer, count] : weights[id])
                if (count && owners[peer] && owners[id] != owners[peer])
                    pressure[owners[id]] += static_cast<double>(count);
        }
    }

    [[nodiscard]] double weight(std::size_t a, std::size_t b) const {
        const auto& peers = weights[a];
        auto it = std::ranges::lower_bound(peers, b, {}, &sample::TemporalProfile::Neighbors::value_type::first);
        return it != peers.end() && it->first == b ? static_cast<double>(it->second) : 0.0;
    }

    // Place the sections with the most measured reuse first, while the
    // most cache colours are available. Keep call chains among the rest.
    void prioritize(std::vector<std::vector<std::size_t>>& clusters, const std::vector<Node>& nodes) const {
        std::vector<std::size_t> measured;
        for (auto& members : clusters) {
            auto tail = std::stable_partition(members.begin(), members.end(), [&](auto i) {
                return !pressure.contains(nodes[i].section);
            });
            measured.insert(measured.end(), tail, members.end());
            members.erase(tail, members.end());
        }
        std::stable_sort(measured.begin(), measured.end(), [&](auto i, auto j) {
            return pressure.at(nodes[i].section) > pressure.at(nodes[j].section);
        });
        std::vector<std::vector<std::size_t>> ranked;
        for (auto i : measured) ranked.push_back({i});
        for (auto& members : clusters)
            if (!members.empty()) ranked.push_back(std::move(members));
        clusters = std::move(ranked);
    }

    // Partition a line into measured pieces and uncovered bytes.
    template<class Emit>
    void parts(const InputSection& section, std::uint64_t begin, std::uint64_t end, Emit emit) const {
        const auto found = sections.find(&section);
        if (found == sections.end()) { emit(no_piece, 1.0); return; }
        const double length = static_cast<double>(end - begin);
        const auto& ranges = found->second;
        auto it = std::upper_bound(ranges.begin(), ranges.end(), begin,
                                   [](auto offset, const auto& r) { return offset < r.end; });
        std::uint64_t covered = 0;
        for (; it != ranges.end() && it->start < end; ++it) {
            const auto bytes = std::min(it->end, end) - std::max(it->start, begin);
            emit(it->piece, static_cast<double>(bytes) / length);
            covered += bytes;
        }
        if (covered < end - begin) emit(no_piece, static_cast<double>(end - begin - covered) / length);
    }
};

// Places clusters densest first, each at the shift (in cache lines) past
// the code before it at which it interferes least with the code already
// in the sets it takes, and fills the gap with code that never ran. Code
// interferes with each line beyond the ways of a set by the affinity of
// the two and, unless the call targets explain the calls of either, as
// often as the lesser of their samples per line.
class Placer {
public:
    Placer(const std::vector<Node>& nodes, const Affinities& affinity, const CacheGeometry& cache,
           std::uint64_t start, const TemporalGraph* temporal)
        : nodes_(nodes), line_(cache.line), ways_(cache.ways),
          sets_(std::max<std::uint64_t>(cache.size / (cache.line * cache.ways), 1)), occupants_(sets_),
          affinity_(affinity), placed_(nodes.size()), temporal_(temporal),
          measured_(temporal ? temporal->weights.size() : 0), uncovered_(temporal ? sets_ : 0),
          tag_count_(sets_), position_(start) {}

    // Hot code outside the description keeps its sets.
    void occupy(std::uint64_t address, const InputSection& section, double samples) {
        sample_lines(section, samples, address, [&](std::uint64_t line, double heat) {
            insert(section, address, {line, used, heat, 0});
        });
    }

    // The code that never ran, which fills the gaps.
    void fillers(std::vector<std::size_t> cold) {
        std::stable_sort(cold.begin(), cold.end(), [&](std::size_t a, std::size_t b) {
            return nodes_[a].section->size > nodes_[b].section->size;
        });
        for (const auto index : cold) spare_ += nodes_[index].section->size;
        cold_ = std::move(cold);
    }

    [[nodiscard]] std::uint64_t shifts() const { return std::min(sets_, spare_ / line_ + 1); }

    void place(const std::vector<std::size_t>& members, std::vector<std::size_t>& order,
               std::optional<std::uint64_t> initial_shift = {}, std::uint64_t slack = 0) {
        const auto shift = initial_shift ? *initial_shift : best_shift(members);
        if (shift != 0) fill(position_ + shift * line_, order);
        for (const auto index : members) {
            const auto& section = *nodes_[index].section;
            position_ = align_up(position_, section.alignment);
            record(index, position_);
            position_ += section.size;
            order.push_back(index);
        }
        position_ += slack;
    }

    void record(std::size_t index, std::uint64_t address) {
        if (nodes_[index].samples == 0) return;
        sample_lines(*nodes_[index].section, nodes_[index].samples, address, [&](std::uint64_t line, double heat) {
            insert(*nodes_[index].section, address, {line, index, heat, nodes_[index].explained});
            placed_[index].emplace_back(line, heat);
        });
    }

    // A section absent from the profile has no pair weights. Break ties
    // using just the heat of known hot code that its lines could evict.
    [[nodiscard]] double exposed_heat(std::uint64_t address, std::uint64_t size, double hot,
                                      const Node* unseen = nullptr) const {
        double result = 0;
        const auto last = (address + size - 1) / line_;
        for (auto line = address / line_; line <= last; ++line) {
            for (const auto& other : occupants_[line % sets_]) {
                if (other.line == line || other.node == used) continue;
                const auto& node = nodes_[other.node];
                if (unseen && !resident(*unseen, node)) continue;
                if (node.samples >= hot) result += other.heat * other.share;
            }
        }
        return result;
    }

    // Price the new section against the occupied lines at its actual address.
    [[nodiscard]] double cost(std::size_t index, std::uint64_t address,
                              std::span<const std::uint8_t> movers = {}) const {
        const auto& node = nodes_[index];
        if (node.samples == 0) return 0;
        auto tags = ways_ == 1 ? std::vector<std::uint64_t>{} : tag_count_;
        const auto last = (address + node.section->size - 1) / line_;
        if (!tags.empty()) {
            for (auto line = address / line_; line <= last; ++line)
                if (!tags_.contains(line)) ++tags[line % sets_];
        }
        double result = 0;
        sample_lines(*node.section, node.samples, address, [&](std::uint64_t line, double heat) {
            const auto set = line % sets_;
            if (!tags.empty() && tags[set] <= ways_) return;
            Occupant here{line, index, heat, node.explained};
            parts(*node.section, address, line, [&](std::size_t piece, double share) {
                here.piece = piece;
                here.share = share;
                for (const auto& other : occupants_[set]) {
                    const bool moving = other.node < movers.size() && movers[other.node];
                    charge_pair(result, here, other, moving);
                }
            });
        });
        return result;
    }

    [[nodiscard]] double score() const {
        double result = 0;
        for (std::size_t set = 0; set < sets_; ++set) {
            if (tag_count_[set] <= ways_) continue;
            const auto& occupants = occupants_[set];
            // A pair only competes if it can see more tags than ways
            // during one residency. Fix the members containing the pair.
            // Each independent overlay can supply at most one member.
            using Tags = std::set<std::uint64_t>;
            std::map<const Placement*, std::map<const OutputSection*, Tags>> overlays;
            Tags fixed;
            const Node outside{};
            const auto owner = [&](const auto& entry) -> const Node& {
                return entry.node == used ? outside : nodes_[entry.node];
            };
            if (ways_ > 1 && std::ranges::any_of(occupants, [&](const auto& e) { return owner(e).overlay; })) {
                for (const auto& entry : occupants)
                    if (!owner(entry).overlay) fixed.insert(entry.line);
                for (const auto& entry : occupants) {
                    const auto& node = owner(entry);
                    if (node.overlay && !fixed.contains(entry.line))
                        overlays[node.overlay][node.section->output].insert(entry.line);
                }
            }
            const auto overflows = [&](const Node& left, const Node& right) {
                auto tags = fixed.size();
                for (const auto& [group, members] : overlays) {
                    std::size_t peak = 0;
                    for (const auto& [output, lines] : members) {
                        if (left.overlay == group && left.section->output != output) continue;
                        if (right.overlay == group && right.section->output != output) continue;
                        peak = std::max(peak, lines.size());
                    }
                    tags += peak;
                }
                return tags > ways_;
            };
            for (std::size_t a = 0; a < occupants.size(); ++a) {
                for (std::size_t b = a + 1; b < occupants.size(); ++b) {
                    if (!overlays.empty() && !overflows(owner(occupants[a]), owner(occupants[b])))
                        continue;
                    charge_pair(result, occupants[a], occupants[b]);
                }
            }
        }
        return result;
    }

    // Compare complete layouts. Keep the common part of the image in
    // place and visit just the incident pairs on a direct-mapped cache.
    double change(std::span<const std::uint64_t> before, std::span<const std::uint64_t> after) const {
        const auto changed = [&](std::size_t i) { return before[i] != after[i]; };
        const auto incident = [&](std::span<const std::uint64_t> addresses) {
            double price = 0;
            std::vector<std::vector<Occupant>> moved(sets_);
            for (std::size_t i = 0; i < nodes_.size(); ++i) {
                if (!changed(i)) continue;
                const auto& node = nodes_[i];
                const auto at = addresses[i];
                sample_lines(*node.section, node.samples, at, [&](std::uint64_t line, double heat) {
                    const auto set = line % sets_;
                    parts(*node.section, at, line, [&](std::size_t piece, double share) {
                        Occupant here{line, i, heat, node.explained, piece, share};
                        for (const auto& peer : occupants_[set])
                            if (!changed(peer.node)) charge_pair(price, here, peer);
                        for (const auto& peer : moved[set]) charge_pair(price, here, peer);
                        moved[set].push_back(here);
                    });
                });
            }
            return price;
        };
        if (ways_ == 1) {
            const auto old = incident(before);
            return incident(after) - old;
        }
        // A tag entering or leaving a set can change whether the stationary
        // pairs in it exceed associativity too.
        auto trial = *this;
        trial.tags_.clear();
        std::ranges::fill(trial.tag_count_, 0);
        for (auto& set : trial.occupants_) set.clear();
        for (std::size_t i = 0; i < nodes_.size(); ++i) trial.record(i, after[i]);
        return trial.score() - score();
    }

private:
    struct Occupant {
        std::uint64_t line{};
        std::size_t node{};
        double heat{};
        double explained{};
        std::size_t piece{no_piece};
        double share{1};
    };

    template<class Emit>
    void parts(const InputSection& section, std::uint64_t address, std::uint64_t line, Emit emit) const {
        if (!temporal_) { emit(no_piece, 1.0); return; }
        const auto begin = std::max(line * line_, address) - address;
        const auto end = begin + std::min(line_ - (address + begin) % line_, section.size - begin);
        temporal_->parts(section, begin, end, emit);
    }

    void insert(const InputSection& section, std::uint64_t address, Occupant entry) {
        if (tags_.insert(entry.line).second) ++tag_count_[entry.line % sets_];
        parts(section, address, entry.line, [&](std::size_t piece, double share) {
            entry.piece = piece;
            entry.share = share;
            occupants_[entry.line % sets_].push_back(entry);
            if (piece != no_piece) measured_[piece].emplace_back(entry.line, share);
            else if (temporal_) uncovered_[entry.line % sets_].push_back(entry);
        });
    }

    [[nodiscard]] double call_cost(const Occupant& left, const Occupant& right) const {
        if (left.node != used && right.node != used) {
            const auto& row = affinity_[left.node];
            if (const auto it = row.find(right.node); it != row.end())
                return std::min({it->second, left.heat, right.heat});
        }
        return 0;
    }

    [[nodiscard]] static double heat_cost(double heat, double known, const Occupant& other) {
        // Even full entry counts leave the interleaving of separate calls
        // unknown. Retain a small sample-based contribution for it.
        constexpr double unexplained_interleaving = 1.0 / 8;
        return (1 - (1 - unexplained_interleaving) * std::max(known, other.explained)) *
               std::min(heat, other.heat);
    }

    [[nodiscard]] static bool resident(const Node& a, const Node& b) {
        return !a.overlay || a.overlay != b.overlay || a.section->output == b.section->output;
    }

    void charge_pair(double& result, const Occupant& left, const Occupant& right, bool moving = false) const {
        if (left.line == right.line || (left.node == used && right.node == used)) return;
        if (left.node != used && right.node != used && !resident(nodes_[left.node], nodes_[right.node])) return;
        if (left.piece != no_piece && right.piece != no_piece) {
            const auto reuse = temporal_->weight(left.piece, right.piece) * left.share * right.share;
            result += moving ? 4 * reuse : reuse;
        } else {
            const auto share = left.share * right.share;
            result += heat_cost(left.heat, left.explained, right) * share;
            result += call_cost(left, right) * share;
        }
    }

    // Spread each block's executions across its bytes, then scale the
    // resulting heat to the link profile's samples for the section.
    template<class Emit>
    void sample_lines(const InputSection& section, double samples, std::uint64_t address, Emit emit) const {
        double mass = 0;
        std::uint64_t covered = 0;
        for (const auto& block : section.block_profile) {
            mass += static_cast<double>(block.count) * static_cast<double>(block.size);
            covered += block.size;
        }
        const auto density = samples / static_cast<double>(section.size);
        if (mass == 0) {
            const auto heat = density * static_cast<double>(line_);
            for (auto line = address / line_; line <= (address + section.size - 1) / line_; ++line) {
                emit(line, heat);
            }
            return;
        }
        const auto average = mass / static_cast<double>(covered);
        // The compiler's sample may miss paths in the link profile's
        // workloads. Leave a small uniform share on the mapped bytes.
        constexpr double uniform_share = 1.0 / 8;
        auto block = section.block_profile.begin();
        std::uint64_t offset = 0;
        for (auto line = address / line_; offset < section.size; ++line) {
            const auto limit = offset + std::min(line_ - (address + offset) % line_, section.size - offset);
            const auto bytes = limit - offset;
            double heat = 0;
            while (offset < limit) {
                const bool in_block = block != section.block_profile.end() && offset >= block->offset;
                const auto next = block == section.block_profile.end() ? limit
                                  : std::min(limit, in_block ? block->offset + block->size : block->offset);
                const auto count = in_block ? static_cast<double>(block->count) : average;
                heat += count * static_cast<double>(next - offset);
                offset = next;
                if (in_block && offset == block->offset + block->size) ++block;
            }
            emit(line, (heat * (1 - uniform_share) / average + static_cast<double>(bytes) * uniform_share) * density);
        }
    }

    // Score shifts with distinct physical tags for associativity. Reuse the
    // per-set costs of each piece across its lines and candidate shifts.
    [[nodiscard]] std::uint64_t temporal_shift(const std::vector<std::size_t>& members) const {
        struct Part { std::size_t row; std::uint64_t line; double share; };
        std::vector<Part> parts_to_place;
        std::vector<std::vector<double>> rows;
        std::vector<std::uint64_t> own(sets_);
        std::optional<std::uint64_t> last;
        auto at = position_;
        for (auto index : members) {
            const auto& node = nodes_[index];
            const auto& section = *node.section;
            at = align_up(at, section.alignment);
            std::map<std::pair<std::size_t, double>, std::size_t> cached;
            sample_lines(section, node.samples, at, [&](std::uint64_t line, double heat) {
                if (last != line) ++own[line % sets_];
                last = line;
                parts(section, at, line, [&](std::size_t piece, double share) {
                    auto [it, fresh] = cached.emplace(std::pair{piece, heat}, rows.size());
                    if (fresh) {
                        auto& row = rows.emplace_back(sets_);
                        Occupant here{line, index, heat, node.explained, piece, share};
                        const auto& proxies = piece == no_piece ? occupants_ : uncovered_;
                        for (std::size_t set = 0; set < sets_; ++set)
                            for (const auto& o : proxies[set])
                                row[set] += (heat_cost(heat, node.explained, o) + call_cost(here, o)) * o.share;
                        if (piece != no_piece) {
                            for (const auto& [peer, weight] : temporal_->weights[piece])
                                for (const auto& [tag, fraction] : measured_[peer])
                                    row[tag % sets_] += static_cast<double>(weight) * fraction;
                        }
                    }
                    parts_to_place.push_back({it->second, line, share});
                });
            });
            at += section.size;
        }
        double least = std::numeric_limits<double>::infinity();
        std::uint64_t best = 0;
        for (std::uint64_t shift = 0; shift < shifts(); ++shift) {
            double cost = 0;
            for (auto [row, line, share] : parts_to_place) {
                const auto set = (line + shift) % sets_;
                if (own[line % sets_] + tag_count_[set] > ways_) cost += rows[row][set] * share;
            }
            if (cost < least) { least = cost; best = shift; }
            if (least == 0) break;
        }
        return best;
    }

    // The shift whose interference is least, the smallest of equal ones.
    [[nodiscard]] std::uint64_t best_shift(const std::vector<std::size_t>& members) const {
        if (shifts() == 1) return 0;
        if (temporal_) return temporal_shift(members);
        // The cluster's lines from the current position, and how many of
        // them share each set.
        std::vector<std::pair<std::size_t, std::uint64_t>> lines;
        std::vector<std::vector<double>> weights;
        std::vector<std::uint64_t> own(sets_);
        auto at = position_;
        for (const auto index : members) {
            const auto& section = *nodes_[index].section;
            at = align_up(at, section.alignment);
            std::map<double, std::size_t> by_heat;
            sample_lines(section, nodes_[index].samples, at, [&](std::uint64_t line, double heat) {
                const auto [found, inserted] = by_heat.emplace(heat, weights.size());
                if (inserted) {
                    auto& row = weights.emplace_back(sets_);
                    for (std::uint64_t set = 0; set < sets_; ++set) {
                        for (const auto& occupant : occupants_[set]) {
                            row[set] += heat_cost(heat, nodes_[index].explained, occupant);
                        }
                    }
                    for (const auto& [other, weight] : affinity_[index]) {
                        for (const auto& [other_line, other_heat] : placed_[other]) {
                            row[other_line % sets_] += std::min({weight, heat, other_heat});
                        }
                    }
                }
                lines.emplace_back(found->second, line);
                ++own[line % sets_];
            });
            at += section.size;
        }
        std::uint64_t best = 0;
        double least = 0;
        for (std::uint64_t shift = 0; shift < shifts(); ++shift) {
            double cost = 0;
            for (const auto& [member, line] : lines) {
                const auto set = (line + shift) % sets_;
                if (occupants_[set].size() + own[line % sets_] > ways_) cost += weights[member][set];
            }
            if (shift == 0 || cost < least) {
                least = cost;
                best = shift;
            }
            if (least == 0) break;
        }
        return best;
    }

    // Code that never ran, largest first, up to `target`.
    void fill(std::uint64_t target, std::vector<std::size_t>& order) {
        for (auto& index : cold_) {
            if (index == used) continue;
            const auto& section = *nodes_[index].section;
            const auto at = align_up(position_, section.alignment);
            if (at + section.size > target) continue;
            spare_ -= section.size;
            order.push_back(index);
            position_ = at + section.size;
            index = used;
        }
    }

    static constexpr auto used = static_cast<std::size_t>(-1);
    const std::vector<Node>& nodes_;
    std::uint64_t line_;
    std::uint64_t ways_;
    std::uint64_t sets_;
    // The samples per line of the code in each set, and how much of its
    // calls the call targets explain.
    std::vector<std::vector<Occupant>> occupants_;
    const Affinities& affinity_;
    // Each placed node's lines and their heat.
    std::vector<std::vector<std::pair<std::uint64_t, double>>> placed_;
    const TemporalGraph* temporal_;
    std::vector<std::vector<std::pair<std::uint64_t, double>>> measured_;
    std::vector<std::vector<Occupant>> uncovered_;
    std::unordered_set<std::uint64_t> tags_;
    std::vector<std::uint64_t> tag_count_;
    std::vector<std::size_t> cold_;
    std::uint64_t spare_{};
    std::uint64_t position_;
};

// A file or section name as a script names it.
std::string script_name(std::string_view name) {
    const bool plain = std::all_of(name.begin(), name.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '$' || c == '/' ||
               c == '-' || c == '+';
    });
    return plain ? std::string(name) : "\"" + std::string(name) + "\"";
}

// Old order fragments wrote namespaced section names without quotes.
std::string normalize_selector(std::string text) {
    const auto at = text.find('(');
    if (at == std::string::npos || !text.ends_with(')') || at + 1 >= text.size() || text[at + 1] == '"' ||
        text.find('(', at + 1) != std::string::npos || text.find("::", at + 1) == std::string::npos)
        return text;
    return text.substr(0, at + 1) + script_name(std::string_view(text).substr(at + 1, text.size() - at - 2)) + ")";
}

constexpr auto no_slot = static_cast<std::size_t>(-1);

struct StableSlot {
    std::string selector;
    std::uint64_t offset{};
    std::uint64_t size{};
    std::uint64_t fingerprint{};
    std::size_t cluster{};
    unsigned home_share{};
    std::string link_selector{};
    std::size_t from{no_slot};
};

struct StableRange {
    std::uint64_t base{};
    std::vector<std::uint64_t> ends;
    std::vector<StableSlot> slots;
    std::optional<Placement::OrderAnchor> anchor;
};

using RangeKey = std::pair<std::string, std::size_t>;

struct OrderUpdate {
    const StableRange* seed{};
    std::vector<std::size_t> match, used, profile_destination;
    std::vector<bool> shifted_for_growth;
    struct Append {
        std::size_t node;
        std::uint64_t end;
        std::uint64_t next_start;
    };
    std::vector<Append> appends;
};

struct OrderedRange {
    const Placement* placement{};
    Placement::Item* item{};
    std::vector<Node> nodes;
    Affinities affinity;
    std::vector<std::size_t> order;
    std::vector<std::string> selectors;
    std::string prefix;
    bool keep{};
    bool print{};
    RangeKey key;
    StableRange range;
    std::vector<std::size_t> groups;
    std::vector<Edge> recorded;
    OrderUpdate update;
    std::string changes;
    std::optional<std::uint64_t> previous_start;
};

constexpr std::string_view stable_version = "/* cross-order-v1 */";

struct OrderSeed {
    std::map<RangeKey, StableRange> ranges;
    std::map<std::string, std::size_t, std::less<>> legacy;
    std::optional<std::uint64_t> profile;

    bool read(const std::filesystem::path& path) {
        std::ifstream input(path, std::ios::binary);
        std::string line;
        std::size_t rank = 0;
        bool version = false;
        StableRange* range = nullptr;
        std::uint64_t last_end = 0;
        std::set<std::string> selectors;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line == stable_version) {
                if (rank != 0 || version) return false;
                version = true;
                continue;
            }
            if (!version) {
                if (line.starts_with("/* cross-order-")) return false;
                if (line.empty() || line.starts_with("/*")) continue;
                if (line.starts_with("KEEP(") && line.ends_with(")")) line = line.substr(5, line.size() - 6);
                if (line.find('(') == std::string::npos || !line.ends_with(")")) return false;
                legacy.emplace(normalize_selector(line), rank++);
                continue;
            }
            if (!line.starts_with("/* cross-order-")) continue;
            if (!line.ends_with(" */")) return false;
            std::istringstream fields(line.substr(15, line.size() - 18));
            std::string type;
            fields >> type;
            if (type == "profile") {
                if (profile || !(fields >> profile.emplace()) || !(fields >> std::ws).eof()) return false;
                continue;
            }
            if (type == "range") {
                RangeKey key;
                StableRange next;
                if (!(fields >> std::quoted(key.first) >> key.second >> next.base)) return false;
                auto end = next.base;
                for (std::uint64_t value; fields >> value;) {
                    if (value <= end) return false;
                    next.ends.push_back(end = value);
                }
                if (!fields.eof() || next.ends.empty()) return false;
                const auto [it, inserted] = ranges.emplace(std::move(key), std::move(next));
                if (!inserted) return false;
                range = &it->second;
                last_end = range->base;
                selectors.clear();
                continue;
            }
            if (!range) return false;
            if (type == "start") {
                if (range->anchor || !range->slots.empty()) return false;
                Placement::OrderAnchor anchor{};
                if (!(fields >> anchor.address >> anchor.alignment) || !(fields >> std::ws).eof() ||
                    !anchor.alignment || anchor.address < range->base ||
                    range->ends.back() - range->base > UINT64_MAX - anchor.address) return false;
                range->anchor = anchor;
                continue;
            }
            if (type == "from") {
                if (range->slots.empty() || range->slots.back().from != no_slot ||
                    !(fields >> range->slots.back().from) || !(fields >> std::ws).eof()) return false;
                continue;
            }
            if (type != "slot") return false;
            StableSlot slot;
            if (!(fields >> slot.offset >> slot.size >> slot.cluster >> slot.fingerprint >> slot.home_share >>
                  std::quoted(slot.selector)) || slot.cluster >= range->ends.size() || slot.home_share > 10000 ||
                slot.offset < std::max(last_end, slot.cluster ? range->ends[slot.cluster - 1] : range->base) ||
                slot.offset >= range->ends[slot.cluster] || slot.size == 0 ||
                slot.size > range->ends[slot.cluster] - slot.offset || !selectors.insert(slot.selector).second ||
                !(fields >> std::ws).eof()) {
                return false;
            }
            slot.selector = normalize_selector(std::move(slot.selector));
            last_end = slot.offset + slot.size;
            range->slots.push_back(std::move(slot));
        }
        return input.eof() && (version ? profile.has_value() : rank != 0);
    }
};

struct StableHash {
    std::uint64_t value = 14695981039346656037ULL;
    void byte(std::uint8_t b) { value = (value ^ b) * 1099511628211ULL; }
    void number(std::uint64_t n) {
        for (unsigned i = 0; i < 64; i += 8) byte(static_cast<std::uint8_t>(n >> i));
    }
    void text(std::string_view s) {
        number(s.size());
        for (const auto c : s) byte(static_cast<std::uint8_t>(c));
    }
};

std::uint64_t profile_fingerprint(const sample::Profile& profile, const sample::TemporalProfile* temporal) {
    StableHash hash;
    for (const auto& [name, record] : profile.functions) {
        hash.text(name);
        std::map<std::string_view, double> targets;
        add_targets(record, targets);
        hash.number(targets.size());
        for (const auto& [target, count] : targets) {
            hash.text(target);
            hash.number(std::bit_cast<std::uint64_t>(count));
        }
    }
    for (const auto& [identity, variants] : profile.probes) {
        hash.text(identity);
        for (const auto& [checksum, record] : variants) {
            hash.number(checksum);
            hash.number(record.total);
            hash.number(record.head);
            std::map<std::string_view, double> targets;
            add_targets(record, targets);
            hash.number(targets.size());
            for (const auto& [target, count] : targets) {
                hash.text(target);
                hash.number(std::bit_cast<std::uint64_t>(count));
            }
        }
    }
    if (temporal) {
        hash.text("temporal 1");
        for (std::size_t i = 0; i < temporal->pieces.size(); ++i) {
            const auto& piece = temporal->pieces[i];
            hash.text(piece.function);
            hash.number(piece.visits);
            hash.number(piece.line.has_value());
            if (piece.line) { hash.number(piece.line->offset); hash.number(piece.line->discriminator); }
            hash.number(piece.ranges.size());
            for (const auto& r : piece.ranges) {
                hash.number(r.body_size); hash.number(r.offset); hash.number(r.length); hash.number(r.relative);
            }
            hash.number(temporal->edges[i].size());
            for (const auto& [j, count] : temporal->edges[i]) { hash.number(j); hash.number(count); }
        }
    }
    return hash.value;
}

using OrderNames = std::unordered_map<const InputSection*, std::set<std::string_view>>;

std::uint64_t section_fingerprint(const InputSection& section, const OrderNames& source_names) {
    StableHash hash;
    for (auto value : section.data) hash.byte(value);
    for (const auto& relocation : section.relocations) {
        hash.number(relocation.offset);
        hash.number(relocation.type);
        hash.number(static_cast<std::uint64_t>(relocation.addend));
        if (relocation.symbol.value >= section.file->symbols.size()) continue;
        const auto& target = section.file->symbols[relocation.symbol.value];
        const auto& sections = section.file->sections;
        const auto* defined = target.shndx < sections.size() ? sections[target.shndx].get() : nullptr;
        std::string_view name;
        if (defined != &section) {
            if (target.type == elf::stt_section && defined) {
                const auto source = source_names.find(defined);
                name = source == source_names.end() ? std::string_view(defined->name) : *source->second.begin();
            } else {
                name = target.global && target.global->defined() ? target.global->source() : target.source();
            }
        }
        hash.text(name);
        hash.number(target.value);
    }
    return hash.value;
}

using ClusterWeights = std::vector<std::map<std::size_t, double>>;

ClusterWeights cluster_weights(const std::vector<StableSlot>& slots, std::span<const Edge> edges) {
    ClusterWeights weights(slots.size());
    for (const auto& edge : edges) {
        const auto a = slots[edge.from].cluster, b = slots[edge.to].cluster;
        if (b != no_slot) weights[edge.from][b] += edge.weight;
        if (a != no_slot) weights[edge.to][a] += edge.weight;
    }
    return weights;
}

unsigned call_share(const std::map<std::size_t, double>& weights, std::size_t cluster) {
    const auto found = weights.find(cluster);
    if (found == weights.end()) return 0;
    double total = 0;
    for (const auto& [_, weight] : weights) total += weight;
    return total > 0 ? static_cast<unsigned>(10000 * found->second / total) : 0;
}

class ClusterSpace {
public:
    using Gaps = std::map<std::uint64_t, std::uint64_t>;

    ClusterSpace(std::uint64_t origin, const StableRange& range, const std::vector<StableSlot>& slots) : origin_(origin) {
        auto begin = range.base;
        for (const auto end : range.ends) {
            append(begin, end);
            begin = end;
        }
        for (const auto& slot : slots) {
            if (slot.cluster != no_slot) occupy(slot);
        }
    }

    void append(std::uint64_t begin, std::uint64_t end) {
        auto& gaps = gaps_.emplace_back();
        if (begin < end) gaps.emplace(begin, end);
    }

    void extend_last(std::uint64_t begin, std::uint64_t end) {
        auto& gaps = gaps_.back();
        if (!gaps.empty() && gaps.rbegin()->second == begin) gaps.rbegin()->second = end;
        else gaps.emplace(begin, end);
    }

    void occupy(const StableSlot& slot) {
        take(gaps_[slot.cluster], slot.offset, slot.size);
    }

    [[nodiscard]] const Gaps& gaps(std::size_t cluster) const { return gaps_[cluster]; }

    [[nodiscard]] std::optional<std::uint64_t> first_fit(std::size_t cluster, const InputSection& section) const {
        for (const auto& [begin, end] : gaps_[cluster]) {
            const auto pad = alignment_padding(origin_ + begin, section.alignment);
            if (pad <= end - begin && section.size <= end - begin - pad) return begin + pad;
        }
        return {};
    }

    std::optional<std::uint64_t> allocate(std::size_t cluster, const InputSection& section) {
        const auto at = first_fit(cluster, section);
        if (at) take(gaps_[cluster], *at, section.size);
        return at;
    }

private:
    static void take(Gaps& gaps, std::uint64_t begin, std::uint64_t size) {
        const auto gap = std::prev(gaps.upper_bound(begin));
        const auto first = gap->first, end = gap->second;
        gaps.erase(gap);
        if (first < begin) gaps.emplace(first, begin);
        if (begin + size < end) gaps.emplace(begin + size, end);
    }

    std::uint64_t origin_;
    std::vector<Gaps> gaps_;
};

void report_change(std::ostream& report, std::string_view event, std::string_view reason,
                   const StableSlot* old, const StableSlot* next) {
    report << event << '\t' << reason << '\t';
    if (old) report << old->offset << '\t' << old->size << '\t' << std::quoted(old->selector);
    else report << "-\t-\t-";
    report << '\t';
    if (next) report << next->offset << '\t' << next->size << '\t' << std::quoted(next->selector);
    else report << "-\t-\t-";
    report << '\n';
}

// The initial order keeps the C3 boundaries at the end of each hot run.
// A legacy list can cut a C3 cluster, so its contiguous pieces get separate
// slots. All sections in the cold tail share one unreserved extent.
void initial_slots(StableRange& range, std::vector<StableSlot>& slots, const std::vector<Node>& nodes,
                   const std::vector<std::size_t>& order, const std::vector<std::size_t>& fresh_cluster,
                   std::optional<std::uint64_t> origin, std::uint64_t slack) {
    std::vector<bool> ends_cluster(order.size());
    auto previous = no_slot;
    std::size_t last_hot = 0;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const auto group = fresh_cluster[order[i]];
        if (group == no_slot) continue;
        if (previous != no_slot && group != previous) ends_cluster[last_hot] = true;
        previous = group;
        last_hot = i;
    }
    if (previous != no_slot) ends_cluster[last_hot] = true;
    auto at = range.base;
    for (std::size_t i = 0; i < order.size(); ++i) {
        auto& slot = slots[order[i]];
        const auto& section = *nodes[order[i]].section;
        at = origin ? align_up(*origin + at, section.alignment) - *origin : section.offset;
        slot.cluster = range.ends.size();
        slot.offset = at;
        at += slot.size;
        if (ends_cluster[i] || i + 1 == order.size()) {
            if (ends_cluster[i]) at += slack;
            range.ends.push_back(at);
        }
    }
}

bool advance_range(StableRange& range, const StableRange& seed, const std::vector<Node>& nodes,
                   std::span<const std::size_t> used, std::uint64_t origin, std::uint64_t limit,
                   const std::optional<CacheGeometry>& cache, double peak_samples,
                   const TemporalGraph* temporal, const Placer* placer, bool price_ranges) {
    if (seed.anchor) {
        const auto start = seed.anchor->start(origin + range.base, origin + limit);
        if (!start || seed.ends.back() - seed.base > origin + limit - *start) return false;
        range.anchor = Placement::OrderAnchor{*start, seed.anchor->alignment};
        range.base = *start - origin;
        for (const auto end : seed.ends) range.ends.push_back(range.base + (end - seed.base));
        return true;
    }
    auto alignment = std::uint64_t{1};
    double samples = 0;
    double visits = 0;
    for (const auto& node : nodes) {
        alignment = std::max(alignment, node.section->alignment);
        samples += node.samples;
        if (temporal) {
            const auto found = temporal->visits.find(node.section);
            if (found != temporal->visits.end()) visits += found->second;
        }
    }
    const auto advance = range.base > seed.base ? range.base - seed.base : 0;
    if (seed.ends.back() > limit || advance > limit - seed.ends.back()) return false;
    const auto room = limit - seed.ends.back() - advance;
    auto extra = alignment_padding(advance, alignment);
    if (extra > room) return false;
    // With whole-image pricing, start compact and compare shifts once
    // the other ranges have their slots and script addresses.
    if (advance && cache && samples > 0 && !price_ranges) {
        const auto period = cache->size / cache->ways;
        const auto factor = period / std::gcd(period, alignment);
        // A range as hot as the hottest linked section earns one way of padding.
        const auto budget = samples / peak_samples * static_cast<double>(period);
        if (visits > 0) {
            // Price one way of range shifts within its padding budget.
            // A line shift preserves the sub-line geometry within the range.
            const auto step = std::max(alignment, cache->line);
            const auto minimum = extra;
            const auto cost = [&](std::uint64_t padding) {
                double sum = 0;
                auto next_cluster = no_slot;
                std::uint64_t end = 0;
                for (auto i = used.size(); i-- > 0;) {
                    if (used[i] == no_slot) continue;
                    const auto& node = nodes[used[i]];
                    const auto& slot = seed.slots[i];
                    if (next_cluster != slot.cluster) {
                        next_cluster = slot.cluster;
                        end = seed.ends[slot.cluster];
                    }
                    const auto at = origin + slot.offset + advance + padding;
                    if (node.section->size <= end - slot.offset && at % node.section->alignment == 0)
                        sum += placer->cost(used[i], at);
                    end = slot.offset;
                }
                return sum;
            };
            auto least = cost(minimum);
            for (auto next = minimum; least > 0 && step <= room - next;) {
                next += step;
                if (next - minimum >= period || static_cast<double>(next - minimum) > budget) break;
                const auto price = cost(next);
                if (price < least) { least = price; extra = next; }
            }
            // Also try preserving sets when the minimum has a different byte phase.
            if (least > 0 && alignment <= limit / factor) {
                const auto preserve = alignment_padding(advance, alignment * factor);
                if (preserve <= room && static_cast<double>(preserve - minimum) <= budget &&
                    cost(preserve) < least) extra = preserve;
            }
        } else if (alignment <= limit / factor) {
            const auto preserve = alignment_padding(advance, alignment * factor);
            if (preserve <= room && static_cast<double>(preserve - extra) <= budget) extra = preserve;
        }
    }
    const auto shift = advance + extra;
    range.base = seed.base + shift;
    for (const auto end : seed.ends) range.ends.push_back(end + shift);
    return true;
}

// Lift only the overlapping suffix, preserving each member's cache sets
// and alignment. A failed trial leaves every slot untouched.
std::vector<std::pair<std::size_t, std::uint64_t>> grow_cluster(
        std::size_t growing, std::size_t home, std::uint64_t anchor, std::uint64_t cap,
        std::uint64_t period, const std::vector<Node>& nodes, const std::vector<StableSlot>& slots) {
    std::vector<std::size_t> members;
    for (std::size_t j = 0; j < slots.size(); ++j)
        if (j != growing && slots[j].cluster == home) members.push_back(j);
    std::ranges::sort(members, {}, [&](auto j) { return slots[j].offset; });
    std::vector<std::pair<std::size_t, std::uint64_t>> shifts;
    auto cursor = anchor + slots[growing].size;
    for (const auto j : members) {
        const auto& member = slots[j];
        if (member.offset < anchor) {
            if (member.size > anchor - member.offset) return {};
            continue;
        }
        auto at = member.offset;
        if (at < cursor) {
            const auto alignment = nodes[j].section->alignment;
            const auto factor = period / std::gcd(period, alignment);
            if (alignment > cap / factor) return {};
            const auto pad = alignment_padding(cursor - at, alignment * factor);
            if (pad > cap - cursor || member.size > cap - cursor - pad) return {};
            at = cursor + pad;
            shifts.emplace_back(j, at);
        }
        cursor = at + member.size;
    }
    return shifts;
}

struct PackedGrowth {
    std::vector<std::pair<std::size_t, std::uint64_t>> shifts;
    std::vector<std::uint64_t> ends;
};

// Carry an aligned overlap through consecutive slots until a gap absorbs it.
std::optional<PackedGrowth> pack_growth(
        std::size_t growing, std::size_t home, std::uint64_t anchor,
        std::uint64_t origin, std::uint64_t limit, const StableRange& range,
        const std::vector<Node>& nodes, const std::vector<StableSlot>& slots) {
    if (slots[growing].size > limit - anchor) return {};
    std::vector<std::size_t> following;
    for (std::size_t j = 0; j < slots.size(); ++j) {
        const auto& slot = slots[j];
        if (j == growing || slot.cluster == no_slot) continue;
        if (slot.offset >= anchor) following.push_back(j);
        else if (slot.size > anchor - slot.offset) return {};
    }
    std::ranges::sort(following, {}, [&](auto j) { return std::pair{slots[j].offset, j}; });
    PackedGrowth growth{{}, range.ends};
    auto cursor = anchor + slots[growing].size;
    growth.ends[home] = std::max(growth.ends[home], cursor);
    for (const auto j : following) {
        const auto& slot = slots[j];
        if (cursor <= slot.offset) break;
        const auto pad = alignment_padding(origin + cursor, nodes[j].section->alignment);
        if (pad > limit - cursor || slot.size > limit - cursor - pad) return {};
        const auto at = cursor + pad;
        growth.shifts.emplace_back(j, at);
        cursor = at + slot.size;
        growth.ends[slot.cluster] = std::max(growth.ends[slot.cluster], cursor);
    }
    // The seed stores strictly increasing cluster ends.
    if (std::ranges::adjacent_find(growth.ends, std::greater_equal{}) != growth.ends.end()) return {};
    return growth;
}

// Charge one line for each additional seed address at risk.
double growth_price(double byte_price, std::uint64_t line, std::uint64_t bytes, std::size_t displaced) {
    return byte_price * (static_cast<double>(bytes) + static_cast<double>(displaced) * static_cast<double>(line));
}

bool update_slots(StableRange& range, const StableRange& seed, std::vector<StableSlot>& slots,
                  const std::vector<Node>& nodes, std::span<const Edge> recorded, std::span<const Edge> edges,
                  std::uint64_t origin, std::uint64_t limit, const std::optional<CacheGeometry>& cache,
                  const TemporalGraph* temporal, std::optional<Placer> placer, double peak_samples, double byte_price,
                  const StableSectionOrder& options, std::span<const StableRange* const> later,
                  bool profile_changed, OrderUpdate& update) {
    update.seed = &seed;
    const auto slack = options.slack.value_or(0);
    std::map<std::string_view, std::size_t> previous;
    for (std::size_t i = 0; i < seed.slots.size(); ++i) previous.emplace(seed.slots[i].selector, i);
    auto& match = update.match;
    auto& used = update.used;
    match.resize(slots.size(), no_slot);
    used.resize(seed.slots.size(), no_slot);
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::vector<std::size_t>> old_body, new_body;
    for (std::size_t i = 0; i < slots.size(); ++i) {
        auto found = previous.find(slots[i].selector);
        if (found == previous.end() && !slots[i].link_selector.empty())
            found = previous.find(slots[i].link_selector);
        if (found != previous.end() && used[found->second] == no_slot) {
            match[i] = found->second;
            used[found->second] = i;
        } else {
            new_body[{slots[i].fingerprint, slots[i].size}].push_back(i);
        }
    }
    for (std::size_t i = 0; i < seed.slots.size(); ++i) {
        if (used[i] == no_slot) old_body[{seed.slots[i].fingerprint, seed.slots[i].size}].push_back(i);
    }
    for (const auto& [body, old] : old_body) {
        const auto found = new_body.find(body);
        if (old.size() == 1 && found != new_body.end() && found->second.size() == 1) {
            const auto node = found->second.front();
            match[node] = old.front();
            used[old.front()] = node;
        }
    }
    if (!advance_range(range, seed, nodes, used, origin, limit, cache, peak_samples, temporal,
                       placer ? &*placer : nullptr, options.range_conflicts)) return false;
    const auto shift = range.base - seed.base;

    // Never consume a surviving neighbour's anchor. Shrinkage and removed
    // slots leave holes in their original clusters.
    auto next_cluster = no_slot;
    std::uint64_t slot_end = 0;
    for (auto i = seed.slots.size(); i-- > 0;) {
        const auto node = used[i];
        if (node == no_slot) continue;
        const auto& old = seed.slots[i];
        auto& slot = slots[node];
        slot.from = old.from;
        if (next_cluster != old.cluster) {
            next_cluster = old.cluster;
            slot_end = range.ends[old.cluster];
        }
        const auto at = old.offset + shift;
        if (slot.size <= slot_end - at && (origin + at) % nodes[node].section->alignment == 0) {
            slot.offset = at;
            slot.cluster = old.cluster;
        }
        slot_end = at;
    }

    auto& profile_destination = update.profile_destination;
    profile_destination.resize(slots.size(), no_slot);
    if (profile_changed) {
        auto memberships = slots;
        for (std::size_t i = 0; i < slots.size(); ++i) {
            if (match[i] != no_slot) memberships[i].cluster = seed.slots[match[i]].cluster;
        }
        const auto weights = cluster_weights(memberships, recorded);
        ClusterSpace space(origin, range, slots);
        for (std::size_t i = 0; i < slots.size(); ++i) {
            auto& slot = slots[i];
            if (slot.cluster == no_slot || match[i] == no_slot) continue;
            const auto& old = seed.slots[match[i]];
            const auto home = call_share(weights[i], slot.cluster);
            // Require a new majority and a loss of at least 20 percentage
            // points at home. Small changes keep the existing slot.
            if (home + 2000 > old.home_share) continue;
            for (const auto& [candidate, weight] : weights[i]) {
                if (candidate == slot.cluster || weight == 0 || call_share(weights[i], candidate) < 6000) continue;
                const auto& section = *nodes[i].section;
                const auto at = placer ? space.first_fit(candidate, section) : space.allocate(candidate, section);
                if (at) {
                    profile_destination[i] = candidate;
                    if (placer) slot.cluster = no_slot;
                    else {
                        slot.offset = *at;
                        slot.cluster = candidate;
                    }
                }
                break;
            }
        }
    }
    const auto outside = placer;
    auto& shifted_for_growth = update.shifted_for_growth;
    shifted_for_growth.resize(slots.size());
    if (placer) {
        for (std::size_t i = 0; i < slots.size(); ++i)
            if (slots[i].cluster != no_slot) placer->record(i, origin + slots[i].offset);
    }

    // Use the current homes of each unplaced section's callers and callees,
    // including sections placed earlier in this pass.
    std::vector<std::vector<std::pair<std::size_t, double>>> neighbors(slots.size());
    for (const auto& edge : edges) {
        if (slots[edge.from].cluster == no_slot) neighbors[edge.from].emplace_back(edge.to, edge.weight);
        if (slots[edge.to].cluster == no_slot) neighbors[edge.to].emplace_back(edge.from, edge.weight);
    }
    ClusterSpace space(origin, range, slots);
    std::vector<std::size_t> pending;
    for (std::size_t i = 0; i < slots.size(); ++i)
        if (slots[i].cluster == no_slot) pending.push_back(i);
    if (placer && temporal) {
        const auto pressure = [&](std::size_t i) {
            const auto found = temporal->pressure.find(nodes[i].section);
            return found == temporal->pressure.end() ? 0.0 : found->second;
        };
        std::ranges::stable_sort(pending, std::greater{}, pressure);
    }
    const auto period = cache ? cache->size / cache->ways : 1;
    const auto capacity = range.ends.back() - range.base;
    std::vector<std::uint8_t> movers;
    if (temporal && cache && cache->ways == 1) movers.resize(slots.size());
    double pending_heat = 0;
    for (const auto i : pending) {
        pending_heat += nodes[i].samples;
        if (!movers.empty()) movers[i] = 1;
    }
    const auto default_padding = peak_samples > 0
        ? static_cast<std::uint64_t>(std::min(static_cast<double>(std::min(capacity, period)),
                                              pending_heat / peak_samples * static_cast<double>(period)))
        : 0;
    auto padding = options.padding ? *options.padding : default_padding;
    const auto displaced_slots = [&](std::uint64_t end) {
        std::size_t slots_at_risk = 0, anchors_at_risk = 0;
        for (const auto* next : later) {
            const auto start = next->anchor ? std::max(next->anchor->address, origin) - origin : next->base;
            if (end > start) {
                slots_at_risk += next->slots.size();
                anchors_at_risk += next->anchor.has_value();
            }
            const auto base = std::min(std::max(end, start), limit);
            end = base + std::min(next->ends.back() - next->base, limit - base);
        }
        return std::pair{slots_at_risk, anchors_at_risk};
    };
    for (const auto i : pending) {
        auto& slot = slots[i];
        const auto allocate = [&](std::size_t candidate) {
            const auto at = space.allocate(candidate, *nodes[i].section);
            if (!at) return false;
            slot.offset = *at;
            slot.cluster = candidate;
            return true;
        };
        const auto home = match[i] == no_slot ? no_slot : seed.slots[match[i]].cluster;
        if (!placer && home != no_slot && allocate(home)) continue;
        std::vector<double> weights(range.ends.size());
        for (const auto& [neighbor, weight] : neighbors[i]) {
            const auto cluster = slots[neighbor].cluster;
            if (cluster != no_slot) weights[cluster] += weight;
        }
        std::vector<std::size_t> candidates(range.ends.size());
        std::iota(candidates.begin(), candidates.end(), 0);
        const auto preferred = profile_destination[i] == no_slot ? home : profile_destination[i];
        std::ranges::stable_sort(candidates, std::greater{}, [&](std::size_t candidate) {
            return std::pair{candidate == preferred, weights[candidate]};
        });
        if (placer) {
            const auto& section = *nodes[i].section;
            const auto reserve = nodes[i].samples > 0 ? slack : 0;
            const auto step = std::max(section.alignment, cache->line);
            const auto end = range.ends.back();
            const auto anchor = home == no_slot ? 0 : seed.slots[match[i]].offset + shift;
            const bool can_retain = home != no_slot && profile_destination[i] == no_slot &&
                anchor >= (home == 0 ? range.base : range.ends[home - 1]) &&
                (origin + anchor) % section.alignment == 0;
            const auto displaced = displaced_slots(end);
            // Two relocated bodies can both have drifted within their
            // profile pieces. For the hottest arrivals, give their mutual
            // reuse extra weight before committing to a direct-mapped set.
            const auto hot = peak_samples / 4;
            std::span<const std::uint8_t> competing;
            if (nodes[i].samples >= hot) competing = movers;
            const auto space_price = [&](std::uint64_t tail) {
                return growth_price(byte_price, cache->line, tail - end, displaced_slots(tail).first - displaced.first);
            };
            double least = std::numeric_limits<double>::infinity();
            const auto search = [&](std::size_t cluster, std::uint64_t lo, std::uint64_t hi, bool append) {
                const auto pad = alignment_padding(origin + lo, section.alignment);
                if (pad > hi - lo || slot.size > hi - lo - pad) return;
                auto first = lo + pad;
                // Keep first fit for an unmeasured mover, but compare the
                // two ends when they offer disjoint placements. A body of
                // two lines covers a full line even at an unaligned start.
                if (!append && !movers.empty() && home != no_slot && nodes[i].samples == 0 &&
                    slot.size / cache->line >= 2) {
                    const auto last = hi - slot.size - (hi - slot.size - first) % section.alignment;
                    if (last - first >= slot.size) {
                        const auto front = placer->exposed_heat(origin + first, slot.size, hot);
                        if (placer->exposed_heat(origin + last, slot.size, hot) < front) first = last;
                    }
                }
                const auto consider = [&](std::uint64_t at) {
                    auto price = placer->cost(i, origin + at, competing);
                    if (append) price += space_price(at + slot.size + reserve);
                    if (price < least) {
                        least = price;
                        slot.offset = at;
                        slot.cluster = cluster;
                    }
                };
                for (auto at = first;; at += step) {
                    consider(at);
                    if (least == 0 || step > hi - at - slot.size || step >= period - (at - first)) break;
                }
                // A line shared with the next section can change the price
                // at the far end of a gap even when its sets were tried.
                if (least > 0 && !append) {
                    const auto last = hi - slot.size - (hi - slot.size - first) % step;
                    if (last - first >= period) consider(last);
                }
            };
            for (const auto candidate : candidates) {
                for (const auto& [lo, hi] : space.gaps(candidate)) {
                    search(candidate, lo, hi, false);
                    if (least == 0) break;
                }
                if (least == 0) break;
            }
            // Keep a grown section's anchor if its cluster can absorb it by
            // shifting later members by whole ways, including their alignment.
            std::vector<std::pair<std::size_t, std::uint64_t>> shifts;
            if (can_retain) {
                const auto cap = range.ends[home];
                if (slot.size <= cap - anchor)
                    shifts = grow_cluster(i, home, anchor, cap, period, nodes, slots);
            }
            // Start an append in trailing free space if the body can straddle the range end.
            auto append_from = end;
            const auto& trailing = space.gaps(range.ends.size() - 1);
            if (!trailing.empty() && trailing.rbegin()->second == end) {
                append_from = std::max(trailing.rbegin()->first, end - std::min(end, slot.size - 1));
            }
            auto compact = end;
            const auto align = alignment_padding(origin + append_from, section.alignment);
            if (align <= limit - append_from && slot.size <= limit - append_from - align &&
                reserve <= limit - append_from - align - slot.size) {
                const auto first_tail = append_from + align + slot.size + reserve;
                if (slot.cluster == no_slot && shifts.empty()) compact = first_tail;
                const auto required = first_tail - compact;
                if (least > 0 && required <= padding) {
                    const auto extra = std::min(padding - required, limit - first_tail);
                    const auto high = first_tail + extra - reserve;
                    if (append_from < end) {
                        const auto last = std::min(high - slot.size, end - 1);
                        search(range.ends.size(), append_from, last + slot.size, true);
                    }
                    // Try the alignment phase at the end even when trailing slack has a different phase.
                    search(range.ends.size(), end, high, true);
                }
            }
            const auto appended = slot.cluster == range.ends.size();
            auto tail = appended ? slot.offset + slot.size + reserve : end;
            // If the append puts another absolute start at risk, also consider
            // making room at the old offset through consecutive slots.
            std::optional<PackedGrowth> packed;
            if (can_retain && appended && displaced_slots(tail).second > displaced.second) {
                packed = pack_growth(i, home, anchor, origin, limit, range, nodes, slots);
                if (packed && packed->ends.back() - end > padding) packed.reset();
            }
            if (!shifts.empty() || packed) {
                auto alternative = *placer;
                if (slot.cluster != no_slot) alternative.record(i, origin + slot.offset);
                auto best = slot.cluster == no_slot ? std::numeric_limits<double>::infinity() :
                    alternative.score() + space_price(tail);
                std::optional<Placer> growth;
                bool use_packed = false;
                const auto trial_growth = [&](const auto& moved, std::uint64_t growth_end, bool is_packed) {
                    auto trial_slots = slots;
                    for (const auto& [j, at] : moved) trial_slots[j].offset = at;
                    trial_slots[i].offset = anchor;
                    trial_slots[i].cluster = home;
                    auto trial = *outside;
                    for (std::size_t j = 0; j < slots.size(); ++j) {
                        if (trial_slots[j].cluster != no_slot) trial.record(j, origin + trial_slots[j].offset);
                    }
                    auto price = trial.score();
                    if (is_packed) {
                        const auto displaced_here = std::ranges::count_if(moved, [&](const auto& placement) {
                            const auto j = placement.first;
                            return match[j] != no_slot && slots[j].offset == seed.slots[match[j]].offset + shift;
                        });
                        price += space_price(growth_end) +
                            byte_price * static_cast<double>(cache->line) * static_cast<double>(displaced_here);
                    }
                    if (price < best || (price == best && !growth)) {
                        best = price;
                        growth.emplace(std::move(trial));
                        use_packed = is_packed;
                    }
                };
                if (!shifts.empty()) trial_growth(shifts, end, false);
                if (packed) trial_growth(packed->shifts, packed->ends.back(), true);
                if (growth) {
                    for (const auto& [j, at] : use_packed ? packed->shifts : shifts) {
                        slots[j].offset = at;
                        shifted_for_growth[j] = true;
                    }
                    slot.offset = anchor;
                    slot.cluster = home;
                    if (use_packed) {
                        padding -= packed->ends.back() - end;
                        range.ends = std::move(packed->ends);
                    }
                    space = ClusterSpace(origin, range, slots);
                    placer.emplace(std::move(*growth));
                    continue;
                }
            }
            if (slot.cluster == no_slot) return false;
            if (appended) {
                // If even a compact append displaces a later anchor, avoid
                // spending the full shift on a phase predicted from a smaller
                // body. Reclaim half the growth in whole alignment steps,
                // leaving mandatory extension and trailing slack intact.
                if (!movers.empty() && home != no_slot && slot.size > seed.slots[match[i]].size &&
                    compact > end && temporal->projected_growth.contains(&section) &&
                    displaced_slots(compact).second > displaced.second) {
                    const auto growth = std::min(slot.size - seed.slots[match[i]].size,
                                                 temporal->projected_growth.at(&section));
                    const auto reclaim = std::min(growth / 2, tail - compact) / step * step;
                    slot.offset -= reclaim;
                    tail -= reclaim;
                }
                if (options.range_conflicts && home != no_slot && slot.size > seed.slots[match[i]].size &&
                    displaced_slots(tail).first != 0) {
                    const auto& next = *later.front();
                    const auto start = next.anchor ? std::max(next.anchor->address, origin) - origin : next.base;
                    update.appends.push_back({i, end, std::min(start, limit)});
                }
                padding -= tail - compact;
                if (slot.offset < end) {
                    slot.cluster = range.ends.size() - 1;
                    range.ends.back() = tail;
                    space.extend_last(end, tail);
                } else {
                    range.ends.push_back(tail);
                    space.append(end, tail);
                }
            }
            space.occupy(slot);
            placer->record(i, origin + slot.offset);
            continue;
        }
        for (const auto candidate : candidates) {
            if (candidate != home && allocate(candidate)) break;
        }
        if (slot.cluster != no_slot) continue;
        const auto end = range.ends.back();
        const auto pad = alignment_padding(origin + end, nodes[i].section->alignment);
        if (pad > limit - end || slot.size > limit - end - pad) return false;
        slot.offset = end + pad;
        slot.cluster = range.ends.size();
        const auto tail = slot.offset + slot.size;
        const auto reserve = nodes[i].samples > 0 ? slack : 0;
        if (reserve > limit - tail) return false;
        range.ends.push_back(tail + reserve);
        space.append(end, range.ends.back());
        space.occupy(slot);
    }

    return true;
}

// Resolve trial offsets for both the change report and the final seed.
void rebase_slots(OrderedRange& result) {
    auto& range = result.range;
    if (!result.item->order_anchor || range.ends.empty()) return;
    const auto base = result.item->order_offset;
    for (auto& end : range.ends) end = base + (end - range.base);
    for (auto& slot : range.slots)
        if (slot.cluster != no_slot) slot.offset = base + (slot.offset - range.base);
    range.base = base;
}

void report_slots(std::ostream& report, const OrderedRange& result) {
    const auto& range = result.range;
    const auto& slots = range.slots;
    const auto& update = result.update;
    const auto& seed = *update.seed;
    const auto& match = update.match;
    const auto shift = range.base - seed.base;
    for (std::size_t i = 0; i < seed.slots.size(); ++i) {
        if (update.used[i] == no_slot) report_change(report, "removed", "removed", &seed.slots[i], nullptr);
    }
    for (std::size_t i = 0; i < slots.size(); ++i) {
        const auto& slot = slots[i];
        if (slot.cluster == no_slot) continue;
        if (match[i] == no_slot) {
            report_change(report, "added", "new", nullptr, &slot);
            continue;
        }
        const auto& old = seed.slots[match[i]];
        if (slot.selector != old.selector) {
            // A seed's literal selector for the same section is a spelling change.
            if (old.selector == slot.link_selector) report_change(report, "respelled", "source", &old, &slot);
            else report_change(report, "renamed", "renamed", &old, &slot);
        }
        if (slot.size != old.size) report_change(report, "resized", "size", &old, &slot);
        const auto old_offset = seed.anchor ? old.offset - seed.base : old.offset;
        const auto new_offset = seed.anchor ? slot.offset - range.base : slot.offset;
        if (new_offset != old_offset) {
            const auto reason = slot.offset == old.offset + shift ? "prefix" :
                                update.profile_destination[i] != no_slot ? "profile" :
                                update.shifted_for_growth[i] ? "cluster-growth" :
                                "size-or-alignment";
            report_change(report, "moved", reason, &old, &slot);
        }
    }
}

// An input may spill across adjacent descriptions in the same output
// section. Never cross a script command or change its KEEP semantics.
bool spill_path(const Placement::Item* first, const Placement::Item* last) {
    const auto* pattern = std::get_if<script::InputPattern>(first->item);
    for (auto* it = first + 1; it <= last; ++it) {
        const auto* next = it->item ? std::get_if<script::InputPattern>(it->item) : nullptr;
        if (!next || next->keep != pattern->keep) return false;
    }
    return true;
}

void install(OrderedRange& r) {
    auto& item = *r.item;
    const auto& range = r.range;
    const auto base = item.order_anchor ? range.base : 0;
    r.order.clear();
    for (std::size_t i = 0; i < range.slots.size(); ++i)
        if (range.slots[i].cluster != no_slot) r.order.push_back(i);
    std::ranges::sort(r.order, {}, [&](auto i) { return range.slots[i].offset; });
    item.order_slots.clear();
    std::vector<InputSection*> sections;
    for (auto i : r.order) {
        auto* section = r.nodes[i].section;
        sections.push_back(section);
        item.order_slots.emplace(section, range.slots[i].offset - base);
    }
    for (auto* section : item.sections)
        if (!code(*section)) sections.push_back(section);
    item.sections = std::move(sections);
    item.order_end = range.ends.back() - base;
}

// Reopen the local append after the seed update. The other sections now
// have real slots, including any bodies that occupied the vacated home.
void alternatives(OrderedRange& source, OrderedRange& last, OrderUpdate::Append append,
                  const CacheGeometry& cache, std::uint64_t limit, const std::function<void()>& trial) {
    const auto [i, end, next_start] = append;
    const auto& prior = *source.update.seed;
    const auto& old = prior.slots[source.update.match[i]];
    auto& range = source.range;
    const auto origin = source.placement->output->address;
    const auto alignment = source.nodes[i].section->alignment;
    const auto period = cache.size / cache.ways;
    const auto step = std::max(alignment, cache.line);
    const auto saved = range.slots[i];
    range.slots[i].cluster = no_slot;
    // Reclaim only the extension the append still owns.
    if (saved.cluster + 1 == range.ends.size()) {
        auto tail = end;
        for (const auto& other : range.slots)
            if (other.cluster == saved.cluster) tail = std::max(tail, other.offset + other.size);
        if (range.ends.size() > 1 && tail == range.ends[range.ends.size() - 2]) range.ends.pop_back();
        else range.ends.back() = tail;
    }
    const auto bounds = range.ends;
    ClusterSpace space(origin, range, range.slots);
    // A compact placement can straddle the old end and consume part of
    // the next range's prefix without moving any of its slots.
    if (next_start > bounds.back()) space.extend_last(bounds.back(), next_start);
    for (std::size_t c = 0; c < bounds.size(); ++c) {
        for (const auto& [lo, hi] : space.gaps(c)) {
            const auto pad = alignment_padding(origin + lo, alignment);
            if (pad > hi - lo || saved.size > hi - lo - pad) continue;
            const auto first = lo + pad;
            const auto final = hi - saved.size;
            const auto place = [&](std::uint64_t at) {
                range.slots[i].cluster = c;
                range.slots[i].offset = at;
                range.ends.back() = std::max(bounds.back(), at + saved.size);
                trial();
                range.ends.back() = bounds.back();
            };
            for (auto at = first;; at += step) {
                place(at);
                if (step > final - at || step >= period - (at - first)) break;
            }
            const auto back = final - (final - first) % alignment;
            if (back != range.slots[i].offset) place(back);
        }
    }
    range.slots[i].cluster = no_slot;
    const auto anchor = range.base + (old.offset - prior.base);
    if (anchor >= (old.cluster ? bounds[old.cluster - 1] : range.base) &&
        (origin + anchor) % alignment == 0) {
        const auto repair = [&](const auto& moves) {
            range.slots[i].cluster = old.cluster;
            range.slots[i].offset = anchor;
            for (const auto& [j, at] : moves) {
                range.slots[j].offset = at;
                source.update.shifted_for_growth[j] = true;
            }
            trial();
        };
        const auto slots = range.slots;
        const auto shifted = source.update.shifted_for_growth;
        if (anchor <= bounds[old.cluster] && saved.size <= bounds[old.cluster] - anchor) {
            const auto moves = grow_cluster(i, old.cluster, anchor, bounds[old.cluster], period,
                                            source.nodes, range.slots);
            if (!moves.empty()) repair(moves);
        }
        range.slots = slots;
        source.update.shifted_for_growth = shifted;
        auto packed = pack_growth(i, old.cluster, anchor, origin, limit, range, source.nodes, slots);
        if (packed && packed->ends.back() <= std::max(bounds.back(), next_start)) {
            range.ends = std::move(packed->ends);
            repair(packed->shifts);
        }
        range.slots = slots;
        range.ends = bounds;
        source.update.shifted_for_growth = shifted;
    }

    if (!spill_path(source.item, last.item)) return;
    auto& dest = last.range;
    const auto tail = dest.ends.back();
    const auto pad = alignment_padding(origin + tail, alignment);
    if (pad > limit - tail || saved.size > limit - tail - pad) return;
    auto moved = saved;
    moved.offset = tail + pad;
    moved.cluster = dest.ends.size();
    if (moved.from == no_slot) moved.from = source.key.second;
    dest.ends.push_back(moved.offset + moved.size);
    dest.slots.push_back(std::move(moved));
    last.nodes.push_back(source.nodes[i]);
    last.affinity.emplace_back();
    last.update.match.push_back(no_slot);
    source.update.used[source.update.match[i]] = no_slot;
    trial();
}

bool write_order_file(const std::filesystem::path& path, const std::string& contents, Diagnostics& diagnostics) {
    std::ofstream out(path, std::ios::binary);
    out << contents;
    out.close();
    if (!out) {
        diagnostics.command_error("cannot write '" + path.string() + "'");
        return false;
    }
    return true;
}

// Preserve a checked-in seed when a write fails, including in-place updates.
bool replace_order_file(const std::filesystem::path& path, const std::string& contents, Diagnostics& diagnostics) {
    std::error_code error;
    std::random_device random;
    auto temp = path;
    temp += ".tmp-" + std::to_string(random()) + "-" + std::to_string(random());
    if (!std::filesystem::create_directory(temp, error)) {
        diagnostics.command_error("cannot stage section order file '" + path.string() + "'");
        return false;
    }
    const auto staged = temp / "output";
    const bool written = write_order_file(staged, contents, diagnostics);
    if (written) std::filesystem::rename(staged, path, error);
    if (error) diagnostics.command_error("cannot replace '" + path.string() + "': " + error.message());
    std::error_code cleanup;
    std::filesystem::remove(staged, cleanup);
    std::filesystem::remove(temp, cleanup);
    return written && !error;
}

bool finish_section_order(const Link& link, std::vector<OrderedRange>& ranges,
                          const std::optional<CacheGeometry>& cache, const TemporalGraph* temporal,
                          const std::unordered_map<const InputSection*, Counts>& counts, const Options& options,
                          bool images, Diagnostics& diagnostics, std::string fragment,
                          std::string report, std::string_view removed) {
    std::vector<const InputSection*> hot;
    if (cache) {
        for (const auto& [section, entry] : counts) {
            if (entry.samples > 0 && code(*section)) hot.push_back(section);
        }
        std::ranges::sort(hot, {}, [&](const auto* section) { return link.address(*section); });
    }
    std::uint64_t bytes = 0, padding = 0;
    const auto write_selector = [&](std::string_view selector, bool keep) {
        if (keep) fragment += "KEEP(";
        fragment += selector;
        fragment += keep ? ")\n" : "\n";
    };
    for (auto& result : ranges) {
        const auto* output = result.placement->output;
        auto& range = result.range;
        fragment += result.prefix;
        if (!result.key.first.empty()) {
            rebase_slots(result);
            // Relative seeds include any new prefix in their first gap.
            range.base = range.anchor && result.item->order_anchor ? result.item->order_offset : result.item->offset;
            if (range.anchor) range.anchor->address = output->address + range.base;
            if (range.ends.empty()) {
                initial_slots(range, range.slots, result.nodes, result.order, result.groups, std::nullopt, 0);
                // Keep any trailing alignment or linker-generated thunks
                // inside the captured range too.
                for (const auto* section : result.item->sections) {
                    if (!section->included() || (section->merged && section->merged != section)) continue;
                    range.ends.back() = std::max(range.ends.back(), section->offset + section->size);
                }
            }
            const auto weights = cluster_weights(range.slots, result.recorded);
            std::uint64_t used = 0;
            for (std::size_t i = 0; i < range.slots.size(); ++i) {
                auto& slot = range.slots[i];
                if (slot.cluster == no_slot) continue;
                slot.home_share = call_share(weights[i], slot.cluster);
                used += slot.size;
            }
            const auto end = range.ends.back();
            if (end < range.base || used > end - range.base) {
                diagnostics.command_error("stable section order exceeds the address space in '" + result.key.first + "'");
                return false;
            }
            const auto prefix = range.anchor ? range.base - result.item->offset : 0;
            const auto gaps = end - range.base - used + prefix;
            bytes += used;
            padding += gaps;
            std::ostringstream metadata;
            metadata << "/* cross-order-range " << std::quoted(result.key.first) << ' ' << result.key.second
                     << ' ' << range.base;
            for (const auto boundary : range.ends) metadata << ' ' << boundary;
            metadata << " */\n";
            if (range.anchor) {
                metadata << "/* cross-order-start " << range.anchor->address << ' ' << range.anchor->alignment
                         << " */\n";
            }
            for (const auto i : result.order) {
                const auto& slot = range.slots[i];
                metadata << "/* cross-order-slot " << slot.offset << ' ' << slot.size << ' ' << slot.cluster << ' '
                         << slot.fingerprint << ' ' << slot.home_share << ' ' << std::quoted(slot.selector) << " */\n";
                if (slot.from != no_slot) metadata << "/* cross-order-from " << slot.from << " */\n";
            }
            fragment += std::move(metadata).str();
            std::ostringstream capacity;
            capacity << "# range\t" << std::quoted(result.key.first) << '\t' << result.key.second << '\n';
            if (range.anchor) {
                capacity << "# start\t";
                if (result.previous_start) capacity << *result.previous_start;
                else capacity << '-';
                capacity << '\t' << range.anchor->address << '\t'
                         << (result.previous_start ? range.anchor->address - *result.previous_start : 0)
                         << '\t' << prefix << '\n';
            }
            capacity << result.changes << "# capacity\t" << range.ends.size() << '\t' << used << '\t' << gaps << '\n';
            report += std::move(capacity).str();
        }
        if (cache) {
            std::unordered_map<const InputSection*, std::size_t> index;
            for (std::size_t i = 0; i < result.nodes.size(); ++i) index.emplace(result.nodes[i].section, i);
            Placer scorer(result.nodes, result.affinity, *cache, 0, temporal);
            for (const auto* section : hot) {
                if (section->output != output) continue;
                const auto at = link.address(*section);
                if (const auto found = index.find(section); found != index.end()) scorer.record(found->second, at);
                else scorer.occupy(at, *section, counts.at(section).samples);
            }
            const auto score = scorer.score();
            if (result.print) {
                char value[64];
                const auto formatted = std::to_chars(value, value + sizeof(value), score);
                fragment += "/* cache interference score = ";
                fragment.append(value, formatted.ptr);
                fragment += " */\n";
            }
        }
        const auto write_offset = [&](std::uint64_t offset) {
            fragment += ". = ";
            if (range.anchor) {
                if (!images) fragment += "ABSOLUTE(";
                fragment += std::to_string(output->address + offset);
                if (!images) fragment += ')';
            } else {
                if (images) fragment += output->name + ".v + ";
                fragment += std::to_string(offset);
            }
            fragment += ";\n";
        };
        if (!range.ends.empty()) {
            if (range.anchor) write_offset(range.base);
            for (const auto i : result.order) {
                const auto& slot = range.slots[i];
                write_offset(slot.offset);
                write_selector(slot.selector, result.keep);
            }
            write_offset(range.ends.back());
        } else {
            for (const auto& selector : result.selectors) write_selector(selector, result.keep);
        }
    }
    if (!options.section_order) return true;
    if (!options.stable_order) return write_order_file(*options.section_order, fragment, diagnostics);
    report += removed;
    report += "# total\t" + std::to_string(bytes) + '\t' + std::to_string(padding) + '\n';
    fragment += "/* section order padding bytes = " + std::to_string(padding) + " */\n";
    return (!options.stable_order.report || replace_order_file(*options.stable_order.report, report, diagnostics)) &&
           replace_order_file(*options.section_order, fragment, diagnostics);
}

} // namespace

bool Link::order_sections(std::function<bool()>& finish) {
    const auto& stable = options_.stable_order;
    const auto slack = stable.slack.value_or(0);
    const auto reserve = stable.reserve.value_or(64);
    OrderSeed seed;
    if (stable) {
        const auto same = [](const auto& a, const auto& b) {
            std::error_code first, second;
            const auto left = std::filesystem::weakly_canonical(a, first);
            const auto right = std::filesystem::weakly_canonical(b, second);
            return !first && !second && left == right;
        };
        if (same(*options_.section_order, options_.output)) {
            diagnostics_.command_error("--print-section-order needs a separate output file in stable mode");
            return false;
        }
        if (stable.report && (same(*stable.report, *options_.section_order) ||
                              same(*stable.report, options_.output) ||
                              (stable.seed && same(*stable.report, *stable.seed)))) {
            diagnostics_.command_error("--section-order-report needs a separate output file");
            return false;
        }
    }
    if (stable.seed && !seed.read(*stable.seed)) {
        diagnostics_.command_error("cannot read section order seed '" + stable.seed->string() + "'");
        return false;
    }
    auto profile = options_.sample_profile
        ? sample::read(*options_.sample_profile, diagnostics_, sample::LineMatching::LinkName)
        : sample::Profile{};
    if (!profile) return false;
    std::optional<CacheGeometry> cache;
    if (options_.instruction_cache && !options_.instruction_cache(object_.machine, cache, diagnostics_)) return false;
    // The counts of each code section, those of the functions it defines,
    // and the sections that define each function name.
    std::unordered_map<const InputSection*, Counts> counts;
    std::unordered_map<std::string_view, std::vector<InputSection*>> functions;
    double peak_samples = 0;
    std::set<std::pair<const InputSection*, std::string_view>> counted;
    const bool probed = !profile->probes.empty();
    for (const auto& file : files_) {
        if (probed) {
            for (const auto& section : file->sections) {
                if (!section || !code(*section)) continue;
                // The compiler signs what it matched, also by fingerprints.
                const auto matched = [&](const auto& part) {
                    return part.profile_signature == profile->probe_signature;
                };
                if (section->probe_parts.empty() || !std::ranges::all_of(section->probe_parts, matched))
                    section->block_profile.clear();
                for (const auto& part : section->probe_parts) {
                    if (part.cold) continue;
                    if (!counted.emplace(section.get(), part.function.identity).second) continue;
                    functions[part.function.identity].push_back(section.get());
                    const auto* record = profile->find_probe(part.function);
                    if (!record && matched(part)) record = profile->stale_probe(part.function);
                    if (!record) {
                        if (profile->probes.contains(part.function.identity)) {
                            diagnostics_.command_note("stale sample probe record for " + part.function.identity +
                                " in " + file->name() + " (expected checksum " +
                                std::to_string(part.function.checksum) + ")");
                        }
                        continue;
                    }
                    auto& entry = counts[section.get()];
                    entry.samples += static_cast<double>(record->total);
                    entry.calls += static_cast<double>(record->head);
                    add_targets(*record, entry.targets);
                }
            }
            continue;
        }
        for (const auto& symbol : file->symbols) {
            if (symbol.type != elf::stt_func || symbol.shndx == 0 || symbol.shndx >= file->sections.size()) continue;
            auto* section = file->sections[symbol.shndx].get();
            if (!section || !code(*section) || (symbol.global && symbol.global->section != section)) continue;
            if (!counted.emplace(section, symbol.name).second) continue;
            functions[symbol.name].push_back(section);
            const auto* record = profile->find(symbol.name);
            if (!symbol.source_name.empty() && symbol.source_name != symbol.name) {
                auto& named = functions[symbol.source_name];
                if (std::ranges::find(named, section) == named.end()) named.push_back(section);
                if (!record) record = profile->find(symbol.source_name);
            }
            if (!record) continue;
            auto& entry = counts[section];
            entry.samples += static_cast<double>(record->total);
            entry.calls += static_cast<double>(record->head);
            add_targets(*record, entry.targets);
        }
    }
    std::optional<sample::TemporalProfile> graph;
    if (options_.temporal_profile) {
        graph = sample::read_temporal(*options_.temporal_profile, diagnostics_);
        if (!graph) return false;
    }
    const auto current_profile = stable ? profile_fingerprint(*profile, graph ? &*graph : nullptr) : 0;
    std::optional<TemporalGraph> temporal;
    if (graph) {
        temporal.emplace(*graph, files_);
        for (const auto& [section, visits] : temporal->visits) {
            auto& entry = counts[section];
            if (entry.samples == 0) entry.samples = visits;
        }
        if (temporal->visits.empty()) temporal.reset();
    }
    double peak_line_samples = 0;
    for (const auto& [section, entry] : counts) {
        if (entry.samples < peak_samples) continue;
        const auto line_samples = cache && section->size > 0
            ? entry.samples / static_cast<double>(1 + (section->size - 1) / cache->line) : 0.0;
        if (entry.samples > peak_samples) peak_line_samples = line_samples;
        else peak_line_samples = std::max(peak_line_samples, line_samples);
        peak_samples = entry.samples;
    }
    const auto byte_price = cache ? peak_line_samples / static_cast<double>(cache->size / cache->ways) : 0.0;
    // A callee: the caller's own definition of the name, else its only
    // definition.
    const auto callee = [&](std::string_view name, const InputFile& file) -> InputSection* {
        const auto found = functions.find(name);
        if (found == functions.end()) return nullptr;
        for (auto* section : found->second) {
            if (section->file == &file) return section;
        }
        return found->second.size() == 1 ? found->second.front() : nullptr;
    };
    struct CallGraph {
        std::vector<Edge> edges;
        std::size_t recorded;
        std::vector<double> inflow;
    };
    const auto call_graph = [&](std::vector<Node>& nodes, const auto& index, std::span<const std::size_t> hot) {
        // The call graph of the hot sections: the calls that the
        // profile's call targets record, and the static call graph of
        // the relocations, whose callers share each callee's other calls
        // in proportion to their samples.
        const auto hot_node = [&](const InputSection* section, std::size_t from) -> std::optional<std::size_t> {
            const auto found = section ? index.find(section) : index.end();
            if (found == index.end() || found->second == from || nodes[found->second].samples == 0) return {};
            return found->second;
        };
        std::map<std::pair<std::size_t, std::size_t>, double> recorded;
        std::vector<double> inflow(nodes.size());
        for (const auto from : hot) {
            const auto& section = *nodes[from].section;
            for (const auto& [name, count] : counts[&section].targets) {
                if (const auto to = hot_node(callee(name, *section.file), from)) {
                    recorded[{from, *to}] += count;
                    inflow[*to] += count;
                }
            }
        }
        std::vector<Edge> edges;
        for (const auto& [ends, count] : recorded) edges.push_back({ends.first, ends.second, count});
        std::vector<Edge> estimated;
        std::vector<double> callers(nodes.size());
        for (const auto from : hot) {
            std::set<std::size_t> targets;
            const auto& section = *nodes[from].section;
            for (const auto& relocation : section.relocations) {
                const auto to = hot_node(defining_section(*section.file, relocation.symbol.value), from);
                if (!to || recorded.contains({from, *to}) || !targets.insert(*to).second) continue;
                estimated.push_back({from, *to, 0});
                callers[*to] += nodes[from].samples;
            }
        }
        for (auto& edge : estimated) {
            const auto rest = std::max(nodes[edge.to].calls - inflow[edge.to], 0.0);
            edge.weight = rest * nodes[edge.from].samples / callers[edge.to];
            if (edge.weight > 0) edges.push_back(edge);
        }
        for (std::size_t node = 0; node < nodes.size(); ++node) {
            if (nodes[node].calls > 0) nodes[node].explained = std::min(inflow[node] / nodes[node].calls, 1.0);
        }
        return CallGraph{std::move(edges), recorded.size(), std::move(inflow)};
    };
    // With a cache, sets come from addresses: lay out once to find where
    // each description starts and where the code outside it lies.
    const bool addresses = cache || stable;
    if (temporal && cache) {
        for (auto& placement : placements_) {
            for (auto& item : placement->items) {
                const auto* pattern = item.item ? std::get_if<script::InputPattern>(item.item) : nullptr;
                if (!pattern || pattern->sort != script::InputPattern::Sort::None) continue;
                const auto measured = [&](const InputSection* section) {
                    const auto found = counts.find(section);
                    return found != counts.end() && found->second.samples > 0;
                };
                if (std::ranges::count_if(item.sections, measured) < 2) continue;
                // Keep each object's section order when breaking placement ties.
                std::ranges::stable_sort(item.sections, {}, input_file_order);
            }
        }
    }
    if (addresses && !layout(false)) return false;
    auto included = included_sections();
    if (temporal && cache) std::ranges::stable_sort(included, {}, input_file_order);
    std::unordered_map<std::string_view, unsigned> names;
    std::unordered_map<std::string_view, std::vector<const InputSection*>> sources;
    for (const auto* section : included) {
        ++names[section->name];
        for (const auto& source : section->source_names) {
            auto& matches = sources[source];
            if (matches.empty() || matches.back() != section) matches.push_back(section);
        }
    }
    OrderNames order_names;
    const auto identifies_section = [](std::uint8_t type) {
        return type == elf::stt_func || type == elf::stt_gnu_ifunc ||
               type == elf::stt_object || type == elf::stt_tls;
    };
    for (const auto& file : files_) {
        for (const auto& symbol : file->symbols) {
            if (!symbol.named_definition() || !identifies_section(symbol.type) ||
                symbol.shndx >= file->sections.size()) continue;
            const auto* section = file->sections[symbol.shndx].get();
            if (section && section->included()) order_names[section].insert(symbol.source());
        }
    }
    for (const auto& symbol : symbols_)
        if (symbol.common_index && symbol.section && symbol.section->included() &&
            identifies_section(symbol.type)) order_names[symbol.section].insert(symbol.source());
    std::string fragment;
    std::string report;
    std::vector<OrderedRange> ranges;
    if (stable) {
        fragment = std::string(stable_version) + "\n";
        fragment += "/* cross-order-profile " + std::to_string(current_profile) + " */\n";
        report = "# cross section order v1\n";
        report += "# event\treason\told-offset\told-size\told-section\tnew-offset\tnew-size\tnew-section\n";
        if (!seed.legacy.empty()) report += "# imported legacy order; baseline offsets and sizes are unavailable\n";
    }
    const auto file_selector = [](const InputFile& file) {
        return script_name(file.member.empty() ? file.path : file.path + ":" + file.member);
    };
    const auto group_prefix = [&](const InputSection& section) -> std::string {
        if (!script_.images || image_groups_.empty()) return {};
        return (section.image_group.empty() ? "*" : script_name(section.image_group)) + ":";
    };
    const auto link_selector = [&](const InputSection& section) {
        const auto input = names[section.name] > 1 ? file_selector(*section.file) : "*";
        return group_prefix(section) + input + "(" + script_name(section.name) + ")";
    };
    const auto selector = [&](const InputSection& section) {
        const auto found = order_names.find(&section);
        if (found == order_names.end()) return link_selector(section);
        for (const auto source : found->second) {
            if (source.find_first_of("*?[\"\r\n") != std::string_view::npos) continue;
            const auto& matches = sources.at(source);
            const bool unique = matches.size() == 1;
            if (!unique && std::ranges::count_if(matches, [&](const auto* other) {
                    return other->file->path == section.file->path && other->file->member == section.file->member;
                }) != 1) continue;
            const auto file = unique ? "*" : file_selector(*section.file);
            return group_prefix(section) + file + "(source(\"" + std::string(source) + "\"))";
        }
        return link_selector(section);
    };
    const auto legacy_rank = [&](const InputSection& section) {
        auto found = seed.legacy.find(selector(section));
        if (found == seed.legacy.end()) found = seed.legacy.find(link_selector(section));
        return found == seed.legacy.end() ? no_slot : found->second;
    };
    const auto write_section = [&](const InputSection& section, bool keep) {
        if (keep) fragment += "KEEP(";
        fragment += selector(section);
        fragment += keep ? ")\n" : "\n";
    };
    std::map<std::string, std::size_t> ordinals;
    std::size_t legacy_matches = 0;
    bool needs_layout = false;
    // A spill retains its original script description. Recover its seeded
    // home even when this link only consumes the previous order.
    struct Description { const Placement* placement; Placement::Item* item; };
    std::map<std::string, std::vector<Description>> descriptions;
    for (const auto& [key, range] : seed.ranges) {
        for (const auto& slot : range.slots) {
            if (slot.from == no_slot || slot.from >= key.second) continue;
            auto& items = descriptions[key.first];
            if (items.empty()) {
                for (const auto& placement : placements_) {
                    if (!placement->output || placement->output->name != key.first) continue;
                    for (auto& item : placement->items)
                        if (item.item && std::holds_alternative<script::InputPattern>(*item.item))
                            items.push_back({placement.get(), &item});
                }
            }
            if (key.second >= items.size()) continue;
            if (items[slot.from].placement != items[key.second].placement) continue;
            auto* from = items[slot.from].item;
            auto* to = items[key.second].item;
            if (!spill_path(from, to)) continue;
            auto found = std::ranges::find_if(from->sections, [&](const auto* section) {
                return code(*section) && (selector(*section) == slot.selector ||
                                          link_selector(*section) == slot.selector);
            });
            if (found == from->sections.end()) continue;
            to->sections.push_back(*found);
            from->sections.erase(found);
            needs_layout = true;
        }
    }
    for (auto& placement : placements_) {
        // One INCLUDE can replace adjacent descriptions. Preserve the tail
        // of an earlier description before naming sections from a later one.
        std::vector<std::pair<const InputSection*, bool>> pending;
        bool writing_run = false;
        for (auto& item : placement->items) {
            const auto* pattern = item.item ? std::get_if<script::InputPattern>(item.item) : nullptr;
            if (item.item && !pattern) {
                pending.clear();
                writing_run = false;
                continue;
            }
            const bool stable_range = stable && pattern && placement->output;
            RangeKey key;
            const StableRange* prior = nullptr;
            if (stable_range) {
                key.first = placement->output->name;
                key.second = ordinals[key.first]++;
                if (const auto found = seed.ranges.find(key); found != seed.ranges.end()) prior = &found->second;
            }
            const bool keep = pattern && pattern->keep;
            const auto defer = [&](std::span<InputSection* const> tail) {
                for (const auto* section : tail) {
                    if (section->included()) pending.emplace_back(section, keep);
                }
            };
            std::vector<Node> nodes;
            std::unordered_map<const InputSection*, std::size_t> index;
            std::vector<std::size_t> hot;
            std::vector<std::size_t> cold;
            for (auto* section : item.sections) {
                if (!code(*section)) continue;
                const auto found = counts.find(section);
                const auto samples = found == counts.end() ? 0.0 : found->second.samples;
                const auto calls = found == counts.end() ? 0.0 : found->second.calls;
                nodes.push_back({section, samples, calls, 0});
            }
            if (cache) {
                std::vector<std::pair<std::string, Node>> named;
                for (const auto& node : nodes) named.emplace_back(selector(*node.section), node);
                std::ranges::stable_sort(named, {}, &decltype(named)::value_type::first);
                nodes.clear();
                for (const auto& [_, node] : named) nodes.push_back(node);
            }
            for (std::size_t i = 0; i < nodes.size(); ++i) {
                const auto& node = nodes[i];
                index.emplace(node.section, i);
                if (node.samples > 0) hot.push_back(i);
            }
            const auto in_legacy = [&](const Node& node) { return legacy_rank(*node.section) != no_slot; };
            const bool legacy = !seed.legacy.empty() && std::ranges::any_of(nodes, in_legacy);
            if (!prior && hot.size() < 2 && !legacy) {
                if (writing_run) defer(item.sections);
                continue;
            }
            if (stable_range && ((placement->statement && placement->statement->subalign) ||
                           std::ranges::any_of(item.sections, [](const InputSection* section) {
                               return section->included() && section->size != 0 && !code(*section);
                           }))) {
                diagnostics_.command_error("stable section order needs code-only descriptions without SUBALIGN in '" +
                                           key.first + "'");
                return false;
            }
            if (needs_layout && !layout(false)) return false;
            needs_layout = false;
            auto [edges, recorded, inflow] = call_graph(nodes, index, hot);
            // Placement ties use the input description's order. The cache
            // model above uses selector order for reproducible call weights.
            hot.clear();
            for (const auto* section : item.sections) {
                const auto found = index.find(section);
                if (found == index.end()) continue;
                if (nodes[found->second].samples > 0) hot.push_back(found->second);
                else if (!probed || counts.contains(section)) cold.push_back(found->second);
            }
            auto clusters = prior ? std::vector<std::vector<std::size_t>>{} :
                                          cluster(nodes, hot, edges, cache ? cache->size : unbounded_cluster);
            if (temporal && cache && !prior) temporal->prioritize(clusters, nodes);
            auto affinity = cache ? interference(nodes, edges, recorded, inflow) : Affinities{};
            std::vector<std::size_t> order;
            const auto origin = placement->output ? placement->output->address : 0;
            const auto limit = mask(~std::uint64_t{}) - origin;
            auto range_offset = item.offset;
            std::optional<Placement::OrderAnchor> fresh_anchor;
            if (stable_range && !prior) {
                auto alignment = placement->output->alignment;
                for (const auto& node : nodes) alignment = std::max(alignment, node.section->alignment);
                if (reserve) {
                    item.order_anchor = Placement::OrderAnchor{0, alignment};
                    item.order_reserve = align_up(reserve, alignment);
                    const auto start = item.offset <= limit && item.order_reserve <= limit - item.offset
                                     ? item.order_anchor->start(origin + item.offset + item.order_reserve, origin + limit)
                                     : std::nullopt;
                    if (!start) {
                        diagnostics_.command_error("stable section order exceeds the address space in '" + key.first + "'");
                        return false;
                    }
                    range_offset = *start - origin;
                    needs_layout = true;
                }
                fresh_anchor = Placement::OrderAnchor{origin + range_offset, alignment};
            }
            const auto populate = [&](Placer& placer, bool earlier_only = false) {
                std::vector<const InputSection*> placed;
                for (const auto* section : included) {
                    const auto found = counts.find(section);
                    if (addresses && found != counts.end() && found->second.samples > 0 &&
                        !index.contains(section) && section->output == placement->output &&
                        (!earlier_only || address(*section) < origin + item.offset)) {
                        placed.push_back(section);
                    }
                }
                if (earlier_only) std::ranges::sort(placed, {}, [&](const auto* section) { return address(*section); });
                for (const auto* section : placed) placer.occupy(address(*section), *section, counts.at(section).samples);
            };
            if (legacy) {
                std::vector<std::size_t> rank;
                for (const auto& node : nodes) {
                    const auto found = legacy_rank(*node.section);
                    rank.push_back(found);
                    if (found != no_slot) ++legacy_matches;
                }
                order.resize(nodes.size());
                std::iota(order.begin(), order.end(), 0);
                std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
                    return rank[a] < rank[b];
                });
            } else if (!prior && !cache) {
                for (const auto& members : clusters) order.insert(order.end(), members.begin(), members.end());
            } else if (!prior) {
                // The code that runs elsewhere in the output section keeps
                // its sets.
                Placer placer(nodes, affinity, *cache, origin + range_offset, temporal ? &*temporal : nullptr);
                populate(placer);
                placer.fillers(cold);
                std::set<std::vector<std::size_t>> starts;
                std::optional<double> best_cost;
                const auto trial = [&](std::optional<std::uint64_t> shift) {
                    auto candidate = placer;
                    std::vector<std::size_t> ordered;
                    const auto cluster_slack = stable_range ? slack : 0;
                    candidate.place(clusters.front(), ordered, shift, cluster_slack);
                    if (!starts.insert(ordered).second) return;
                    for (std::size_t i = 1; i < clusters.size(); ++i) {
                        candidate.place(clusters[i], ordered, {}, cluster_slack);
                    }
                    const auto cost = candidate.score();
                    if (!best_cost || cost < *best_cost) {
                        best_cost = cost;
                        order = std::move(ordered);
                    }
                };
                trial({});
                // Sample starting shifts across the reachable part of one way.
                // The first trial retains the ordinary greedy order on ties.
                const auto attempts = std::min<std::uint64_t>(16, placer.shifts());
                for (std::uint64_t i = 0; i < attempts && *best_cost > 0; ++i) {
                    trial(i * placer.shifts() / attempts);
                }
            }
            OrderedRange result;
            if (stable_range) {
                result.key = std::move(key);
                auto& range = result.range;
                range.base = range_offset;
                range.anchor = fresh_anchor;
                auto& slots = range.slots;
                std::set<std::string> selectors;
                for (const auto& node : nodes) {
                    auto name = selector(*node.section);
                    if (name.find_first_of("\r\n") != std::string::npos || name.find("*/") != std::string::npos ||
                        !selectors.insert(name).second) {
                        diagnostics_.command_error("cannot write a unique stable section selector for " + name);
                        return false;
                    }
                    auto& slot = slots.emplace_back(StableSlot{
                        std::move(name), 0, node.section->size, section_fingerprint(*node.section, order_names), no_slot});
                    slot.link_selector = link_selector(*node.section);
                }
                const auto recorded_edges = std::span(edges).first(recorded);
                result.recorded.assign(recorded_edges.begin(), recorded_edges.end());
                if (prior) {
                    std::vector<const StableRange*> later;
                    if (cache) {
                        for (auto next = seed.ranges.upper_bound(result.key);
                             next != seed.ranges.end() && next->first.first == result.key.first; ++next)
                            later.push_back(&next->second);
                    }
                    std::optional<Placer> placer;
                    if (cache) {
                        placer.emplace(nodes, affinity, *cache, origin + item.offset, temporal ? &*temporal : nullptr);
                        populate(*placer, true);
                    }
                    if (!update_slots(range, *prior, slots, nodes, recorded_edges, edges, origin, limit, cache,
                                      temporal ? &*temporal : nullptr, std::move(placer), peak_samples, byte_price,
                                      stable, later,
                                      current_profile != seed.profile, result.update)) {
                        diagnostics_.command_error("section order seed range exceeds the address space in '" +
                                                   result.key.first + "'");
                        return false;
                    }
                    if (prior->anchor) {
                        result.previous_start = prior->anchor->address;
                        item.order_anchor = prior->anchor;
                    } else if (stable.range_conflicts && cache && range.base > prior->base) {
                        std::uint64_t alignment = 1;
                        for (const auto& node : nodes) alignment = std::max(alignment, node.section->alignment);
                        item.order_anchor = Placement::OrderAnchor{origin + prior->base, alignment};
                    }
                    order.resize(slots.size());
                    std::iota(order.begin(), order.end(), 0);
                    std::ranges::sort(order, {}, [&](auto i) { return slots[i].offset; });
                } else {
                    result.groups.resize(nodes.size(), no_slot);
                    for (std::size_t i = 0; i < clusters.size(); ++i) {
                        for (const auto node : clusters[i]) result.groups[node] = i;
                    }
                    if (slack && !legacy) {
                        std::vector<bool> named(nodes.size());
                        for (const auto node : order) named[node] = true;
                        for (const auto* section : item.sections) {
                            const auto found = index.find(section);
                            if (found != index.end() && !named[found->second]) order.push_back(found->second);
                        }
                    }
                    if (slack) initial_slots(range, slots, nodes, order, result.groups, origin, slack);
                }
                // Fresh ranges without cluster slack use normal packing.
                // Capture their slots after layout settles.
                if (!range.ends.empty()) {
                    if (range.ends.back() > limit) {
                        diagnostics_.command_error("stable section order exceeds the address space in '" +
                                                   result.key.first + "'");
                        return false;
                    }
                    const auto base = item.order_anchor ? range.base : 0;
                    for (const auto i : order) item.order_slots.emplace(nodes[i].section, slots[i].offset - base);
                    item.order_end = range.ends.back() - base;
                    needs_layout = true;
                }
            }
            // The order first, then the description's other sections.
            std::vector<bool> ordered(nodes.size());
            std::vector<InputSection*> sections;
            for (const auto node : order) {
                ordered[node] = true;
                sections.push_back(nodes[node].section);
            }
            for (auto* section : item.sections) {
                const auto found = index.find(section);
                if (found == index.end() || !ordered[found->second]) sections.push_back(section);
            }
            item.sections = std::move(sections);
            result.print = options_.section_order && (!stable || stable_range);
            if (result.print) {
                for (const auto& [section, retain] : pending) write_section(*section, retain);
                pending.clear();
                writing_run = true;
                if (!stable) {
                    fragment += "/* " + (placement->output ? placement->output->name : std::string("?"));
                    if (pattern && pattern->location.file) {
                        fragment += ": " + pattern->location.file->path.filename().string() + ":" +
                                    std::to_string(pattern->location.line);
                    }
                    fragment += " */\n";
                    for (const auto node : order) result.selectors.push_back(selector(*nodes[node].section));
                }
                result.prefix.swap(fragment);
                if (stable_range && result.range.ends.empty()) {
                    const auto tail = std::span(item.sections).subspan(order.size());
                    for (const auto* section : tail) {
                        if (const auto found = index.find(section); found != index.end()) order.push_back(found->second);
                        else if (section->included()) pending.emplace_back(section, keep);
                    }
                } else {
                    defer(std::span(item.sections).subspan(order.size()));
                }
            }
            if (result.print || cache) {
                result.placement = placement.get();
                result.item = &item;
                result.nodes = std::move(nodes);
                result.affinity = std::move(affinity);
                result.order = std::move(order);
                result.keep = keep;
                ranges.push_back(std::move(result));
            }
        }
    }
    const auto refine = [&] {
        if (!stable.range_conflicts || !cache || seed.ranges.empty()) return true;
        if (!layout(false)) return false;
        const auto address_of = [](const OrderedRange& r) {
            return r.placement->output->address + r.item->order_offset;
        };
        const auto range_displaced = std::ranges::any_of(ranges, [&](const OrderedRange& r) {
            return r.update.seed && r.item->order_anchor && address_of(r) > r.item->order_anchor->address;
        });
        // Shrinkage can move a hot line even when the range still fits.
        // Only spend the part of the old slot that remains unoccupied.
        const auto room_for_shift = [&](const OrderedRange& r, std::size_t pos) -> std::uint64_t {
            const auto i = r.order[pos];
            const auto match = r.update.match[i];
            if (match == no_slot) return 0;
            const auto& old = r.update.seed->slots[match];
            const auto& slot = r.range.slots[i];
            if (old.size <= slot.size || old.offset - r.update.seed->base != slot.offset - r.range.base ||
                !temporal->pressure.contains(r.nodes[i].section)) return 0;
            auto end = r.range.ends[slot.cluster];
            if (pos + 1 < r.order.size()) end = std::min(end, r.range.slots[r.order[pos + 1]].offset);
            return std::min(old.size - slot.size, end - slot.offset - slot.size);
        };
        const bool shifts = temporal && cache->ways == 1 && std::ranges::any_of(ranges, [&](const OrderedRange& r) {
            if (!r.update.seed) return false;
            for (std::size_t pos = 0; pos < r.order.size(); ++pos)
                if (room_for_shift(r, pos) >= cache->line) return true;
            return false;
        });
        if (!range_displaced && !shifts) return true;

        // Resolve the profile against the whole linked image. OVERLAY
        // members can meet resident code, but never each other.
        std::vector<Node> image, unknown;
        const Placement* overlay = nullptr;
        for (const auto& placement : placements_) {
            using Overlay = script::OutputSection::Overlay;
            const auto kind = placement->statement ? placement->statement->overlay : Overlay::None;
            if (kind == Overlay::First) overlay = placement.get();
            if (kind == Overlay::None) overlay = nullptr;
            for (const auto& item : placement->items) {
                for (auto* section : item.sections) {
                    const auto it = counts.find(section);
                    if (!code(*section) || !section->output) continue;
                    if (it != counts.end() && it->second.samples > 0) {
                        image.push_back({section, it->second.samples, it->second.calls, 0, overlay});
                    } else if (temporal && temporal->pressure.contains(section)) {
                        image.push_back({section, temporal->pressure.at(section), 0, 0, overlay});
                    } else {
                        unknown.push_back({section, 0, 0, 0, overlay});
                    }
                }
            }
        }
        const auto positions = [&] {
            std::vector<std::uint64_t> result;
            for (const auto& node : image) result.push_back(address(*node.section));
            return result;
        };
        if (image.empty()) return true;
        const auto initial = positions();
        std::unordered_map<const InputSection*, std::size_t> by_section;
        std::vector<std::size_t> hot;
        for (std::size_t i = 0; i < image.size(); ++i) {
            by_section.emplace(image[i].section, i);
            hot.push_back(i);
        }
        const auto global = call_graph(image, by_section, hot);
        auto affinity = interference(image, global.edges, global.recorded, global.inflow);
        Placer price(image, affinity, *cache, 0, temporal ? &*temporal : nullptr);
        for (std::size_t i = 0; i < image.size(); ++i) price.record(i, initial[i]);
        const auto valid = [&] { return diagnostics_.probe([&] { return layout(); }); };
        // There is no reuse estimate for unseen code. On a tie compare
        // the measured line heat it exposes, in both layouts.
        const auto exposure = [&] {
            Placer occupants(image, affinity, *cache, 0, temporal ? &*temporal : nullptr);
            for (std::size_t i = 0; i < image.size(); ++i)
                occupants.record(i, address(*image[i].section));
            double exposed = 0;
            for (const auto& node : unknown)
                exposed += occupants.exposed_heat(address(*node.section), node.section->size, 0, &node);
            return exposed;
        };
        const auto period = cache->size / cache->ways;
        std::vector<OrderedRange*> seeded;
        for (auto& r : ranges)
            if (r.update.seed && r.item->order_anchor) seeded.push_back(&r);
        using Starts = std::vector<std::uint64_t>;
        const auto starts = [&] {
            Starts values;
            for (auto* r : seeded) values.push_back(r->item->order_anchor->address);
            return values;
        };
        const auto restore = [&](const Starts& values) {
            for (std::size_t i = 0; i < seeded.size(); ++i) seeded[i]->item->order_anchor->address = values[i];
        };
        const auto original = starts();
        // Sweep in layout order. Every trial propagates through later
        // anchors, region limits, end_at placements and script assertions.
        const auto invalid = std::tuple{std::numeric_limits<double>::infinity(), 0.0, 0.0};
        const bool compare_heat = cache->ways == 1 && !unknown.empty();
        const auto optimize = [&] {
            restore(original);
            if (!valid()) return invalid;
            auto least = price.change(initial, positions());
            double space = 0;
            for (auto* r : seeded) {
                auto& anchor = *r->item->order_anchor;
                const auto start = address_of(*r);
                if (start <= anchor.address) continue;
                // Only a still-fitting later range can lose seed addresses
                // to this shift. Earlier shifts have already paid for theirs.
                std::vector<const OrderedRange*> retained;
                for (const auto* next : seeded)
                    if (next->placement == r->placement && next->key.second > r->key.second &&
                        address_of(*next) == next->item->order_anchor->address)
                        retained.push_back(next);
                auto alignment = anchor.alignment;
                for (const auto& node : r->nodes) alignment = std::max(alignment, node.section->alignment);
                const auto step = std::max(cache->line, alignment);
                const auto room = mask(UINT64_MAX) - start;
                const auto padding = stable.padding ? std::min<std::uint64_t>(*stable.padding, room) : room;
                auto best = anchor.address;
                auto best_space = space;
                for (auto shift = step; shift < period && shift <= padding; shift += step) {
                    anchor.address = start + shift;
                    if (!valid()) continue;
                    std::size_t displaced = 0;
                    for (const auto* next : retained)
                        if (address_of(*next) > next->item->order_anchor->address)
                            displaced += next->update.seed->slots.size();
                    const auto cost = space + growth_price(byte_price, cache->line, shift, displaced);
                    const auto score = price.change(initial, positions()) + cost;
                    if (score < least) {
                        least = score;
                        best = anchor.address;
                        best_space = cost;
                    }
                }
                anchor.address = best;
                space = best_space;
                if (!valid()) return invalid;
            }
            return std::tuple{least, space, compare_heat ? exposure() : 0.0};
        };
        auto least = optimize();
        auto best = starts();
        for (auto& source : ranges) {
            if (!range_displaced || source.update.appends.empty()) continue;
            auto& last = *std::ranges::find_if(ranges.rbegin(), ranges.rend(), [&](const auto& r) {
                return r.placement == source.placement && r.update.seed;
            });
            const auto appends = source.update.appends;
            if (&source == &last) continue;
            for (const auto& append : std::views::reverse(appends)) {
                auto chosen = source, tail = last;
                const auto limit = mask(UINT64_MAX) - source.placement->output->address;
                alternatives(source, last, append, *cache, limit, [&] {
                    install(source);
                    install(last);
                    const auto score = optimize();
                    if (score < least) {
                        least = score;
                        best = starts();
                        chosen = source;
                        tail = last;
                    }
                });
                source = std::move(chosen);
                last = std::move(tail);
                install(source);
                install(last);
                restore(best);
                if (!layout(false)) return false;
            }
        }
        restore(best);
        if (!shifts || !valid()) return true;
        auto score = price.change(initial, positions());
        for (auto& r : ranges) {
            if (!r.update.seed) continue;
            for (std::size_t pos = 0; pos < r.order.size(); ++pos) {
                const auto room = room_for_shift(r, pos);
                const auto i = r.order[pos];
                const auto* section = r.nodes[i].section;
                const auto step = std::max(cache->line, section->alignment);
                if (room < step || step >= period) continue;
                auto& offset = r.item->order_slots.at(section);
                const auto start = offset;
                std::uint64_t shift = 0;
                for (auto delta = step; delta <= room && delta < period; delta += step) {
                    offset = start + delta;
                    if (!valid()) continue;
                    const auto trial = price.change(initial, positions());
                    if (trial < score) {
                        score = trial;
                        shift = delta;
                    }
                }
                offset = start + shift;
                r.range.slots[i].offset += shift;
            }
        }
        return layout(false);
    };
    if (!refine()) return false;
    for (auto& r : ranges) {
        if (!r.update.seed) continue;
        if (stable.range_conflicts) rebase_slots(r);
        std::ostringstream changes;
        report_slots(changes, r);
        r.changes = std::move(changes).str();
        r.update = {};
    }
    if (!options_.section_order && ranges.empty()) return true;
    std::ostringstream removed;
    if (stable) {
        if (!seed.legacy.empty() && legacy_matches == 0) {
            diagnostics_.command_error("no input sections match the legacy section order seed");
            return false;
        }
        for (const auto& [key, range] : seed.ranges) {
            if (const auto i = ordinals.find(key.first); i != ordinals.end() && key.second < i->second) continue;
            removed << "# range\t" << std::quoted(key.first) << '\t' << key.second << '\n';
            for (const auto& slot : range.slots) report_change(removed, "removed", "description", &slot, nullptr);
        }
    }
    finish = [this, ranges = std::move(ranges), cache, temporal = std::move(temporal), counts = std::move(counts),
              report = std::move(report), removed = std::move(removed).str(), fragment = std::move(fragment)]() mutable {
        return finish_section_order(*this, ranges, cache, temporal ? &*temporal : nullptr, counts, options_,
                                    script_.images.has_value(), diagnostics_, std::move(fragment),
                                    std::move(report), removed);
    };
    return true;
}

} // namespace cross::linker
