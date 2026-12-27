// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <chrono>
#include <memory>
#include <unordered_map>

namespace cross::mir {

struct GroupEffects;
struct BorrowedFields;

// One fitter owns this cache. Its target, data initializers, profile and
// resolved options are fixed within each kind of trial and cleanup.
class FitCache {
public:
    FitCache(const CompilerOptions& options, const Subtarget& target,
             const ManagedModule& managed, const data::Module& data,
             const std::shared_ptr<const sample::Profile>& profile);
    ~FitCache();

    // The `last` trial takes the results it finds and keeps none of its own.
    void trial(std::uint64_t allowance, bool probe = false, bool last = false);

    struct OriginalInlinePrices {
        std::optional<std::size_t> body;
        std::unordered_map<std::uint32_t, std::size_t> calls;
    };
    std::vector<OriginalInlinePrices> inline_prices;

    class Observation {
    public:
        Observation() = default;
        Observation(FitCache& cache, std::string_view phase,
                    const ManagedModule& module, const hir::Module& hir);
        ~Observation();
        Observation(const Observation&) = delete;
        Observation& operator=(const Observation&) = delete;
    private:
        FitCache* cache_{};
        std::string_view phase_;
        std::size_t fingerprint_{};
        std::chrono::steady_clock::time_point start_;
    };

    struct Passes {
        FitCache& cache;
        const hir::Module& hir;
        const GroupEffects* effects{};
        std::string_view phase;
        bool cleanup{};
        const BorrowedFields* borrowers{};
    };

    bool run(const Passes& inputs, ManagedModule& module, unsigned jobs, bool serial,
             std::size_t first, const std::function<bool(ManagedFunction&)>& run);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace cross::mir
