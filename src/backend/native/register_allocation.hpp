// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/register_file.hpp"

#include <span>
#include <unordered_map>
#include <unordered_set>

namespace cross::native {

enum class AllocationPriority { Weight, Degree };

// What a value that crosses calls costs in a register they clobber, a save
// and a restore at each call, against its frame home, a reload at each use:
// its uses and calls, and with Weight priority the summed block frequencies
// of its uses and calls and the highest frequency of a use.
struct CallSplitCosts {
    std::size_t uses{}, calls{};
    std::uint64_t use_weight{}, hottest_use{}, call_weight{};
};

// When an address formed by two instructions that gets no register is formed
// again at its reads, instead of its store to a home and the reloads: never,
// where that takes no more instructions, or no more executed ones, or always.
enum class AddressRecipes { None, Fewer, FewerExecuted, Always };

struct RankedEndpoint {
    std::uint16_t unit{};
    unsigned priority{}; // Higher priorities take precedence among legal colors.
    // Reserve the selected endpoint for legal, noninterfering copy partners.
    bool reserve_affinities{};
};

struct CallSavePrices {
    unsigned save, split, paired_split;
    unsigned link{}; // Link save avoided when the whole path becomes frameless.
};

struct AllocationPolicy {
    // Compare the weighted cost of definitions and uses before degree.
    // Retry with cost per live point if pressure leaves values without colors.
    bool prioritize_spill_cost{};
    // Bytes of colored spill and save storage priced as one cold access.
    unsigned frame_cost_unit{};
    // Build and price complete PHI copies. An exchange takes the copy
    // width and a physical storage ID. Zero means it needs a temporary.
    std::function<unsigned(unsigned, std::uint32_t)> parallel_exchange_cost;
    // When nonzero for a value, compare static copy bytes with save and split bytes.
    std::function<unsigned(std::uint32_t)> copy_move_bytes;
    AllocationPriority priority{AllocationPriority::Weight};
    bool evict{};
    // With degree priority, a value that its color would split around its
    // calls takes a color that crosses them intact from neighbors whose
    // splits cost less (AllocationValue::split_weight).
    bool evict_splits{};
    SelectConstraints constraints;
    bool enabled{true};
    InstructionPredicate is_phi;
    bool copy_affinities{true};
    bool coalesce_colored_copies{};
    // Among equal registers, leave those that a neighbor reaches or leaves by
    // a copy, such as a parameter's.
    bool leave_wanted_registers{};
    // Recolor forwarding joins when that reduces static and weighted copies.
    bool price_loop_phi_copies{};
    // Exchange registers between values after the coloring, by executed
    // accesses to memory at speed goals and by their number at size goals.
    // Not for a target that needs a spare register to reach a home.
    enum class Exchange : std::uint8_t { None, Size, Speed } exchange{};
    // Price loop state and call splits by path and retain repeated
    // reloads in colors already paid for by the function.
    bool price_loop_spills{};
    // Fill a load delay with arithmetic using an earlier reload.
    bool schedule_reloads{};
    // Split a cached spill at intervening register pressure on each path.
    bool split_reload_regions{};
    // Around calls prefer fewer saves to saves that run less often.
    bool fewer_saves{};
    // The target's PHI, if values that sleep through a loop can lend their
    // registers to spilled values of the loop.
    machine::TargetOpcodeId lending_phi{};
    // Whether what a loop forms again at each turn moves in front of it as
    // well, into a register that is free all through the loop.
    bool loop_constants{};
    // With weight priority, prefer an invariant dispatch table base.
    bool prioritize_dispatch_base{};
    // At speed, try to keep dispatch values in registers. Price the
    // serialized load in units of a spill access. Zero disables the trial.
    unsigned dispatch_load_cost{};
    // Retain simultaneous values even when their only storage is a stack home.
    bool stack_home_interference{};
    // Track fixed operands of selected, block-local transport sequences.
    bool track_fixed_operands{};
    // Read the registers that a naked body binds in place.
    bool read_bound_registers{};
    // Recipes may only read physical registers whose values are invariant.
    InstructionPredicate is_rematerializable;
    // Instructions in the expansion of a single selected recipe at speed.
    std::function<unsigned(const machine::Instruction&)> recipe_instructions;
    // Recipes of two instructions, the second of which reads only the first.
    AddressRecipes address_recipes{AddressRecipes::None};
    // Prefer a recipe at its reads even if a call-preserved color fits.
    std::function<bool(const machine::Instruction&, const CallSplitCosts&)> rematerialize_across_calls;
    // The uses whose register an instruction's result preferably shares,
    // as an operation that copies one of them into its result first.
    std::function<std::vector<std::size_t>(const machine::Instruction&)> preferred_uses;
    std::function<unsigned(const DenseSet&, std::uint16_t)> save_cost;
    // With weight priority, price a new save against the first or
    // second transfer of a pair around a clobbering call.
    std::function<CallSavePrices(const DenseSet&, std::uint16_t)> call_save_prices;
    // With degree priority, price fresh saves and call splits.
    bool price_register_saves{};
    bool amortize_register_saves{};
    // Prefer a call split that costs less than opening a new frame save.
    std::function<bool(std::uint32_t, RegisterCandidate)> cheaper_split;
    // Additional cost of withdrawing a save from the tentative coloring.
    std::function<std::uint64_t(std::span<const std::optional<machine::PhysicalRegisterId>>,
                                std::uint16_t, std::uint64_t)> save_benefit;
    // Prefer cheaper physical encodings when other color costs tie.
    std::function<unsigned(std::uint32_t, RegisterCandidate)> encoding_cost;
    // Whether to split around calls at the initial price. Dispatch
    // retries can reconsider a color preserved by a subset of the calls.
    std::function<bool(const CallSplitCosts&)> call_split;
    bool keep_region_reloads{};
    // Limit full interference rebuilds per reload scope. Zero keeps
    // the function-size budget.
    unsigned reload_trials{};
    // With degree priority, what splitting a value around the calls that
    // change a color costs, in the target's weighted frame accesses: the
    // colors that split it are tried cheapest first, and evict_splits takes
    // any color that costs less. Without it every split color costs the
    // value's split_weight, that of a color all its calls change.
    std::function<std::uint64_t(std::uint32_t, RegisterCandidate)> split_cost;
    std::function<std::vector<RankedEndpoint>(std::uint32_t)> ranked_endpoints;
    // The target will insert a copy when these destructive forms cannot
    // share a register. Each pair names a definition and a use.
    std::function<std::vector<machine::OperandTie>(const machine::Instruction&)> destructive;
};
struct AllocationValue {
    std::vector<RegisterCandidate> candidates;
    std::vector<std::uint32_t> neighbors, affinities, backedges;
    std::vector<std::uint32_t> operand_affinities, forward_phis;
    std::vector<std::uint16_t> endpoints;
    std::vector<RankedEndpoint> ranked_endpoints;
    std::vector<std::uint32_t> destructive;
    std::vector<std::size_t> calls;
    DenseSet forbidden;
    // Weight priority ranks definitions and uses at block frequencies.
    // The split test compares the sum and maximum use frequencies with
    // the frequency of crossed calls. A dispatch PHI input can have a
    // lower incoming-edge frequency for this test.
    std::uint64_t weight{}, use_weight{}, call_weight{}, hottest_use{};
    // What splitting the value around the calls it crosses costs, in the
    // target's weighted frame accesses; zero when the target does not say.
    std::uint64_t split_weight{}, spill_cost{};
    std::size_t length{}, uses{};
    // How many arms of a dispatch share the length. Each pass takes one.
    std::size_t arms{1};
    bool active{}, unspillable{}, rematerializable{}, dispatch_priority{};
    // The instructions that form the value again at a read, if it needs no
    // home without a register.
    std::optional<unsigned> formation;
    // Cost of going to the home, in the units save_cost uses.
    std::optional<std::uint64_t> fresh_save_budget;
};
struct AllocationCall {
    std::size_t block{}, instruction{};
    CallPreservation preservation;
};
struct CopyEndpoint {
    std::optional<std::uint32_t> value;
    std::uint32_t physical{};
};
struct AllocationMove {
    CopyEndpoint source, target;
    unsigned bits{};
};
struct AllocationCopyEdge {
    std::uint64_t weight{1};
    bool critical{};
};
struct AllocationHomeEffect {
    std::vector<machine::VirtualRegisterId> triggers;
    DenseSet units;
    LiveSet affected;
};
struct AllocationProblem {
    std::vector<AllocationValue> values;
    std::vector<AllocationCall> calls;
    // Exclusions from selected reservations and fixed operands, also included in forbidden.
    std::vector<DenseSet> reservations;
    MachineLiveness live;
    std::vector<std::vector<AllocationMove>> copies;
    std::vector<AllocationCopyEdge> copy_edges;
    std::vector<std::vector<std::size_t>> copies_of;
    std::vector<AllocationHomeEffect> home_effects;
    [[nodiscard]] bool needs_call_split(std::uint32_t id, RegisterCandidate color, unsigned bits) const;
};
struct AllocationResult {
    bool valid{true};

};

[[nodiscard]] DenseSet required_allocation_homes(const machine::Function& function);
// Optional indexed block frequencies for loop spills. Spill rewriting
// preserves the CFG, so all rounds can use the same estimates.
[[nodiscard]] AllocationProblem build_allocation_problem(const machine::Function& function,
    const RegisterFile& file, const AllocationPolicy& policy,
    const std::vector<bool>& spilled = {}, const std::vector<bool>& unspillable = {},
    std::span<const std::uint64_t> frequencies = {});
[[nodiscard]] std::vector<std::optional<std::uint32_t>> color_spill_homes(
    const machine::Function& function, const AllocationProblem& problem,
    std::vector<std::uint32_t> spill_order, std::uint32_t base, bool weight_edge_copies);

// With home operands a read can cost less than a separate load. The
// target prices all three in the same units and supplies the legal
// register classes and constraints through the allocation policy.
struct HomeLoanCosts {
    unsigned read, load, store;
    // A target that already delays restores past calls until the
    // register is read cannot count them as savings inside a loop.
    bool deferred_call_reloads{};
};
void lend_home_registers(machine::Function& function, const RegisterFile& file, const CallPreservation& own,
    const AllocationPolicy& policy, const AllocationProblem& colored, HomeLoanCosts costs);

// Gives the two sides of PHI and ordinary copies, and a result and the input
// it overwrites, one register where the colors of the others allow it, those
// of the block with the greatest weight first.
void recolor_copies(machine::Function& function, const RegisterFile& file, const CallPreservation& own,
                    const AllocationPolicy& policy, const AllocationProblem& problem,
                    std::span<const std::uint64_t> weights);
[[nodiscard]] std::size_t color_registers(machine::Function& function,
    const RegisterFile& file, const CallPreservation& own, const AllocationPolicy& policy,
    const AllocationProblem& problem);
// Reconcile the initial coloring with scratch writes activated by home operands.
// If supplied, withdrawal_bank is the disjoint register class to retry after
// the whole-function rounds, preserving assignments in other classes.
void settle_home_register_effects(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const AllocationPolicy& policy, AllocationProblem& problem,
    std::optional<std::uint16_t> withdrawal_bank = {});
[[nodiscard]] AllocationResult allocate_registers(machine::Function& function,
    const RegisterFile& file, const CallPreservation& own, const AllocationPolicy& policy,
    Diagnostics& diagnostics);

// The values whose color, or home register (color_home_registers), a call
// they cross changes, which the call then lists as live across it.
[[nodiscard]] DenseSet mark_call_splits(machine::Function& function,
    const AllocationProblem& problem, std::span<const std::uint32_t> order = {});

// Split values saved on all paths to a call. A definition, including a
// loop PHI, invalidates a store of the previous value.
using CallHomeSet = std::unordered_set<std::uint32_t>;
using SavedCalls = std::unordered_map<const machine::Instruction*, CallHomeSet>;
// The values a call saves: of those that share a register, and so hold the
// same bits, the widest. A narrower reload would clear the rest of it.
[[nodiscard]] std::vector<machine::Register> saved_values(const machine::Function& function, const machine::Instruction& call);
[[nodiscard]] SavedCalls saved_calls(const machine::Function& function);
[[nodiscard]] CallHomeSet kept_in_home(const machine::Function& function,
    const machine::Block& block, std::size_t call_index);

// Keep the original definitions while the target rewrites the call blocks.
// Targets choose which values can be reconstructed and name each new result.
class CallSplitRecipes {
public:
    CallSplitRecipes(const machine::Function& function, const InstructionPredicate& eligible);
    [[nodiscard]] std::optional<machine::Instruction> restore(
        std::uint32_t id, machine::Register destination, const machine::Instruction& call) const;

private:
    std::unordered_map<std::uint32_t, machine::Instruction> recipes_;
};

// What a value without a color costs in the target's weighted cycles: in its
// frame home, or no value when it keeps that home; and with `home`, one
// register of another class that `transfer` reaches, as its home, or no
// value when it may not live there. `taken` learns each home chosen.
struct HomeRegisterPolicy {
    InstructionPredicate is_phi;
    std::function<std::optional<std::uint64_t>(std::uint32_t)> frame_cost;
    std::function<std::optional<std::uint64_t>(std::uint32_t, RegisterCandidate,
                                               const RegisterTransfer&)> register_cost;
    std::function<void(std::uint32_t, RegisterCandidate)> taken;
};

// Gives values without a color a register of another class as their home
// (GCC's spill classes), where the register file declares a transfer for
// their class and width, the register is free over their whole range (no
// neighbor holds it as a color or a home, and the problem does not forbid
// it), and it costs less than their frame home. Values that PHI edges connect
// take one register together where they can. The values whose frame homes
// cost most choose first, each taking its cheapest register. Returns how
// many took one.
std::size_t color_home_registers(machine::Function& function, const RegisterFile& file,
    const AllocationProblem& problem, const HomeRegisterPolicy& policy);

// The memory view names slots by virtual register ID unless home maps
// the target's virtual registers directly to their spill slots.
// With `phi_copies_by_value`, the target orders the PHI copies of each edge
// by value, so that a PHI's result shares no cell with a value that another
// PHI of its block takes.
void color_home_slots(machine::Function& function, const machine::Function& memory,
    const std::vector<bool>& used, const InstructionPredicate& is_phi,
    bool phi_copies_by_value = false, const LivenessIdentity& home = {});

void add_callee_save(machine::Function& function, machine::Register saved,
    std::string name = {});

// Lower verified parallel copies before assembly emission. Break register
// cycles with a free temporary or, failing that, the target's exchange.
using RegisterSwap = std::function<std::vector<machine::Instruction>(machine::Register,
    machine::Register, const machine::Instruction&)>;
[[nodiscard]] bool materialize_phi_copies(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const InstructionPredicate& is_phi, const RegisterSwap& swap,
    Diagnostics& diagnostics);
void physicalize_registers(machine::Function& function);

} // namespace cross::native
