// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "common/sample_profile.hpp"
#include "linker/link.hpp"

#include <algorithm>
#include <fstream>
#include <map>
#include <set>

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
    Placer(const std::vector<Node>& nodes, const std::vector<Edge>& edges, const InstructionCache& cache,
           std::uint64_t start)
        : nodes_(nodes), line_(cache.line), ways_(cache.ways),
          sets_(std::max<std::uint64_t>(cache.size / (cache.line * cache.ways), 1)), occupants_(sets_),
          affinity_(nodes.size()), placed_(nodes.size()), position_(start) {
        // A caller and its callee run interleaved, and so do two callees of
        // one caller, as often as the lesser of their calls from it.
        std::vector<std::vector<const Edge*>> callees(nodes.size());
        for (const auto& edge : edges) {
            add_affinity(edge.from, edge.to, edge.weight);
            callees[edge.from].push_back(&edge);
        }
        for (const auto& list : callees) {
            for (std::size_t a = 0; a < list.size(); ++a) {
                for (std::size_t b = a + 1; b < list.size(); ++b) {
                    add_affinity(list[a]->to, list[b]->to, std::min(list[a]->weight, list[b]->weight));
                }
            }
        }
    }

    // Code outside the description that runs: `samples` over `size` bytes
    // at `address`.
    void occupy(std::uint64_t address, std::uint64_t size, double samples) {
        const auto heat = samples / static_cast<double>(size) * static_cast<double>(line_);
        for (auto line = address / line_; line <= (address + size - 1) / line_; ++line) {
            occupants_[line % sets_].push_back({heat, 0});
        }
    }

    // The code that never ran, which fills the gaps.
    void fillers(std::vector<std::size_t> cold) {
        std::stable_sort(cold.begin(), cold.end(), [&](std::size_t a, std::size_t b) {
            return nodes_[a].section->size > nodes_[b].section->size;
        });
        for (const auto index : cold) spare_ += nodes_[index].section->size;
        cold_ = std::move(cold);
    }

    void place(const std::vector<std::size_t>& members, std::vector<std::size_t>& order) {
        const auto shift = best_shift(members);
        if (shift != 0) fill(position_ + shift * line_, order);
        for (const auto index : members) {
            const auto& section = *nodes_[index].section;
            position_ = align_up(position_, section.alignment);
            placed_[index] = {position_ / line_, (position_ + section.size - 1) / line_ + 1};
            for (auto line = placed_[index].first; line < placed_[index].second; ++line) {
                occupants_[line % sets_].push_back({heat(index), nodes_[index].explained});
            }
            position_ += section.size;
            order.push_back(index);
        }
    }

private:
    struct Occupant {
        double heat{};
        double explained{};
    };

    void add_affinity(std::size_t a, std::size_t b, double weight) {
        affinity_[a][b] += weight;
        affinity_[b][a] += weight;
    }

    // Samples per cache line.
    [[nodiscard]] double heat(std::size_t index) const {
        return nodes_[index].samples / static_cast<double>(nodes_[index].section->size) * static_cast<double>(line_);
    }

    // The shift whose interference is least, the smallest of equal ones.
    [[nodiscard]] std::uint64_t best_shift(const std::vector<std::size_t>& members) const {
        // The cluster's lines from the current position, and how many of
        // them share each set.
        std::vector<std::pair<std::size_t, std::uint64_t>> lines;
        std::vector<std::uint64_t> own(sets_);
        auto at = position_;
        for (std::size_t member = 0; member < members.size(); ++member) {
            const auto& section = *nodes_[members[member]].section;
            at = align_up(at, section.alignment);
            for (auto line = at / line_; line <= (at + section.size - 1) / line_; ++line) {
                lines.emplace_back(member, line);
                ++own[line % sets_];
            }
            at += section.size;
        }
        // Each member's interference with each set's occupants.
        std::vector<std::vector<double>> weights(members.size(), std::vector<double>(sets_));
        for (std::size_t member = 0; member < members.size(); ++member) {
            const auto index = members[member];
            auto& row = weights[member];
            const auto mine = heat(index);
            const auto known = nodes_[index].explained;
            for (std::uint64_t set = 0; set < sets_; ++set) {
                for (const auto& occupant : occupants_[set]) {
                    row[set] += (1 - std::max(known, occupant.explained)) * std::min(mine, occupant.heat);
                }
            }
            for (const auto& [other, weight] : affinity_[index]) {
                for (auto line = placed_[other].first; line < placed_[other].second; ++line) {
                    row[line % sets_] += weight;
                }
            }
        }
        std::uint64_t best = 0;
        double least = 0;
        const auto shifts = std::min<std::uint64_t>(sets_, spare_ / line_ + 1);
        for (std::uint64_t shift = 0; shift < shifts; ++shift) {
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
    std::vector<std::map<std::size_t, double>> affinity_;
    // The lines each placed node takes, [first, end).
    std::vector<std::pair<std::uint64_t, std::uint64_t>> placed_;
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
    for (auto& placement : placements_) {
        for (auto& item : placement->items) {
            if (item.item && !std::holds_alternative<script::InputPattern>(*item.item)) continue;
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
            if (hot.size() < 2) continue;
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
            if (!cache) {
                for (const auto& members : clusters) order.insert(order.end(), members.begin(), members.end());
            } else {
                // The code that runs elsewhere in the output section keeps
                // its sets.
                Placer placer(nodes, edges, *cache, addresses ? placement->output->address + item.offset : 0);
                for (const auto* section : included) {
                    const auto found = counts.find(section);
                    if (addresses && found != counts.end() && found->second.samples > 0 &&
                        !index.contains(section) && section->output == placement->output) {
                        placer.occupy(address(*section), section->size, found->second.samples);
                    }
                }
                placer.fillers(cold);
                for (const auto& members : clusters) placer.place(members, order);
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
            // Each order follows a comment that names its description.
            const auto* pattern = item.item ? std::get_if<script::InputPattern>(item.item) : nullptr;
            fragment += "/* " + (placement->output ? placement->output->name : std::string("?"));
            if (pattern && pattern->location.file) {
                fragment += ": " + pattern->location.file->path.filename().string() + ":" +
                            std::to_string(pattern->location.line);
            }
            fragment += " */\n";
            for (const auto node : order) {
                const auto& section = *nodes[node].section;
                const auto& file = *section.file;
                fragment += names[section.name] > 1
                                ? script_name(file.member.empty() ? file.path : file.path + ":" + file.member)
                                : "*";
                fragment += "(" + script_name(section.name) + ")\n";
            }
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
