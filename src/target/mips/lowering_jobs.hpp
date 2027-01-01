// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/native_backend.hpp"
#include "backend/native/call_interfaces.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/function_cache.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/backend.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/function_plan.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_set>
#include <vector>

namespace cross::mips {

namespace detail {

void publish_interface(const native::AllocatedInterface& allocated, native::CallInterface& entry);

using native::AllocatedInterface;

using native::FunctionCache;

using native::FunctionInputs;

using native::FunctionResult;

using native::PrivateCallSummary;

using native::UnmodeledCacheRead;

struct RetryBranchBases {};

// Jobs that each print their function, or take it from the cache if any.
struct PrintedJobs {
    const TargetBackend& backend;
    const FunctionCache* cache;
    native::DebugInfo& debug;
    std::vector<FunctionResult> functions;
    std::vector<unsigned char> hits;
    // Allocated functions that drew on their unit's literal pool, emitted
    // again together once every job has finished.
    std::vector<std::optional<machine::Function>> pooled;
    std::unordered_set<std::uint32_t> hazard_members;
};

struct LoweringGroup {
    explicit LoweringGroup(const std::unordered_set<std::uint32_t>& bases) : branch_bases(bases) {}

    const std::unordered_set<std::uint32_t>& branch_bases;
    std::optional<mir::GroupEffects> effects;
    std::unordered_set<std::uint32_t> called;
    std::vector<std::size_t> positions;
    std::vector<std::size_t> ranks;
    std::vector<std::optional<PrivateCallSummary>> summaries;
};

} // namespace detail

} // namespace cross::mips
