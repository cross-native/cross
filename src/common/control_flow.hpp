// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/branch_probability.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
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
        : idom_(count, none), offsets_(count + 1), enter_(count, none), exit_(count) {
        if (entry >= count) return;
        std::vector<std::uint32_t> order, parent(count, none);
        order.reserve(count);
        order.push_back(entry);
        std::vector<std::pair<std::uint32_t, std::size_t>> stack;
        stack.reserve(count);
        stack.emplace_back(entry, 0);
        enter_[entry] = 0;
        while (!stack.empty()) {
            auto& [block, next] = stack.back();
            const auto& edges = successors(block);
            if (next == edges.size()) {
                stack.pop_back();
                continue;
            }
            const auto child = edges[next++].value;
            if (child >= count || reachable(child)) continue;
            parent[child] = block;
            enter_[child] = static_cast<std::uint32_t>(order.size());
            order.push_back(child);
            stack.emplace_back(child, 0);
        }

        auto semi = enter_;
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
                if (reachable(edge.value))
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
        // Each non-root block occurs once, in increasing block order.
        // The write cursors finish at the start of the next child list.
        for (auto id : idom_)
            if (id != none) ++offsets_[id + 1];
        std::uint32_t size = 0;
        for (auto& offset : offsets_) {
            const auto length = offset;
            offset = size;
            size += length;
        }
        children_.resize(size);
        for (std::uint32_t block = 0; block < count; ++block)
            if (idom_[block] != none) children_[offsets_[idom_[block] + 1]++] = block;

        // Replace DFS numbers with dominator subtree intervals.
        std::uint32_t clock = 0;
        stack.emplace_back(entry, offsets_[entry]);
        enter_[entry] = clock++;
        while (!stack.empty()) {
            auto& [block, next] = stack.back();
            if (next < offsets_[block + 1]) {
                const auto child = children_[next++];
                enter_[child] = clock++;
                stack.emplace_back(child, offsets_[child]);
                continue;
            }
            exit_[block] = clock;
            stack.pop_back();
        }
    }

    [[nodiscard]] bool reachable(std::uint32_t block) const {
        return block < enter_.size() && enter_[block] != none;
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
    [[nodiscard]] std::span<const std::uint32_t> children(std::uint32_t block) const {
        return std::span(children_).subspan(offsets_[block], offsets_[block + 1] - offsets_[block]);
    }

private:
    static constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> idom_;
    std::vector<std::uint32_t> offsets_, children_;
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
    EdgeCounts* frequencies = nullptr, bool share_unmeasured = true) {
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
        if (share || !share_unmeasured) break;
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

// Propagate edge probabilities over forward edges. Approximate loop
// amplification once per natural header, capped at six nested loops.
template<class Successors, class Predecessors, class EdgeProbability>
std::vector<std::uint64_t> static_block_frequencies(
    std::size_t count, std::uint32_t entry, const Successors& successors,
    const Predecessors& predecessors, const Dominance& dominance,
    const std::vector<NaturalLoop>& loops, const EdgeProbability& probability) {
    std::vector<bool> header(count);
    for (const auto& loop : loops) header[loop.header] = true;
    // Frequencies in reverse postorder over forward edges; a loop header
    // runs `iterations` times per entry.
    std::vector<std::uint32_t> order;
    {
        std::vector<bool> seen(count);
        std::vector<std::pair<std::uint32_t, std::size_t>> stack{{entry, 0}};
        seen[entry] = true;
        while (!stack.empty()) {
            auto& [block, at] = stack.back();
            if (at < successors(block).size()) {
                const auto successor = successors(block)[at++].value;
                if (successor < count && !seen[successor]) {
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
    std::uint64_t ceiling = branch_certain;
    for (unsigned depth = 0; depth < 6; ++depth) ceiling *= static_loop_iterations;
    std::vector<std::uint64_t> frequency(count);
    for (const auto block : order) {
        std::uint64_t incoming = block == entry ? branch_certain : 0;
        for (const auto& predecessor : predecessors(block)) {
            const auto source = predecessor.value;
            if (source >= count || dominance.dominates(block, source)) continue;
            incoming = std::min(incoming + apply_branch_probability(
                frequency[source], probability(source, block)), ceiling);
        }
        frequency[block] = std::min(
            header[block] ? incoming * static_loop_iterations : incoming, ceiling);
    }
    return frequency;
}

} // namespace cross
