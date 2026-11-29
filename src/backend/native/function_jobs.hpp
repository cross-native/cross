// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"
#include "common/workers.hpp"

#include <algorithm>
#include <functional>
#include <numeric>
#include <span>
#include <vector>

namespace cross::native {

// The caller supplies the serial order and the predecessors whose results
// each job can read. A predecessor after the job in that order (for example
// a recursive call) was unavailable in the serial pipeline as well.
class FunctionJobs {
public:
    explicit FunctionJobs(std::span<const std::size_t> order)
        : order_(order), positions_(order.size()), depths_(order.size()) {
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
             const std::function<void(std::size_t, Diagnostics&)>& function) const {
        if (jobs == 1 || order_.size() < 2) {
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
        }
        for (const auto job : order_) buffers[job].replay(diagnostics);
    }

private:
    std::span<const std::size_t> order_;
    std::vector<std::size_t> positions_;
    std::vector<std::size_t> depths_;
};

inline void run_function_jobs(std::size_t count, unsigned jobs, Diagnostics& diagnostics,
                              const std::function<void(std::size_t, Diagnostics&)>& function) {
    std::vector<std::size_t> order(count);
    std::iota(order.begin(), order.end(), 0);
    FunctionJobs(order).run(jobs, diagnostics, function);
}

} // namespace cross::native
