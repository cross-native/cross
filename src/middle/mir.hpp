// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/data_ir.hpp"
#include "middle/hir.hpp"
#include "common/memory_order.hpp"
#include "common/rare.hpp"
#include "common/compact.hpp"
#include "common/patch_address.hpp"
#include "common/probe_map.hpp"
#include "common/sample_profile.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <unordered_set>
#include <vector>

namespace cross {
class Subtarget;
class FunctionTargets;
namespace native { struct JumpTableCosts; }
namespace sample {
struct Profile;
} // namespace sample
}

namespace cross::mir {

struct BlockId {
    std::uint32_t value{};
    friend bool operator==(BlockId, BlockId) = default;
};

struct ValueId {
    std::uint32_t value{};
    friend bool operator==(ValueId, ValueId) = default;
};

struct SlotId {
    std::uint32_t value{};
    friend bool operator==(SlotId, SlotId) = default;
};

struct EffectId {
    std::uint32_t value{};
    friend bool operator==(EffectId, EffectId) = default;
};

struct InlineSiteId {
    std::uint32_t value{};
    friend bool operator==(InlineSiteId, InlineSiteId) = default;
};

// A call to `callee` at `location` that the inliner replaced with the
// callee's body, inside the body inlined at `parent` or in the function
// itself.
struct InlineSite {
    hir::FunctionId callee;
    SourceLocation location;
    std::optional<InlineSiteId> parent;
    std::uint32_t call_probe{};
};

struct ProbeOrigin {
    std::uint32_t id{};
    std::optional<InlineSiteId> site;
    sample::ProbeKind kind{sample::ProbeKind::Block};
};

struct DebugVariableId {
    std::uint32_t value{};
    friend bool operator==(DebugVariableId, DebugVariableId) = default;
};

// A byte range of another debug variable, in target memory order.
struct DebugFragment {
    DebugVariableId variable;
    std::uint64_t offset;
    std::uint64_t bytes;
};

// An immutable inline argument known independently of instruction placement.
struct DebugArgument {
    enum class Kind { Constant, Parameter } kind;
    std::uint64_t value;
};

// A named local or parameter, or a fragment of one that is tracked separately.
struct DebugVariable {
    std::string name;
    hir::TypeId type;
    SourceLocation location;
    std::optional<std::uint32_t> parameter;
    // The cell that holds the variable while MIR still accesses one.
    std::optional<SlotId> slot;
    std::optional<InlineSiteId> inline_site;
    // Index in the original function's debug variables.
    std::uint32_t origin{};
    std::optional<DebugFragment> fragment{};
    std::optional<DebugArgument> argument{};
    // An out-of-line parameter's pointer into the caller's copy-back storage.
    bool output_channel{};
    std::optional<hir::ObjectId> constant_storage{};
};

// From its position on, `variable` holds `value`, or no value that remains.
// The position follows the nearest values before it in `block` (`after`,
// nearest first; empty at the block's start, after its phis) and precedes
// the nearest after it (`before`). Only -g creates bindings, and no pass
// reads them.
struct DebugBinding {
    DebugVariableId variable;
    std::optional<ValueId> value;
    BlockId block;
    std::vector<ValueId> after;
    std::vector<ValueId> before;
    // The bits of a scalar integer constant whose instruction was removed.
    std::optional<std::uint64_t> constant{};
};

enum class ValueKind : std::uint8_t {
    Parameter,
    ConstantInteger,
    ConstantFloating,
    LabelAddress,
    FunctionAddress,
    SlotAddress,
    GlobalAddress,
    IndexedAddress,
    VariadicState,
    Unary,
    Binary,
    Cast,
    Select,
    Splat,
    ExtractElement,
    InsertElement,
    Phi,
    LifetimeStart,
    LifetimeEnd,
    ReturnAddress,
    StackAddress,
    DynamicStackSave,
    // Allocates the bytes of its operand, a multiple of memory_alignment,
    // aligned to integer_high. The most that they can be is in integer, or
    // zero.
    DynamicAlloca,
    DynamicStackRestore,
    Load,
    Store,
    PointerLoad,
    PointerStore,
    IndexedLoad,
    GlobalLoad,
    GlobalStore,
    Atomic,
    Call,
    PatchValue,
    Intrinsic,
    // A registry instruction form in managed code. Operands follow the
    // form's operand order without its outputs: register inputs, constant
    // immediates, and addresses of memory operands. The value is the single
    // output, if any. It joins the effect chain unless the form is pure.
    MachineInstruction,
    // A completed, effect-free void expression; never a machine register.
    VoidValue,
    // A native record return, with one scalar operand per ABI piece.
    RecordPieces,
    // One register piece of the native record result of the operand call.
    // `integer` is the index into its classified result pieces.
    RecordResultPiece,
    // Pack the low lanes of two f32 values into one 64-bit FP carrier,
    // or extract the f32 lane indexed by `integer` from that carrier.
    RecordFloatPair,
    RecordFloatLane,
    // Keep existing sample profile operation numbers stable.
    Undefined,
};
// Ordinary memory accesses.
[[nodiscard]] constexpr bool load_kind(ValueKind kind) {
    return kind == ValueKind::Load || kind == ValueKind::GlobalLoad ||
        kind == ValueKind::PointerLoad || kind == ValueKind::IndexedLoad;
}
[[nodiscard]] constexpr bool store_kind(ValueKind kind) {
    return kind == ValueKind::Store || kind == ValueKind::GlobalStore || kind == ValueKind::PointerStore;
}
enum class IntrinsicOperation : std::uint8_t {
    Expect,
    Assume,
    Unreachable,
    Trap,
    MachineNop,
    // Pure operations on one floating type: correctly rounded square root,
    // sign operations, and minNum/maxNum, whose NaN operand yields the
    // other operand and whose equal operands yield the first.
    Sqrt,
    Fabs,
    Copysign,
    Fmin,
    Fmax,
    // Pure operations on one unsigned integer: leading zeros, trailing
    // zeros, and one bits as a u32, where zero gives the width, and the
    // operand with its bytes reversed.
    Clz,
    Ctz,
    Popcount,
    Bswap,
    // Memory operations expanded to loops or selected directly by a target.
    Memcpy,
    Memmove,
    Memset,
    // Per floating lane: x >= 0 ? y : z, including z for unordered x.
    SelectNonnegative,
    // Integer lane operations on equal-width vectors. Differences
    // return the unsigned magnitude, regardless of input signedness.
    UnsignedRoundedAverage,
    UnsignedSaturatingAdd,
    // Low half of the exact signed product shifted right by lane bits
    // minus one. No rounding or saturation at the negative endpoint.
    SignedFractionalMultiply,
    SignedAbsoluteDifference,
    UnsignedAbsoluteDifference,
    // Partial reductions. Only the sum of all result lanes modulo
    // 2^32 is defined. A target may partition the inputs differently.
    ByteSum, ByteDistanceSum, EqualByteCount, SignedPairProducts,
    // Extend one half of a register, or join two registers in order.
    SignExtendLow, SignExtendHigh, ZeroExtendLow, ZeroExtendHigh,
    TruncateLanes, SaturateSigned, SaturateSignedToUnsigned, SaturateUnsigned,
    // The low bits after a logical right shift by integer (1..result bits).
    // Rounding adds half a unit before the shift.
    ShiftNarrow, RoundShiftNarrow,
    SignedMultiplyHigh, UnsignedMultiplyHigh,
    SignedPairSum, UnsignedPairSum,
    // One integer vector in and out. Counts (including clz/ctz of
    // zero) fit in the input lane. Rotation amounts are reduced.
    LaneClz, LaneCtz, LanePopcount, LaneBswap, LaneRotateLeft, LaneRotateRight,
    // A byte's sign bit (integer = 1), or bits 4..11 of each
    // halfword (4). A true comparison contributes 1 or 4 bits per byte.
    PackMask,
    MaskedStore,
    // One or two vectors of the result type. Byte i of integer:integer_high
    // followed by rare->lanes16/24 (low bytes first) selects lane i from the concatenated operands.
    PermuteLanes,
    // Whether the object that a pointer leads to holds as many bytes there
    // as the second operand says (-fobject-bounds-trap). Decided after
    // inlining, and true if no object is known.
    WithinObject,
};
[[nodiscard]] inline bool lane_width_intrinsic(IntrinsicOperation op) {
    return op >= IntrinsicOperation::SignExtendLow && op <= IntrinsicOperation::LaneRotateRight;
}
[[nodiscard]] inline bool packed_integer_intrinsic(IntrinsicOperation operation) {
    return operation >= IntrinsicOperation::UnsignedRoundedAverage &&
           operation <= IntrinsicOperation::LaneRotateRight;
}
[[nodiscard]] inline bool floating_intrinsic_operation(IntrinsicOperation operation) {
    return operation == IntrinsicOperation::Sqrt ||
           operation == IntrinsicOperation::Fabs ||
           operation == IntrinsicOperation::Copysign ||
           operation == IntrinsicOperation::Fmin ||
           operation == IntrinsicOperation::Fmax;
}
[[nodiscard]] inline bool bit_intrinsic_operation(IntrinsicOperation operation) {
    return operation == IntrinsicOperation::Clz ||
           operation == IntrinsicOperation::Ctz ||
           operation == IntrinsicOperation::Popcount ||
           operation == IntrinsicOperation::Bswap;
}
[[nodiscard]] inline bool memory_intrinsic_operation(IntrinsicOperation operation) {
    return operation == IntrinsicOperation::Memcpy ||
           operation == IntrinsicOperation::Memmove ||
           operation == IntrinsicOperation::Memset;
}
enum class AtomicOperation : std::uint8_t {
    Load, Store, Exchange, CompareExchange,
    FetchAdd, FetchSub, FetchAnd, FetchXor, FetchOr,
    // A source-level atomic compound operation without a direct target RMW
    // instruction. `ManagedValue::binary` identifies the update computed by
    // the target's inline compare-exchange loop.
    FetchUpdate,
    ThreadFence, SignalFence,
};
using cross::MemoryOrder;
enum class UnaryOperation : std::uint8_t { Negate, BitNot, IsZero };
enum class BinaryOperation : std::uint8_t {
    Add, Subtract, Multiply, SignedDivide, UnsignedDivide,
    SignedRemainder, UnsignedRemainder, BitAnd, BitOr, BitXor,
    ShiftLeft, ShiftRightArithmetic, ShiftRightLogical,
    RotateLeft, RotateRight,
    // The high half of the double-width product of two same-width integer
    // operands, both zero- or both sign-extended. Created only where the
    // target's cost model reports a multiply-high at that width.
    UnsignedMultiplyHigh, SignedMultiplyHigh,
    Equal, NotEqual, SignedLess, SignedLessEqual, SignedGreater,
    SignedGreaterEqual, UnsignedLess, UnsignedLessEqual,
    UnsignedGreater, UnsignedGreaterEqual,
};
[[nodiscard]] constexpr bool is_comparison(BinaryOperation operation) {
    return operation >= BinaryOperation::Equal;
}
// The comparison that holds for exchanged operands.
[[nodiscard]] constexpr BinaryOperation swapped_comparison(BinaryOperation operation) {
    using B = BinaryOperation;
    switch (operation) {
    case B::SignedLess: return B::SignedGreater;
    case B::SignedLessEqual: return B::SignedGreaterEqual;
    case B::SignedGreater: return B::SignedLess;
    case B::SignedGreaterEqual: return B::SignedLessEqual;
    case B::UnsignedLess: return B::UnsignedGreater;
    case B::UnsignedLessEqual: return B::UnsignedGreaterEqual;
    case B::UnsignedGreater: return B::UnsignedLess;
    case B::UnsignedGreaterEqual: return B::UnsignedLessEqual;
    default: return operation;
    }
}
// The comparison that holds where this one does not, for ordered operands.
[[nodiscard]] constexpr BinaryOperation negated_comparison(BinaryOperation operation) {
    using B = BinaryOperation;
    switch (operation) {
    case B::Equal: return B::NotEqual;
    case B::NotEqual: return B::Equal;
    case B::SignedLess: return B::SignedGreaterEqual;
    case B::SignedLessEqual: return B::SignedGreater;
    case B::SignedGreater: return B::SignedLessEqual;
    case B::SignedGreaterEqual: return B::SignedLess;
    case B::UnsignedLess: return B::UnsignedGreaterEqual;
    case B::UnsignedLessEqual: return B::UnsignedGreater;
    case B::UnsignedGreater: return B::UnsignedLessEqual;
    case B::UnsignedGreaterEqual: return B::UnsignedLess;
    default: return operation;
    }
}
enum class CastOperation : std::uint8_t {
    SignExtend, ZeroExtend, Truncate, Reinterpret, FloatExtend, FloatTruncate,
    SignedIntegerToFloat, UnsignedIntegerToFloat,
    FloatToSignedInteger, FloatToUnsignedInteger,
};

struct PhiIncoming {
    BlockId predecessor;
    ValueId value;
    friend bool operator==(const PhiIncoming&,
                           const PhiIncoming&) = default;
};

struct CallArgument {
    std::optional<ValueId> value;
    std::optional<SlotId> cell;
    hir::TypeId type;
    bool unnamed{};
    // `value` is the address of the record argument, which the call reads
    // as it starts, at `memory_alignment` (zero: the record's natural
    // alignment). Created after optimization, for the targets.
    bool in_memory{};
    unsigned memory_alignment{};
    // Native register transport: `value` is the first carrier, followed by
    // the remaining carriers in the call's ordinary operands, in ABI order.
    // Zero keeps the source value. Created after ordinary optimization.
    unsigned native_piece_count{};
    // The argument's stack pieces have already been written at the
    // outgoing SP, or its indirect operand is the private copy.
    bool prepared{};
};

struct PatchSink {
    hir::ObjectId object;
    std::uint64_t offset{};
    PatchAddressRepresentation representation{PatchAddressRepresentation::Unavailable};
    unsigned storage_bytes{};

    friend bool operator==(const PatchSink&, const PatchSink&) = default;
};

// Fixed fields of an instruction form. An address keeps both register
// views. Immediate values and symbol references remain ordinary SSA uses.
struct FixedOperand {
    std::optional<std::uint32_t> reg;
    std::optional<std::uint32_t> index;
    std::int64_t displacement{};
    unsigned scale{1};
    bool memory{};
};

struct ManagedValue {
    struct BitFieldRegion {
        unsigned width{};
        unsigned offset{};
    };

    struct LaneAccess { std::optional<std::uint32_t> index; };
    struct RareMembers {
        std::vector<FixedOperand> fixed_operands;
        std::optional<PatchSink> patch_sink;
        std::optional<data::AddressConstant> patch_initial_address;
        // One physical cell per source identity/concrete owner; copied uses can
        // have separate SSA values/control paths but must agree on cell metadata.
        std::uint32_t patch_id{};
        // Selection hint on the first contiguous access. Each load,
        // permutation and store retains its ordinary, independent meaning.
        unsigned interleave{};
        // The upper sixteen indices of a byte permutation on 256 bits.
        std::uint64_t lanes16{}, lanes24{};
    };

    // For a native record call, the number of ABI result pieces captured
    // by RecordResultPiece values, or zero when the result keeps its home.
    std::uint64_t integer{};
    std::uint64_t integer_high{};
    SourceLocation location{};
    std::vector<ValueId> operands{};
    CompactVector<CallArgument> call_arguments{};
    CompactVector<PhiIncoming> incoming{};
    std::optional<std::uint64_t> access_offset{};
    // A bit-field access uses a carrier load/store, but its source-semantic
    // access covers only the named field.
    BoxedOptional<BitFieldRegion> bit_field_region{};
    // A source lane access can lower to a whole-vector slot load or store.
    BoxedOptional<LaneAccess> lane_access{};
    Rare<RareMembers> rare{};
    ValueId id{};
    hir::TypeId type{};
    std::uint32_t parameter_index{};
    // Native ABI capture of an unsigned byte unit, in record address order.
    std::optional<std::uint32_t> parameter_byte_offset{};
    // The innermost inlined call the value comes from.
    OptionalId<InlineSiteId> inline_site{};
    OptionalId<EffectId> effect_input{};
    OptionalId<EffectId> effect_output{};
    // The slot that a slot operation accesses. A call's slot receives its
    // record result, which the call's value then does not carry. A native
    // record parameter can instead initialize its sole cell here.
    OptionalId<SlotId> slot{};
    OptionalId<hir::FunctionId> callee{};
    // Indirect calls carry their stable function TypeId and place the target
    // value first in operands. Direct calls retain only canonical callee ID.
    OptionalId<hir::TypeId> call_signature{};
    OptionalId<hir::LabelId> label{};
    // Direct global accesses name their HIR object. IndexedLoad obtains its
    // scale and result type from the pointer-typed first operand.
    OptionalId<hir::ObjectId> object{};
    // Proven minimum alignment for pointer-based memory operations. Zero
    // means the pointee type's natural alignment.
    unsigned memory_alignment{};
    // Under -fstrict-aliasing, the record or union whose object a load's or
    // store's source lvalue accesses through its member accesses, or as a
    // whole (MemoryAccess::sharing); none for accesses that passes add. With
    // it, where the accessed bytes start in that object, when the access
    // path fixes it (MemoryAccess::record_offset).
    OptionalId<hir::RecordId> access_record{};
    // Without it, the bytes of the member that a variable subscript on the
    // path selects an element of (MemoryAccess::record_begin).
    std::uint32_t access_begin{}, access_end{};
    InstructionFormId instruction_form{};
    std::uint32_t call_probe{};
    // The type classes of a load's or store's source lvalue under
    // -fstrict-aliasing (MemoryAccess::type_classes); zero, any type, for
    // accesses that passes add.
    std::uint16_t type_classes{};
    AbiStateId variadic_state{};
    ValueKind kind{ValueKind::ConstantInteger};
    UnaryOperation unary{UnaryOperation::Negate};
    BinaryOperation binary{BinaryOperation::Add};
    CastOperation cast{CastOperation::Reinterpret};
    IntrinsicOperation intrinsic{IntrinsicOperation::Expect};
    AtomicOperation atomic{AtomicOperation::Load};
    MemoryOrder memory_order{MemoryOrder::SeqCst};
    MemoryOrder failure_order{MemoryOrder::SeqCst};
    bool is_volatile_access{};
    // A source [[musttail]] return owns this call. Optimizers and targets must
    // preserve the call boundary and either emit a tail transfer or diagnose.
    bool must_tail{};
    // The source calls through a pointer. A direct call found its target: an
    // always_inline callee is then a wish that inlining may not grant. An
    // indirect call follows a test for its usual target.
    bool bound{};
    // A machine instruction only leaves undefined contents in memory: a load
    // after it may still yield what its location held before.
    bool undefines_memory{};
    // Loop pressure was priced with this value at its use.
    bool keep_in_loop{};
    // An inline trap introduced by a checked array subscript.
    bool array_bounds_trap{};
    // The load of a bit-field carrier or a vector that a store of one field
    // or lane adds: not a source read of the otherwise unassigned rest.
    bool partial_update_read{};
    // The load that copies an `out`/`inout` cell out at a normal return.
    // Definite assignment checks it as that return, not as a source read.
    bool copy_out_read{};
    // This store initializes a fixed automatic aggregate at its declaration.
    bool aggregate_initializer_store{};
    // Capture the owned incoming record's address rather than its value.
    bool parameter_address{};
    // This address points into the incoming argument area, which a
    // sibling call reuses. An indirect copy has separate storage.
    bool parameter_stack_address{};
    // Read an immutable incoming stack piece at its use, not in the prologue.
    bool parameter_memory{};
    // The original parameter is represented only by its unit captures.
    bool parameter_unused{};
    // The record's fields were captured, so it has no whole-record home.
    bool parameter_fields{};

    // Machine instructions omit inputs fixed to a zero register by the
    // selected form. Each bit names the position in the form.
    [[nodiscard]] bool zero_register_input(std::size_t index) const {
        return kind == ValueKind::MachineInstruction && index < 64 && ((integer >> index) & 1);
    }

    [[nodiscard]] bool register_record_result() const {
        return kind == ValueKind::Call && integer != 0;
    }
};

// A form whose only effect is its register result: the optimizer may
// merge, move, or delete it like a language operation. A form without a
// result runs for an effect, declared or not.
[[nodiscard]] inline bool pure_instruction_form(const InstructionEntry& form) {
    return form.implicit_reads.empty() && form.implicit_writes.empty() &&
           !form.volatile_effect && !form.privileged &&
           form.control == InstructionControlEffect::None &&
           form.stack_delta == 0 && form.ordered_stack_delta == 0 &&
           !form.ordered_stack_reset &&
           std::none_of(form.operands.begin(), form.operands.end(),
                        [](const InstructionOperandEntry& operand) {
                            return operand.allow_memory;
                        }) &&
           std::any_of(form.operands.begin(), form.operands.end(),
                       [](const InstructionOperandEntry& operand) {
                           return operand.allow_register &&
                                  operand.role != InstructionOperandRole::Input;
                       });
}

struct ManagedSlot {
    SlotId id;
    SourceLocation location;
    hir::TypeId type;
    std::string name;
    std::optional<std::string> physical_location;
    bool is_volatile{};
    bool address_taken{};
    // An `out`/`inout` cell of a manual interface: its target copies it to the
    // caller after the body. Optimizers must model that implicit return-edge
    // read.
    bool live_on_return{};
    unsigned minimum_alignment{1};
    // Present only for a source parameter cell. Kept through lowering so
    // source definite-assignment checks do not infer identity from slot names.
    std::optional<std::uint32_t> source_parameter;
    // An automatic object that a source declaration defines, whose reads the
    // assignment proof checks.
    bool declared{};
    bool provides_storage{};
    // A `stack` object, or one whose creation a goto or case label jumps
    // past into its scope: a frame slot of its own, which no other object
    // shares.
    bool distinct{};
    // The function's record result, which only SlotAddress values address:
    // the caller's result memory when the ABI passes one hidden pointer to
    // all of it, and otherwise a frame object that the return reads.
    bool result{};
    // Nonzero for an object aligned beyond the stack: it lives at the slot's
    // address rounded up to this alignment, which every access goes
    // through, and its frame slot, aligned like the stack, holds the
    // difference more.
    unsigned rounded_alignment{};
    // Present only for the cell of a variadic binding: its index in the
    // source function's bindings.
    std::optional<std::uint32_t> variadic_binding{};
};

enum class EffectKind { Entry, Phi, Operation };

struct EffectIncoming {
    BlockId predecessor;
    EffectId effect;
};

struct ManagedEffect {
    EffectId id;
    SourceLocation location;
    EffectKind kind{EffectKind::Entry};
    std::optional<EffectId> input;
    std::optional<ValueId> operation;
    std::vector<EffectIncoming> incoming;
};

enum class TerminatorKind {
    None, Return, Branch, ConditionalBranch, IndirectBranch, Unreachable, Trap,
};

struct ManagedTerminator {
    TerminatorKind kind{TerminatorKind::None};
    SourceLocation location;
    std::optional<ValueId> value;
    std::vector<BlockId> successors;
    EffectId effect;
    std::optional<InlineSiteId> inline_site{};
    // A return whose `value` is the address of the record it returns, which
    // it reads at `memory_alignment` (zero: natural alignment).
    bool in_memory{};
    unsigned memory_alignment{};
    // The arguments of a naked musttail are already in place. Its direct
    // transfer still has to satisfy the calling convention's stack rules.
    bool naked_must_tail{};
};

struct ManagedBlock {
    BlockId id;
    SourceLocation location;
    std::vector<ValueId> values;
    std::vector<BlockId> predecessors;
    ManagedTerminator terminator;
    EffectId effect;
    std::vector<ProbeOrigin> probes{};
    // The output vectorizer has already priced copies of this loop.
    bool copies_priced{};
    // As the header of a loop whose first test continues on every entry.
    bool entered{};
};

struct ManagedLabel {
    hir::LabelId label;
    BlockId block;
    // Code outside the function can enter the block. The address of any
    // label of a naked function can leave it, for example as the return
    // address of a function that it jumps to.
    bool external{};
};

struct PrivateCallRanges;
struct ManagedFunction;
using InterfaceRegisters = std::optional<std::vector<std::string_view>> (*)(
    const ManagedFunction&, const hir::Module&, const Subtarget&, const CompilerOptions&);

struct ManagedFunction {
    const Subtarget* target_override{};
    [[nodiscard]] const Subtarget& processor(const Subtarget& base) const {
        return target_override ? *target_override : base;
    }
    // Target ABI service for pressure queries, retained by function copies.
    InterfaceRegisters interface_registers{};
    // Immutable entry and direct-call bounds during scalar optimization.
    std::shared_ptr<const PrivateCallRanges> private_call_ranges;
    std::uint64_t estimated_inline_bytes{};
    hir::FunctionId source;
    SourceLocation location;
    hir::TypeId result_type;
    BlockId entry;
    std::vector<ValueId> parameters;
    std::vector<ManagedSlot> slots;
    std::vector<ManagedValue> values;
    std::vector<ManagedEffect> effects;
    std::vector<ManagedBlock> blocks;
    std::vector<ManagedLabel> labels;
    std::vector<InlineSite> inline_sites;
    std::vector<DebugVariable> debug_variables;
    std::vector<DebugBinding> debug_bindings;
};

// Whether `variable` is the function's result object.
[[nodiscard]] inline bool built_in_result(const ManagedFunction& function, const DebugVariable& variable) {
    return variable.slot && function.slots[variable.slot->value].result;
}

// Whether `variable` is a record argument that the function reads through
// the pointer that arrived. The variable is bound to that pointer.
[[nodiscard]] bool read_through_pointer(const ManagedFunction& function, const DebugVariable& variable,
                                        const hir::Module& module);

struct ObjectOffset {
    hir::ObjectId object;
    std::int64_t bytes;
};

// Counts of ordinary operands and phi inputs for address selection.
[[nodiscard]] std::vector<std::uint32_t> address_use_counts(const ManagedFunction& function);

// A constant byte offset from a symbol, at a pointer use or indexed load.
[[nodiscard]] std::optional<ObjectOffset> object_offset(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, ValueId id, const std::vector<std::uint32_t>& uses);

class FitCache;
struct FitCacheVerificationFailure { hir::FunctionId function; };

struct GroupEffects;
struct ManagedModule {
    [[nodiscard]] bool owns(hir::FunctionId id) const {
        return definitions.contains(id.value);
    }
    [[nodiscard]] const ManagedFunction* find(hir::FunctionId id) const;
    [[nodiscard]] bool owns(hir::ObjectId id) const {
        return object_definitions.contains(id.value);
    }

    std::vector<ManagedFunction> functions;
    std::unordered_set<std::uint32_t> definitions;
    std::unordered_set<std::uint32_t> object_definitions;
    // The counts of -fprofile-sample-use, which sample_block_counts reads.
    std::shared_ptr<const sample::Profile> sample_profile;
    // Indexed by the surviving body. Names keep their own source identities.
    std::map<std::uint32_t, std::vector<hir::FunctionId>> merged_functions;
    std::map<std::uint32_t, std::vector<sample::BlockCount>> merged_counts;
    // Keep the capture summaries until record results have homes.
    std::shared_ptr<const GroupEffects> record_effects;
    std::vector<sample::ProbeFunction> probe_functions;
    // The fingerprints of each function's probes, by probe ID less one.
    std::vector<std::vector<std::uint32_t>> probe_fingerprints;
    // By position in `functions`, the bodies that a cleanup after the main
    // passes still has to visit; empty when it visits all of them.
    std::vector<bool> unsettled;
    // The integers that bodies read in place of a parameter.
    struct AgreedArgument {
        hir::FunctionId function;
        std::size_t parameter;
        hir::TypeId type;
        UInt128 value;
    };
    std::vector<AgreedArgument> agreed_arguments;
    [[nodiscard]] bool settled(const ManagedFunction& function) const {
        return !unsettled.empty() && !unsettled[static_cast<std::size_t>(&function - functions.data())];
    }
    FunctionTargets* function_targets{}; // Interns processors for generated routines.
    FitCache* fit_cache{}; // Borrowed from the driver for size observations.
    bool allow_constant_store_packs{};
    bool has_constant_store_packs{};
};

// `abi_endpoints` places the parameters that a naked musttail passes.
// Told, possibly on another thread, that nothing reads a function's syntax
// any more.
using BodyRelease = std::function<void(const hir::Function&)>;
ManagedModule lower_managed(hir::Module& hir_module,
                            const Subtarget& subtarget,
                            const CompilerOptions& options,
                            Diagnostics& diagnostics,
                            const hir::AbiEndpoints& abi_endpoints = {},
                            const BodyRelease& release = {});
bool verify(const ManagedModule& module, const hir::Module& hir_module,
            Diagnostics& diagnostics, unsigned jobs = 1);
// Lists the variables of a lowered function for -g and binds the `in`
// parameters that have no cell to their values.
void describe_debug_variables(ManagedFunction& function, const hir::Module& module);
std::optional<DebugArgument> inline_debug_argument(const ManagedFunction& caller,
    const ManagedValue& call, const DebugVariable& variable);
std::uint64_t estimated_body_bytes(const ManagedFunction& function, const hir::Module& module,
                                   const Subtarget& subtarget, const CompilerOptions& options);
// The slots that a function still accesses, which hold their variables.
[[nodiscard]] std::vector<bool> accessed_slots(const ManagedFunction& function);
// Whether scalar locals leave their slots for values.
[[nodiscard]] inline bool promotes_slots(const CompilerOptions& options) {
    return options.tree_copy_prop || options.tree_sra;
}
// The scalar variables in such slots of an optimized function. A store can
// go or wait: a binding says what one holds until its next store.
[[nodiscard]] std::vector<bool> traced_variables(const ManagedFunction& function, const hir::Module& module,
                                                 const CompilerOptions& options);
// Moves each debug binding after the nearest value before it that its block
// still holds; a pass that changes a function's values calls it after.
void refresh_debug_bindings(ManagedFunction& function);
// How many values of the function share the position, inlined call, kind,
// and type of each value a debug binding names; after a pass, a variable
// bound to a value of which the pass made copies loses its values.
using DebugCopyCounts =
    std::map<std::tuple<const SourceFile*, std::size_t, std::uint32_t, ValueKind, std::uint32_t,
                        unsigned, std::uint64_t>,
             std::size_t>;
[[nodiscard]] DebugCopyCounts count_debug_copies(const ManagedFunction& function);
void lose_copied_variables(ManagedFunction& function, const DebugCopyCounts& before);
// The instructions that a call of a function spends passing its arguments
// and result through the interface the target gives it, if the target
// classifies that interface.
using CallTransport = std::function<std::optional<unsigned>(const hir::Function&)>;

struct InlineBudgetUsage {
    std::size_t growing_sites{};
    std::size_t refused_sites{};
};

// The size fitter can run the same inliner over the whole call graph, then
// run the remaining passes on the few bodies it needs to price.
void inline_calls(ManagedModule& module, hir::Module& hir_module,
                  const Subtarget& subtarget, const CompilerOptions& options,
                  Diagnostics& diagnostics, const data::Module* data_module,
                  const CallTransport& call_transport, InlineBudgetUsage* usage);
// Native passes can synthesize private objects in the current data image.
using PolynomialTables = std::map<
    std::tuple<unsigned, unsigned, std::array<std::uint64_t, 8>>, hir::ObjectId>;
struct NativeTables {
    data::Module& data;
    const native::JumpTableCosts& costs;
    // Share the same basis images between rolled and straight-line updates.
    PolynomialTables polynomials{};
};
void optimize_after_inlining(ManagedModule& module, hir::Module& hir_module,
                             const Subtarget& subtarget, const CompilerOptions& options,
                             Diagnostics& diagnostics, const data::Module* data_module,
                             NativeTables* tables = nullptr);

// `data_module` supplies const initializers and the complete data-reference
// graph for called-once inlining. Without it, cleanup keeps the function set.
// Without `call_transport`, inlining prices a call's transport at one
// instruction per argument.
void optimize(ManagedModule& module, hir::Module& hir_module,
              const Subtarget& subtarget, const CompilerOptions& options,
              Diagnostics& diagnostics,
              const data::Module* data_module = nullptr,
              const CallTransport& call_transport = {}, InlineBudgetUsage* usage = nullptr,
              NativeTables* tables = nullptr);

void convert_switches(ManagedModule& module, hir::Module& hir, data::Module& data,
                      const Subtarget& subtarget, const CompilerOptions& options,
                      const native::JumpTableCosts& costs);
void lower_crc_loops(ManagedModule& module, hir::Module& hir, NativeTables& tables,
                     const Subtarget& subtarget, const CompilerOptions& options);
void lower_linear_recurrences(ManagedModule& module, hir::Module& hir, NativeTables& tables,
                              const Subtarget& subtarget, const CompilerOptions& options);
// Drops masks, extensions and orders with zero that known bits make
// redundant, once no pass looks for steps on narrow integers.
void clear_known_bits(ManagedModule& module, const hir::Module& hir, const Subtarget& subtarget,
                      const CompilerOptions& options);
void share_immutable_aggregates(ManagedModule& module, hir::Module& hir_module,
                                data::Module& data_module, const Subtarget& subtarget,
                                const CompilerOptions& options);

// After the target has prepared its interfaces: gives each local whose
// alignment the stack does not provide, and whose address the body takes,
// an address of its own that the body rounds up within a larger slot
// (ManagedSlot::rounded_alignment). Slots at an interface stay.
void round_overaligned_slots(ManagedModule& module, hir::Module& hir_module,
                             const Subtarget& subtarget);

// Materialize native-register-width views of proven non-wrapping unsigned
// loop inductions. Targets whose integer registers are wider than their
// pointer-sized source mode can call this bridge after the target-independent
// pipeline, avoiding a repeated extension at every wide use while preserving
// the source recurrence's modular semantics.
bool promote_native_induction_views(ManagedModule& module,
                                    const hir::Module& hir_module,
                                    unsigned native_integer_bits, unsigned jobs = 1);

// Specializes only calls that survived the inline phase. The driver invokes
// this after its first whole-program ABI analysis; newly created private
// variants are then included in the final boundary plan.
bool specialize_surviving_calls(ManagedModule& module,
                                hir::Module& hir_module,
                                const Subtarget& subtarget,
                                const CompilerOptions& options);

// Replaces each `in` parameter of a dynamic function that only direct calls
// of the group reach, and to which each of them passes the same constant,
// with that constant in its body, so that the body no longer reads the
// parameter. The calls still pass it; a target's dynamic interface may
// drop it. A constant is a small integer, which the module's list of agreed
// arguments keeps, or a function that the body calls. Marks the changed
// bodies by their position and returns whether there is one.
bool propagate_constant_arguments(ManagedModule& module, const hir::Module& hir_module,
                                  std::vector<bool>& changed);

// Makes a dynamic function that only direct calls of the group reach return
// an undefined value when none of them reads its result, so that cleanup can
// drop what computes it. Marks changed bodies as above.
bool discard_unread_results(ManagedModule& module, const hir::Module& hir_module, std::vector<bool>& changed);

// Discards the managed bodies that no root reaches once no later pass adds a
// reference, and marks their HIR functions Discarded. The roots are `global`,
// `used`, and `retain` functions, alias and weak-reference targets, bodies
// with a patch sink, and the functions and label owners static data names.
void discard_unreferenced_functions(ManagedModule& module,
                                    hir::Module& hir_module,
                                    const data::Module& data_module);


void find_invariant_objects(const ManagedModule& module, const hir::Module& hir,
                            data::Module& data);

// Marks the objects that only managed bodies name (hir::Object::managed_only).
void find_managed_objects(const ManagedModule& module, hir::Module& hir,
                          const data::Module& data);

// Once no later pass adds a reference, removes the internal objects that no
// emitted code reads, with their stores, from Data IR, and marks them
// discarded in HIR. An object stays when it is `global`, weak, `used`,
// `retain`, volatile, `noinit`, in a section, an alias, a weak reference, or
// the target of one, a patch sink, named by a patch or by the initializer of
// an object that stays, or when code uses its address other than as the
// address of its own stores. Returns whether it removed any.
bool discard_write_only_objects(ManagedModule& module,
                                hir::Module& hir_module,
                                data::Module& data_module,
                                const CompilerOptions& options);

// Diagnoses a patch identity that more than one function of the final module
// contains. Required inlining copies the sinkless patch of an always_inline
// or raw_inline callee, which must leave exactly one emitted identity.
[[nodiscard]] bool check_patch_owners(const ManagedModule& module,
                                      const hir::Module& hir_module,
                                      Diagnostics& diagnostics);

} // namespace cross::mir
