// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/incremental_cache.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_profile.hpp"
#include "middle/assembly.hpp"
#include "target/subtarget.hpp"

#include <map>
#include <mutex>

namespace cross {
class TargetBackend;
namespace native {

class DebugInfo;
struct UnmodeledCacheRead {};

struct PrivateCallSummary {
    std::vector<machine::PhysicalRegisterId> clobbers;
    std::uint16_t kept_bits{};
    // Known extension width of the first integer result register.
    // Zero extension on AArch64, the result type's extension on MIPS.
    std::uint16_t result_width{64};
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

// Why no job of a compilation may use the function caches, or empty.
std::string_view uncached_job(const CompilerOptions&, const Subtarget&, bool shared_output);
// With -fincremental-cache, notes that it has no effect and why.
void note_uncached(const CompilerOptions&, Diagnostics&, std::string_view reason);
// Whether the group may use the function caches; notes a reason of its own.
bool cacheable_functions(const TargetBackend&, const mir::ManagedModule&, const hir::Module&,
                         const Subtarget&, const CompilerOptions&, Diagnostics&);

// Each trial opens its exact native context before launching workers. Records
// stay immutable and their addresses stay stable through the last trial.
class FitFunctionCache {
public:
    // The last trial keeps no results of its own.
    void close() { available_ = 0; }

private:
    friend class FunctionCache;
    using Records = std::map<std::string, std::string, std::less<>>;
    Records* open(std::string_view context);
    std::string_view read(const Records&, std::string_view key);
    void store(Records&, std::string_view key, std::string_view payload);

    std::mutex mutex_;
    std::map<std::string, Records, std::less<>> contexts_;
    std::size_t available_{128 * 1024 * 1024};
};

class FunctionCache {
public:
    FunctionCache(const hir::Module&, const Subtarget&, const CompilerOptions&);
    bool active() const { return directory_ || records_; }
    FunctionKey key(const FunctionInputs&) const;
    std::optional<FunctionResult> evaluate(const FunctionKey&, const hir::Function&, Diagnostics&,
        unsigned char& hit, const std::function<std::optional<FunctionResult>(Diagnostics&)>&) const;
    void report(std::span<const unsigned char> hits) const;

private:
    std::optional<FunctionResult> read(std::string_view key, hir::FunctionId id) const;
    void store(std::string_view key, const FunctionResult&) const;

    incremental::DiskCache disk_;
    incremental::DiskCache::Namespace directory_;
    FitFunctionCache* fit_{};
    FitFunctionCache::Records* records_{};
    bool verify_{};
};

} // namespace native
} // namespace cross
