// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "middle/mir.hpp"

#include <span>
#include <unordered_map>

namespace cross::mir {

// Values live across the call, excluding constants and rematerializable
// addresses. Wide counts the integer and pointer values over 32 bits.
struct CallLiveness {
    ValueId call;
    std::optional<hir::FunctionId> callee;
    unsigned live{};
    unsigned wide{};
    unsigned floating{};
    std::uint64_t frequency{1};
    BlockId block;
    bool returning{};
};

struct CallSite : CallLiveness {
    std::size_t caller;
};

struct CallPressure {
    std::vector<std::vector<CallLiveness>> calls_of;
    std::vector<std::vector<CallSite>> sites_of;

    CallPressure(const ManagedModule& managed, const hir::Module& module,
                 const std::unordered_map<std::uint32_t, std::size_t>& indices,
                 bool size_goal);
};

// Charge a fixed caller for its frame once per entry (once for size).
std::uint64_t entry_runs(const ManagedModule& managed, const hir::Module& module,
                         const ManagedFunction& body, std::span<const CallSite> sites,
                         bool size_goal);

} // namespace cross::mir
