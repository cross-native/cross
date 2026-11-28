// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>
#include <vector>

namespace cross {

// Dominance over a control-flow graph whose blocks are numbered densely. The
// immediate dominators use the Lengauer-Tarjan algorithm with path compression.
// Queries compare dominator-tree interval numbers.
// Blocks unreachable from the entry dominate nothing and are dominated by
// nothing.
class Dominance {
public:
    // successors(block) and predecessors(block) return ranges of IDs with a
    // `value` member.
    template<class Successors, class Predecessors>
    Dominance(std::size_t count, std::uint32_t entry, const Successors& successors,
              const Predecessors& predecessors)
        : reachable_(count), idom_(count, none), children_(count),
          enter_(count), exit_(count) {
        if (entry >= count) return;
        std::vector<std::uint32_t> order{entry}, number(count, none), parent(count, none);
        std::vector<std::pair<std::uint32_t, std::size_t>> stack{{entry, 0}};
        reachable_[entry] = true;
        number[entry] = 0;
        while (!stack.empty()) {
            auto& [block, next] = stack.back();
            const auto& edges = successors(block);
            if (next == edges.size()) {
                stack.pop_back();
                continue;
            }
            const auto child = edges[next++].value;
            if (child >= count || reachable_[child]) continue;
            reachable_[child] = true;
            parent[child] = block;
            number[child] = static_cast<std::uint32_t>(order.size());
            order.push_back(child);
            stack.emplace_back(child, 0);
        }

        auto semi = number;
        std::vector<std::uint32_t> ancestor(count, none), label(count), path;
        for (auto block : order) label[block] = block;
        // The label of least semidominator number on the linked DFS path.
        const auto eval = [&](std::uint32_t block) {
            path.clear();
            for (auto v = block; ancestor[v] != none && ancestor[ancestor[v]] != none; v = ancestor[v])
                path.push_back(v);
            for (auto it = path.rbegin(); it != path.rend(); ++it) {
                const auto v = *it, a = ancestor[v];
                if (semi[label[a]] < semi[label[v]]) label[v] = label[a];
                ancestor[v] = ancestor[a];
            }
            return label[block];
        };
        std::vector<std::uint32_t> bucket(count, none), next_in_bucket(count);
        for (std::size_t i = order.size(); --i != 0;) {
            const auto w = order[i];
            for (const auto edge : predecessors(w)) {
                if (edge.value < count && reachable_[edge.value])
                    semi[w] = std::min(semi[w], semi[eval(edge.value)]);
            }
            const auto s = order[semi[w]];
            next_in_bucket[w] = bucket[s];
            bucket[s] = w;
            const auto p = parent[w];
            ancestor[w] = p;
            for (auto v = bucket[p]; v != none; v = next_in_bucket[v]) {
                const auto best = eval(v);
                idom_[v] = semi[best] < semi[v] ? best : p;
            }
            bucket[p] = none;
        }
        for (std::size_t i = 1; i < order.size(); ++i) {
            const auto w = order[i];
            if (idom_[w] != order[semi[w]]) idom_[w] = idom_[idom_[w]];
        }
        for (std::uint32_t block = 0; block < count; ++block)
            if (idom_[block] != none) children_[idom_[block]].push_back(block);
        std::uint32_t clock = 0;
        std::vector<std::pair<std::uint32_t, std::size_t>> walk{{entry, 0}};
        enter_[entry] = clock++;
        while (!walk.empty()) {
            const auto [block, next] = walk.back();
            if (next < children_[block].size()) {
                ++walk.back().second;
                const auto child = children_[block][next];
                enter_[child] = clock++;
                walk.push_back({child, 0});
                continue;
            }
            exit_[block] = clock++;
            walk.pop_back();
        }
    }

    [[nodiscard]] bool reachable(std::uint32_t block) const {
        return block < reachable_.size() && reachable_[block];
    }
    [[nodiscard]] bool dominates(std::uint32_t dominator, std::uint32_t block) const {
        return reachable(dominator) && reachable(block) &&
               enter_[dominator] <= enter_[block] && exit_[block] <= exit_[dominator];
    }
    [[nodiscard]] std::optional<std::uint32_t> immediate_dominator(std::uint32_t block) const {
        if (block >= idom_.size() || idom_[block] == none) return std::nullopt;
        return idom_[block];
    }
    // Dominator-tree children in increasing block order.
    [[nodiscard]] const std::vector<std::uint32_t>& children(std::uint32_t block) const {
        return children_[block];
    }

private:
    static constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    std::vector<bool> reachable_;
    std::vector<std::uint32_t> idom_;
    std::vector<std::vector<std::uint32_t>> children_;
    std::vector<std::uint32_t> enter_;
    std::vector<std::uint32_t> exit_;
};

// Natural loops, one per header, holding every block that reaches one of
// the header's back edges without passing through the header.
struct NaturalLoop {
    std::uint32_t header{};
    std::vector<bool> members;
    std::size_t size{};
};

// The natural loops of a graph whose blocks are numbered densely.
// successors(block) and predecessors(block) return ranges of IDs with a
// `value` member.
template<class Successors, class Predecessors>
std::vector<NaturalLoop> natural_loops(std::size_t count, const Successors& successors,
                                       const Predecessors& predecessors,
                                       const Dominance& dominance) {
    std::vector<NaturalLoop> loops;
    std::vector<std::optional<std::size_t>> header_loop(count);
    for (std::uint32_t source = 0; source < count; ++source) {
        if (!dominance.reachable(source)) continue;
        for (const auto& successor : successors(source)) {
            const auto header = successor.value;
            if (header >= count || !dominance.dominates(header, source)) continue;
            if (!header_loop[header]) {
                header_loop[header] = loops.size();
                loops.push_back({header, std::vector<bool>(count), 1});
                loops.back().members[header] = true;
            }
            auto& loop = loops[*header_loop[header]];
            std::vector<std::uint32_t> pending{source};
            while (!pending.empty()) {
                const auto block = pending.back();
                pending.pop_back();
                if (loop.members[block]) continue;
                loop.members[block] = true;
                ++loop.size;
                for (const auto& predecessor : predecessors(block)) {
                    if (dominance.reachable(predecessor.value)) pending.push_back(predecessor.value);
                }
            }
        }
    }
    return loops;
}

// Strongly connected component number of each block (Tarjan's algorithm);
// blocks on a common cycle share a number. successors(block) returns a range
// of IDs with a `value` member.
template<class Successors>
std::vector<std::uint32_t> strongly_connected_components(std::size_t count,
                                                         const Successors& successors) {
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> component(count, none), index(count, none), low(count);
    std::vector<std::uint32_t> stack;
    std::vector<bool> on_stack(count);
    std::vector<std::pair<std::uint32_t, std::size_t>> frames;
    std::uint32_t next_index = 0, next_component = 0;
    const auto open = [&](std::uint32_t block) {
        index[block] = low[block] = next_index++;
        stack.push_back(block);
        on_stack[block] = true;
        frames.push_back({block, 0});
    };
    for (std::uint32_t root = 0; root < count; ++root) {
        if (index[root] != none) continue;
        open(root);
        while (!frames.empty()) {
            const auto [block, next] = frames.back();
            const auto& edges = successors(block);
            if (next < edges.size()) {
                ++frames.back().second;
                const auto successor = edges[next].value;
                if (successor >= count) continue;
                if (index[successor] == none) open(successor);
                else if (on_stack[successor]) low[block] = std::min(low[block], index[successor]);
                continue;
            }
            frames.pop_back();
            if (!frames.empty())
                low[frames.back().first] = std::min(low[frames.back().first], low[block]);
            if (low[block] != index[block]) continue;
            for (auto member = none; member != block;) {
                member = stack.back();
                stack.pop_back();
                on_stack[member] = false;
                component[member] = next_component;
            }
            ++next_component;
        }
    }
    return component;
}

// For each source, the known successor IDs and their execution counts.
using EdgeCounts = std::vector<std::vector<std::pair<std::uint32_t, std::uint64_t>>>;

// Execution counts of every block of a graph whose blocks are numbered
// densely, from those that `known` gives for some of them, by propagation
// over edges (as LLVM's sample profile loader propagates weights, without
// its equivalence classes or minimum-cost flow): a block's count is the sum
// of its incoming edges' and of its outgoing edges', so the one unknown edge
// of a block takes what the block's count leaves, a block whose edges are
// all known takes their sum, and when that settles nothing more, the
// unknown edges of a block with a known count share what it leaves evenly.
// Counts that disagree are clamped at zero; a block nothing reaches counts
// zero. successors(block) returns a range of IDs with a `value` member.
// The optional edge counts expose the same inferred flow to clients.
template <class Successors>
std::vector<std::uint64_t> infer_block_counts(
    std::size_t count, const Successors& successors,
    const std::vector<std::optional<std::uint64_t>>& known,
    EdgeCounts* frequencies = nullptr) {
    struct Edge {
        std::uint32_t from{};
        std::uint32_t to{};
        std::optional<std::uint64_t> weight;
    };
    std::vector<Edge> edges;
    std::vector<std::vector<std::size_t>> in(count), out(count);
    for (std::uint32_t block = 0; block < count; ++block) {
        for (const auto& successor : successors(block)) {
            const auto to = successor.value;
            if (to >= count) continue;
            const bool repeated = std::any_of(out[block].begin(), out[block].end(),
                [&](std::size_t edge) { return edges[edge].to == to; });
            if (repeated) continue;
            out[block].push_back(edges.size());
            in[to].push_back(edges.size());
            edges.push_back({block, to, std::nullopt});
        }
    }
    std::vector<std::optional<std::uint64_t>> counts(count);
    for (std::size_t block = 0; block < count && block < known.size(); ++block) {
        counts[block] = known[block];
    }
    const auto settle = [&](std::uint64_t total, const std::vector<std::size_t>& side,
                            bool share) {
        std::uint64_t used = 0;
        std::vector<std::size_t> open;
        for (const auto edge : side) {
            if (edges[edge].weight) used += *edges[edge].weight;
            else open.push_back(edge);
        }
        if (open.empty() || (open.size() > 1 && !share)) return false;
        const auto left = total > used ? total - used : 0;
        for (std::size_t index = 0; index < open.size(); ++index) {
            edges[open[index]].weight =
                left / open.size() + (index < left % open.size() ? 1 : 0);
        }
        return true;
    };
    const auto sum = [&](const std::vector<std::size_t>& side) -> std::optional<std::uint64_t> {
        std::uint64_t total = 0;
        for (const auto edge : side) {
            if (!edges[edge].weight) return std::nullopt;
            total += *edges[edge].weight;
        }
        return total;
    };
    for (bool share = false;;) {
        bool changed = false;
        for (std::uint32_t block = 0; block < count; ++block) {
            if (!counts[block]) {
                if (const auto incoming = in[block].empty() ? std::nullopt : sum(in[block])) {
                    counts[block] = *incoming;
                } else if (const auto outgoing =
                               out[block].empty() ? std::nullopt : sum(out[block])) {
                    counts[block] = *outgoing;
                } else {
                    continue;
                }
                changed = true;
            }
            changed = settle(*counts[block], out[block], share) || changed;
            changed = settle(*counts[block], in[block], share) || changed;
            if (changed && share) break;
        }
        if (changed) {
            share = false;
            continue;
        }
        if (share) break;
        share = true;
    }
    std::vector<std::uint64_t> result(count);
    for (std::size_t block = 0; block < count; ++block) result[block] = counts[block].value_or(0);
    if (frequencies) {
        frequencies->assign(count, {});
        for (const auto& edge : edges) {
            if (edge.weight) (*frequencies)[edge.from].emplace_back(edge.to, *edge.weight);
        }
    }
    return result;
}

// Estimated frequencies of the blocks of a graph whose blocks are numbered
// densely, the entry's being `weight` and every block counting at least
// one: a loop header runs `iterations` times for each entry of its loop,
// and a conditional branch leaves its innermost loop one time in
// `iterations`, almost never takes an edge to a block that only traps
// (`traps`), takes one in three to a block that calls (`calls`), that it
// dominates and that the function can leave without (Ball and Larus's loop
// and call heuristics, as GCC guesses a profile), and its other edges
// evenly. A loop nest counts six loops at most. successors(block) and
// predecessors(block) return ranges of IDs with a `value` member.
template<class Successors, class Predecessors>
std::vector<std::uint64_t> static_block_frequencies(
    std::size_t count, std::uint32_t entry, const Successors& successors,
    const Predecessors& predecessors, const std::vector<bool>& traps,
    const std::vector<bool>& calls, std::uint64_t weight, unsigned iterations) {
    std::vector<std::uint64_t> result(count, 1);
    if (entry >= count) return result;
    const Dominance dominance(count, entry, successors, predecessors);
    const auto loops = natural_loops(count, successors, predecessors, dominance);
    std::vector<std::optional<std::size_t>> innermost(count);
    std::vector<bool> header(count);
    for (std::size_t index = 0; index < loops.size(); ++index) {
        header[loops[index].header] = true;
        for (std::uint32_t block = 0; block < count; ++block) {
            if (loops[index].members[block] &&
                (!innermost[block] || loops[index].size < loops[*innermost[block]].size)) {
                innermost[block] = index;
            }
        }
    }
    std::vector<std::vector<std::uint32_t>> next(count);
    std::vector<std::size_t> seen_from(count, count);
    for (std::uint32_t block = 0; block < count; ++block) {
        for (const auto& successor : successors(block)) {
            if (successor.value < count && seen_from[successor.value] != block) {
                seen_from[successor.value] = block;
                next[block].push_back(successor.value);
            }
        }
    }
    // A guarded call can be bypassed on a path to an exit. In the
    // reverse graph rooted at all exits, its block cannot dominate that
    // alternative successor.
    std::optional<Dominance> postdominance;
    const auto guarded_call = [&](std::uint32_t block, std::uint32_t target,
                                  std::uint32_t other) {
        if (!calls[target] || target == block || !dominance.dominates(block, target)) return false;
        if (!postdominance) {
            struct Node { std::uint32_t value; };
            const auto exit = static_cast<std::uint32_t>(count);
            std::vector<std::vector<Node>> forward(count + 1), reverse(count + 1);
            for (std::uint32_t from = 0; from < count; ++from) {
                for (auto to : next[from]) {
                    forward[from].push_back({to});
                    reverse[to].push_back({from});
                }
                if (next[from].empty()) {
                    forward[from].push_back({exit});
                    reverse[exit].push_back({from});
                }
            }
            postdominance.emplace(count + 1, exit,
                [&](std::uint32_t id) -> const auto& { return reverse[id]; },
                [&](std::uint32_t id) -> const auto& { return forward[id]; });
        }
        return postdominance->reachable(other) && !postdominance->dominates(target, other);
    };
    // Edge probabilities in units of 2^-20.
    constexpr std::uint64_t certain = std::uint64_t{1} << 20;
    std::vector<std::vector<std::uint64_t>> probability(count);
    for (std::uint32_t block = 0; block < count; ++block) {
        const auto& list = next[block];
        probability[block].assign(list.size(), list.empty() ? 0 : certain / list.size());
        if (list.size() != 2) continue;
        auto& odds = probability[block];
        const auto split = [&](std::size_t unlikely, std::uint64_t share) {
            odds[unlikely] = share;
            odds[1U - unlikely] = certain - share;
        };
        if (traps[list[0]] != traps[list[1]]) {
            split(traps[list[0]] ? 0U : 1U, 1);
        } else if (innermost[block] &&
                   loops[*innermost[block]].members[list[0]] !=
                       loops[*innermost[block]].members[list[1]]) {
            split(loops[*innermost[block]].members[list[0]] ? 1U : 0U,
                  certain / iterations);
        } else if (const bool first = guarded_call(block, list[0], list[1]);
                   first != guarded_call(block, list[1], list[0])) {
            split(first ? 0U : 1U, certain / 3U);
        }
    }
    // Frequencies in reverse postorder over forward edges; a loop header
    // runs `iterations` times per entry.
    std::vector<std::uint32_t> order;
    {
        std::vector<bool> seen(count);
        std::vector<std::pair<std::uint32_t, std::size_t>> stack{{entry, 0}};
        seen[entry] = true;
        while (!stack.empty()) {
            auto& [block, at] = stack.back();
            if (at < next[block].size()) {
                const auto successor = next[block][at++];
                if (!seen[successor]) {
                    seen[successor] = true;
                    stack.push_back({successor, 0});
                }
                continue;
            }
            order.push_back(block);
            stack.pop_back();
        }
        std::reverse(order.begin(), order.end());
    }
    // Multiway edges have uniform odds. Once traversal order is fixed,
    // sort their destinations for predecessor lookup.
    for (auto& list : next)
        if (list.size() > 2) std::sort(list.begin(), list.end());
    std::uint64_t ceiling = certain;
    for (unsigned depth = 0; depth < 6; ++depth) ceiling *= iterations;
    std::vector<std::uint64_t> frequency(count);
    for (const auto block : order) {
        std::uint64_t incoming = block == entry ? certain : 0;
        for (const auto& predecessor : predecessors(block)) {
            const auto source = predecessor.value;
            if (source >= count || dominance.dominates(block, source)) continue;
            const auto& list = next[source];
            const auto found = list.size() > 2 ? std::lower_bound(list.begin(), list.end(), block)
                                               : std::find(list.begin(), list.end(), block);
            if (found == list.end() || *found != block) continue;
            const auto odds = probability[source][static_cast<std::size_t>(found - list.begin())];
            incoming = std::min(incoming + frequency[source] / certain * odds +
                                    frequency[source] % certain * odds / certain,
                                ceiling);
        }
        frequency[block] = std::min(header[block] ? incoming * iterations : incoming, ceiling);
    }
    for (std::uint32_t block = 0; block < count; ++block) {
        result[block] = std::max<std::uint64_t>(
            1, frequency[block] / certain * weight + frequency[block] % certain * weight / certain);
    }
    return result;
}

} // namespace cross
