// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Discriminators for line tables and sample profiles, and the block counts
// that a sample profile (-fprofile-sample-use) gives a function.

#include "common/branch_probability.hpp"
#include "common/sample_profile.hpp"
#include "middle/mir.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cross::mir {

void assign_sample_probes(ManagedModule& module, const hir::Module& hir_module,
                          const Subtarget& subtarget, const CompilerOptions& options);
// Gives functions that changed since the capture the counts of the probes
// whose code is still the same.
void match_stale_probes(ManagedModule& module);
// Complete line IDs after internalization and discard stale line records.
void prepare_sample_lines(ManagedModule& module, hir::Module& hir_module,
                          const CompilerOptions& options, Diagnostics& diagnostics);
void validate_sample_probes(const ManagedModule& module, Diagnostics& diagnostics, bool verbose);

[[nodiscard]] const sample::Record* sample_record(const ManagedModule& module,
                                                  const ManagedFunction& function,
                                                  const hir::Module& hir_module);
[[nodiscard]] std::uint64_t sample_working_set_count(const ManagedModule& module, unsigned permille);

// Gives the code of each block a discriminator that tells it from the other
// blocks of its function on the same written line, in block order: zero in
// the first block, then one, two, and so on, counted apart within each
// inlined call. The function's declaration line starts at one, as code
// placed at the function's own location, such as its prologue, has zero.
// The line table writes them (-g) and sample_block_counts reads a profile by
// them, so both number the same MIR alike.
void assign_discriminators(ManagedFunction& function);
void assign_discriminators(ManagedModule& module, unsigned jobs = 1);

// The execution count of each block of `function`, by position, from the
// module's sample profile: a block counts the largest count among the keys
// of its values and terminator, a value of inlined code reading the record
// of its call, and infer_block_counts gives the blocks without one theirs.
// Code of a call that the profiled program did not inline reads the
// callee's own record, scaled from the callee's entries to the call's
// count, and a line without a count of its own on which the profiled
// program inlined calls counts their entries. Empty without a profile or a
// record of the function. For a provisional CFG, renumber the lines
// locally without publishing new discriminators in the MIR.
[[nodiscard]] std::vector<sample::BlockCount> sample_block_counts(
    const ManagedModule& module, const ManagedFunction& function,
    const hir::Module& hir_module, bool renumber = false);

// Source paths marked by a statement or a jump to a label.
struct PathHint {
    BlockId block;
    SourceLocation location;
    bool likely;
};
void apply_path_hints(ManagedFunction& function, std::span<const PathHint> hints,
                      Diagnostics& diagnostics);

// The programmer's expectation after looking through comparisons and negation.
[[nodiscard]] std::optional<bool> expected_condition(const ManagedFunction& function, ValueId id);

// Probability of a true scalar condition before a select becomes a branch.
[[nodiscard]] std::uint64_t condition_probability(const ManagedFunction& function,
                                                   ValueId condition);

// Predictions for two-way branches, indexed by the source block.
[[nodiscard]] std::vector<std::optional<BranchPrediction>> predict_branches(
    const ManagedFunction& function, const hir::Module& module);

// The blocks that run only after a branch went against an explicit
// expectation, a cold or non-returning call, or a trap.
[[nodiscard]] std::vector<bool> rare_blocks(const ManagedFunction& function, const hir::Module& module);

// Estimate a zero test reached from the two distinct exits of a loop:
// exhaustion of the counter, or an early exit after its nonzero test.
[[nodiscard]] std::optional<std::uint64_t> loop_exit_retest_probability(
    const ManagedFunction& function, BlockId block);

// How often each block of `function` runs, by position: sample_block_counts
// where the profile counts the function's entry, otherwise
// static_block_frequencies' estimate with the entry weighing `entry` and
// the shared loop iteration estimate.
[[nodiscard]] std::vector<std::uint64_t> block_frequencies(
    const ManagedModule& module, const ManagedFunction& function,
    const hir::Module& hir_module, std::uint64_t entry);

// How often the module's sample profile says that the direct call `call`
// of `function` ran, read as sample_block_counts reads its block (the
// call's line, or the callee's own record for code of a call that the
// profiled program did not inline; Record::calls_on); zero when its line
// never ran. Nullopt without a profile, a record of the function, or
// where the inlined code around the call has no record.
[[nodiscard]] std::optional<std::uint64_t> sampled_call_count(
    const ManagedModule& module, const ManagedFunction& function,
    const ManagedValue& call, const hir::Module& hir_module);

// What the sample profile records of the function's own body, if anything.
[[nodiscard]] const sample::Record* sampled_record(
    const ManagedModule& module, hir::FunctionId function, const hir::Module& hir_module);

// The function of the module that an indirect call reached most often while
// the sample profile was taken, how often it did, and how often the call ran.
struct SampledTarget {
    hir::FunctionId callee;
    std::uint64_t count{};
    std::uint64_t total{};
};

class SampledTargets {
public:
    SampledTargets(const ManagedModule& module, const hir::Module& hir_module);
    [[nodiscard]] std::optional<SampledTarget> operator()(const ManagedFunction& function,
                                                          const ManagedValue& call) const;

private:
    const ManagedModule& module_;
    const hir::Module& hir_module_;
    // Functions by the names that call targets use.
    std::unordered_map<std::string_view, hir::FunctionId> functions_;
};

} // namespace cross::mir
