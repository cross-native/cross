// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/branch_probability.hpp"
#include "common/compact.hpp"

// Machine IR is deliberately target-neutral.  Targets select opcodes, physical
// register numbers, and calling-convention details; the middle end owns the
// CFG, virtual-register, and frame invariants declared here.

#include "common/diagnostic.hpp"
#include "common/sample_profile.hpp"
#include "middle/hir.hpp"
#include "middle/mir.hpp"
#include "middle/mir_analysis.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <type_traits>
#include <unordered_map>
#include <variant>
#include <vector>

namespace cross::machine {

struct BlockId {
    std::uint32_t value{};
    friend bool operator==(BlockId, BlockId) = default;
};

struct VirtualRegisterId {
    std::uint32_t value{};
    friend bool operator==(VirtualRegisterId, VirtualRegisterId) = default;
};

struct PhysicalRegisterId {
    std::uint32_t value{};
    friend bool operator==(PhysicalRegisterId, PhysicalRegisterId) = default;
};

// Exact target register views are distinct from physical storage: on x86,
// for example, `ah` and `al` share one register but name different bit ranges.
// Machine IR keeps the target-local dense identity without retaining source
// spelling or imposing one architecture's alias model on another.
struct TargetRegisterViewId {
    static constexpr std::uint16_t invalid_value =
        std::numeric_limits<std::uint16_t>::max();
    std::uint16_t value{invalid_value};

    [[nodiscard]] constexpr bool valid() const { return value != invalid_value; }
    friend constexpr bool operator==(TargetRegisterViewId,
                                     TargetRegisterViewId) = default;
};

struct StackSlotId {
    std::uint32_t value{};
    friend bool operator==(StackSlotId, StackSlotId) = default;
};

// Target opcodes are dense, target-local identities.  Machine IR never owns
// their textual spelling: the active target's machine description maps an ID
// to diagnostics, instruction properties, scheduling data, and assembly
// lowering.  Value zero is reserved for "no opcode" so generic instructions
// cannot accidentally masquerade as selected target instructions.
struct TargetOpcodeId {
    std::uint32_t value{};

    constexpr TargetOpcodeId() = default;
    constexpr TargetOpcodeId(std::uint32_t raw) : value(raw) {}

    template <typename TargetOpcode>
        requires std::is_enum_v<TargetOpcode>
    constexpr TargetOpcodeId(TargetOpcode opcode)
        : value(static_cast<std::uint32_t>(opcode)) {}

    template <typename TargetOpcode>
        requires std::is_enum_v<TargetOpcode>
    constexpr TargetOpcodeId& operator=(TargetOpcode opcode) {
        value = static_cast<std::uint32_t>(opcode);
        return *this;
    }

    [[nodiscard]] constexpr bool valid() const { return value != 0; }
    [[nodiscard]] constexpr bool empty() const { return !valid(); }
    friend constexpr bool operator==(TargetOpcodeId, TargetOpcodeId) = default;

    template <typename TargetOpcode>
        requires std::is_enum_v<TargetOpcode>
    friend constexpr bool operator==(TargetOpcodeId left,
                                     TargetOpcode right) {
        return left.value == static_cast<std::uint32_t>(right);
    }

    template <typename TargetOpcode>
        requires std::is_enum_v<TargetOpcode>
    friend constexpr bool operator==(TargetOpcode left,
                                     TargetOpcodeId right) {
        return right == left;
    }
};

// Integer modes name values by their representation width, not a host type.
// A target may use any positive width, including target-specific extended ones.
struct IntegerMode {
    std::uint16_t bits{};

    constexpr IntegerMode() = default;
    constexpr IntegerMode(unsigned width)
        : bits(static_cast<std::uint16_t>(width > 65535U ? 65535U : width)),
          wide_bits_(width > 65535U ? width : 0U) {}

    [[nodiscard]] constexpr unsigned representation_bits() const {
        return wide_bits_ ? wide_bits_ : bits;
    }
    [[nodiscard]] constexpr bool valid() const { return bits != 0; }
    friend constexpr bool operator==(IntegerMode, IntegerMode) = default;

private:
    // A memory value can exceed the width of every register mode.
    std::uint32_t wide_bits_{};
};

inline constexpr IntegerMode i1{1};
inline constexpr IntegerMode i8{8};
inline constexpr IntegerMode i16{16};
inline constexpr IntegerMode i32{32};
inline constexpr IntegerMode i64{64};
inline constexpr IntegerMode i128{128};

enum class RegisterKind { Virtual, Physical };

// The representation width alone cannot distinguish an integer/pointer value
// from a scalar floating or vector value. Targets use this class to choose a
// physical register bank while keeping the Machine IR contract independent of
// architecture-specific register names.
enum class VirtualRegisterClass { Integer, Floating, Vector, Memory };

struct Register {
    RegisterKind kind{RegisterKind::Virtual};
    std::uint32_t id{};
    IntegerMode mode{};

    [[nodiscard]] static constexpr Register virtual_register(VirtualRegisterId id,
                                                               IntegerMode mode) {
        return {RegisterKind::Virtual, id.value, mode};
    }
    [[nodiscard]] static constexpr Register physical_register(PhysicalRegisterId id,
                                                                IntegerMode mode) {
        return {RegisterKind::Physical, id.value, mode};
    }
    friend constexpr bool operator==(Register, Register) = default;
};

struct RegisterOperand {
    Register value;
    friend bool operator==(const RegisterOperand&,
                           const RegisterOperand&) = default;
};

struct ImmediateOperand {
    std::uint64_t value{};
    std::uint64_t high{};
    IntegerMode mode{};
    bool is_signed{};
    friend bool operator==(const ImmediateOperand&,
                           const ImmediateOperand&) = default;
};

struct TargetRelocationId {
    std::uint16_t value{};
    friend bool operator==(TargetRelocationId, TargetRelocationId) = default;
};

// The target chooses the relocation spelling and code model.  The symbol name
// is the canonical HIR linkage name when the operand originates in Cross.
struct SymbolOperand {
    std::string name;
    std::int64_t addend{};
    bool is_function{};
    OptionalId<hir::ObjectId> object;
    OptionalId<hir::FunctionId> function{};
    OptionalId<hir::LabelId> label{};
    // The function's own jump table of this index, whose assembler label
    // the target spells as `name`.
    std::optional<std::uint32_t> jump_table{};
    TargetRelocationId relocation{};
    std::optional<std::uint32_t> patch_cell{};
    // A data object addressed without the base register of its data base.
    bool without_data_base{};
    friend bool operator==(const SymbolOperand&,
                           const SymbolOperand&) = default;
};

struct BlockOperand {
    BlockId target;
    friend bool operator==(const BlockOperand&,
                           const BlockOperand&) = default;
};

struct StackSlotOperand {
    StackSlotId slot;
    std::int32_t offset{};
    IntegerMode mode{};
    friend bool operator==(const StackSlotOperand&,
                           const StackSlotOperand&) = default;
};

enum class AbiStackArea { Incoming, Outgoing };

struct AbiStackOperand {
    AbiStackArea area;
    std::uint32_t offset{};
    friend bool operator==(const AbiStackOperand&, const AbiStackOperand&) = default;
};

struct FrameAddressOperand {
    Register base;
    std::int32_t offset{};
    friend bool operator==(const FrameAddressOperand&, const FrameAddressOperand&) = default;
};

enum class LiteralPoolKind { Integer, Floating, Vector, BytePattern };

// A pool reference keeps the literal bits until emission interns the symbol.
struct LiteralPoolOperand {
    ImmediateOperand value;
    TargetRelocationId relocation{};
    std::int64_t addend{};
    LiteralPoolKind kind{LiteralPoolKind::Integer};
    // For vector entries wider than the two words in value.
    CompactVector<std::uint64_t> trailing_words{};
    friend bool operator==(const LiteralPoolOperand&, const LiteralPoolOperand&) = default;
};

using Operand = std::variant<RegisterOperand, ImmediateOperand, SymbolOperand,
                             BlockOperand, StackSlotOperand, AbiStackOperand,
                             FrameAddressOperand, LiteralPoolOperand>;

enum class StackSlotKind { Local, Spill, OutgoingArgument, IncomingArgument, CalleeSave };

struct StackSlot {
    StackSlotId id;
    StackSlotKind kind{StackSlotKind::Local};
    std::uint32_t size{};
    std::uint32_t alignment{1};
    std::optional<std::int32_t> frame_offset;
    SourceLocation location;
    std::string name;
    std::optional<TargetRegisterViewId> hard_register;
    std::optional<Register> saved_register;
    // A target may keep an explicit fallback home for a virtual register and
    // elide it after physical assignment. Elision is represented explicitly
    // so finalized-frame verification never mistakes a missing offset for a
    // partially lowered slot.
    std::optional<VirtualRegisterId> spill_for;
    // Slots with the same color have disjoint lifetimes and share one
    // finalized frame range, as large and as aligned as their largest
    // member needs: spill homes that the target allocator colors, and locals
    // that share_frame_slots colors. Generic Machine IR verification treats
    // it as optional layout metadata.
    std::optional<std::uint32_t> frame_color;
    bool elided{};
    // An incoming argument's slot that can be the home of the value that a
    // load of it defines: `spill_for` is in it from the entry on.
    bool arrives{};
    // The object is the memory whose address slot `address_home` holds, as a
    // function's result object in its caller's memory is; this slot itself
    // stores nothing.
    std::optional<StackSlotId> address_home;
};

enum class FrameOperation { AdjustStack, CopyBase, Save, Restore };
enum class FrameUpdate { None, BeforeMemory, AfterMemory };
// Placement of materialized fixed-frame instructions. Component transfers
// belong to separate shrink-wrapping. Entry instructions precede the entry
// block's label, so backedges skip the entry setup.
enum class FrameRegion {
    Component,
    Prologue,
    Epilogue,
    Entry,
    PinnedPrologue,
    SchedulableRestore,
    BodyRestore,
    PrologueLoadGap,
};

struct FrameTransfer {
    Register reg;
    std::int32_t offset{};
    // Required for selected save/restore forms; absent only during construction.
    std::optional<StackSlotId> slot;
    friend bool operator==(const FrameTransfer&, const FrameTransfer&) = default;
};

enum class FrameUnwindKind : std::uint8_t {
    Cfa, CfaRegister, CfaOffset, Offset, Restore, Undefined,
    SehPush, SehAllocate, SehFrame, SehSave, SehSaveXmm, SehEndPrologue,
};

struct FrameUnwindRecord {
    FrameUnwindKind kind;
    unsigned reg{}; // DWARF register number for both formats
    std::int64_t offset{};
    // With Cfa, load the anchor from this base and displacement.
    std::optional<std::pair<unsigned, std::int64_t>> anchor_home{};
};

struct FrameEffect {
    FrameOperation operation{FrameOperation::AdjustStack};
    Register base;
    std::optional<Register> destination;
    std::int32_t stack_delta{};
    FrameUpdate update{FrameUpdate::None};
    // One selected instruction may transfer several independent registers.
    std::vector<FrameTransfer> transfers;
    FrameRegion region{FrameRegion::Component};
};

// Patch metadata is carried independently from an immediate so legalization,
// allocation, and printing cannot accidentally turn a siteful patch source
// into an ordinary constant. The target printer defines the label immediately
// after the selected contiguous field; the data emitter may relocate `sink`
// to that label minus the field width.
struct PatchSite {
    std::uint32_t identity{};
    unsigned field_bits{};
    std::optional<mir::PatchSink> sink;
};

enum class InstructionKind : std::uint8_t {
    Target,
    Copy,
    Call,
    Branch,
    ConditionalBranch,
    IndirectBranch,
    Return,
    Unreachable,
    Trap,
    ImplicitDef,
    Scratch,
};

// A narrow register may cross a wider ABI result boundary without first
// materializing the extended value. The target places each result piece from
// this semantic extension directly. None means the return use already has
// the complete logical result width.
enum class ExtensionKind : std::uint8_t { None, Zero, Sign };

// A result that its ABI carries in several pieces may be returned piece by
// piece, so that each piece comes from the cheapest value that holds its
// bits.  Pieces means that uses[i] of a return, or defs[i] of a call, holds
// the value bits of the i-th piece of the result layout, in a register as
// wide as those bits.
enum class ResultComposition : std::uint8_t { None, Pieces };

// A selected boundary value may consume only a contiguous bit range of its
// logical ABI value.  Keeping this projection separate from the target opcode
// lets calling-convention lowering select the required transport piece without
// first materializing the complete source value.  The defining register holds
// exactly `bit_width` bits beginning at `bit_offset`, where offset zero names
// the least-significant bit independently of target byte order.
struct ValueProjection {
    std::uint32_t bit_offset{};
    std::uint32_t bit_width{};
    friend bool operator==(ValueProjection, ValueProjection) = default;
};

// `defs`, `uses`, and `clobbers` describe register effects independently from
// target operand spelling.  A call's first operand is its callee (symbol or
// register). Branch operands contain their target block(s): one for Branch,
// two for ConditionalBranch. A target opcode may use the same operands but is
// otherwise interpreted solely by its target lowering/emitter.
struct OperandConstraint {
    enum class Role : std::uint8_t { Def, Use };
    enum class Kind : std::uint8_t { Fixed, Subset, Early };
    Role role{Role::Def};
    std::uint16_t index{};
    Kind kind{Kind::Fixed};
    std::uint16_t subset{};
    PhysicalRegisterId unit;
};

// An instruction encoding requires the definition and use to name the
// same storage. Selection can use distinct SSA operands until the tie is
// satisfied by coalescing or a preparatory copy.
struct OperandTie {
    std::uint16_t definition{};
    std::uint16_t use{};
    friend bool operator==(const OperandTie&, const OperandTie&) = default;
};

// Relationships between a selected definition and input. An input read
// after the result is written must retain its storage until that read.
struct AllocationOperand {
    enum class Kind : std::uint8_t { Prefer, PreserveLowBits, ReadAfterWrite, StorageCopy };
    OperandTie pair;
    Kind kind;
    // The selected form writes first only when this input dies here.
    std::optional<std::uint16_t> when_dead;
    friend bool operator==(const AllocationOperand&, const AllocationOperand&) = default;
};

// A physical endpoint or scratch that selection makes unavailable at a
// particular point, including the parallel copies of the block's PHIs.
struct RegisterReservation {
    enum class Scope : std::uint8_t { Across, Uses, Defs, PhiUses, PhiDefs };
    PhysicalRegisterId unit;
    Scope scope{Scope::Across};
    // This value may already occupy the endpoint.
    std::optional<VirtualRegisterId> exempt;
    friend bool operator==(const RegisterReservation&, const RegisterReservation&) = default;
};

// The selected expansion writes these units if any listed value takes its
// fallback location. An empty trigger list denotes mandatory staging.
struct HomeRegisterEffect {
    std::vector<PhysicalRegisterId> units;
    std::vector<VirtualRegisterId> when_unassigned;
    friend bool operator==(const HomeRegisterEffect&, const HomeRegisterEffect&) = default;
};

struct Instruction {
    SourceLocation location;
    std::vector<Operand> operands;
    std::vector<Register> defs;
    std::vector<Register> uses;
    std::vector<Register> clobbers;
    CompactVector<OperandConstraint> constraints;
    CompactVector<OperandTie> ties;
    CompactVector<AllocationOperand> allocation_operands;
    CompactVector<RegisterReservation> register_reservations;
    CompactVector<HomeRegisterEffect> home_register_effects;
    // Selected operands or results whose expansion addresses their frame homes.
    CompactVector<VirtualRegisterId> required_homes;
    // Physical ABI transport of a selected copy, even when that register
    // would otherwise be reserved from use as an allocator temporary.
    CompactVector<PhysicalRegisterId> abi_copy_endpoints;
    CompactVector<Register> call_preserved_views;
    // Virtual registers whose assigned physical storage must survive this
    // call. A volatile allocation is split through its spill home immediately
    // around the call; preserved allocations need no emitted move.
    std::vector<Register> live_across_call;
    BoxedOptional<PatchSite> patch;
    struct FixedForm {
        const InstructionEntry* form{};
        std::vector<mir::FixedOperand> fields;
    };
    BoxedOptional<FixedForm> fixed_form;
    // Logical source types remain attached to call operands after instruction
    // selection.  Width/register class alone cannot distinguish every
    // variadic floating, vector, pointer, and by-reference boundary value.
    CompactVector<hir::TypeId> call_argument_types;
    // An argument that its ABI carries in several pieces may take one
    // operand per piece, in layout order, each holding the value bits of its
    // piece in a register as wide as those bits: argument i then has
    // call_argument_pieces[i] operands. Empty means one operand each.
    CompactVector<std::uint16_t> call_argument_pieces;
    // A record argument that the call reads from memory as it starts has
    // the record's address as its operand and here the alignment of that
    // memory; zero marks any other argument, and empty means none.
    CompactVector<std::uint16_t> call_memory_alignments;
    // The bytes a load or store accesses, as the source function's access
    // analysis names them; absent when unknown. Scheduling within a block
    // lets accesses that mir::may_alias() keeps apart pass each other.
    BoxedOptional<mir::MemoryAccess> memory;
    BoxedOptional<FrameEffect> frame_effect;
    // Unwind changes at the boundary after this instruction.
    CompactVector<FrameUnwindRecord> frame_unwind;
    // The word executed in this transfer's delay slot. A target NOP owns
    // an empty slot. A null pointer leaves the transfer unbundled.
    std::shared_ptr<const Instruction> delay_slot;
    // A target-local, pinned expansion. Local targets belong to this
    // sequence, while the enclosing instruction carries its CFG effects.
    std::shared_ptr<const std::vector<Instruction>> local_program;
    TargetOpcodeId opcode;
    // The innermost inlined call of the MIR function it comes from.
    OptionalId<mir::InlineSiteId> inline_site;
    // Original value of a scalar spill transfer, independently of its
    // selected stack operand and the register staging the transfer.
    OptionalId<VirtualRegisterId> spill_value;
    // Targets may fold a comparison into a conditional operation and retain
    // its selected comparison/test opcode here.  The identity and
    // interpretation are target-owned; generic Machine IR only verifies that
    // non-target instructions use it where the contract permits.
    TargetOpcodeId condition_predicate;
    // Direct calls retain canonical identity independently from symbol
    // spelling so IPA and target ABI planning never reverse-map assembler
    // names. Indirect calls leave this empty.
    OptionalId<hir::FunctionId> direct_callee;
    std::uint32_t call_probe{};
    OptionalId<hir::FunctionId> probe_callee;
    OptionalId<hir::TypeId> call_signature;
    // The local slot that a call delivers its record result into instead of
    // a register, or the function's result object that a return returns;
    // an incoming-argument slot instead holds the address of that memory.
    OptionalId<StackSlotId> result_slot;
    // A return whose one use addresses the record it returns: the alignment
    // of that memory.
    unsigned returned_memory_alignment{};
    std::optional<ValueProjection> input_projection;
    // An entry definition of a whole source parameter, for debug locations
    // and facts about its ABI representation.
    std::optional<std::uint32_t> source_parameter;
    // A record capture writes its one cell, or reads an unsigned byte unit
    // in record address order, or takes a caller-owned object's address.
    OptionalId<StackSlotId> parameter_slot;
    std::optional<std::uint32_t> parameter_byte_offset;
    // With -g, one more than the index in Function::debug_states of what
    // the variables hold before the instruction; zero for an instruction
    // that a pass adds. Nothing else reads it.
    std::uint32_t debug_state{};
    // With -g, the place of a selected instruction in their original order;
    // zero for one that a pass adds.
    std::uint32_t debug_order{};
    // This instruction does a part of `source`, or all of it, in its place.
    void take_debug_place(const Instruction& source) {
        debug_state = source.debug_state;
        debug_order = source.debug_order;
    }
    // The source call whose arguments describe this transfer's return PC.
    OptionalId<mir::ValueId> debug_call;
    // End of a selected sequence delivering a virtual result in its color.
    OptionalId<VirtualRegisterId> debug_definition;
    // The upper member when two frame stores become one instruction.
    OptionalId<StackSlotId> debug_paired_store;
    // Dense identity of model-provided incoming variadic state. It is local
    // to the function's ABI model and never appears in the operand stream.
    AbiStateId variadic_state;
    InstructionKind kind{InstructionKind::Target};
    bool parameter_address : 1 {};
    // Read an immutable incoming stack piece at its use, not in the prologue.
    bool parameter_memory : 1 {};
    ExtensionKind result_extension{ExtensionKind::None};
    ResultComposition result_composition{ResultComposition::None};
    // This word continues the previous source instruction's debug row.
    bool debug_continuation : 1 {};
    bool may_load : 1 {};
    bool may_store : 1 {};
    // Stores have side effects even when nonvolatile. A target combining
    // a load and a store must still be able to distinguish the two.
    bool is_volatile_access : 1 {};
    bool has_side_effects : 1 {};
    // A floating operation that may raise a trapped exception and that its
    // function's exception behavior never runs where the source does not.
    bool may_trap : 1 {};
    bool must_tail : 1 {};
    // A live caller object may be visible to the callee at this call.
    bool may_access_frame : 1 {};
    // The callee receives our incoming object with compatible result
    // channels. Keep this proof when selection consumes result_slot.
    bool forwards_result : 1 {};
    // Combining this transfer must not require natural alignment.
    bool may_be_unaligned : 1 {};
    bool noreturn_call{};
    // Selection has resolved the call as a tail transfer.
    bool tail_transfer{};
    // All destinations of this indirect branch are CFG successors.
    bool exhaustive_targets : 1 {};
    // The call reads its argument registers directly. Each stack piece's
    // operand gives the offset written by an explicit outgoing store.
    bool fixed_arguments : 1 {};
};

// The operands of argument `index` of a call: the first and their count.
struct CallArgumentOperands {
    std::size_t first{};
    std::size_t count{};
};
[[nodiscard]] CallArgumentOperands call_argument_operands(
    const Instruction& call, std::size_t index);

struct FrameAddresses {
    FrameAddressOperand local;
    FrameAddressOperand return_address;
    std::uint32_t red_zone_storage{};
    std::uint32_t stack_usage{};
    bool dynamic{};
    // Negative callee-save displacements use this incoming-frame base.
    std::optional<Register> fixed_save_base;
};

struct FrameProgram {
    Register stack_pointer;
    std::uint32_t stack_size{};
    std::uint32_t entry_alignment{1};
    std::uint32_t entry_stack_residue{};
    std::uint32_t body_alignment{1};
    // Pinned entry/exit regions until boundary expansions have complete
    // physical effects. The instructions themselves use the ordinary schema.
    std::vector<Instruction> prologue;
    std::vector<Instruction> epilogue;
    CompactVector<FrameUnwindRecord> entry_unwind;
    // ABI initialization placed immediately before or after the stack setup.
    std::vector<Instruction> before_prologue;
    std::vector<Instruction> after_prologue;
    std::optional<FrameAddresses> addresses;
    // Realignment and probing use stack effects beyond the common linear
    // displacement model.
    bool target_stack_effects{};
    // Some ABIs reserve a word in the caller's linkage area for this save.
    std::optional<StackSlotId> caller_link_slot;
};

// A register view and the independently writable parts of the save it
// reaches. A wider reference can overlap more than one part.
struct FrameRegisterView {
    Register reg;
    unsigned parts{1};
    friend bool operator==(const FrameRegisterView&, const FrameRegisterView&) = default;
};

// A preserved register that frame instructions inside blocks save and
// restore instead of the frame program (separate shrink-wrapping): the
// register as its save transfers it; the low bits of it that the
// function's contract keeps for its callers, which a call that keeps fewer
// changes; and the references that reach what that save keeps, each a
// register and the narrowest width that reaches it, such as both halves of
// a pair under one doubleword save, or a doubleword in an even register,
// which reaches an odd one saved alone.
struct FrameComponent {
    Register saved;
    std::uint16_t kept_bits{};
    std::vector<FrameRegisterView> covers;
    friend bool operator==(const FrameComponent&, const FrameComponent&) = default;
};

struct FrameInfo {
    std::uint32_t stack_alignment{1};
    std::uint32_t local_size{};
    std::uint32_t outgoing_argument_size{};
    std::uint32_t outgoing_argument_alignment{1};
    bool realign_outgoing_arguments{};
    // Stable pre-realignment CFA anchor. A target may save/reserve it even
    // when the function's ABI does not preserve that register.
    std::optional<PhysicalRegisterId> cfa_anchor_register;
    bool calls_clobber_cfa_anchor{};
    std::optional<FrameProgram> program;
    // A delayed prologue runs on entry to this block. A frame can
    // also have disjoint regions which end before a branch. Returns
    // restore implicitly when reached with an active frame.
    std::optional<BlockId> prologue_block;
    std::vector<BlockId> other_prologues;
    std::vector<BlockId> early_epilogues;
    bool regional() const { return !early_epilogues.empty() || !other_prologues.empty(); }
    bool begins_at(BlockId id) const {
        return prologue_block == id || std::ranges::find(other_prologues, id) != other_prologues.end();
    }
    bool ends_at(BlockId id) const {
        return std::ranges::find(early_epilogues, id) != early_epilogues.end();
    }
    // Registers saved and restored inside blocks instead of by the program.
    std::vector<FrameComponent> components;
    bool has_frame_pointer{};
    bool dynamic_stack{};
    // Elision on paths without a return, and the stronger whole-frame case.
    bool elide_noreturn_saves{};
    bool elide_incoming_saves{};
    bool finalized{};
};

struct EdgeProgram {
    // An absent target runs the copies before the branch condition.
    std::optional<BlockId> target;
    std::vector<Instruction> instructions;
};

struct Block {
    BlockId id;
    SourceLocation location;
    std::string label;
    std::vector<Instruction> instructions;
    std::vector<BlockId> predecessors;
    std::vector<BlockId> successors;
    // With -g, the MIR blocks whose selected code the block holds.
    CompactVector<mir::BlockId> origins;
    CompactVector<mir::ProbeOrigin> probes;
    // How often the block ran, from a sample profile (-fprofile-sample-use).
    BoxedOptional<sample::BlockCount> count;
    [[nodiscard]] std::optional<std::uint64_t> sampled_executions() const {
        if (!count || count->unprofiled) return std::nullopt;
        return count->executions;
    }
    // In the function's cold part (-freorder-blocks-and-partition), which
    // the target emits in a section of its own after the hot part: the
    // layout lists every cold block after every hot one.
    bool cold{};
    bool reachable{};
    CompactVector<EdgeProgram> edge_programs;
    // A spilled phi holds its result on entry even when an incoming copy
    // coalesces with the destination and emits no store.
    CompactVector<StackSlotId> debug_phi_homes;
    // A duplicated test bypasses coalesced PHIs. The names still change
    // at this block's exit even though there is no register move.
    CompactVector<std::pair<VirtualRegisterId, Register>> debug_phi_copies;
    BoxedOptional<BranchPrediction> prediction;

    void redirect_successor(BlockId from, BlockId to) {
        for (auto& successor : successors)
            if (successor == from) successor = to;
        if (!prediction) return;
        if (prediction->truth == from.value) prediction->truth = to.value;
        if (prediction->falsity == from.value) prediction->falsity = to.value;
        if (prediction->truth == prediction->falsity) prediction.reset();
    }
};

// A variable of the function's MIR debug table and the register or constant
// that holds its value.
struct DebugValue {
    std::uint32_t variable{};
    std::optional<Register> value;
    std::optional<ImmediateOperand> constant;
    // The incoming register when the source parameter still holds that value.
    std::optional<Register> entry_register{};
    // A local within its lifetime, or a candidate spill home checked after scheduling.
    std::optional<StackSlotId> spill{};
    friend bool operator==(const DebugValue&, const DebugValue&) = default;
};

// A table of blocks that an indirect branch dispatches through, which the
// target emits with its function: selector value `base + i` (in the
// selector's width) reaches `entries[i]` and any other value `fallback`.
// Without `bounded` no range check guards the table: the selector's value
// cannot leave it, or doing so is undefined. The branch names the table by
// its index in `Function::jump_tables`.
struct JumpTable {
    std::vector<BlockId> entries;
    std::uint64_t base{};
    BlockId fallback;
    bool bounded{true};
};

// Defines a register without writing any bits.
[[nodiscard]] inline Instruction implicit_def(Register reg, SourceLocation location) {
    Instruction value;
    value.kind = InstructionKind::ImplicitDef;
    value.location = location;
    value.defs = {reg};
    return value;
}

struct Function {
    const Subtarget* target_override{};
    hir::FunctionId source;
    std::optional<mir::BlockId> source_entry;
    SourceLocation location;
    std::string symbol;
    AbiId abi;
    BlockId entry;
    std::vector<IntegerMode> virtual_registers;
    std::vector<VirtualRegisterClass> virtual_register_classes;
    // A target allocator may assign selected virtual registers to physical
    // storage. Unassigned values retain their spill-home fallback.
    std::vector<std::optional<PhysicalRegisterId>> virtual_register_assignments;
    // A target may declare that a pure virtual-register definition can be
    // reconstructed from an immediate at each selected use. Allocation may
    // still cache the value in a physical register; otherwise this is a
    // spill-free fallback and no materialized home is needed. The target
    // retains the defining instruction so SSA identity and diagnostics remain
    // explicit.
    // Scalar immediates and the target-independent repeated-zero vector
    // recipe may be reconstructed at uses instead of owning a spill home.
    std::vector<std::optional<ImmediateOperand>> rematerialized_immediates;
    // A target may also form a virtual register without a color again at
    // each use from its defining instruction, a pure one that reads no
    // register and then emits nothing, so that it needs no home either.
    // Registers past the end of the table are not formed again.
    std::vector<bool> rematerialized_definitions;
    // A target may give a virtual register without a color a register of
    // another bank as its home in place of a frame slot: a read moves the
    // home's bits into a register of the value's own bank and a definition
    // moves them back, where a frame home would be loaded and stored.
    // Registers past the end of the table have no such home.
    std::vector<std::optional<PhysicalRegisterId>> virtual_register_homes;
    // Where wide registers overlap narrow ones: the bits of a narrow one. A
    // wider value takes that many consecutive physical registers. Else zero.
    std::uint16_t register_part_bits{};
    // Physical storage this function must preserve: allocator colors from
    // its ABI-preserved set plus bridge saves required by stronger caller
    // contracts. The target frame lowerer owns the slots and unwind records.
    std::vector<PhysicalRegisterId> callee_saved_registers;
    std::vector<StackSlot> stack_slots;
    // Physical temporaries selected by a target for its late expansions.
    std::optional<std::array<PhysicalRegisterId, 6>> expansion_registers;
    // The target frame must provide an address base for a relaxed local jump.
    bool needs_branch_base{};
    // A second return can revisit a spill home after its last ordinary
    // use. The control-flow graph does not include that transfer.
    bool calls_returns_twice{};
    FrameInfo frame;
    std::vector<Block> blocks;
    std::vector<BlockId> layout;
    std::vector<JumpTable> jump_tables;
    struct LocalLabel {
        hir::LabelId label;
        BlockId block;
    };
    std::vector<LocalLabel> labels;
    // Selection can split a bound value further. These fragment IDs follow
    // the MIR debug variables and name byte ranges in the source variable.
    std::vector<mir::DebugFragment> debug_fragments;
    // With -g, what the variables with a known value hold at points of the
    // code, by variable, and the MIR block of each, which an instruction that
    // a pass moved to a block not holding that block's code does not hold;
    // without origins every state holds anywhere.
    std::vector<std::vector<DebugValue>> debug_states;
    std::vector<mir::BlockId> debug_origins;
    // With -g, the first Instruction::debug_order of each selected block.
    std::vector<std::uint32_t> debug_starts;
    // With -g, the calls (second) whose code an equal call (first) took over.
    std::vector<std::pair<mir::ValueId, mir::ValueId>> merged_calls;
};

struct Module {
    std::vector<Function> functions;
};

template <typename Visitor>
void for_each_instruction(const Function& function, Visitor&& visitor) {
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            visitor(instruction);
            if (instruction.delay_slot) visitor(*instruction.delay_slot);
        }
        for (const auto& program : block.edge_programs)
            for (const auto& instruction : program.instructions) visitor(instruction);
    }
    if (function.frame.program) {
        for (const auto& instruction : function.frame.program->prologue) visitor(instruction);
        for (const auto& instruction : function.frame.program->epilogue) visitor(instruction);
    }
}

// Reachable blocks in reverse postorder for a densely numbered function.
[[nodiscard]] std::vector<std::uint32_t> reverse_postorder(const Function& function);

// Whether instructions of this kind end a block.
[[nodiscard]] bool is_terminator(InstructionKind kind);

// Whether the uses of a virtual register without a color form it again, from
// an immediate or its definition, instead of reading a home.
[[nodiscard]] bool rematerialized(const Function& function, std::uint32_t id);

// The register of another bank that a virtual register without a color has
// as its home (Function::virtual_register_homes).
[[nodiscard]] std::optional<PhysicalRegisterId> home_register(const Function& function,
                                                              std::uint32_t id);
// The register that holds a virtual register's bits wherever it lives: its
// color, or else its home register.
[[nodiscard]] std::optional<PhysicalRegisterId> storage_register(const Function& function,
                                                                 std::uint32_t id);

// The first frame color above every color the function's slots use.
[[nodiscard]] std::uint32_t next_frame_color(const Function& function);
// Colors the slots of MIR's slots, which keep their numbering, that may
// share frame storage under `conflicts`: largest first, each joins the
// first color with no slot it conflicts with, or takes a new one (GCC's
// partition_stack_vars). A slot left alone keeps no color.
void share_frame_slots(Function& function, const mir::SlotConflicts& conflicts);
[[nodiscard]] std::vector<std::uint32_t> frame_slot_alias_roots(const Function& function,
                                                              std::size_t count);
struct FrameColorShape {
    std::uint32_t size{};
    std::uint32_t alignment{1};
};
// The frame range of each color the function's slots use.
[[nodiscard]] std::unordered_map<std::uint32_t, FrameColorShape> frame_color_shapes(
    const Function& function);

// Places the listed slots in preferred order, first fitting each color's
// complete range into earlier alignment holes. Bytes below begin are reserved;
// unlisted slots keep their target-owned positions. Returns the range end.
[[nodiscard]] std::uint32_t place_frame_slots(
    Function& function, const std::vector<StackSlotId>& order, std::uint32_t begin);

// Checks structural invariants only, so it can run before target-specific
// register allocation or instruction-form verification. It returns false when
// it emits one or more errors into `diagnostics`.
bool verify(const Module& module, Diagnostics& diagnostics);
bool verify(const Function& function, Diagnostics& diagnostics);
// During lowering, frame regions still have PHIs whose accesses belong
// to the incoming edges. Check the frame program after edge lowering.
bool verify_structure(const Function& function, Diagnostics& diagnostics);

[[nodiscard]] Instruction frame_instruction(TargetOpcodeId opcode,
                                             FrameEffect effect,
                                             SourceLocation location);
[[nodiscard]] bool may_return(const Function& function);
[[nodiscard]] bool can_elide_saves(const CompilerOptions& options, const hir::Function& entity);
[[nodiscard]] ReturnPaths return_paths(const Function& function);
[[nodiscard]] ReturnPaths save_paths(const Function& function);
[[nodiscard]] std::vector<bool> virtual_writes(const Function& function, const ReturnPaths& paths);
[[nodiscard]] bool verify_frame_program(const Function& function,
                                        Diagnostics& diagnostics);

} // namespace cross::machine
