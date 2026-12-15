// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/control_flow.hpp"
#include "common/diagnostic.hpp"
#include "common/workers.hpp"

#include <algorithm>
#include <functional>
#include <numeric>
#include <span>
#include <unordered_map>
#include <vector>

namespace cross::native {

// The caller supplies the serial order and the predecessors whose results
// each job can read. A predecessor after the job in that order (for example
// a recursive call) was unavailable in the serial pipeline as well.
class FunctionJobs {
public:
    explicit FunctionJobs(std::span<const std::size_t> order)
        : order_(order.begin(), order.end()), positions_(order.size()), depths_(order.size()) {
        for (std::size_t position = 0; position < order_.size(); ++position)
            positions_[order_[position]] = position;
    }

    [[nodiscard]] bool precedes(std::size_t predecessor, std::size_t job) const {
        return positions_[predecessor] < positions_[job];
    }

    void depend(std::size_t job, std::size_t predecessor) {
        if (precedes(predecessor, job))
            depths_[job] = std::max(depths_[job], depths_[predecessor] + 1);
    }

    void run(unsigned jobs, Diagnostics& diagnostics,
             const std::function<void(std::size_t, Diagnostics&)>& function,
             const std::function<void(std::span<const std::size_t>)>& publish = {}) const {
        if (!publish && (jobs == 1 || order_.size() < 2)) {
            for (const auto job : order_) function(job, diagnostics);
            return;
        }
        std::vector<std::vector<std::size_t>> layers;
        for (const auto job : order_) {
            const auto depth = depths_[job];
            if (layers.size() <= depth) layers.resize(depth + 1);
            layers[depth].push_back(job);
        }
        std::vector<DiagnosticBuffer> buffers(order_.size());
        for (const auto& layer : layers) {
            run_jobs(layer.size(), jobs, [&](std::size_t index) {
                const auto job = layer[index];
                Diagnostics local(diagnostics, buffers[job]);
                function(job, local);
            });
            if (publish) publish(layer);
        }
        for (const auto job : order_) buffers[job].replay(diagnostics);
    }

private:
    std::vector<std::size_t> order_;
    std::vector<std::size_t> positions_;
    std::vector<std::size_t> depths_;
};

// Map source function IDs to dense job indices. Calls outside the group
// have no job. Visit direct edges in selection order, including tail calls.
class DirectCalls {
public:
    explicit DirectCalls(std::size_t count) : edges_(count) {}

    void define(std::uint32_t function, std::size_t index) {
        indices.emplace(function, index);
    }
    void call(std::size_t caller, std::uint32_t callee) {
        const auto it = indices.find(callee);
        if (it != indices.end()) edges_[caller].push_back({static_cast<std::uint32_t>(it->second)});
    }

    [[nodiscard]] FunctionJobs callee_first() const {
        std::vector<std::size_t> order;
        std::vector<bool> visited(edges_.size());
        const auto visit = [&](auto& self, std::size_t index) -> void {
            if (visited[index]) return;
            visited[index] = true;
            for (auto callee : edges_[index]) self(self, callee.value);
            order.push_back(index);
        };
        for (std::size_t index = 0; index < edges_.size(); ++index) visit(visit, index);
        FunctionJobs work(order);
        for (const auto caller : order)
            for (auto callee : edges_[caller]) work.depend(caller, callee.value);
        return work;
    }

    [[nodiscard]] std::vector<bool> recursive() const {
        const auto component = strongly_connected_components(edges_.size(),
            [&](auto index) -> const auto& { return edges_[index]; });
        std::vector<bool> result(edges_.size());
        for (std::size_t i = 0; i < edges_.size(); ++i)
            for (auto callee : edges_[i])
                if (component[i] == component[callee.value]) result[i] = true;
        return result;
    }

    std::unordered_map<std::uint32_t, std::size_t> indices;

private:
    struct Index { std::uint32_t value; };
    std::vector<std::vector<Index>> edges_;
};

inline void run_function_jobs(std::size_t count, unsigned jobs, Diagnostics& diagnostics,
                              const std::function<void(std::size_t, Diagnostics&)>& function) {
    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), 0);
    FunctionJobs(order).run(jobs, diagnostics, function);
}

} // namespace cross::native
