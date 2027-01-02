// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_analysis.hpp"
#include "target/abi_lowering.hpp"

#include <array>
#include <functional>
#include <span>
#include <unordered_map>
#include <utility>

namespace cross::sample { struct BlockCount; }

namespace cross::mir {

// Reconsider floating PRE after the target has priced private saves.
[[nodiscard]] bool place_private_floating_operations(
    ManagedFunction& function, const ManagedModule& managed,
    const hir::Module& module, const Subtarget& subtarget, const CompilerOptions& options,
    std::uint64_t save_budget);

void lower_fixed_vectors(ManagedFunction& function, hir::Module& module,
                         const Subtarget& subtarget, const CompilerOptions& options);

void expand_wide_vector_lanes(ManagedFunction& function, hir::Module& module,
                              ByteOrder byte_order);

// Target-independent canonical forms consumed by every native target and by
// the optional debug serializers. These entry points are intentionally small:
// pass ordering and policy remain owned by optimize().
struct RotateMatch {
    BinaryOperation operation;
    ValueId input;
    ValueId amount;
    // The operations that the rotation replaces, computations of the amounts included.
    unsigned replaced{};
};
[[nodiscard]] std::optional<RotateMatch> match_rotate(
    const ManagedFunction& function, const hir::Module& module,
    const UseLists& uses, BlockId block, ValueId id);
[[nodiscard]] bool
canonicalize_bitwise_operations(ManagedFunction& function, const hir::Module& hir_module,
                                const Subtarget& subtarget);
// The last change to MIR: a variable shift or rotation reads its count
// without masks and from a negation in place of a difference from the width,
// where the target takes counts modulo the width.
[[nodiscard]] bool simplify_shift_counts(ManagedFunction& function, const hir::Module& hir_module,
                                         const Subtarget& subtarget);
// Joins of the shifted and masked bytes of one integer become byte swaps,
// rotations, shifts, and masks where the target prices these lower.
[[nodiscard]] bool simplify_byte_moves(ManagedFunction& function, const hir::Module& module,
                                       const Subtarget& subtarget);
// Shifts and masks of one integer, or of the test of one of its bits, become
// one shift and one mask.
[[nodiscard]] bool simplify_bit_moves(ManagedFunction& function, const hir::Module& module,
                                      const Subtarget& subtarget, const CompilerOptions& options);
// For native selection, compute just the observed low bits of integer lanes.
[[nodiscard]] std::optional<ManagedFunction> narrow_vector_expressions(
    const ManagedFunction& source, const hir::Module& module, unsigned minimum_vector_bits);
[[nodiscard]] bool narrow_bitwise_values(
    ManagedFunction& function, hir::Module& hir_module,
    const TargetInfo& target);
// Drops masks and extensions that clear or fill only bits known to be clear,
// and tests a value without a sign for zero instead of its order with zero.
[[nodiscard]] bool eliminate_redundant_bit_masks(
    ManagedFunction& function, const hir::Module& module, unsigned register_bits);
// Combine equal-width narrow operands before one shared zero extension. This
// preserves exact bitwise semantics while shortening wide XOR/OR/AND chains.
[[nodiscard]] bool factor_zero_extended_bitwise_chains(
    ManagedFunction& function, const hir::Module& hir_module);
// Collect local computed gotos before constructing scalar SSA.
[[nodiscard]] bool join_indirect_branches(ManagedFunction& function, hir::Module& module,
                                          const CompilerOptions& options);

// Split a single successor edge and update the destination's phi inputs.
BlockId insert_edge_block(ManagedFunction& function, BlockId from, BlockId to);

[[nodiscard]] bool eliminate_forwarding_blocks(ManagedFunction& function);
// Labels at one place begin as blocks that only lead on. A dispatch that
// makes up every way to the code behind them can jump there itself, since
// distinct labels may share an address.
[[nodiscard]] bool merge_label_entries(ManagedFunction& function);
// Gives each loop the shape that the loop passes look for: one backedge,
// steps of its counters in the body, not beside the test, and with
// PREHEADERS one block in front of it. Eliminating
// forwarding blocks takes the joined backedges apart again.
[[nodiscard]] bool canonicalize_loops(ManagedFunction& function, const hir::Module& module,
                                      const Subtarget& subtarget, const floating::Environment& environment,
                                      const LoopForest& forest, const DominatorTree& dominators,
                                      bool preheaders);
// Which of the blocks that continue their only predecessor join it: all,
// those that hold nothing but a test, those that return, or all but the
// latches of loops, which the loop passes expect apart from the body.
enum class ChainMerge { All, Tests, Returns, KeepLatches };
// Merges each block into its predecessor when that is the block's only
// predecessor and the block its only successor.
[[nodiscard]] bool merge_block_chains(ManagedFunction& function, ChainMerge merge = ChainMerge::All,
                                      std::span<const ManagedBlock> region = {});
// Computes a comparison again in each other block that reads it, when only
// branches, selects and the logic in front of them do: its answer is in flags
// that they can read right after it, and no register has to carry it. A
// target that branches on the equality of two registers repeats such tests
// and floating ones, for branches only. A loop never gains an operation.
[[nodiscard]] bool repeat_comparisons(ManagedFunction& function, const hir::Module& module,
                                      const TargetInfo& target, const floating::Environment& environment,
                                      FunctionAnalysisManager& analyses);
// Gives the parts of `if (a & b)` and `if (a | b)` branches of their own where
// a loop does not change one of them: a processor predicts that branch, and
// what it decides needs no other test. A target that selects by branches gains
// from every such test.
[[nodiscard]] bool split_joined_tests(ManagedFunction& function, const hir::Module& module,
                                      const Subtarget& subtarget, const floating::Environment& environment,
                                      FunctionAnalysisManager& analyses);
// Joins the members, predecessors of a block, in a block of their own that
// branches to it. Values that differ between them meet in its phis.
BlockId join_predecessors(ManagedFunction& function, BlockId header, std::span<const BlockId> members);
// Whether two ordinary operations differ in nothing but the values they
// read and what the source says about the storage they access.
[[nodiscard]] bool same_operation(const ManagedValue& a, const ManagedValue& b);
// Operations that several predecessors of a join end with, on other values
// at most, run once behind the join, or behind one of their own in front of
// it. Phis take the values that differ. Counts instructions, so it suits
// size goals: a member can need a move or a constant for a phi.
[[nodiscard]] bool sink_common_tails(ManagedFunction& function, const hir::Module& module,
                                     const Subtarget& subtarget, const CompilerOptions& options,
                                     const GroupEffects* effects);
// Reuse an existing unsigned `index + 1` latch value in expressions shaped
// as `(base + index) + 1`. This is modular integer algebra, but deliberately
// requires a canonical unit recurrence so the rewrite removes an add instead
// of merely changing evaluation order or increasing register pressure.
[[nodiscard]] bool reassociate_unit_recurrence_adds(
    ManagedFunction& function, const hir::Module& hir_module,
    std::span<const CanonicalLoop> loops, const UseLists& use_lists);
// Build a conversion, folding scalar integer literals at their new width.
[[nodiscard]] ManagedValue make_cast(const ManagedFunction& function,
                                     const hir::Module& module, hir::TypeId type,
                                     CastOperation operation, ValueId operand);
// An integer conversion of a `source_bits`-wide constant.
[[nodiscard]] std::optional<UInt128> fold_integer_cast(CastOperation cast,
                                                       UInt128 value,
                                                       unsigned source_bits,
                                                       unsigned target_bits);
// The exact result of an integer operation on `bits`-wide constants (the
// operand width for a comparison), or nothing when the operation is
// undefined for them or not folded. Shift counts are reduced modulo the
// width.
[[nodiscard]] std::optional<UInt128> fold_integer_binary(
    BinaryOperation operation, UInt128 left, UInt128 right, unsigned bits);

// An order of an integer with a constant that one comparison of a half
// decides: x < c where the low half of c is zero needs the high half alone,
// x == 0 and an unsigned x < 1 the union of both. x <= c and x > c go by c + 1.
struct HalfTest {
    BinaryOperation operation;
    UInt128 bound;
    bool both{};
};
[[nodiscard]] std::optional<HalfTest> half_test(
    BinaryOperation operation, UInt128 bound, unsigned half_bits);

struct KnownBits {
    UInt128 must, may;
};
[[nodiscard]] KnownBits known_bits(const ManagedFunction& function, const hir::Module& module,
                                   ValueId value, unsigned depth = 6);

// The multiplicative inverse of an odd word modulo 2^64.
inline std::uint64_t odd_inverse(std::uint64_t odd) {
    auto inverse = odd;
    for (int step = 0; step < 6; ++step) inverse *= 2U - odd * inverse;
    return inverse;
}

bool simplify_integer_test(ManagedFunction& function, const hir::Module& module,
                           const Subtarget& subtarget, const CompilerOptions& options,
                           ManagedBlock& block, std::size_t& position, std::span<const unsigned> readers);

// Conservative high-zero-bit proof through integer operations, casts and phis.
[[nodiscard]] unsigned known_leading_zeros(const ManagedFunction& function,
                                          const hir::Module& hir_module,
                                          ValueId value);

// Upper bound on the modular unsigned difference LEFT - RIGHT. EQUALITIES
// are value equalities already proved at the query point. Uses integer
// ranges and cancellation, including x - (x & mask).
[[nodiscard]] std::optional<std::uint64_t> unsigned_difference_upper_bound(
    const ManagedFunction& function, const hir::Module& module,
    const DominatorTree& dominators, ValueId left, ValueId right,
    std::span<const std::pair<ValueId, ValueId>> equalities = {});

using RotationPrice = std::function<bool(const NaturalLoop&, std::span<const ValueId>,
                                         unsigned live_outs, unsigned carried_copies)>;

// Convert a legal top-tested natural loop into an initial zero-trip guard
// and a bottom-tested loop. The transform repairs value SSA and effect SSA
// and deliberately rejects secondary exits, multiple latches, and
// addressable blocks rather than weakening those invariants. An inner loop,
// or one whose body is its latch, rotates when its first test specializes
// with the incoming values, a dominating branch decides it, or the speed
// policy prices the remaining guard and edge copies as a win. A size goal
// allows rotation only when that first test folds to a constant or is
// decided, so that no guard remains. With load scheduling, rotate small tests with
// a single ordinary integer reload of an invariant address, to overlap its
// latency with work already in the latch.
[[nodiscard]] bool rotate_guarded_loops(ManagedFunction& function,
                                        const hir::Module& hir_module,
                                        bool size_goal = false,
                                        const floating::Environment& environment = {},
                                        bool load_scheduling = false,
                                        const RotationPrice& price = {});

// Values that a loop's header computes for the body alone would keep the
// loop from rotating. They move to the body, or to the exit if only the code
// after the loop reads them. Returns whether a value moved.
[[nodiscard]] bool sink_header_values(ManagedFunction& function, const hir::Module& module,
                                      const floating::Environment& environment);

// Run after interprocedural cleanup, which can make load PRE profitable.
[[nodiscard]] bool schedule_loop_test_loads(ManagedModule& module,
                                            hir::Module& hir_module,
                                            const Subtarget& subtarget,
                                            const CompilerOptions& options);

// Propose one loop load PRE rewrite for a target to price after allocation.
[[nodiscard]] std::optional<ManagedFunction> trial_loop_load_pre(
    const ManagedFunction& source, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options, const GroupEffects* group_effects);

// Folds a branch that the branch edges dominating it decide, and threads an
// edge into a join past the branches that the path from it decides, through
// copies of the path's blocks that keep at most `limit` operations. Integer
// bounds and relations come from constants, arithmetic, masks, shifts, and
// conversions, from the comparisons of the edges, and from the values phis
// take on the path. A thread may exit enclosing loops and never bypasses a
// target loop's header.
[[nodiscard]] bool thread_decided_branches(ManagedFunction& function,
                                           const ManagedModule& module,
                                           const hir::Module& hir_module,
                                           const Subtarget& subtarget,
                                           const CompilerOptions& options);
// The same for branches that every path to them decides, without copies.
bool fold_decided_branches(ManagedFunction& function, const ManagedModule& module, const hir::Module& hir_module,
                           const Subtarget& subtarget, const CompilerOptions& options);

[[nodiscard]] bool profitable_thread_growth(std::uint64_t instructions, std::uint64_t runs,
                                             std::uint64_t entries, const Subtarget& subtarget,
                                             const CompilerOptions& options);

[[nodiscard]] std::size_t estimated_sequence_instructions(
    const ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
    const CompilerOptions& options, std::span<const ValueId> sequence);

// Copy the loaded test on the dedicated loop entry. If a separate
// conditional header precedes it, the caller proves it continues there.
// Only build the trial when the blocks can be duplicated.
[[nodiscard]] std::optional<BlockId> copy_loop_entry_test(
    ManagedFunction& function, const hir::Module& module, const NaturalLoop& loop, BlockId test,
    ManagedFunction& trial);

// Thread invariant header predicates and specialize loop-carried truth tests.
[[nodiscard]] bool thread_loop_latches(ManagedFunction& function, const ManagedModule& module,
                                       const hir::Module& hir_module, const Subtarget& subtarget,
                                       const CompilerOptions& options);

[[nodiscard]] bool optimize_array_bounds(ManagedFunction& function,
                                         const hir::Module& module,
                                         const CompilerOptions& options);

// Skips runs of dominators without a single conditional incoming edge.
// Reuse while the idom paths used by the queries stay valid and edits
// can only remove qualifying edges along those paths.
using DominatingEdgeIndex = std::unordered_map<std::uint32_t, std::optional<BlockId>>;

// Seed the group's ordinary range queries from direct private calls.
void seed_private_call_ranges(ManagedModule& module, const hir::Module& hir_module, unsigned jobs);

bool fold_tested_joins(ManagedFunction& function, const hir::Module& module,
                       const Subtarget& subtarget);

// Simplify scalar operations decided by the range analysis.
[[nodiscard]] bool fold_integer_ranges(ManagedFunction& function, const hir::Module& hir_module,
                                       const DominatorTree& dominators, bool fold_conditions);

enum class RangeOperations { Scalar, WideDivisions, ConstantDivisions };
bool simplify_relational_ranges(ManagedFunction& function, const hir::Module& module,
                                FunctionAnalysisManager& analyses, const Subtarget& subtarget,
                                const CompilerOptions& options, RangeOperations operations = RangeOperations::Scalar);

// Records the most bytes that each dynamic allocation can take, if few.
bool bound_dynamic_allocations(ManagedFunction& function, const hir::Module& module);

// Drops the releases of dynamic stack that only a return follows, which
// takes the whole frame down.
bool drop_final_releases(ManagedFunction& function);

// The count of a variable doubleword shift is known to stay in one word.
enum class ShiftWord { Either, First, Second };
std::unordered_map<std::uint32_t, ShiftWord> wide_shift_words(
    const ManagedFunction& function, const hir::Module& module);

// Inclusive bounds under the branch conditions on entry to a block.
std::optional<std::pair<std::uint64_t, std::uint64_t>> unsigned_bounds_on_entry(
    const ManagedFunction& function, const hir::Module& module,
    const DominatorTree& dominators, BlockId block, ValueId value);
std::optional<std::pair<std::int64_t, std::int64_t>> signed_bounds_on_entry(
    const ManagedFunction& function, const hir::Module& module,
    const DominatorTree& dominators, BlockId block, ValueId value);

// The most passes through HEADER that a loop entered from PREHEADER makes,
// when the bounds of its header phis decide its exit TEST (which leaves on
// EXIT_ON_TRUE, in a block that every pass runs before LATCH) within
// LIMIT passes: the bounds of the values the phis enter with, under the
// branch edges that dominate PREHEADER, then in each pass those of the
// values LATCH passes back when the test continues. A `u32` divided by 10
// until it is below 10 makes at most 10 passes, and `t % 60` divided so
// at most 2.
[[nodiscard]] std::optional<unsigned> range_bounded_passes(
    const ManagedFunction& function, const hir::Module& hir_module,
    const DominatorTree& dominators, BlockId preheader, BlockId header,
    BlockId latch, ValueId test, bool exit_on_true, unsigned limit,
    DominatingEdgeIndex& edges);

// Whether a loop entered from PREHEADER passes its first exit TEST (which
// leaves on EXIT_ON_TRUE): the branch edges that dominate PREHEADER, with
// HEADER's phis holding the values they enter with, decide it.
[[nodiscard]] bool first_test_continues(const ManagedFunction& function,
                                        const hir::Module& hir_module,
                                        const DominatorTree& dominators,
                                        BlockId preheader, BlockId header,
                                        ValueId test, bool exit_on_true,
                                        DominatingEdgeIndex* edges = nullptr);

// Replace a shift-until-zero loop with a native zero count.
[[nodiscard]] bool fold_shift_counts(ManagedFunction& function, const hir::Module& module,
                                     const Subtarget& subtarget, std::span<const CanonicalLoop> loops,
                                     const UseLists& uses);

// Cost of the scalar plan, including inline expansions when a
// target has no single instruction for this operation and width.
[[nodiscard]] unsigned scalar_bit_cost(const ManagedValue& value, unsigned bits,
                                       const hir::Module& module, const Subtarget& subtarget);

// Lowers each bit intrinsic and rotation to the target's instructions or to
// an inline sequence, whichever the subtarget's costs favor; afterwards the
// target lowers every remaining one itself.
[[nodiscard]] bool lower_bit_operations(ManagedFunction& function,
                                        const hir::Module& hir_module,
                                        const Subtarget& subtarget);

bool fold_constants(ManagedFunction& function, const hir::Module& module,
                    const floating::Environment& environment, floating::NanEncoding encoding);
// The size of the integer code that replaces a floating operation of
// `function` in instructions, or zero where the target computes it.
std::size_t software_float_instructions(const ManagedFunction& function, const hir::Module& module,
                                        const Subtarget& subtarget, const ManagedValue& value);
bool expand_software_floating(ManagedFunction& function, const hir::Module& module, SoftwareFloatExpansion mode,
                              const Subtarget& subtarget, const CompilerOptions& options,
                              Diagnostics& diagnostics);

// Splits integers wider than the subtarget's selected integer width into
// operations on halves, in descending rounds, as inline sequences: division and
// remainder use digit division or a restoring loop. Parameters and call results
// stay wide and are split after their definitions; call arguments and returns are
// joined before their uses, so only those boundary forms stay wide.
bool expand_wide_integers(ManagedFunction& function, hir::Module& hir_module,
                          const Subtarget& subtarget, Diagnostics& diagnostics,
                          const CompilerOptions& options, bool software_float = false,
                          bool split_floating = false);

// The widest native vector that the subtarget and -mprefer-vector-width
// allow for at least two lanes of `element_bits`, lanes it implements, or
// zero.
[[nodiscard]] unsigned preferred_vector_bits(const Subtarget& subtarget,
                                             const CompilerOptions& options,
                                             bool floating, unsigned element_bits);
// The widest integer lanes with which one register holds so many bytes, or 0.
[[nodiscard]] unsigned register_lane_bytes(const Subtarget& subtarget, unsigned bytes);
// The widest vector that copies memory, if any. Its lanes are doublewords
// unless the target keeps only narrower ones in one register. Without such a
// register the vector leaves for scalar ones at once, and a fill, whose value
// would first have to enter it, has none.
struct TransferVector {
    unsigned bytes{};
    unsigned lane_bytes{8};
    bool in_register{};
};
[[nodiscard]] TransferVector transfer_vector(const Subtarget& subtarget, const CompilerOptions& options,
                                             bool fill = false);
// Where the values of a vector type live: in one register, in several, or in
// those of the lanes, into which lowering divides them.
enum class VectorHome : std::uint8_t { Divided, Register, Registers };
[[nodiscard]] VectorHome vector_home(const hir::Module& module, const Subtarget& subtarget, hir::TypeId vector);
// Whether a value of one vector type can have the other type of the same size
// without a way through memory.
[[nodiscard]] bool vectors_convert(const hir::Module& module, const Subtarget& subtarget,
                                   hir::TypeId left, hir::TypeId right);

// A group whose first lane comes from the previous group and whose
// remaining lanes are the prefix of the current group.
[[nodiscard]] std::optional<std::pair<ValueId, ValueId>> match_previous_lane(
    const ManagedFunction& function, const hir::Module& module, const ManagedValue& value);

[[nodiscard]] bool vectorize_byte_map(ManagedFunction& function, hir::Module& module,
                                      const Subtarget& target, const CompilerOptions& options,
                                      const CanonicalLoop& loop, const UseLists& uses);

// Pack interleaved loads or stores across adjacent iterations. With MANAGED,
// a loop of chosen addresses that the map planner can pack is left to it.
[[nodiscard]] bool vectorize_interleaved_loops(
    ManagedFunction& function, hir::Module& module, const Subtarget& target,
    const CompilerOptions& options, std::span<const CanonicalLoop> loops, const UseLists& uses,
    const ManagedModule* managed = nullptr);

// Strip-mine independent output lanes around an ordered inner recurrence.
[[nodiscard]] bool vectorize_output_loops(ManagedFunction& function, hir::Module& module,
                                          const Subtarget& target, const CompilerOptions& options,
                                          std::span<const CanonicalLoop> loops, const DominatorTree& dom,
                                          const UseLists& uses);
[[nodiscard]] unsigned packed_output_registers(const ManagedFunction&, const hir::Module&,
                                               const Subtarget&, const CompilerOptions&, unsigned native_bits);
[[nodiscard]] bool packed_output_pressure_fits(const ManagedFunction& function, const hir::Module& module,
                                               const Subtarget& target, const CompilerOptions& options,
                                               std::span<const BlockId> blocks, unsigned native_bits,
                                               unsigned invariant_vectors = 0,
                                               unsigned* saved_vectors = nullptr);

[[nodiscard]] bool form_loop_fills(
    ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
    const CompilerOptions& options, std::span<const CanonicalLoop> loops, const UseLists& uses);

// Pack contiguous narrow fill/copy and bitwise store streams into general
// registers, with alignment peeling, overlap guards, and scalar cleanup.
[[nodiscard]] bool vectorize_memory_loops(
    ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
    const CompilerOptions& options, std::span<const CanonicalLoop> loops);

// Join the loads of consecutive bytes that an OR tree gathers in one integer,
// or the stores of consecutive pieces of an integer or of constants.
[[nodiscard]] bool merge_loads(ManagedFunction& function, hir::Module& module,
                               const Subtarget& subtarget, const CompilerOptions& options);
[[nodiscard]] bool merge_stores(ManagedFunction& function, hir::Module& module,
                                const Subtarget& subtarget, const CompilerOptions& options);

// A part of an aggregate that one register-wide access moves.
struct MemoryUnit {
    std::uint64_t offset{};
    unsigned bytes{};
    bool vector{};
    bool floating{};
    // The lanes of a vector that only moves memory, or the vector that the
    // function keeps in these bytes.
    unsigned lane_bytes{8};
    std::optional<hir::TypeId> field{};
};

enum class MemoryUnitUse { Transfer, ScalarTransfer, Initializer };

// The units that cover `size` bytes with the fewest instructions per byte
// that the target's memory accesses allow, preferring naturally aligned
// accesses on a tie: stores at `store_alignment` and, unless absent, loads
// at `load_alignment`, both the alignment of offset zero.
[[nodiscard]] std::vector<MemoryUnit> plan_memory_units(
    std::uint64_t size, std::optional<unsigned> load_alignment,
    unsigned store_alignment, const Subtarget& subtarget,
    const CompilerOptions& options, MemoryUnitUse use = MemoryUnitUse::Transfer);
// Every byte of an integer zero splat has the same known representation.
[[nodiscard]] bool zero_splat(const ManagedFunction& function, ValueId id);
// The type through which a unit is accessed, which may alias any object.
[[nodiscard]] hir::TypeId memory_unit_type(hir::Module& module, const MemoryUnit& unit);
// How many equal units a copy or fill repeats in straight-line code before
// a loop is shorter (size goals) or the code grows too large (speed goals).
[[nodiscard]] unsigned straight_unit_limit(const CompilerOptions& options);

enum class MemoryExpansion { Codegen, Assignment };
// Expands $::memcpy, $::memmove, and $::memset into unit loads and stores,
// and loops where the count is not a constant or the run is long.
bool expand_memory_intrinsics(ManagedFunction& function, hir::Module& module,
                              const Subtarget& subtarget, const CompilerOptions& options,
                              MemoryExpansion mode = MemoryExpansion::Codegen,
                              std::span<const sample::BlockCount> counts = {});

// Whether a phi of the function joins records.
[[nodiscard]] bool joins_records(const ManagedFunction& function, const hir::Module& module);

// Copies the records that only stores consume as units, without the
// temporary that holds a record value (-ftree-sra).
bool copy_records_by_units(ManagedFunction& function, const ManagedModule& managed, hir::Module& module,
                           const Subtarget& subtarget, const CompilerOptions& options);

[[nodiscard]] bool allows_slot_phis(const ManagedFunction& function, const hir::Module& module);
[[nodiscard]] bool allows_local_sra(const ManagedFunction& function, const hir::Module& module);

// Promote scalar cells and the vector cells created by native ABI splitting.
void promote_scalar_slots(ManagedFunction& function, const hir::Module& module,
                          std::span<const SlotId> vector_cells = {});

// Turn constant-offset accesses to contained local records into scalar cells,
// after record copies have been expanded. Scalar promotion builds their SSA.
bool scalarize_local_records(ManagedFunction& function, hir::Module& module,
                             const Subtarget& subtarget);

enum class RecordPieceBank { Unsupported, Integer, PackedInteger, Floating, PackedFloating, Vector };

// The scalar representation of the bytes that travel in one ABI register.
struct RecordRegisterPiece {
    unsigned offset;
    unsigned bytes;
    unsigned low_padding_bits;
    hir::TypeId type;
    bool packed_floats{};

    friend bool operator==(const RecordRegisterPiece&, const RecordRegisterPiece&) = default;
};

using RecordPieceBankFor = std::function<RecordPieceBank(const ValuePiece&)>;
std::vector<RecordRegisterPiece> record_register_pieces(
    hir::Module& module, const Subtarget& subtarget, const ReturnAssignment& assignment,
    const RecordPieceBankFor& bank_for);

std::vector<RecordRegisterPiece> record_register_pieces(
    hir::Module& module, const Subtarget& subtarget, const ArgumentAssignment& assignment,
    const RecordPieceBankFor& bank_for);

using RecordCallPieces = std::function<std::vector<RecordRegisterPiece>(const ManagedValue& call)>;
using RecordCallArgumentPieces =
    std::function<std::vector<RecordRegisterPiece>(const ManagedValue& call, std::size_t index)>;
bool scalarize_record_boundaries(ManagedFunction& function, hir::Module& module,
                                 const Subtarget& subtarget, const CompilerOptions& options,
                                 std::span<const RecordRegisterPiece> returns,
                                 const RecordCallPieces& results, const RecordCallArgumentPieces& arguments,
                                 bool returned_calls);

// A call's surviving ABI result captures, in piece order.
using RecordResultCaptures =
    std::unordered_map<std::uint32_t, std::vector<std::pair<unsigned, ValueId>>>;
RecordResultCaptures record_result_captures(const ManagedFunction& function);

// Whether a target reads record argument `index` of a call from memory.
using RecordArgumentFilter = std::function<bool(const ManagedValue& call, std::size_t index)>;

// Fill contiguous stack arguments and caller-owned indirect copies before
// selection. The selector still places the remaining register pieces.
using RecordCallLayout = std::function<std::optional<SignatureLayout>(const ManagedValue&)>;
bool prepare_record_arguments(ManagedFunction& function, hir::Module& module,
                              const Subtarget& subtarget, const CompilerOptions& options,
                              const RecordCallLayout& classify);

// Integer-register pieces a target can pass without a record's memory image.
using RecordArgumentPieces =
    std::function<std::vector<ValuePiece>(const ManagedValue& call, std::size_t index)>;
bool split_record_arguments(ManagedFunction& function, hir::Module& module,
                            const Subtarget& subtarget, const RecordArgumentPieces& pieces,
                            bool split_memory_loads = false);
// Scalar replacement and ordinary scalar cleanup after native ABI splitting.
void optimize_record_arguments(ManagedFunction& function, hir::Module& module,
                               const Subtarget& subtarget, const CompilerOptions& options,
                               Diagnostics& diagnostics);

// Resolve record parameter storage after ABI planning and ordinary MIR passes.
bool lower_record_parameters(ManagedFunction& function, hir::Module& module,
                             const Subtarget& subtarget, const CompilerOptions& options,
                             const std::vector<ArgumentAssignment>& arguments,
                             const RecordPieceBankFor& bank_for, const RecordArgumentFilter& reads);

template <class Classify>
bool lower_record_parameter_storage(ManagedFunction& function, hir::Module& module,
                                    const Subtarget& subtarget, const CompilerOptions& options,
                                    Classify classify, const RecordPieceBankFor& bank_for,
                                    const RecordArgumentFilter& reads = {}) {
    const auto layout = classify(module.function(function.source));
    return layout && lower_record_parameters(function, module, subtarget, options,
                                              layout->call.arguments, bank_for, reads);
}

// After optimization, for targets that place records at call and return
// boundaries directly: call arguments read from memory (those `reads`
// accepts, or all), call results delivered into slots, returns read from
// memory, and the function's result object (CallArgument::in_memory,
// ManagedValue::slot on a call, ManagedTerminator::in_memory,
// ManagedSlot::result). Leave returned calls intact for selectors that
// forward register results by value.
bool lower_record_boundaries(ManagedFunction& function, hir::Module& module,
                             const TargetInfo& target, const GroupEffects* effects,
                             const RecordArgumentFilter& reads = {}, bool result_object = true);

// Value replacements collected by one sweep and applied to every use at once,
// instead of rescanning the function per replaced value. Chains resolve to
// their final value. A sweep that inspects operands rewrites each value with
// `rewrite` before inspecting it, which sees every replacement made so far.
class ValueReplacements {
public:
    void add(ValueId from, ValueId to);
    [[nodiscard]] bool empty() const { return targets_.empty(); }
    [[nodiscard]] ValueId resolve(ValueId id);
    void rewrite(ManagedValue& value);
    void apply(ManagedFunction& function);

private:
    std::unordered_map<std::uint32_t, ValueId> targets_;
};

// Project source assignments onto a copied block or block fragment. The
// value map returns no value for an omitted computation. Return the end
// of this fragment, for consecutive copies sharing one destination.
std::size_t copy_debug_bindings(ManagedFunction& function, BlockId source,
                                const ManagedBlock& destination, std::size_t first,
                                const std::function<std::optional<ValueId>(ValueId)>& map);

// Several scalar iterations execute together here. A variable assigned in
// the loop has no single scalar value unless the transform rebinds it.
void kill_packed_debug_bindings(ManagedFunction& function, const CanonicalLoop& loop,
                                BlockId packed);

// Keep assignments in sequence even when every nearby instruction goes.
void preserve_debug_positions(ManagedFunction& function,
                              const std::function<bool(ValueId)>& removed);

// Keep debug bindings on the values, blocks, and slots that a transformation
// renumbers, replaces, or removes.
void remap_debug_values(ManagedFunction& function,
                        const std::vector<std::optional<ValueId>>& remap);
void replace_debug_value(ManagedFunction& function, ValueId from, ValueId to);
// Move the bindings of a single-predecessor successor along with its code.
void append_debug_bindings(ManagedFunction& function, const ManagedBlock& head, BlockId next);

// A store to `slot` leaves its place in `block`. A variable that the slot
// holds has the stored value from there on, where the store wrote all of it.
void keep_departing_assignment(ManagedFunction& function, BlockId block, ValueId store, SlotId slot, bool whole);
// The test in INNER joins the one that OWNER ends with and runs in any case.
// What INNER assigned is known only behind both tests, in TARGET.
void join_debug_tests(ManagedFunction& function, BlockId owner, BlockId inner, BlockId target);
// The code of LOOP goes. What it assigned is unknown behind EXIT, which stays.
void forget_loop_assignments(ManagedFunction& function, const NaturalLoop& loop, BlockId exit);
// `sum`, the last value of `block`, replaces `old`: what computes it stands
// from place `end` on and keeps the source position of `old`. Its variable
// has no value in between, and the assignments that `old` came before are
// not made where the sum runs.
void delay_debug_assignment(ManagedFunction& function, const ManagedBlock& block, std::size_t end,
                            ValueId old, ValueId sum);
// A bypassed block may still have source assignments. Their values hold in TO
// if every path into it ran FROM; PARTIAL says that one before TO's own
// predecessors did not.
void forward_debug_bindings(ManagedFunction& function, BlockId from, BlockId to, bool partial = false);
// An in-place rewrite can preserve all executable uses without preserving
// the entire source value. Keep its assignment as an end of availability.
void discard_debug_values(ManagedFunction& function,
                          const std::function<bool(ValueId)>& changed);
void remap_debug_blocks(ManagedFunction& function,
                        const std::vector<std::optional<BlockId>>& remap);
DebugVariableId add_debug_fragment(ManagedFunction& function, DebugVariableId variable,
                                   hir::TypeId type, std::uint64_t offset, std::uint64_t bytes,
                                   std::optional<SlotId> slot = {});
void remap_debug_slots(ManagedFunction& function,
                       const std::vector<std::optional<SlotId>>& remap);

void rewrite_recorded_use(ManagedFunction& function, const ValueUse& use,
                          ValueId from, ValueId to);

// Copy large local initializers from a private constant.
void copy_initializer_images(ManagedFunction& function, hir::Module& hir,
                             data::Module& data, const Subtarget& subtarget,
                             const CompilerOptions& options);

// Materialize the immutable images recognized in this body.
bool share_immutable_aggregate_slots(ManagedFunction& function, hir::Module& hir,
                                     data::Module& data, const Subtarget& subtarget,
                                     const CompilerOptions& options);

// Reverse postorder from the entry, then the unreachable blocks, so that a
// definition precedes its uses other than those of phis.
[[nodiscard]] std::vector<BlockId> definition_order(const ManagedFunction& function);

// Keep canonical dense value IDs after a transformation removes definitions.
// The helper rewrites every value-bearing MIR edge, including effect owners,
// parameter lists, phi inputs, and terminators.
void compact_managed_values(ManagedFunction& function);

// Removes effectful values whose uses were already replaced and reconnects
// the effect chain around them.
void remove_effectful_values(ManagedFunction& function,
                             const std::unordered_set<std::uint32_t>& removed);

// Removes value `id` from `block`, joining the block's effect chain around
// it when it is effectful.
void take_from_block(ManagedFunction& function, ValueId id, BlockId block);

// Moves value `id` from block `from` to the start of block `to`, after its
// phis; an effectful value leaves the effect chain of `from` and starts
// that of `to`.
void move_to_block_start(ManagedFunction& function, ValueId id, BlockId from, BlockId to);

// Forms `address` again at `position` of `block`, from the values that
// `reaches` accepts there: copies, operands first, of the slot addresses,
// integer constants, reinterpretations, and constant-index addresses of its
// computation that it rejects, unless the block forms the same before the
// position. Returns the address there, or nothing, with the function
// unchanged, when another operation forms part of it.
[[nodiscard]] std::optional<ValueId> form_address_again(
    ManagedFunction& function, ValueId address, BlockId block, std::size_t position,
    const std::function<bool(ValueId)>& reaches);

// The registers that values a forwarded load would keep alive across a call
// may take: by call, how many more of each bank, integer and floating, the
// registers it preserves hold beside the values already live across it;
// and the registers of each bank that a value takes.
struct CallRegisterRoom {
    std::unordered_map<std::uint32_t, std::array<unsigned, 2>> room;
    std::function<std::array<unsigned, 2>(ValueId)> weight;
};

// Replaces a non-volatile load of a location whose contents are known on
// every path, from a dominating store or load and no intervening effect
// that may change it, with that value. With the group's effects, a call
// changes only what its callee may write; with `room`, the values of each
// bank that stay known across a call fit what the call leaves room for.
// Where all predecessors of a join but one know a location that a load of the
// join reads before anything may change it, and that one branches only to the
// join and closes no cycle, a load at its end makes the location known on
// every edge: the join's load runs on that edge only. A load that may fault,
// of anything but a slot, moves there only with ENVIRONMENT, when the join
// makes it before anything that may not return or may trap, and not into the
// head of a loop.
// FORWARDED receives the block, removed load and reaching value for each
// direct load substitution, before compaction renumbers the values.
[[nodiscard]] bool forward_memory_values(ManagedFunction& function,
                                         const hir::Module& hir_module,
                                         const Subtarget& subtarget,
                                         const GroupEffects* effects = nullptr,
                                         const CallRegisterRoom* room = nullptr,
                                         const floating::Environment* environment = nullptr,
                                         const std::function<void(BlockId, ValueId, ValueId)>& forwarded = {});

// Removes the non-volatile stores whose bytes later stores of their block
// write before any operation may read them.
bool eliminate_overwritten_stores(ManagedFunction& function,
                                  const hir::Module& hir_module,
                                  const TargetInfo& target, const GroupEffects* effects);

// Moves a non-volatile store to one location out of a natural loop when it
// runs before every exit and no other memory operation of the loop may access
// its bytes; a copy runs on each exit edge instead, under a size goal only
// with one exit.
// Calls, atomics, volatile accesses, machine instructions, patch values, and
// floating operations that may raise an enabled trap keep the stores of their
// loop.
[[nodiscard]] bool sink_loop_stores(ManagedFunction& function,
                                    const hir::Module& hir_module,
                                    const TargetInfo& target,
                                    const CompilerOptions& options);

// GCC's code sinking: a pure scalar or vector value, or a non-volatile load
// of one, moves down the dominator tree toward its uses, to the start of a
// block that runs on fewer paths than its own (within a loop, on fewer of
// its passes: exits do not count) and never more often: one in no loop that
// does not hold its block. Of the candidates on the way to the
// nearest block that dominates its uses, it takes the deepest; a value that
// reads two or more operands other than constants takes instead the highest
// that runs whenever the deepest does (GCC's choice, which keeps operands
// live the shortest). A load moves only past effects that write none of its
// bytes (AccessAnalysis, with the group's effects for calls). Operations
// that may raise a trap `environment` enables keep their place, nothing
// moves into a labeled block or an empty loop latch, and a function with an
// irreducible cycle keeps its code. Returns whether a value moved.
[[nodiscard]] bool sink_code(ManagedFunction& function, const hir::Module& hir_module,
                             const TargetInfo& target,
                             const floating::Environment& environment,
                             const GroupEffects* effects = nullptr);

// Where a load of a loop may run once, before the loop, instead of in it.
enum class LoadPlacement : std::uint8_t {
    // Its bytes cannot fault, or it runs in the loop's first pass before
    // anything that may end the pass or raise a trap.
    Preheader,
    // As Preheader once the loop is entered only when its first test
    // continues.
    Entered,
};

// The non-volatile scalar loads of LOOP whose bytes no operation of the loop
// may write: no store that may overlap them, lifetime marker of their slot,
// call whose writes they may read (AccessAnalysis::may_read_call_written),
// atomic, volatile access, machine instruction, or other effect (which reach
// no slot whose address is not taken), placed by loop_load_placement.
[[nodiscard]] std::unordered_map<std::uint32_t, LoadPlacement> invariant_loop_loads(
    const ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const CanonicalLoop& loop, const DominatorTree& dominators,
    const AccessAnalysis& analysis,
    std::span<const std::optional<BlockId>> definitions);

// The alignment that load or store `value` assumes of its address: the one
// proven for it, else its type's, which a typedef request may lower.
[[nodiscard]] std::uint64_t assumed_alignment(const ManagedFunction& function,
                                              const hir::Module& hir_module,
                                              const TargetInfo& target,
                                              const ManagedValue& value);

// Whether `access` reads bytes at a constant place within a slot or an
// object that the compilation group defines, which cannot fault for an
// access that assumes `alignment`: the storage's alignment and the offset
// are multiples of it.
[[nodiscard]] bool faultless_access(const ManagedFunction& function,
                                    const hir::Module& hir_module,
                                    const TargetInfo& target, const MemoryAccess& access,
                                    std::uint64_t alignment);

// Bytes remaining in a plain slot or a defined object, zero if unknown.
[[nodiscard]] std::uint64_t readable_extent(const ManagedFunction& function, const hir::Module& module,
                                            const TargetInfo& target, ValueId base, std::uint64_t alignment);

// A load with a bounded subscript from identified storage and sufficient
// alignment may execute even on a path that skipped the original read.
[[nodiscard]] bool faultless_indexed_load(const ManagedFunction& function,
                                          const hir::Module& hir_module,
                                          const TargetInfo& target,
                                          const MemoryAccess& access,
                                          std::uint64_t required_alignment = 1);

// Where an operation that may fault at `position` of `block`, a block of LOOP,
// may run once before the loop instead: when the loop's first pass runs it
// before a latch or an exit, except the header's first test (Entered), and
// after no inner loop, call or other effect that may not return, or floating
// operation that may raise a trap `environment` enables.
[[nodiscard]] std::optional<LoadPlacement> first_pass_placement(
    const ManagedFunction& function, const hir::Module& hir_module,
    const floating::Environment& environment, const CanonicalLoop& loop,
    const DominatorTree& dominators, const AccessAnalysis& analysis,
    BlockId block, std::size_t position);

// The same for a load of `access`, which runs anywhere when its bytes cannot
// fault for it (faultless_access).
[[nodiscard]] std::optional<LoadPlacement> loop_load_placement(
    const ManagedFunction& function, const hir::Module& hir_module,
    const TargetInfo& target, const floating::Environment& environment,
    const CanonicalLoop& loop, const DominatorTree& dominators,
    const AccessAnalysis& analysis, BlockId block, std::size_t position,
    const MemoryAccess& access);

// The initial bytes of the const objects defined in the compilation group
// whose contents no store, loader, or patcher may change.
class ConstantObjects {
public:
    ConstantObjects(const hir::Module& hir_module,
                    const data::Module& data_module,
                    const CompilerOptions& options);
    // The `bytes` bytes at `offset` as an integer in the target byte order,
    // unless they are unknown or hold a relocation.
    [[nodiscard]] std::optional<UInt128> read(hir::ObjectId object,
                                              std::int64_t offset,
                                              unsigned bytes) const;
    // The function whose address the `bytes` bytes at `offset` hold.
    [[nodiscard]] std::optional<hir::FunctionId> read_function(hir::ObjectId object,
                                                               std::int64_t offset,
                                                               std::uint64_t bytes) const;
    // What a scalar load of `type` and `size` bytes at `offset` reads, as
    // its constant's bits; nothing for a bool whose byte is not 0 or 1.
    [[nodiscard]] std::optional<UInt128> read_scalar(
        const hir::Module& hir_module, hir::TypeId type, hir::ObjectId object,
        std::int64_t offset, std::uint64_t size) const;

private:
    struct Image {
        std::vector<unsigned char> bytes;
        std::vector<data::Relocation> relocations;
    };
    ByteOrder byte_order_;
    std::unordered_map<std::uint32_t, Image> images_;
};

// Replaces non-volatile scalar loads from constant offsets of such objects
// with constants and function addresses.
[[nodiscard]] bool fold_constant_object_reads(ManagedFunction& function,
                                              const hir::Module& hir_module,
                                              const ConstantObjects& objects,
                                              const TargetInfo& target,
                                              std::span<const std::optional<hir::ObjectId>> arguments = {},
                                              std::unordered_set<std::uint32_t>* folded_blocks = nullptr);
void fold_private_object_reads(ManagedModule& module, const hir::Module& hir_module,
                               const ConstantObjects& objects, const TargetInfo& target);

// Makes the calls direct whose target can only hold the address of one
// function of the call's own type, and returns those functions. `objects`,
// if any, resolves addresses that immutable objects hold.
[[nodiscard]] bool has_indirect_calls(const ManagedFunction& function);
[[nodiscard]] bool can_bind_call(const hir::Module& module, const ManagedValue& call,
                                 hir::FunctionId callee);
std::vector<hir::FunctionId> bind_known_calls(ManagedFunction& function, const hir::Module& module,
                                              const TargetInfo& target, const ConstantObjects* objects);
// Puts a direct call of CALLEE beside an indirect call, for the case that its
// target is CALLEE's address. Returns the blocks of the direct call, of the
// indirect call and of what follows them, in layout order.
std::array<BlockId, 3> guard_known_call(ManagedFunction& function, const hir::Module& module, BlockId site,
                                        std::size_t position, hir::FunctionId callee);

// Shared identity-preserving cleanup used by CFG transforms after they make
// one or more non-addressable blocks unreachable.
void prune_unreachable_blocks(ManagedFunction& function);

// Removes the effect-free values that nothing uses, except floating
// operations that may raise an exception `environment` traps.
void remove_dead_values(ManagedFunction& function,
                        const hir::Module& hir_module,
                        const floating::Environment& environment);

} // namespace cross::mir
