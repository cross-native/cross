// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/incremental_cache.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_profile.hpp"
#include "middle/raw_mir.hpp"
#include "target/subtarget.hpp"

#include <map>

namespace cross {
class TargetBackend;
namespace native {

class DebugInfo;
struct UnmodeledCacheRead {};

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
    std::set<std::uint32_t> functions, objects, labels, signatures;
    void append(std::string_view extra);
    void append(const std::map<std::uint32_t, std::optional<PrivateCallSummary>>& summaries);

    struct ReadScope {
        explicit ReadScope(const FunctionKey&);
        ~ReadScope();
        hir::EntityReads reads;
        hir::EntityReads* outer;
    };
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

bool cacheable_functions(const TargetBackend&, const mir::ManagedModule&, const Subtarget&,
                         const CompilerOptions&, const DebugInfo&);

class FunctionCache {
public:
    FunctionCache(const hir::Module&, const Subtarget&, const CompilerOptions&);
    bool active() const { return static_cast<bool>(directory_); }
    FunctionKey key(const FunctionInputs&) const;
    std::optional<FunctionResult> evaluate(const FunctionKey&, const hir::Function&, Diagnostics&,
        unsigned char& hit, const std::function<std::optional<FunctionResult>(Diagnostics&)>&) const;
    void report(std::span<const unsigned char> hits) const;

private:
    std::optional<FunctionResult> read(std::string_view key, hir::FunctionId id) const;
    void store(std::string_view key, const FunctionResult&) const;

    incremental::DiskCache disk_;
    incremental::DiskCache::Namespace directory_;
    bool verify_{};
};

} // namespace native
} // namespace cross
