// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/control_flow.hpp"
#include "common/options.hpp"
#include "middle/machine_ir.hpp"

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace cross { class Subtarget; }

namespace cross::native {

// Selection exposes copies, repeated encodable expressions, repeated loads,
// and dead definitions on every target. The common algorithms own SSA use
// rewriting and block-local availability; targets provide only instruction
// eligibility and storage constraints through typed predicates.
using MachineInstructionPredicate =
    std::function<bool(const machine::Instruction&)>;
using MachineRegisterPredicate = std::function<bool(const machine::Register&)>;
using MachineBlockPredicate = std::function<bool(machine::BlockId)>;

// After physicalization, aliases share an id.
struct PhysicalCopyPolicy {
    unsigned unit_count{}; // Track the units below this id.
    // Transfers one whole unit with no other effects.
    MachineInstructionPredicate full_copy{};
    // An opaque write or internal control flow that defs and clobbers
    // cannot describe.
    MachineInstructionPredicate barrier{};
    // Writes the low word of its input and zeros above it.
    MachineInstructionPredicate extending_copy{};
    // Writes nothing: its defs only name what its registers hold.
    MachineInstructionPredicate marker{};
    // Its expansion also overwrites the registers it reads.
    MachineInstructionPredicate consumes{};
    // Drops a repeated copy. Without it the copy's use becomes its def,
    // which lowers to zero words.
    std::function<void(machine::Instruction&)> elide{};
};
void elide_redundant_physical_copies(machine::Function& function, const PhysicalCopyPolicy& policy);

// Absorb a sole user's immediate into an allocated stack address. The
// target checks the displacement in its final frame layout.
void fold_frame_offsets(machine::Function& function, machine::TargetOpcodeId address,
                        machine::TargetOpcodeId add, machine::TargetOpcodeId subtract,
                        const MachineInstructionPredicate& is_phi,
                        const std::function<bool(const machine::StackSlot&, std::int32_t,
                                                 std::int32_t)>& encodable);

struct SpillAccess {
    machine::StackSlotOperand home;
    machine::Register value;
    bool load{};
};

// The target recognizes exact scalar spill accesses with virtual operands
// that already have colors, and accounts for every
// write to a stored register or home, including implicit staging and aliases.
struct SpillForwardingPolicy {
    std::function<std::optional<SpillAccess>(const machine::Instruction&)> access;
    std::function<bool(const machine::Instruction&, const SpillAccess&)> invalidates;
    // Optional recognition of an implicit scalar reload. The stored source
    // must also be safe from the instruction's internal staging writes.
    std::function<bool(const machine::Instruction&, machine::Register,
                       const SpillAccess&)> implicit_reload;
    // Includes reads as well as writes to the register's physical units.
    std::function<bool(const machine::Instruction&, machine::Register)> touches;
};

// What a target tells the reuse of held constants, after allocation: which
// instructions form a constant from no register, which are PHIs, and the
// physical units of a register, virtual or physical. An instruction's defs
// and clobbers name every register it writes.
struct HeldConstantPolicy {
    MachineInstructionPredicate is_constant;
    MachineInstructionPredicate is_phi;
    std::function<void(machine::Register, const std::function<void(std::size_t)>&)> units;
    // As LoopConstantPolicy::is_unchanging.
    MachineInstructionPredicate is_unchanging{};
};

// Drops a constant that another one formed before on every path, when a
// register keeps that one at each place that reads the dropped one: late
// rematerialization and the constants of comparisons and floating operands
// often repeat what a register still holds. No assignment changes, and no
// reader that needed no move gets one.
[[nodiscard]] bool reuse_held_constants(machine::Function& function, const HeldConstantPolicy& policy);

// Replace reloads by allocated copies when the same stored value survives
// on every incoming path. No register assignment or frame access is added.
[[nodiscard]] bool forward_spill_loads(
    machine::Function& function, const SpillForwardingPolicy& policy);

// Estimated transfers saved by laying a guarded arm between its branch
// and their shared continuation. A target can discount work that its
// transfer instruction already performs in the other orientation.
struct GuardedArmFallthroughs {
    std::uint64_t entry;
    std::uint64_t exit;
};
using PriceGuardedFallthroughs = std::function<void(
    const machine::Block&, const machine::Block&, const machine::Block&, GuardedArmFallthroughs&)>;

// How many operations a block issues without a jump at its end, and how
// many a line of the instruction cache holds (zero to ignore the cache).
struct SkippedCode {
    std::function<std::size_t(const machine::Block&)> operations;
    std::size_t line{};
};

// Where dispatch_copies will put its copies, before the instructions are
// final. A block in a loop that mostly goes on to a computed jump, or to a
// short path of plain jumps to one, that others share takes a copy in place
// of its own last jump. Nothing else needs to follow such a block, and its
// other way out should take the conditional branch.
class DispatchPaths {
public:
    // BUDGET is that of dispatch_copies. PHIs cost nothing.
    DispatchPaths(const machine::Function& function, unsigned budget,
                  const MachineInstructionPredicate& is_phi = {});
    [[nodiscard]] bool copied(machine::BlockId from, machine::BlockId to) const;
    // Whether FROM ends in a copy.
    [[nodiscard]] bool ends(machine::BlockId from) const;
private:
    const machine::Function& function_;
    std::vector<bool> repeated_, cyclic_;
    EdgeCounts odds_;
};

struct LayoutPolicy {
    // Which blocks keep their place.
    MachineBlockPredicate keeps_place{};
    // A conditional back edge joins only after every forward edge, so a
    // loop's chain starts at its header and its latch branches back once. A
    // target whose emitter places a non-fallthrough edge's PHI copies inline
    // after the branch (MIPS) asks for it.
    bool late_conditional_back_edges{};
    std::function<std::optional<machine::BlockId>(const machine::Block&, const EdgeCounts&)>
        preferred_fallthrough{};
    // A target can still speculate work or insert copies on these edges.
    bool price_guarded_arms{true};
    PriceGuardedFallthroughs price_fallthroughs{};
    SkippedCode skipped{};
    // On a target that calls dispatch_copies.
    const DispatchPaths* dispatches{};
};

// Forms hot fallthrough traces and rotates canonical test-first loops in
// layout only. The CFG and SSA edges remain unchanged.
[[nodiscard]] bool schedule_block_layout(
    machine::Function& function, OptimizationGoal goal = OptimizationGoal::Speed,
    const LayoutPolicy& policy = {});

// Reorders the blocks of LAYOUT to reduce the number of jumps with a
// matching of blocks to the SUCCESSORS that follow them, grown from the given
// order by augmenting paths. A block without a follower ends a chain; chains
// keep the order of their first blocks. The first block stays first.
[[nodiscard]] std::vector<machine::BlockId> fewest_jumps(
    std::span<const machine::BlockId> layout,
    const std::function<std::vector<machine::BlockId>(machine::BlockId)>& successors);

// Match direct branches to fallthrough successors before slot scheduling
// and branch relaxation. Leave addressable and partitioned layouts alone.
[[nodiscard]] bool compact_fallthroughs(machine::Function& function);

// In issue units, zero when the tuning CPU or optimization goal
// does not benefit from distinct computed jump sites.
[[nodiscard]] unsigned dispatch_budget(
    const machine::Function& function, const Subtarget& subtarget, const CompilerOptions& options);

// The final jump may be the terminator itself or a selected instruction
// immediately before the logical terminator. Prefix costs are in half
// operations. An absent price forbids duplication.
struct DispatchPolicy {
    machine::TargetOpcodeId direct;
    machine::TargetOpcodeId indirect;
    unsigned trailing;
    std::function<std::optional<unsigned>(const machine::Instruction&)> prefix_cost;
    // Targets that can copy guarded switch paths invert a selected test
    // to put the continuation on its fallthrough.
    void (*invert)(machine::Instruction&){};
};

struct DispatchCopy {
    machine::BlockId source;
    std::vector<machine::BlockId> path;
};

// Replace only a final direct jump, after the edge's allocated copies.
// The target materializes the selected sites before branch relaxation.
[[nodiscard]] std::vector<DispatchCopy> dispatch_copies(
    const machine::Function& function, const Subtarget& subtarget,
    const CompilerOptions& options, const DispatchPolicy& policy);

// Materialize the sites on targets with a single-word indirect branch
// and a zero opcode for fallthrough. Run before branch relaxation.
void duplicate_dispatch_paths(machine::Function& function, const Subtarget& subtarget,
                              const CompilerOptions& options, const DispatchPolicy& policy);

// Finish the layout after PHI copies have been planned. Put the latch at
// the end of a contiguous loop when its back edge and the new fallthrough
// need no edge-specific instructions.
void rotate_copy_free_latches(machine::Function& function);

// What a target tells branch duplication: which instructions are PHIs
// (their uses arrive on predecessor edges) and which emit no code, whether
// an edge needs no PHI copies under the register assignment, and which
// blocks a source-visible label keeps in place.
struct BranchDuplicationPolicy {
    MachineInstructionPredicate is_phi;
    MachineInstructionPredicate emits_nothing;
    std::function<bool(machine::BlockId, machine::BlockId)> copy_free;
    MachineBlockPredicate is_addressable;
    // Permit a copy of a non-fallthrough test when one of its successors
    // follows the predecessor. Targets account for the test's encoded size.
    std::function<bool(const machine::Block&, const machine::Instruction&)>
        duplicate_test;
    // Permit moving a detached body and latch ahead of a shared loop
    // exit, with a copy of the header test at the latch.
    std::function<bool(const machine::Block&, const machine::Instruction&)>
        rotate_detached_loop;
};

// Loop rotation by tail duplication after register allocation: a latch
// that falls through to its loop's header, where the header holds only
// PHIs and a conditional branch that falls through into the loop and
// branches out of it, and whose edge needs no PHI copies, ends with a copy
// of that branch instead, so the loop tests at its bottom. The header moves
// after another predecessor that jumps to it and is laid out before one of
// the branch's targets, so that predecessor falls through, or else after
// any predecessor that jumps to it, whose jump the header then makes. The
// targets gain the latch as a predecessor with the values the header passed
// them. A non-fallthrough predecessor can also take a copy when one target
// follows it in layout and duplicate_test permits the encoded cost. This
// replaces its jump by a test with a fallthrough, without moving the tail.
[[nodiscard]] bool duplicate_branch_blocks(
    machine::Function& function, const BranchDuplicationPolicy& policy);

// Allocated tails share exact physical storage and target operands. Targets
// exclude operations with hidden state and price the extra transfer before
// delay slots are filled. PHIs remain edge operations; addressable blocks stay,
// and so does a block that code falls into and that only leads to the next.
struct CrossjumpPolicy {
    MachineInstructionPredicate is_phi;
    MachineInstructionPredicate eligible;
    MachineBlockPredicate is_addressable;
    // Whether a block may share its tail, by default every one.
    MachineBlockPredicate shares;
    // Keep the individual entries into a shared computed jump until
    // dispatch_copies can see the final instructions.
    unsigned dispatch_budget{};
    // Slot offsets and the instructions implementing edge copies are final.
    bool final_storage{};
    std::function<unsigned(const machine::Instruction&)> instruction_cost;
    unsigned jump_cost{1};
    // Estimated executions by block. With them, the block that runs more
    // than `margin` times as often keeps its code in place, and `pays` decides
    // whether removing code of the given cost is worth a jump on every run of
    // the other.
    std::vector<std::uint64_t> frequencies;
    std::uint64_t margin{1};
    std::function<bool(unsigned cost, std::uint64_t runs)> pays;
    // A fused condition may be discarded when both edges now agree only
    // if evaluating it has no observable effect (including traps).
    MachineInstructionPredicate condition_is_pure;
};

// At speed goals a jump on one call in 32 is worth an instruction less.
void share_rare_tails(CrossjumpPolicy& policy, const machine::Function& function);
[[nodiscard]] bool crossjump_allocated_tails(
    machine::Function& function, const CrossjumpPolicy& policy);

// After all spill offsets and edge copies have been assigned, compare
// equivalent storage only between blocks with the same frame state.
[[nodiscard]] bool crossjump_final_tails(
    machine::Function& function, CrossjumpPolicy policy, std::vector<bool> framed,
    unsigned return_teardown = 0);

// The number of natural loops that contain each block, by block id.
[[nodiscard]] std::vector<unsigned>
loop_depths(const machine::Function& function);

// Moves each step, an operation on one value and an immediate, behind the
// block's last reader of the old value where that ends its life and nothing
// before reads the new one. One register then holds both, and an access can
// absorb the step of its address.
bool sink_steps(machine::Function& function, const MachineInstructionPredicate& is_phi,
                const MachineInstructionPredicate& is_step);

// Whether a dispatch, some block with many successors, runs at least twice as
// often as any loop in its arms. Its state is then what the function reads
// most, as in an interpreter.
[[nodiscard]] bool outruns_inner_loops(std::span<const unsigned> depths, std::span<const std::uint64_t> frequencies,
                                       std::size_t dispatch);

// The header of the innermost natural loop that contains each block, by
// block id; none for a block outside loops.
[[nodiscard]] std::vector<std::optional<std::uint32_t>>
innermost_loop_headers(const machine::Function& function);

// Static or sampled probabilities, in units of branch_certain.
[[nodiscard]] EdgeCounts estimated_edge_probabilities(const machine::Function& function);

inline std::uint64_t edge_probability(const EdgeCounts& odds, std::uint32_t from,
                                      std::uint32_t to) {
    for (const auto& [target, probability] : odds[from])
        if (target == to) return probability;
    return 0;
}

// Block frequencies by block id, the entry's being `entry` and every block
// counting at least one. A function with profile counts (Block::count) takes
// them, with infer_block_counts filling in blocks that lack one, scaled to
// the entry. Others use the shared static flow estimate.
[[nodiscard]] std::vector<std::uint64_t> estimated_block_frequencies(
    const machine::Function& function, std::uint64_t entry);

// Frame pricing treats a dispatch ending in a retry call separately
// from a normal loop. Report that case for joint call split decisions.
struct FrameFrequencies {
    std::vector<std::uint64_t> runs;
    bool retry{};
};
[[nodiscard]] FrameFrequencies frame_frequencies(
    const machine::Function& function, std::uint64_t entry);

// Merges a block into its only predecessor when that predecessor ends with
// an unconditional branch to it: the block's instructions replace the
// branch, and its successors, whose PHIs then name the predecessor, become
// the predecessor's. The merged block keeps only an `unreachable`
// placeholder at the end of the layout. The entry, blocks that hold a PHI,
// and blocks `is_addressable` accepts stay.
[[nodiscard]] bool merge_linear_blocks(
    machine::Function& function, const MachineInstructionPredicate& is_phi,
    const MachineBlockPredicate& is_addressable = {});

[[nodiscard]] bool
propagate_virtual_register_copies(machine::Function& function,
                                  const MachineInstructionPredicate& is_copy);

// A register-to-register copy without memory or other effects.
[[nodiscard]] bool plain_copy(const machine::Instruction& instruction);

// A new virtual register of the width and class of another one.
[[nodiscard]] machine::Register clone_register(machine::Function& function, const machine::Register& like);

// Uses of a copy's result read its source instead when both are virtual
// registers of one class, each defined once, and of one width or integers of
// at most 32 bits: a reader of such a register sees the bits of its own
// width and ignores those above them, while a wider one reads what an
// extension that became the copy left there. A PHI's inputs keep its width,
// and a copy that something still reads stays.
bool propagate_word_copies(machine::Function& function, machine::TargetOpcodeId phi);

// Makes every narrower integer register a word, for a target whose readers
// rely on the bits above a narrow value: its frame home then keeps them.
void widen_integer_registers(machine::Function& function);

[[nodiscard]] bool share_phi_views(machine::Function& function,
                                   const MachineInstructionPredicate& is_phi,
                                   const MachineInstructionPredicate& is_view);

[[nodiscard]] bool
eliminate_redundant_expressions(machine::Function& function,
                                const MachineInstructionPredicate& is_eligible);

[[nodiscard]] bool
eliminate_redundant_loads(machine::Function& function,
                          const MachineInstructionPredicate& is_eligible);

// Some targets temporarily represent values through implicit storage not yet
// modeled as SSA uses (for example, chunked over-wide vectors). Such values
// are retained when `definition_is_observable` returns true. With `copies`,
// a copy into a virtual register that nothing reads is dead too. Targets
// may recognize loads from guaranteed, nonvolatile storage that have no
// observable effect when their result is unused.
[[nodiscard]] bool eliminate_dead_definitions(
    machine::Function& function,
    const MachineRegisterPredicate& definition_is_observable = {},
    bool copies = false, const MachineInstructionPredicate& discardable_load = {});

// Moves every instruction `is_capture` accepts to the start of the entry
// block, keeping their order, so no other entry code can overwrite an
// incoming register before its capture. Returns how many were moved; they
// form the entry block's prefix.
std::size_t hoist_entry_captures(machine::Function& function,
                                 const MachineInstructionPredicate& is_capture);

// Selection commonly gives every virtual register a conservative fallback
// home before target-independent cleanup has removed copies and dead values.
// Elide homes whose virtual register no longer occurs in Machine IR so every
// target can keep that early, simple construction without paying frame cost.
[[nodiscard]] bool
elide_unused_virtual_spill_slots(machine::Function& function);

// What a target tells loop-constant hoisting: which instructions
// materialize a constant (they have no register uses), which are PHIs
// (whose uses are live on predecessor edges), the register bank of a
// virtual register that takes an allocatable color, how many colors of
// each bank the values of one loop may occupy, and how many colors each
// bank has; optionally block frequencies by block id.
struct LoopConstantPolicy {
    MachineInstructionPredicate is_constant;
    // Also a constant: a single definition without other effects that loads
    // memory nothing writes, or reads only registers that never change.
    MachineInstructionPredicate is_unchanging{};
    // An address adjustment with one SSA input already live on entry.
    MachineInstructionPredicate is_address{};
    MachineInstructionPredicate is_phi;
    std::function<std::optional<unsigned>(const machine::Register&)> bank;
    std::vector<unsigned> capacity;
    std::vector<unsigned> colors;
    std::vector<std::uint64_t> frequencies;
    // Estimate frequencies for loops with calls and require at least
    // one formation per estimated back edge before paying for a split.
    bool price_backedges{};
    // Give headroom first to definitions in a single latch's linear tail.
    bool prioritize_latch{};
    // Let the constants of an innermost loop take the registers of values
    // that it never mentions, where the allocator puts those to sleep.
    bool sleepers_yield{};
    // Volatile colors available throughout a loop with narrowed calls.
    std::function<std::vector<unsigned>(std::span<const std::uint32_t>)> spare_volatile_colors{};
    MachineInstructionPredicate costly_constant{};
    // Optional alternative to the unit-cost frequency test. Given
    // the source block, preheader and total call frequency, decide
    // whether motion can pay even if a value must spill.
    std::function<bool(const machine::Instruction&, const machine::Block&,
                       const machine::Block&, std::uint64_t)> profitable_split{};
};

// Moves constant materializations out of natural loops to the end of the
// loop's only predecessor outside it, which dominates the loop, while every
// point of the loop and of the preheader's end keeps its live values and
// the hoisted constants within each bank's capacity, or within the
// function's peak pressure when that is higher but fits the bank's colors.
// A hoisted constant adds a value only where it was not already live. Out
// of a loop with calls, a constant that an operation other than a call
// reads leaves into the call-preserved colors that the function's busiest
// call needs and the loop's calls leave free, or, given block frequencies,
// into any color when its formations in the loop run more often than the
// preheader and twice the loop's calls. A target may also budget expensive
// constants in volatile colors that every loop call leaves intact.
// A target with a profitable_split policy can also accept a constant
// that pays for exceeding the pressure limit in a loop with calls.
// Inner loops come first, so a
// constant leaves as many loops of a nest as the budget allows; equal
// constants hoisted into one block are merged.
[[nodiscard]] bool hoist_loop_constants(machine::Function& function,
                                        const LoopConstantPolicy& policy);

using RegisterFactory = std::function<machine::Register(
    machine::Function&, const machine::Register&)>;

// A PHI whose value on its loop's back edge is another PHI of the same
// header (`second = first; first = next`) takes a copy of that value, made
// just before the loop computes the other PHI's new value in a block that
// every pass to the latch runs through.
// The back edge's parallel copy then needs neither move once allocation
// shares the copy's color with the PHI it feeds and the new value's with
// the other PHI's: scheduling keeps each update after the uses of its PHI's
// current value that precede it.
[[nodiscard]] bool copy_rotating_phis(machine::Function& function,
                                      const MachineInstructionPredicate& is_phi,
                                      const RegisterFactory& clone_register);

// What a target tells loop-carried operations: which instructions are PHIs
// and which emit no code, which operations may run on a path that does not
// need them (pure, one instruction, no memory access, no trap), whether a
// block's own operations leave its terminator's delay slot empty, the PHI
// opcode, and how to make a virtual register like a given one.
struct CarriedOperationPolicy {
    MachineInstructionPredicate is_phi;
    MachineInstructionPredicate emits_nothing;
    MachineInstructionPredicate is_movable;
    std::function<bool(const machine::Block&)> slot_empty;
    machine::TargetOpcodeId phi_opcode;
    std::function<machine::Register(machine::Function&,
                                    const machine::Register&)>
        clone_register;
};

// A loop whose header only tests (PHIs and a conditional branch) and whose
// latch leaves its delay slot empty has nothing to put there: the latch's
// operations feed its branch, and the header offers no first operation.
// The first operation of the body block that only the header reaches moves
// into the header's two predecessors, each computing it from the values it
// passes the header, and a PHI in the header merges them; the latch's copy
// fills its delay slot. Its operands must come from outside the loop or
// from the header's PHIs.
[[nodiscard]] bool carry_loop_operations(
    machine::Function& function, const CarriedOperationPolicy& policy);

// What a target tells call sinking: which instructions are PHIs and which
// operations may run later in their block (pure, no memory access, no trap,
// virtual operands only).
struct CallSinkingPolicy {
    MachineInstructionPredicate is_phi;
    MachineInstructionPredicate is_movable;
};

// An operation before a call whose result nothing reads before the call ends,
// and whose operands live after the call anyway, moves to just after the call
// (past each later call of its block that it may also pass). Its result then
// no longer lives across the call, where it would take a call-preserved
// register or a store and a reload, and no other value lives longer.
[[nodiscard]] bool sink_past_calls(machine::Function& function,
                                   const CallSinkingPolicy& policy);

// What a target tells PHI constant rematerialization: which instructions
// materialize a constant and which are PHIs, and how to make a virtual
// register like a given one, with its fallback home.
struct PhiConstantPolicy {
    MachineInstructionPredicate is_constant;
    MachineInstructionPredicate is_phi;
    std::function<machine::Register(machine::Function&,
                                    const machine::Register&)>
        clone_register;
};

// A constant that a PHI reads on the edge from a block other than the
// constant's own costs a copy on that edge anyway. A copy of its
// materialization at the end of the edge's predecessor costs the same
// instruction and keeps no register live from the definition to the edge;
// a definition left without uses is removed.
[[nodiscard]] bool rematerialize_phi_constants(
    machine::Function& function, const PhiConstantPolicy& policy);

// What a target tells branch-tail merging: which instructions are PHIs,
// which blocks a source-visible label keeps in place, and which tails
// (second argument) should join their predecessors (first), such as those
// whose operations could fill the predecessor's waits.
struct BranchTailPolicy {
    MachineInstructionPredicate is_phi;
    MachineBlockPredicate is_addressable;
    std::function<bool(const machine::Block&, const machine::Block&)> joins;
};

// A block that ends with a conditional branch, whose only predecessor falls
// into it unconditionally and is its only predecessor's only successor, as
// the latch of a bottom-tested loop is its body's, runs whenever that
// predecessor does: it joins the predecessor when the policy asks, so that
// block-local passes such as scheduling see its operations and its test
// with the predecessor's. Its successors' PHIs then name the predecessor,
// and it stays an unreachable block. Addressable blocks and the entry stay.
[[nodiscard]] bool merge_branch_tails(machine::Function& function,
                                      const BranchTailPolicy& policy);

// When neither arm falls through, a local copy of a shared return can
// replace the second jump. The target prices the complete exit sequence.
[[nodiscard]] bool duplicate_layout_returns(
    machine::Function& function, unsigned jump_cost,
    const std::function<std::optional<unsigned>(const machine::Block&,
                                                const machine::Block&)>& return_cost);

// Remove a tail-call edge and its PHI inputs after selecting the transfer.
void detach_return_edge(machine::Block& head, machine::Block& tail,
                        const MachineInstructionPredicate& is_phi);

// Replace an unconditional edge to a return-only block by its return,
// resolving a returned PHI on that edge. Only commit the change when the
// target proves that the preceding call can leave as a sibling call.
[[nodiscard]] bool duplicate_tail_returns(
    machine::Function& function, const MachineInstructionPredicate& is_phi,
    const std::function<bool(machine::Register, machine::Register)>& same_register,
    const std::function<bool(const std::vector<machine::Instruction>&,
                             std::size_t)>& can_tail_call);

// A quotient and a remainder of the same SSA operands in one block become one
// combined instruction at the first position, defining {quotient, remainder}.
struct DivisionKind {
    bool quotient{};
    bool is_signed{};
};
using DivisionClassifier =
    std::function<std::optional<DivisionKind>(const machine::Instruction&)>;
[[nodiscard]] bool fuse_division_results(
    machine::Function& function, const DivisionClassifier& classify,
    machine::TargetOpcodeId signed_combined,
    machine::TargetOpcodeId unsigned_combined);

// Undefined PHI inputs need no edge transfer. Other inputs may take
// any register at the use, without carrying storage across a call.
bool place_implicit_defs(machine::Function& function, const MachineInstructionPredicate& is_phi);
void erase_implicit_defs(machine::Function& function);

} // namespace cross::native
