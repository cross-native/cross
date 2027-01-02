// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/control_flow.hpp"
#include "middle/mir.hpp"
#include "middle/return_paths.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

std::optional<UInt128> unsigned_upper_bound_at_exit(const ManagedFunction& function,
                                                  ValueId value, BlockId at);
[[nodiscard]] ReturnPaths return_paths(const ManagedFunction& function, const hir::Module& module);
bool has_reachable_return(const ManagedFunction& function);

// Whether the dynamic loader may bind a definition to another one.
[[nodiscard]] inline bool interposable(Linkage linkage, hir::SymbolVisibility visibility,
                                       const CompilerOptions& options) {
    return linkage == Linkage::Global && visibility == hir::SymbolVisibility::Default &&
           options.position_independent && !options.pie && options.semantic_interposition;
}

[[nodiscard]] inline bool replaceable(const hir::Function& entity, const CompilerOptions& options) {
    return entity.weak || entity.alias_target || entity.weakref_target ||
           interposable(entity.linkage, entity.visibility, options);
}

// Naked parameters denote registers and a second return can bypass the body.
[[nodiscard]] inline bool can_infer_call_effects(const hir::Function& entity,
                                                 const CompilerOptions& options) {
    return !replaceable(entity, options) && !entity.naked && !entity.returns_twice();
}

std::unordered_set<std::string_view> alias_targets(const hir::Module& module);
[[nodiscard]] bool private_direct_entry(const hir::Function& function,
                                        const std::unordered_set<std::string_view>& aliases);
// The exception behavior of the floating operations of `function`: that of
// its [[fp_exceptions]] attribute, or else the options' in `environment`.
floating::ExceptionBehavior exception_behavior(const ManagedFunction& function,
                                               const hir::Module& hir_module,
                                               const floating::Environment& environment);
// Whether `value` is a floating operation that may raise an exception that
// `environment` traps and that its function's behavior (`maytrap` or
// `strict`) never runs where the source does not run it: it is neither
// speculated nor replaced by a value computed without it. Negation, sign
// operations, reinterpretation, selection, and data movement raise none.
bool traps_where_speculated(const ManagedValue& value,
                            const ManagedFunction& function,
                            const hir::Module& hir_module,
                            const floating::Environment& environment);
// Whether such an operation also runs exactly where the source runs it
// (`strict`): in order with memory accesses and other such operations, and
// even when its result is unused.
bool traps_in_place(const ManagedValue& value,
                    const ManagedFunction& function,
                    const hir::Module& hir_module,
                    const floating::Environment& environment);

// Whether a body touches the channel of its `out` or `inout` parameter
// `index`, of cell `type`, only to copy the cell in, before any copy-out in
// the same block, and out once at most in each block that returns, so that
// its returns may deliver the final cell in a register instead.
bool copies_cell_only(const ManagedFunction& function, std::uint32_t index,
                      bool inout, hir::TypeId type);
// Whether the calls of `callee` in `function` pass, as their argument
// `index`, channels that only such calls use and that the caller only copies
// in just before a call, in its block, for an `inout` parameter, and copies
// out after it in that block, before any other access. Copies of one call
// may sit between two others that share its channel.
bool copies_channels_only(const ManagedFunction& function, hir::FunctionId callee,
                          std::size_t index, bool inout, hir::TypeId type);

// The type classes and the record of the lvalue through which a write
// stores (MemoryAccess::type_classes and the record of its `sharing`), the
// bytes [first, second) of that record's object that the kind's writes
// reach, when their access paths fix them, and for a write of an object
// that a definition names, the records it holds (MemoryAccess::defined).
// No classes and no record stand for a write of any kind.
struct WrittenKind {
    std::uint16_t type_classes{};
    std::optional<hir::RecordId> record;
    std::optional<std::pair<std::uint64_t, std::uint64_t>> bytes;
    std::optional<hir::DefinedRecords> defined;
    friend bool operator==(const WrittenKind&, const WrittenKind&) = default;
};

// Effects visible to the caller, declared or inferred over the call graph.
struct FunctionEffects {
    // A declaration binds every definition. An inferred summary requires
    // the group's own definition to be the one that runs.
    bool known{};
    // Declared accesses to inaccessible state reach any function-local
    // static, including one named by an inlined body.
    bool reads_inaccessible{};
    bool writes_inaccessible{};
    // It may write memory that no pointer argument points into: objects,
    // memory reached through loaded pointers, and anything an unknown
    // callee or a volatile, atomic, or machine operation may reach.
    bool writes_other{};
    // The kinds of those writes, without repeats; only the kind of any
    // write once one may be of any kind.
    std::vector<WrittenKind> other_kinds;
    // Named storage reached by those writes. A missing set means some base
    // is unknown or the set exceeded its budget.
    std::optional<std::vector<hir::ObjectId>> other_objects{std::in_place};
    // By argument position: it may write the object the pointer points
    // into, and the pointer may outlive the call (stored, returned, or
    // passed where it may be).
    std::vector<bool> writes_through;
    std::vector<bool> captures;
    // Reads through an argument and reads of named storage. A missing
    // object set means the function may read any object.
    std::vector<bool> reads_through;
    std::optional<std::vector<hir::ObjectId>> read_objects{std::in_place};
    // The private objects (GroupEffects) that it reads and writes, which the
    // facts above leave out. A missing set means any.
    std::optional<std::vector<hir::ObjectId>> private_reads{std::in_place};
    std::optional<std::vector<hir::ObjectId>> private_writes{std::in_place};
    // May synchronize with another thread or observe effects on a trap.
    bool memory_barrier{};
    friend bool operator==(const FunctionEffects&, const FunctionEffects&) = default;
};
struct GroupEffects {
    // Indexed by function; a function without a known body has `known` false.
    std::vector<FunctionEffects> functions;
    // Defined objects with distinct storage and a stable binding.
    std::vector<bool> named_objects;
    // Objects that no pointer reaches: each function only names them in
    // accesses and compares their addresses.
    std::vector<bool> private_objects;
    // Whether a call does nothing but read memory, so that an equal one gives
    // the same result while that memory stays as it is, and whether the
    // function of such a call reads none.
    [[nodiscard]] bool only_reads(const ManagedValue& call) const;
    [[nodiscard]] bool reads_nothing(hir::FunctionId id) const;
};
[[nodiscard]] GroupEffects infer_group_effects(const ManagedModule& module,
                                               const hir::Module& hir_module,
                                               const TargetInfo& target,
                                               const CompilerOptions& options);

// Walk backwards from a use to a dominating definition, including all
// incoming effect edges at joins and loop headers.
class EffectWalk {
public:
    explicit EffectWalk(const ManagedFunction& function)
        : function_(function), passed_(function.effects.size()) {}

    template<class Writes>
    bool unchanged(EffectId definition, EffectId use, Writes writes) {
        ++pass_;
        for (std::vector<EffectId> pending{use}; !pending.empty();) {
            const auto id = pending.back();
            pending.pop_back();
            if (id == definition || passed_[id.value] == pass_) continue;
            passed_[id.value] = pass_;
            const auto& effect = function_.effects[id.value];
            if (effect.kind == EffectKind::Entry) return false;
            if (effect.kind == EffectKind::Phi) {
                for (const auto& incoming : effect.incoming) pending.push_back(incoming.effect);
            } else if (writes(function_.values[effect.operation->value])) {
                return false;
            } else {
                pending.push_back(*effect.input);
            }
        }
        return true;
    }

private:
    const ManagedFunction& function_;
    std::vector<unsigned> passed_;
    unsigned pass_{};
};

// The bytes an ordinary load or store accesses: a base, a constant byte
// displacement, at most one scaled variable index, and a size. Slot and
// object bases are distinct storage; a value base is any other pointer.
// `addressed` marks a slot whose address a pointer may hold, `escaped` one
// whose address a pointer other than the function's own address arithmetic
// and the arguments of calls that do not keep them may hold, `own` a slot
// that is storage of the call itself (not the caller's result memory),
// `hidden` an object that no pointer reaches, and `incoming` a value base
// derived from a pointer argument of the call.
struct MemoryAddress {
    enum class Base : std::uint8_t { Slot, Object, Value };
    Base base{Base::Value};
    std::uint32_t id{};
    std::optional<ValueId> index;
    std::uint64_t scale{};
    std::int64_t offset{};
    bool addressed{};
    bool escaped{};
    bool own{};
    bool hidden{};
    bool incoming{};
    // A pointer merge can preserve its storage identity without preserving
    // an offset. Keep that fact apart from the address's exact value.
    std::optional<std::pair<Base, std::uint32_t>> origin{};
    // The `restrict` parameter that the pointer is certainly based on, and
    // all those that it may be based on, one bit each.
    std::uint64_t restricted{}, based{};
    // The part of `offset` added to the element that the index selects. The
    // rest leads to the array. Equal addresses may differ in it.
    std::int64_t within{};
    friend bool operator==(const MemoryAddress& left, const MemoryAddress& right) {
        return left.base == right.base && left.id == right.id && left.index == right.index &&
               left.scale == right.scale && left.offset == right.offset && left.addressed == right.addressed &&
               left.escaped == right.escaped && left.own == right.own && left.incoming == right.incoming &&
               left.origin == right.origin;
    }
};

struct FrameSlotAccess {
    SlotId slot;
    std::int32_t offset{};
};

// `type_classes` holds, one bit each, the classes of the effective types
// that the access's lvalue may access under the effective-type rules
// (-fstrict-aliasing): each integer width, signed or unsigned; pointers;
// and each floating format. An aggregate holds its members' classes, and a
// union member access the union's. Zero is any type: byte and `may_alias`
// types, and what holds one. `sharing`, when the lvalue's member accesses
// or the lvalue itself access a record or union object, names the records
// whose objects may share its storage, and `record_offset`, when its
// access path fixes it, where its bytes start in that object. `defined`,
// for an access whose address names an object that a definition names (a
// slot that a source declaration or parameter defines, or a nonweak object
// that the group defines), holds the records that object holds; such an
// object is no other's subobject.
struct MemoryAccess {
    MemoryAddress address;
    std::uint64_t size{};
    std::uint16_t type_classes{};
    const hir::RecordSharing* sharing{};
    std::optional<std::uint64_t> record_offset;
    // The bytes from `record_begin` up to `record_end` of the record that hold
    // the access when a subscript hides its offset; none if both are zero.
    std::uint32_t record_begin{}, record_end{};
    std::optional<hir::DefinedRecords> defined;
    // Query context is not part of a location's identity.
    std::optional<ValueId> point;
    // Selection proved this indexed read valid independently of its path.
    // This belongs to the access, not to the register carrying its address.
    bool indexed_faultless{};
    friend bool operator==(const MemoryAccess& left, const MemoryAccess& right) {
        return left.address == right.address && left.size == right.size &&
               left.type_classes == right.type_classes && left.sharing == right.sharing &&
               left.record_offset == right.record_offset && left.record_begin == right.record_begin &&
               left.record_end == right.record_end && left.defined == right.defined;
    }
    // The start and size of the bytes of its record that the access may reach.
    [[nodiscard]] std::optional<std::pair<std::uint64_t, std::uint64_t>> record_bytes() const {
        if (record_offset) return std::pair{*record_offset, size};
        if (record_end) return std::pair<std::uint64_t, std::uint64_t>{record_begin, record_end - record_begin};
        return std::nullopt;
    }
};

// Whether two accesses of one function can touch a common byte. Distinct
// slots and objects never overlap, and no pointer reaches a hidden object or
// a slot whose address does not escape. A pointer argument predates the call's own slots,
// so it reaches none of them. Equal bases with equal variable parts compare
// their constant displacements, and with other variable parts the members of
// one record object that the accesses stay in; a value is the same value only
// within one execution of a block.
[[nodiscard]] bool may_alias(const MemoryAccess& left,
                             const MemoryAccess& right);
// Whether `restrict` parameters keep two accesses apart of which one writes,
// wherever in the function they run: one goes through a pointer based on a
// parameter that the other is not based on.
[[nodiscard]] bool restrict_apart(const MemoryAddress& left,
                                  const MemoryAddress& right);
// Whether a load may read a byte that an earlier store wrote: may_alias,
// and, unless both name one slot or object or overlap at one pointer and
// index, their type classes meet, the records they access may share
// storage and, where their offsets in those records are known, place their
// bytes together, and the record of an access through a pointer may lie in
// a defined object that the other names where it meets those bytes. A
// store may give raw storage a new effective type, so these facts only
// tell a later load from an earlier store apart, not a later store from an
// earlier access.
[[nodiscard]] bool may_read_written(const MemoryAccess& store,
                                    const MemoryAccess& load);
// The type classes of a source lvalue of `type` whose address `address`
// forms in `function`.
[[nodiscard]] std::uint16_t lvalue_type_classes(const ManagedFunction& function,
                                                const hir::Module& module,
                                                const TargetInfo& target,
                                                hir::TypeId type,
                                                std::optional<ValueId> address);

class DominatorTree;

// What the ordinary, non-volatile loads and stores of a function access.
// With the group's effects, a slot whose address only reaches calls that do
// not keep it is out of reach of other pointers, and a call writes only what
// its callee's summary allows. `storage`, when given, names for each slot
// the slot whose frame storage it shares, or itself: the accesses of slots
// that share storage have one base, which escapes when one of them does.
class AccessAnalysis {
public:
    using IndexValue = std::function<std::optional<std::int64_t>(ValueId)>;

    AccessAnalysis(const ManagedFunction& function, const hir::Module& module,
                   const TargetInfo& target,
                   const GroupEffects* effects = nullptr,
                   std::vector<std::uint32_t> storage = {});
    // A client simulating a loop copy may supply its decided index values.
    [[nodiscard]] std::optional<MemoryAccess> access(
        const ManagedValue& value, const IndexValue& index_value = {}) const;
    // What a registry form does in memory, where its target tells: nothing,
    // or one load or store.
    struct FormMemory {
        std::optional<MemoryAccess> access;
        bool store{};
    };
    [[nodiscard]] std::optional<FormMemory> form_memory(const ManagedValue& value) const;
    // An indirect access wholly inside a local slot at a constant offset.
    // Uses the logical slot before frame sharing, even for volatile accesses.
    [[nodiscard]] std::optional<FrameSlotAccess> frame_slot_access(
        const ManagedValue& value) const;
    // Slots whose address a variable index needs in a register.
    [[nodiscard]] std::vector<bool> indexed_frame_slots() const;
    [[nodiscard]] MemoryAddress decompose(ValueId id) const;
    [[nodiscard]] MemoryAddress decompose(ValueId id, const IndexValue& index_value) const;
    // The object or slot that every way to a pointer starts from.
    [[nodiscard]] std::optional<std::pair<MemoryAddress::Base, std::uint32_t>>
    pointer_origin(ValueId id) const;
    [[nodiscard]] bool may_alias(const MemoryAccess& left,
                                 const MemoryAccess& right) const;
    [[nodiscard]] bool may_read_written(const MemoryAccess& store,
                                        const MemoryAccess& load) const;
    // Whether the branch edges that reach `at` distinguish two indexed
    // accesses from one base. The caller must compare the same dynamic
    // base and index values as those on the path to `at`.
    [[nodiscard]] bool disjoint_indexed_elements(const MemoryAccess& left,
                                                 const MemoryAccess& right,
                                                 const DominatorTree& dominators,
                                                 BlockId at) const;
    // A loop-carried pointer may distinguish storage bases even when its
    // byte displacement changes on each trip.
    [[nodiscard]] bool may_access_loop_store(const MemoryAccess& store,
                                             const MemoryAccess& other,
                                             bool other_is_store) const;
    // Whether the slot's address may reach more than the loads and stores
    // that address it through address arithmetic.
    [[nodiscard]] bool addressed(SlotId slot) const { return addressed_[slot.value]; }
    // Whether a pointer other than those may reach the slot.
    [[nodiscard]] bool escaped(SlotId slot) const { return escaped_[slot.value]; }
    // Whether a path has let the slot's address escape by this operation.
    [[nodiscard]] bool captured(SlotId slot, ValueId point) const {
        return captured(slot.value, point);
    }
    // Whether an argument or an earlier capture may expose this local
    // to the call, independently of the bytes the callee reads or writes.
    [[nodiscard]] bool call_may_reach(const ManagedValue& call,
                                      const MemoryAccess& access) const;
    // Whether `call` may write a byte of `access`.
    [[nodiscard]] bool call_may_write(const ManagedValue& call,
                                      const MemoryAccess& access) const;
    // Whether `call` may read a byte of `access`. In the absence of a
    // declaration only uncaptured slots not passed to the call are safe.
    [[nodiscard]] bool call_may_read(const ManagedValue& call,
                                     const MemoryAccess& access) const;
    // Whether an effect can change an input of a call that only reads memory,
    // by its declaration or the callee's body.
    [[nodiscard]] bool clobbers_call_inputs(const ManagedValue& op,
                                            const ManagedValue& call) const;
    // A summarized call both leaves the bytes alone and cannot expose
    // the motion of a memory access across it through synchronization.
    [[nodiscard]] bool call_preserves(const ManagedValue& call,
                                      const MemoryAccess& access) const;
    // Whether a load of `load` after `call` may read a byte that the call
    // wrote: call_may_write, where the kinds of the callee's writes to
    // memory its arguments do not reach must meet the load's as
    // may_read_written requires of a store, unless the load names an object.
    [[nodiscard]] bool may_read_call_written(const ManagedValue& call,
                                             const MemoryAccess& load) const;
    // Whether `access` may touch a byte of the slot, as the start or end of
    // the slot's lifetime writes all of them.
    [[nodiscard]] bool may_touch(SlotId slot, const MemoryAccess& access) const;

private:
    // An object that no other declared object shares storage with.
    static bool distinct(const hir::Object& object);
    // An object that no function held a pointer to when the group was read.
    bool private_object(hir::ObjectId id) const;
    std::optional<MemoryAccess> sized(MemoryAddress address,
                                      hir::TypeId type) const;
    MemoryAccess sized(MemoryAddress address, std::uint64_t size) const;
    // The address stride of a pointer's pointee, as the targets scale an
    // indexed address.
    std::uint64_t stride(hir::TypeId pointer) const;
    // A constant address index, sign-extended from its width.
    std::optional<std::int64_t> constant_index(ValueId id) const;
    // Adds `index` units of `scale` bytes to the address when the index is
    // constant or the address has no variable part yet.
    bool displace(MemoryAddress& address, ValueId index,
                  std::uint64_t scale, const IndexValue& index_value = {}) const;
    // The effects of a direct call's callee, when the group knows them.
    const FunctionEffects* callee_effects(const ManagedValue& call) const;
    bool call_accesses(const ManagedValue& call, const MemoryAccess& access,
                       bool later_load, bool read = false) const;
    void analyze_captures();
    void analyze_restrict();
    bool captured(std::uint32_t slot, std::optional<ValueId> point) const;

    const ManagedFunction& function_;
    const hir::Module& module_;
    const TargetInfo& target_;
    const GroupEffects* effects_;
    std::vector<bool> addressed_;
    std::vector<bool> escaped_;
    std::vector<std::uint32_t> storage_;
    // The slot each value points into, through address arithmetic.
    std::vector<std::optional<std::uint32_t>> slot_of_;
    // MemoryAddress::restricted and based of each value, if any is nonzero.
    std::vector<std::uint64_t> restricted_, based_;
    // The private objects that a pointer of this function reaches.
    std::unordered_set<std::uint32_t> held_objects_;
    // At most 64 escaping storage roots get flow-sensitive facts. Others
    // retain the whole-function answer, bounding time and space linearly.
    std::vector<std::uint64_t> capture_bit_;
    std::vector<std::uint64_t> captured_at_;
    std::vector<bool> local_derived_;
};

// Indexed by value ID. An optional tail transfer cannot discard an
// addressable object that may still be alive at the call.
[[nodiscard]] std::vector<bool> calls_with_live_frame_addresses(
    const ManagedFunction& function, const hir::Module& module);

// Which slots may share frame storage under -fstack-reuse. Each slot of a
// function that may share has a `conflicts` list of the others it may not
// share with: those live at one point with it. A slot is live from each
// point that names it (its lifetime start, an access, its address, a use of
// a pointer derived from that through address arithmetic, or a call's
// argument cell) until its lifetime ends, and at every point from its
// lifetime start to a later point that names it. Accesses through other
// pointers stay within the lifetime: passes treat its start and end as
// writes of every byte (AccessAnalysis::may_touch). Distinct objects
// (`stack` ones and those a jump bypasses), volatile and hard-bound objects,
// parameter, result, and copy-out cells, and objects aligned beyond the
// stack never share, nor under named_vars the objects that no declaration
// defines. A function that calls a returns_twice function shares nothing.
struct SlotConflicts {
    std::vector<bool> shared;
    std::vector<std::vector<std::uint32_t>> conflicts;
};
[[nodiscard]] SlotConflicts slot_conflicts(const ManagedFunction& function,
                                           const hir::Module& module, StackReuse reuse);

struct LocalAddress {
    SlotId slot;
    // Missing displacement means some part of this cell, not a proven write.
    std::optional<std::uint64_t> bytes;
    friend bool operator==(const LocalAddress&, const LocalAddress&) = default;
};

struct LocalPointerTargets {
    bool unknown{};
    std::vector<LocalAddress> addresses;
    [[nodiscard]] std::optional<LocalAddress> definite() const;
    friend bool operator==(const LocalPointerTargets&,
                           const LocalPointerTargets&) = default;
};

// Flow-sensitive local pointer cells, SSA copies, and CFG joins. This is a
// source-MIR analysis: no optimizer, ABI carrier, or physical register facts
// are required. Calls/unknown writes invalidate addressable pointer cells.
// Widening retains may-alias cell identity without guessing a displacement.
class LocalPointerAnalysis {
public:
    LocalPointerAnalysis(const ManagedFunction& function,
                         const hir::Module& module, const TargetInfo& target);
    [[nodiscard]] const LocalPointerTargets& targets(ValueId value) const;
    // The targets of pointer `base` advanced by `index` pointee elements, as
    // an IndexedAddress or IndexedLoad forms its address.
    [[nodiscard]] LocalPointerTargets indexed(ValueId base, ValueId index) const;
private:
    const ManagedFunction& function_;
    const hir::Module& module_;
    const TargetInfo& target_;
    std::vector<LocalPointerTargets> values_;
};

// The assignment proof on source MIR, before inlining or slot promotion: its
// errors for `out` parameter cells, and -Wuninitialized and
// -Wmaybe-uninitialized for the automatic objects that declarations define.
void check_out_assignment(const ManagedFunction& function,
                          const hir::Module& module, const TargetInfo& target,
                          Diagnostics& diagnostics);
void check_automatic_assignment(const ManagedFunction& function,
                                const hir::Module& module, const TargetInfo& target,
                                Diagnostics& diagnostics);
// -Wvarargs: a call passes a variadic binding whose frame record an earlier
// call may have advanced, with no store to the binding in between.
void check_variadic_reuse(const ManagedFunction& function, const hir::Module& module,
                          Diagnostics& diagnostics);

enum class UseKind : std::uint8_t {
    Operand,
    CallArgument,
    PhiIncoming,
    Terminator,
};

struct ValueUse {
    BlockId block;
    std::optional<ValueId> user;
    UseKind kind{UseKind::Operand};
    std::uint32_t index{};
};

// Reverse SSA edges and definition ownership. This is intentionally an
// analysis rather than fields embedded in ManagedValue: transformations can
// invalidate and rebuild it in one place after compacting value IDs.
class UseLists {
public:
    explicit UseLists(const ManagedFunction& function);

    [[nodiscard]] std::span<const ValueUse> uses(ValueId value) const;
    [[nodiscard]] std::optional<BlockId> definition_block(
        ValueId value) const;
    [[nodiscard]] std::size_t value_count() const { return definition_blocks_.size(); }

private:
    std::vector<std::size_t> offsets_;
    std::vector<ValueUse> uses_;
    std::vector<std::optional<BlockId>> definition_blocks_;
};

// Whole-function SSA liveness: the values live into and out of each block,
// where a phi reads its operands on its predecessor edges.
struct BlockLiveness {
    std::vector<std::unordered_set<std::uint32_t>> live_in;
    std::vector<std::unordered_set<std::uint32_t>> live_out;
};
[[nodiscard]] BlockLiveness block_liveness(const ManagedFunction& function);

// Dominance from the entry and from each block that code outside the
// function enters (ManagedLabel::external), which no other block dominates.
class DominatorTree {
public:
    explicit DominatorTree(const ManagedFunction& function);

    [[nodiscard]] bool reachable(BlockId block) const;
    [[nodiscard]] bool dominates(BlockId dominator, BlockId block) const;
    [[nodiscard]] std::optional<BlockId> immediate_dominator(
        BlockId block) const;
    [[nodiscard]] auto children(BlockId block) const {
        const auto ids = block.value < count_ ? dominance_.children(block.value)
                                              : std::span<const std::uint32_t>{};
        return ids | std::views::transform([](auto id) { return BlockId{id}; });
    }
    [[nodiscard]] std::size_t block_count() const { return count_; }
    // The blocks that no other block dominates: the entry, then those that
    // an external entry reaches without passing through the entry.
    [[nodiscard]] const std::vector<BlockId>& roots() const { return roots_; }
    [[nodiscard]] bool root(BlockId block) const;

private:
    Dominance dominance_;
    std::uint32_t count_;
    std::vector<BlockId> roots_;
};

// Whether every cycle of the function has a header that dominates it, so
// that the loop forest holds them all.
[[nodiscard]] bool reducible_control_flow(const ManagedFunction& function,
                                          const DominatorTree& dominators);

// A natural loop is formed by one or more backedges to the same dominating
// header. `preheader` is present only when the outside edge is a dedicated
// unconditional block, which is the form consumed by LICM/vectorization.
struct NaturalLoop {
    BlockId header;
    std::vector<BlockId> latches;
    std::unordered_set<std::uint32_t> blocks;
    std::optional<BlockId> preheader;
    std::optional<std::size_t> parent;
    std::vector<std::size_t> children;
};

struct CanonicalLoop {
    BlockId header;
    BlockId preheader;
    std::unordered_set<std::uint32_t> blocks;
};

class LoopForest {
public:
    LoopForest(const ManagedFunction& function,
               const DominatorTree& dominators);

    [[nodiscard]] const std::vector<NaturalLoop>& loops() const {
        return loops_;
    }
    [[nodiscard]] const std::vector<CanonicalLoop>& canonical_loops() const {
        return canonical_loops_;
    }
    [[nodiscard]] std::optional<std::size_t> innermost_loop(
        BlockId block) const;

private:
    std::vector<std::optional<std::size_t>> innermost_;
    std::vector<NaturalLoop> loops_;
    std::vector<CanonicalLoop> canonical_loops_;
};

enum class AnalysisKind : std::uint8_t {
    Uses = 1U << 0U,
    Dominators = 1U << 1U,
    Loops = 1U << 2U,
};

using AnalysisMask = std::uint8_t;

[[nodiscard]] constexpr AnalysisMask analysis_mask(AnalysisKind kind) {
    return static_cast<AnalysisMask>(kind);
}

class PreservedAnalyses {
public:
    [[nodiscard]] static constexpr PreservedAnalyses none() {
        return PreservedAnalyses{0};
    }
    [[nodiscard]] static constexpr PreservedAnalyses all() {
        return PreservedAnalyses{
            analysis_mask(AnalysisKind::Uses) |
            analysis_mask(AnalysisKind::Dominators) |
            analysis_mask(AnalysisKind::Loops)};
    }
    // Instruction/value changes leave analyses derived solely from the CFG
    // valid, but invalidate reverse SSA use lists.
    [[nodiscard]] static constexpr PreservedAnalyses cfg() {
        return PreservedAnalyses{
            analysis_mask(AnalysisKind::Dominators) |
            analysis_mask(AnalysisKind::Loops)};
    }

    [[nodiscard]] constexpr bool preserves(AnalysisKind kind) const {
        return (mask_ & analysis_mask(kind)) != 0;
    }

private:
    constexpr explicit PreservedAnalyses(AnalysisMask mask) : mask_(mask) {}
    AnalysisMask mask_{};
};

class FunctionAnalysisManager {
public:
    explicit FunctionAnalysisManager(const ManagedFunction& function)
        : function_(&function) {}

    [[nodiscard]] const UseLists& uses();
    [[nodiscard]] const DominatorTree& dominators();
    [[nodiscard]] const LoopForest& loops();
    [[nodiscard]] bool cached(AnalysisKind kind) const;
    void invalidate(PreservedAnalyses preserved);

private:
    const ManagedFunction* function_{};
    std::optional<UseLists> uses_;
    std::optional<DominatorTree> dominators_;
    std::optional<LoopForest> loops_;
};

} // namespace cross::mir
