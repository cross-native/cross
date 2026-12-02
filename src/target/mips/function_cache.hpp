// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/incremental_cache.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_profile.hpp"
#include "target/mips/native_backend.hpp"

#include <map>

namespace cross::mips::detail {

struct PrivateCallSummary {
    std::vector<machine::PhysicalRegisterId> clobbers;
    std::uint16_t kept_bits{};
    friend bool operator==(const PrivateCallSummary&, const PrivateCallSummary&) = default;
};

// Snapshot after all earlier eligible direct callees have published.
struct FunctionInputs {
    const mir::ManagedFunction& body;
    const hir::Module& hir;
    const Subtarget& target;
    const CompilerOptions& options;
    const mir::GroupEffects* effects;
    bool called;
    std::vector<sample::BlockCount> counts;
    std::map<std::uint32_t, std::optional<PrivateCallSummary>> callees;
};

struct FunctionKey {
    std::string bytes;
    std::set<std::uint32_t> functions, objects;
};

// The native contribution to --print-call-interfaces. Propagated constants
// and address-taking are produced again by the current middle end.
struct AllocatedInterface {
    bool private_layout{};
    std::vector<std::string> kept;
    friend bool operator==(const AllocatedInterface&, const AllocatedInterface&) = default;
};

struct FunctionResult {
    mir::FunctionAssembly assembly;
    std::optional<PrivateCallSummary> summary;
    AllocatedInterface interface;
};

class FunctionCache {
public:
    FunctionCache(const hir::Module&, const Subtarget&, const CompilerOptions&);
    bool active() const { return static_cast<bool>(directory_); }
    bool verify() const { return verify_; }
    FunctionKey key(const FunctionInputs&) const;
    std::optional<FunctionResult> read(std::string_view key, hir::FunctionId id) const;
    void store(std::string_view key, const FunctionResult&) const;

private:
    incremental::DiskCache disk_;
    incremental::DiskCache::Namespace directory_;
    bool verify_{};
};

} // namespace cross::mips::detail
