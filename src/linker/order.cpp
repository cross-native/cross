// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/sample_profile.hpp"
#include "linker/link.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <map>
#include <set>
#include <span>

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

bool code(const InputSection& section) {
    return section.included() && section.alloc() && (section.flags & elf::shf_execinstr) != 0 && !section.nobits() &&
           section.size != 0;
}

// A code section of the ordered input section description: the samples
// and calls of its functions, and the share of the calls that the
// profile's call targets explain.
struct Node {
    InputSection* section{};
    double samples{};
    double calls{};
    double explained{};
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

// Places clusters densest first, each at the shift (in cache lines) past
// the code before it at which it interferes least with the code already
// in the sets it takes, and fills the gap with code that never ran. Code
// interferes with each line beyond the ways of a set by the affinity of
// the two and, unless the call targets explain the calls of either, as
// often as the lesser of their samples per line.
class Placer {
public:
    Placer(const std::vector<Node>& nodes, const Affinities& affinity, const InstructionCache& cache,
           std::uint64_t start)
        : nodes_(nodes), line_(cache.line), ways_(cache.ways),
          sets_(std::max<std::uint64_t>(cache.size / (cache.line * cache.ways), 1)), occupants_(sets_),
          affinity_(affinity), placed_(nodes.size()), position_(start) {}

    // Hot code outside the description keeps its sets.
    void occupy(std::uint64_t address, const InputSection& section, double samples) {
        sample_lines(section, samples, address, [&](std::uint64_t line, double heat) {
            occupants_[line % sets_].push_back({line, used, heat, 0});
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
               std::optional<std::uint64_t> initial_shift = {}) {
        const auto shift = initial_shift ? *initial_shift : best_shift(members);
        if (shift != 0) fill(position_ + shift * line_, order);
        for (const auto index : members) {
            const auto& section = *nodes_[index].section;
            position_ = align_up(position_, section.alignment);
            sample_lines(section, nodes_[index].samples, position_, [&](std::uint64_t line, double heat) {
                occupants_[line % sets_].push_back({line, index, heat, nodes_[index].explained});
                placed_[index].emplace_back(line, heat);
            });
            position_ += section.size;
            order.push_back(index);
        }
    }

    [[nodiscard]] double score() const {
        double result = 0;
        std::vector<std::uint64_t> lines;
        for (const auto& occupants : occupants_) {
            if (occupants.size() <= ways_) continue;
            lines.clear();
            for (const auto& occupant : occupants) lines.push_back(occupant.line);
            std::sort(lines.begin(), lines.end());
            if (static_cast<std::uint64_t>(std::unique(lines.begin(), lines.end()) - lines.begin()) <= ways_) continue;
            for (std::size_t a = 0; a < occupants.size(); ++a) {
                for (std::size_t b = a + 1; b < occupants.size(); ++b) {
                    const auto& left = occupants[a];
                    const auto& right = occupants[b];
                    if (left.line == right.line || (left.node == used && right.node == used)) continue;
                    result += heat_cost(left.heat, left.explained, right);
                    if (left.node != used && right.node != used) {
                        const auto& row = affinity_[left.node];
                        if (const auto it = row.find(right.node); it != row.end()) {
                            result += std::min({it->second, left.heat, right.heat});
                        }
                    }
                }
            }
        }
        return result;
    }

private:
    struct Occupant {
        std::uint64_t line{};
        std::size_t node{};
        double heat{};
        double explained{};
    };

    [[nodiscard]] static double heat_cost(double heat, double known, const Occupant& other) {
        // Even full entry counts leave the interleaving of separate calls
        // unknown. Retain a small sample-based contribution for it.
        constexpr double unexplained_interleaving = 1.0 / 8;
        return (1 - (1 - unexplained_interleaving) * std::max(known, other.explained)) *
               std::min(heat, other.heat);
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

    // The shift whose interference is least, the smallest of equal ones.
    [[nodiscard]] std::uint64_t best_shift(const std::vector<std::size_t>& members) const {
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

} // namespace

bool Link::order_sections() {
    auto profile = sample::read(*options_.sample_profile, diagnostics_);
    if (!profile) return false;
    std::optional<InstructionCache> cache;
    if (options_.instruction_cache && !options_.instruction_cache(object_.machine, cache, diagnostics_)) return false;
    // The counts of each code section, those of the functions it defines,
    // and the sections that define each function name.
    std::unordered_map<const InputSection*, Counts> counts;
    std::unordered_map<std::string_view, std::vector<InputSection*>> functions;
    std::set<std::pair<const InputSection*, std::string_view>> counted;
    for (const auto& file : files_) {
        for (const auto& symbol : file->symbols) {
            if (symbol.type != elf::stt_func || symbol.shndx == 0 || symbol.shndx >= file->sections.size()) continue;
            auto* section = file->sections[symbol.shndx].get();
            if (!section || !code(*section) || (symbol.global && symbol.global->section != section)) continue;
            if (!counted.emplace(section, symbol.name).second) continue;
            functions[symbol.name].push_back(section);
            const auto* record = profile->find(symbol.name);
            if (!record) continue;
            auto& entry = counts[section];
            entry.samples += static_cast<double>(record->total);
            entry.calls += static_cast<double>(record->head);
            add_targets(*record, entry.targets);
        }
    }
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
    // With a cache, sets come from addresses: lay out once to find where
    // each description starts and where the code outside it lies.
    const bool addresses = cache && !script_.images;
    if (addresses && !layout(false)) return false;
    const auto included = included_sections();
    std::unordered_map<std::string_view, unsigned> names;
    for (const auto* section : included) ++names[section->name];
    std::string fragment;
    const auto write_section = [&](const InputSection& section, bool keep) {
        if (keep) fragment += "KEEP(";
        const auto& file = *section.file;
        fragment += names[section.name] > 1
                        ? script_name(file.member.empty() ? file.path : file.path + ":" + file.member)
                        : "*";
        fragment += "(" + script_name(section.name) + ")";
        fragment += keep ? ")\n" : "\n";
    };
    for (auto& placement : placements_) {
        // One INCLUDE can replace adjacent descriptions. Preserve the tail
        // of an earlier description before naming sections from a later one.
        std::vector<std::pair<const InputSection*, bool>> pending;
        bool writing_run = false;
        for (auto& item : placement->items) {
            const auto* pattern = std::get_if<script::InputPattern>(item.item);
            if (item.item && !pattern) {
                pending.clear();
                writing_run = false;
                continue;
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
                index.emplace(section, nodes.size());
                (samples > 0 ? hot : cold).push_back(nodes.size());
                nodes.push_back({section, samples, calls, 0});
            }
            // One section that ran has nothing to be ordered with.
            if (hot.size() < 2) {
                if (writing_run) defer(item.sections);
                continue;
            }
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
            const auto clusters = cluster(nodes, hot, edges, cache ? cache->size : unbounded_cluster);
            std::vector<std::size_t> order;
            std::optional<double> score;
            if (!cache) {
                for (const auto& members : clusters) order.insert(order.end(), members.begin(), members.end());
            } else {
                // The code that runs elsewhere in the output section keeps
                // its sets.
                const auto affinity = interference(nodes, edges, recorded.size(), inflow);
                Placer placer(nodes, affinity, *cache, addresses ? placement->output->address + item.offset : 0);
                for (const auto* section : included) {
                    const auto found = counts.find(section);
                    if (addresses && found != counts.end() && found->second.samples > 0 &&
                        !index.contains(section) && section->output == placement->output) {
                        placer.occupy(address(*section), *section, found->second.samples);
                    }
                }
                placer.fillers(cold);
                std::set<std::vector<std::size_t>> starts;
                const auto trial = [&](std::optional<std::uint64_t> shift) {
                    auto candidate = placer;
                    std::vector<std::size_t> ordered;
                    candidate.place(clusters.front(), ordered, shift);
                    if (!starts.insert(ordered).second) return;
                    for (std::size_t i = 1; i < clusters.size(); ++i) candidate.place(clusters[i], ordered);
                    const auto cost = candidate.score();
                    if (!score || cost < *score) {
                        score = cost;
                        order = std::move(ordered);
                    }
                };
                trial({});
                // Sample starting shifts across the reachable part of one way.
                // The first trial retains the ordinary greedy order on ties.
                const auto attempts = std::min<std::uint64_t>(16, placer.shifts());
                for (std::uint64_t i = 0; i < attempts && *score > 0; ++i) {
                    trial(i * placer.shifts() / attempts);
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
            if (!options_.section_order) continue;
            for (const auto& [section, retain] : pending) write_section(*section, retain);
            pending.clear();
            writing_run = true;
            // Each order follows a comment that names its description.
            fragment += "/* " + (placement->output ? placement->output->name : std::string("?"));
            if (pattern && pattern->location.file) {
                fragment += ": " + pattern->location.file->path.filename().string() + ":" +
                            std::to_string(pattern->location.line);
            }
            fragment += " */\n";
            if (score) {
                char value[64];
                const auto formatted = std::to_chars(value, value + sizeof(value), *score);
                fragment += "/* cache interference score = ";
                fragment.append(value, formatted.ptr);
                fragment += " */\n";
            }
            for (const auto node : order) write_section(*nodes[node].section, keep);
            defer(std::span(item.sections).subspan(order.size()));
        }
    }
    if (!options_.section_order) return true;
    std::ofstream out(*options_.section_order, std::ios::binary);
    out << fragment;
    if (!out) {
        diagnostics_.command_error("cannot write '" + options_.section_order->string() + "'");
        return false;
    }
    return true;
}

} // namespace cross::linker
