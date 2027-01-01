// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The half of instruction selection that depends on the ABI model instead of
// the instruction set: the values' registers and frame slots, records,
// parameters, calls, returns, and block structure. A target derives its
// selector from it and supplies registers, memory accesses, and arithmetic.

#include "backend/native/interfaces.hpp"
#include "backend/native/register_file.hpp"
#include "backend/native/target_facts.hpp"
#include "backend/native/variable_locations.hpp"
#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "middle/hir.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_transform.hpp"
#include "target/subtarget.hpp"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::native {

using machine::Register;

// A function selected into Machine IR over virtual registers, with the
// facts that frame lowering needs and Machine IR does not hold.
struct SelectedFunction {
    machine::Function function;
    // Each incoming stack argument slot and its offset from the caller's
    // stack pointer at the call.
    std::vector<std::pair<machine::StackSlotId, std::uint32_t>> incoming_arguments;
    // The area of outgoing stack arguments at the stack pointer, if a call
    // has any.
    std::optional<machine::StackSlotId> outgoing_arguments;
    // Whether a return is reachable from the entry.
    bool returns{true};
    // The registers that return the function's result, which its frame
    // does not restore.
    std::vector<std::uint32_t> result_registers;
};

// How an indexed address extends its index: not at all, or a 32-bit
// register zero- or sign-extended.
enum class IndexExtend : std::uint8_t { None, Unsigned, Signed };

// An address operand of a load or store: a frame slot plus an offset, a
// base plus an offset, a base plus a shifted index, or a base plus the low
// bits of a symbol.
struct Address {
    enum class Kind : std::uint8_t { Slot, Base, Indexed, Symbol } kind{Kind::Base};
    machine::StackSlotId slot{};
    Register base{};
    Register index{};
    std::int64_t offset{};
    unsigned shift{};
    IndexExtend extend{};
    machine::SymbolOperand symbol{};

    static Address in_slot(machine::StackSlotId slot, std::int64_t offset = 0) {
        Address result;
        result.kind = Kind::Slot;
        result.slot = slot;
        result.offset = offset;
        return result;
    }
    static Address at(Register base, std::int64_t offset = 0) {
        Address result;
        result.base = base;
        result.offset = offset;
        return result;
    }
    static Address indexed(Register base, Register index, unsigned shift,
                           IndexExtend extend = IndexExtend::None) {
        Address result;
        result.kind = Kind::Indexed;
        result.base = base;
        result.index = index;
        result.shift = shift;
        result.extend = extend;
        return result;
    }
    static Address low(Register base, machine::SymbolOperand symbol) {
        Address result;
        result.kind = Kind::Symbol;
        result.base = base;
        result.symbol = std::move(symbol);
        return result;
    }
};

[[nodiscard]] machine::Operand register_operand(Register value);
[[nodiscard]] machine::Operand immediate_operand(std::uint64_t value, bool is_signed = false);
[[nodiscard]] machine::Operand block_operand(std::uint32_t block);
// A physical register as a value of `bits`.
[[nodiscard]] Register hard_register(std::uint32_t unit, unsigned bits);

class FunctionSelector {
public:
    FunctionSelector(const hir::Module& module, const Subtarget& subtarget, const CompilerOptions& options,
                     Diagnostics& diagnostics, const TargetFacts& facts);
    virtual ~FunctionSelector() = default;
    FunctionSelector(const FunctionSelector&) = delete;
    FunctionSelector& operator=(const FunctionSelector&) = delete;

    // Selects `source`, once. Interface values move through explicit copies
    // to and from the physical registers that the ABI model places them in;
    // every other value is a virtual register.
    std::optional<SelectedFunction> select(const mir::ManagedFunction& source);

protected:
    using Instruction = machine::Instruction;

    // An argument piece and the register that holds it.
    struct Placement {
        Register source;
        const ValuePiece* piece;
    };

    // --- What the target supplies: the function ---

    // The registers that the allocator gives a function under an ABI.
    [[nodiscard]] virtual RegisterFile register_file(const AbiEntry& abi) const = 0;
    // Why the target cannot hold a value of `type`, or empty.
    [[nodiscard]] virtual std::string_view unsupported_type(hir::TypeId type) const = 0;
    // Whether a value of `type` lives in a floating-point register, and
    // whether it takes a pair of general registers.
    [[nodiscard]] virtual bool lives_in_floating(hir::TypeId type) const = 0;
    [[nodiscard]] virtual bool lives_in_pair(hir::TypeId type) const = 0;
    // Creates registers for a value that the rules above do not cover.
    virtual bool create_special_registers(const mir::ManagedValue&) { return false; }
    // Analyses before the first block, and lowering after the last one.
    virtual void prepare(const hir::Function& entity) = 0;
    virtual void complete() {}
    // Whether another instruction computes the value, and whether a chain of
    // carries does.
    [[nodiscard]] virtual bool absorbed(mir::ValueId) const { return false; }
    virtual bool lower_carry(mir::ValueId) { return false; }
    virtual bool lower_pair_arithmetic(const mir::ManagedValue&) { return false; }
    // Lowers a value that the target computes in a way of its own, and says
    // whether it did.
    virtual bool lower_combined(const mir::ManagedValue&) { return false; }
    // Lowers a value of one register that an operation computes.
    virtual void lower_operation(const mir::ManagedValue& item) = 0;
    virtual void lower_atomic(const mir::ManagedValue& item) = 0;
    // Lowers an operation on a vector in vector_parts_.
    virtual void lower_vector_parts(const mir::ManagedValue&) {}
    unsigned vector_alignment(const mir::ManagedValue& item) const;
    bool lower_vector_transfer(const mir::ManagedValue& item);
    // Whether one instruction compares values of `type`.
    [[nodiscard]] virtual bool compared_type(hir::TypeId type) const = 0;

    // --- What the target supplies: registers and arithmetic ---

    virtual Register reg(mir::ValueId id);
    virtual void copy(Register to, Register from);
    // A hidden call argument may live in a condition bit rather than a
    // transport register. Return true after defining it and adding its use.
    virtual bool implicit_argument(Instruction&, std::string_view, std::uint64_t) { return false; }
    // Moves the bits of `from` to a register of either class.
    virtual void move(Register to, Register from) = 0;
    // Capture a wider raw carrier when the ABI leaves its upper bits
    // unspecified and the target must normalize the value on entry.
    virtual unsigned incoming_bits(const ValuePiece&, unsigned bits) const { return bits; }
    virtual void constant(Register to, std::uint64_t bits) = 0;
    virtual void floating_constant(Register to, std::uint64_t bits) = 0;
    // The low 8, 16, or 32 `bits` of `from`, or any number of them,
    // extended to `to_bits`.
    virtual Register extend(Register from, unsigned bits, bool is_signed, unsigned to_bits = 32) = 0;
    virtual Register extend_field(Register from, unsigned bits, bool is_signed, unsigned to_bits) = 0;
    virtual Register low_bits(Register from, unsigned kept, unsigned bits) = 0;
    // An and, or, or exclusive or; and a shift by a constant amount.
    virtual void bitwise(mir::BinaryOperation operation, Register to, Register left, Register right) = 0;
    virtual void shift(mir::BinaryOperation operation, Register to, Register from, unsigned amount) = 0;
    // A register that takes one of two values by a condition.
    struct Choice {
        Register to;
        Register truth;
        Register falsity;
    };
    virtual void choose(mir::ValueId condition, std::initializer_list<Choice> choices) = 0;
    // Moves the bits of a floating-point register of two words from and to a
    // pair of general registers.
    virtual void join_pair(Register to, Register low, Register high) = 0;
    virtual void split_pair(Register low, Register high, Register from) = 0;
    // The piece of a vector register that an interface places apart, and a
    // vector register from such pieces.
    virtual std::optional<Register> vector_piece(Register vector, const ValuePiece& piece) = 0;
    // Transfer a vector result to or from its ABI carrier.
    virtual void move_vector_result(Register to, Register from, hir::TypeId,
                                    const ValuePiece&, bool) { move(to, from); }
    // Targets with direct transfers between a packed register and a
    // sequence of core registers can avoid the ABI staging slot.
    virtual bool vector_core_words() const { return false; }
    virtual std::vector<Register> split_vector_words(Register) { return {}; }
    virtual void compose_vector(Register to, const std::vector<std::pair<Register, const ValuePiece*>>& parts) = 0;

    // --- What the target supplies: memory and control ---

    virtual void load_bytes(Register to, const Address& address, unsigned bytes, bool is_signed,
                            bool is_volatile, unsigned alignment = 16) = 0;
    // A store has side effects only where it is volatile.
    virtual void store(Register data, const Address& address, unsigned bytes, unsigned alignment = 16,
                       bool is_volatile = false) = 0;
    // The load of a general register from a slot.
    [[nodiscard]] virtual Instruction word_load(Register to, machine::StackSlotOperand from) const = 0;
    // The store that saves an argument register of `bits` for variadic
    // access, or none for an unused register bank or after a diagnostic.
    virtual std::optional<machine::TargetOpcodeId> variadic_save(std::uint32_t unit, unsigned bits,
                                                                 SourceLocation location) = 0;
    virtual void vector_memory(mir::ValueId id, Address base, bool read, unsigned alignment,
                               bool is_volatile = false) = 0;
    // The load and the store of a value in one register, `bytes` wide, at
    // the address that its source names.
    virtual void load(const mir::ManagedValue& item, Register to, const Address& address, unsigned bytes) = 0;
    virtual void store_value(const mir::ManagedValue& item, mir::ValueId data, const Address& address) = 0;
    virtual Address store_address(const mir::ManagedValue& item, unsigned bytes) {
        return address_of(item.operands.front(), bytes);
    }
    // The widest access that copies records, and the alignment to assume
    // for memory that is `alignment` aligned.
    // Maximum words to leave as one transfer through allocation, or
    // zero if the target has no multiple-transfer instruction.
    virtual unsigned word_copy_limit() const { return 0; }
    virtual unsigned word_copy_minimum() const { return 3; }
    virtual machine::TargetOpcodeId word_copy_opcode() const { return {}; }
    [[nodiscard]] virtual unsigned copy_unit() const = 0;
    [[nodiscard]] virtual unsigned assumed_alignment(unsigned alignment) const = 0;
    // Fills the loop that copies a large record: the instructions of
    // `item`'s block before it, and the loop, which leaves for `done`.
    void indexed_copy_loop(const Instruction& item, machine::Block& before, machine::Block& loop,
                           machine::BlockId done, machine::TargetOpcodeId add, machine::TargetOpcodeId compare,
                           Register flags, unsigned ne);
    virtual void fill_copy_loop(const Instruction& item, machine::Block& before, machine::Block& loop,
                                machine::BlockId done) = 0;
    // `address` plus `delta`, in a form that reaches an access of `bytes`.
    virtual Address advanced(const Address& address, std::int64_t delta, unsigned bytes) = 0;
    virtual Register address_register(const Address& address) = 0;
    bool frame_address(const mir::ManagedValue& item) const {
        return item.kind == mir::ValueKind::SlotAddress && !source_->slots[item.slot->value].result;
    }
    // The address `offset` bytes behind `base`. A local that only its fields
    // use is named by its place in the frame, which needs no register, if
    // all locals lie within the `reach` of the access.
    Address field_address(mir::ValueId base, std::int64_t offset, unsigned bytes, std::int64_t reach);
    bool holds_only_fields(mir::SlotId slot);
    virtual Address address_of(mir::ValueId pointer, unsigned bytes) = 0;
    virtual Address indexed_address(mir::ValueId base, mir::ValueId index, std::uint64_t size,
                                    unsigned bytes) = 0;
    virtual Address object_address(hir::ObjectId id, std::int64_t offset, unsigned bytes) = 0;
    virtual void symbol_address(Register to, machine::SymbolOperand symbol,
                                std::optional<std::uint64_t> fixed_address) = 0;
    virtual void thread_local_address(Register to, hir::ObjectId id) = 0;
    virtual void block_address(Register to, std::uint32_t block) = 0;
    [[nodiscard]] virtual bool prefer_sibling_call() const { return true; }
    [[nodiscard]] virtual bool calls_through_register(const hir::Function& callee) const = 0;
    // Sets what a conditional branch tests: a condition, or whether
    // `destination` is the address of `block`.
    virtual void branch_on(mir::ValueId condition, Instruction& branch) = 0;
    virtual void branch_on_label(Register destination, std::uint32_t block, Instruction& branch) = 0;

    // --- Registers and instructions ---

    Register new_register(unsigned bits,
                          machine::VirtualRegisterClass kind = machine::VirtualRegisterClass::Integer);
    Register new_floating(unsigned bits);
    // Whether `value` is, or is allocated to, a floating-point register.
    [[nodiscard]] bool floating_register(Register value) const;
    // `from` in a general register: itself, or its bits moved there.
    Register general(Register from);
    // The bits of a floating value that the ABI splits, in word registers.
    std::vector<Register> split_bits(Register from);
    [[nodiscard]] Instruction target(machine::TargetOpcodeId opcode) const;
    Instruction& emit(Instruction instruction);
    // An instruction that defines `to` from registers and immediates. The
    // zero register is an operand that no value occupies.
    Instruction& define(machine::TargetOpcodeId opcode, Register to, std::initializer_list<Register> from,
                        std::initializer_list<std::uint64_t> immediates = {});
    Register compute(machine::TargetOpcodeId opcode, unsigned bits, std::initializer_list<Register> from,
                     std::initializer_list<std::uint64_t> immediates = {});
    Register compute_floating(machine::TargetOpcodeId opcode, unsigned bits, std::initializer_list<Register> from,
                              std::initializer_list<std::uint64_t> immediates = {});
    Register shift_left(Register from, unsigned amount, unsigned bits);
    Register shift_right(Register from, unsigned amount, unsigned bits);
    Register either(Register left, Register right, unsigned bits);
    // The value of a constant integer operand, if it is one.
    [[nodiscard]] std::optional<std::uint64_t> constant_of(mir::ValueId id) const;

    struct Interleave {
        std::vector<mir::ValueId> rows, columns, inner;
    };
    [[nodiscard]] std::optional<Interleave> match_interleave(std::span<const mir::ValueId> block,
                                                            unsigned lanes, unsigned bytes) const;
    // Rotate fixed tuples to let allocation coalesce disjoint groups.
    static unsigned next_tuple(std::span<const unsigned> order, unsigned& cursor,
                               unsigned count, unsigned stride);

    // --- Values and types ---

    [[nodiscard]] const mir::ManagedValue& value(mir::ValueId id) const { return source_->values[id.value]; }
    [[nodiscard]] unsigned bits_of(mir::ValueId id) const;
    // The width that an operation on a value of `bits` computes in.
    [[nodiscard]] unsigned operation_bits(unsigned bits) const { return bits > 32 ? word_bits_ : 32U; }
    [[nodiscard]] bool is_zero_register(Register value) const;
    Register constant(unsigned bits, std::uint64_t value);
    [[nodiscard]] bool has_result(const mir::ManagedValue& item) const;
    // A 128-bit integer, which MIR keeps only at interfaces and the casts,
    // shifts, and bitwise operations that join and split its halves.
    bool wide_integer(hir::TypeId type) const {
        const auto& entry = hir_.type(type);
        return entry.kind == hir::Type::Kind::Builtin &&
               (entry.builtin == BuiltinType::I128 || entry.builtin == BuiltinType::U128);
    }

    [[nodiscard]] bool held(mir::ValueId id) const;
    [[nodiscard]] std::uint64_t element_size(const mir::ManagedValue& pointer) const;
    // The value a pointer reinterprets, through any chain of such casts.
    [[nodiscard]] mir::ValueId through_casts(mir::ValueId id) const;
    [[nodiscard]] unsigned access_alignment(const mir::ManagedValue& item, hir::TypeId type) const;
    // Reports each unsupported construct once per function, where it first
    // occurs.
    void unsupported(SourceLocation location, std::string_view what);

    // --- Uses ---

    void count_uses();
    void find_extending_loads();
    void scalar_load(const mir::ManagedValue& item, const Address& address, unsigned bytes);
    [[nodiscard]] std::optional<std::uint32_t> block_of(mir::ValueId id);
    // Comparisons whose only use is a select or branch of their own block,
    // which are emitted with it.
    void find_fused_comparisons(bool word_zero_test = false);
    // Counts the calls before each value in its block.
    void count_calls();
    // Whether only `user` reads `id`, in the same block with no call between
    // them, across which the operands of `id` would stay live in its place.
    [[nodiscard]] bool read_only_here(mir::ValueId id, const mir::ManagedValue& user);
    [[nodiscard]] bool binary_is(mir::ValueId id, mir::BinaryOperation operation) const;
    [[nodiscard]] bool unary_is(mir::ValueId id, mir::UnaryOperation operation) const;
    // The operands of a binary operation; a commutative one takes a constant
    // second.
    [[nodiscard]] std::pair<mir::ValueId, mir::ValueId> ordered_operands(const mir::ManagedValue& item) const;

    // --- Values ---

    void lower_value(const mir::ManagedValue& item);
    void lower_patch(const mir::ManagedValue& item);
    void lower_builtin(const mir::ManagedValue& item);
    void read_stack_pointer(Register to);
    // The forms that join and split integers of two words, whose other
    // operations MIR has expanded into operations on the halves.
    void lower_four_words(const mir::ManagedValue& item);
    void lower_wide(const mir::ManagedValue& item);
    void load_wide(const mir::ManagedValue& item, const Address& address);
    void store_wide(const mir::ManagedValue& item, mir::ValueId data, const Address& address);

    // --- Records ---

    // A record or array value lives in a frame slot of its own; operations
    // on it copy bytes, and interfaces move its pieces.
    [[nodiscard]] std::uint32_t aggregate_bytes(hir::TypeId type) const;
    [[nodiscard]] unsigned aggregate_alignment(hir::TypeId type) const;
    // The largest access of at most `limit` bytes that `alignment` allows.
    [[nodiscard]] static unsigned chunk_bytes(std::uint64_t remaining, unsigned alignment, unsigned limit = 8);
    // The alignment that an offset into a 16-byte aligned slot keeps.
    [[nodiscard]] static unsigned offset_alignment(std::uint64_t offset);
    // Copies `size` bytes in accesses of up to copy_unit() bytes, or what both
    // addresses' `alignment` allows; a large record in a loop.
    void copy_bytes(const Address& to, const Address& from, std::uint64_t size,
                    unsigned alignment);
    // The copy can occur during entry capture as well as in a selected
    // MIR block. Split the complete machine CFG after both are placed.
    void fold_record_homes();
    bool compact_copies_{};
    bool fold_homes_{};
    void expand_record_copy_loops();
    void drop_unused_records();
    void find_argument_homes();
    // The `bits` at `address`, which is `alignment` aligned, in a register
    // whose other bits are zero: a value of that width, or with `carrier`
    // the first bytes of a record in a register of so many bits, which start
    // at the end that the target's memory order puts first.
    Register load_piece(const Address& address, unsigned bits, unsigned alignment,
                        bool is_volatile = false, unsigned carrier = 0);
    // Stores the bits that load_piece places so.
    void store_piece(Register data, const Address& address, unsigned bits, unsigned alignment,
                     bool is_volatile = false, unsigned carrier = 0);
    // The registers of a value in memory order: its own, the halves of a
    // pair, or a vector's.
    std::vector<Register> chunks(mir::ValueId id);
    // How far a piece of a value lies above bit 0 of the register that holds
    // `bits` of it. Offsets of pieces count in memory order.
    [[nodiscard]] unsigned piece_distance(const ValuePiece& piece, unsigned bits) const;
    // The register that holds ABI piece `piece` of a value with `parts`:
    // its bits shifted down to bit 0; the bits above them are unspecified.
    std::optional<Register> piece_of(const std::vector<Register>& parts, const ValuePiece& piece);
    // Defines `targets`, a value's registers, from the registers that hold
    // its ABI pieces.
    void compose(const std::vector<Register>& targets,
                 const std::vector<std::pair<Register, const ValuePiece*>>& parts);
    // Copies and interface moves of record and array values.
    void lower_aggregate(const mir::ManagedValue& item);
    // The address of a slot, computed once at the entry, where it holds
    // everywhere.
    Register entry_address(machine::StackSlotId slot);
    Register slot_address(machine::StackSlotId slot, std::int32_t offset);
    // Copies the values the block's aggregate PHIs chose, once every PHI
    // has read its source.
    void flush_phi_copies();
    void memory_value(mir::ValueId id, const Address& address, bool read);
    [[nodiscard]] bool vector_word_pieces(mir::ValueId id, const auto& assignment) const;
    unsigned vector_slot_alignment() const { return vector_core_words() ? facts_.stack_alignment : 16; }
    [[nodiscard]] bool vector_register_pieces(mir::ValueId id, const auto& assignment) const;
    machine::StackSlotId vector_slot(mir::ValueId id, bool spill);

    // --- Slots and function setup ---

    machine::StackSlotId temporary_slot(std::uint32_t size, std::uint32_t alignment,
                                        std::string name, SourceLocation location);
    void create_slots();
    void create_registers();
    // A result in memory arrives as the addresses of its pieces, which the
    // entry captures; an ABI that returns the address takes it back.
    void capture_result_addresses();
    machine::StackSlotId outgoing_slot(std::uint32_t size, unsigned alignment);
    machine::StackSlotId incoming_slot(std::uint32_t offset, std::uint32_t size,
                                       SourceLocation location);
    void lower_variadic_state(const mir::ManagedValue& item);
    void save_variadic_registers(const hir::Function& entity);
    // The channels of the function's returned cells, and its calls'
    // copy-ins and copy-outs of the cells that their callees return, which
    // plan_dynamic_interfaces found in these places: each copy-in just
    // before its call in its block, and each copy-out after it. A returned
    // cell's register is live where the function returns.
    void prepare_returned_cells();
    [[nodiscard]] std::vector<std::uint32_t> result_registers() const;

    // --- Blocks ---

    void lower_block(const mir::ManagedBlock& block);
    [[nodiscard]] std::optional<mir::ValueId> returned_call(const mir::ManagedBlock& block) const;
    void lower_label_address(const mir::ManagedValue& item);
    // The callee of a naked body's musttail, which the body jumps to by name.
    [[nodiscard]] const hir::Function* naked_jump(const mir::ManagedTerminator& terminator) const;
    void naked_tail_inputs(const hir::Function& callee, SourceLocation location, Instruction& jump);
    // A concrete label retains its address. Test the destinations that
    // need PHI copies and give those edges to ordinary branch allocation.
    void expose_indirect_phi_edges();

    // --- Parameters ---

    void lower_parameter(const mir::ManagedValue& item);
    // A record or array parameter: its pieces, or copies of what the
    // addresses that the ABI passes instead point at, fill its slot.
    void lower_aggregate_parameter(const mir::ManagedValue& item,
                                   const ArgumentAssignment& assignment,
                                   machine::StackSlotId slot);
    // The register that an ABI location names, if it can carry a value.
    std::optional<std::uint32_t> transport_register(const std::string& name,
                                                    SourceLocation location);
    // Captures incoming register `physical` into `to` at entry. A value of
    // the other register class is captured in a register of the incoming
    // one and moved to `to` where the capture's user is.
    void capture_into(Register to, std::uint32_t physical, const ValuePiece* piece = nullptr);
    // The register or stack value of an incoming piece, captured at entry.
    std::optional<Register> incoming_piece(const ValuePiece& piece, unsigned bits,
                                           SourceLocation location);
    Address incoming_endpoint(const ValuePiece& piece);
    Address record_source(mir::ValueId id);
    // Whether `piece` of a record travels in a whole view of a floating-point
    // register and its bytes in memory are `alignment` aligned, so that one
    // access of that view moves them.
    [[nodiscard]] virtual bool floating_piece(const ValuePiece& piece, unsigned alignment) const;
    // The bits of `piece` of a record at `address`, which is `alignment`
    // aligned: in a floating register for a floating piece, otherwise in a
    // general register.
    Register load_transported(const Address& address, const ValuePiece& piece,
                              unsigned alignment);

    // --- Calls ---

    void lower_call(const mir::ManagedValue& item);
    static std::vector<const ValuePiece*> argument_pieces(const ArgumentAssignment& assignment);
    // The pieces of a record or array argument: loads from its slot, or the
    // addresses of a copy that the callee owns.
    bool aggregate_argument(const mir::ManagedValue& call, const mir::CallArgument& argument, Address source,
                            const ArgumentAssignment& assignment,
                            std::optional<machine::StackSlotId> argument_area,
                            const std::unordered_map<const ValuePiece*, Register>& buffers,
                            std::vector<Placement>& placements);
    // Each outgoing indirect piece needs writable storage beyond this frame.
    // Reuse a distinct owned incoming piece, or unused incoming stack space.
    bool tail_record_buffers(const mir::ManagedValue& call, const CallLayout& layout, const interfaces::ParameterOutputs& outputs,
                             std::unordered_map<const ValuePiece*, Register>& buffers);
    // Physical registers that a list of model register names gives.
    void append_clobbers(Instruction& call, const std::vector<std::string>& names);
    // `from` with the carrier bits above an ABI piece filled as it promotes
    // them.
    Register promote(Register from, const ValuePiece& piece);
    // `from` promoted, with the register bits above its carrier filled as
    // the ABI piece requires.
    Register extend_for_piece(Register from, const ValuePiece& piece);
    Register extend_record_piece(Register from, const ValuePiece& piece);
    CallPreservation call_preservation(const hir::FunctionSignature& signature,
                                       const AbiEntry& abi);
    [[nodiscard]] bool same_register(std::string_view a, std::string_view b) const;
    [[nodiscard]] bool same_channel(const ValuePiece& a, const ValuePiece& b) const;
    [[nodiscard]] std::string_view tail_layout_failure(const hir::FunctionSignature& signature, const AbiEntry& abi,
                                                       const SignatureLayout& layout, bool sibling = false) const;
    [[nodiscard]] const mir::ManagedValue* single_store(mir::SlotId slot, std::optional<mir::ValueId> call = {}) const;
    [[nodiscard]] bool forwarded_input(mir::ValueId id, const ValuePiece& destination) const;
    bool can_sibling_call(const mir::ManagedValue& item, const hir::FunctionSignature& signature,
                          const AbiEntry& abi, const SignatureLayout& layout,
                          const CallPreservation& kept);

    // --- Returns and other terminators ---

    void lower_terminator(const mir::ManagedTerminator& terminator);
    // Returns a record or array value: its pieces in the result registers,
    // or a copy at the addresses the caller passed, which an ABI that
    // returns the address takes back.
    void return_result_address(Instruction& result);
    bool return_aggregate(const mir::ManagedTerminator& terminator, Instruction& result, Address source);
    // The final cells that the function returns: what the block's copy-out
    // stores, or an `inout` cell's initial value where it stores nothing.
    bool return_cells(const mir::ManagedTerminator& terminator, Instruction& result);
    void deliver_cell(const mir::ManagedSlot& slot, const ValuePiece& output, std::vector<Register>& uses);

    const hir::Module& hir_;
    const Subtarget& subtarget_;
    const TargetInfo& target_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    const TargetFacts& facts_;
    const unsigned word_bits_;
    const bool big_endian_;

    SelectedFunction result_;
    const mir::ManagedFunction* source_{};
    const AbiEntry* abi_{};
    interfaces::ParameterOutputs parameter_outputs_;
    std::optional<SignatureLayout> layout_;
    std::size_t popped_bytes_{};
    machine::Block* block_{};
    SourceLocation location_;
    std::optional<mir::InlineSiteId> site_;
    std::optional<mir::AccessAnalysis> accesses_;
    // Gives the selected instructions what the variables hold, for -g.
    DebugBindingSelection* debug_selection_{};

    std::vector<std::uint32_t> uses_;
    std::unordered_map<std::uint32_t, mir::ValueId> extending_loads_;
    std::vector<std::uint32_t> value_blocks_;
    // Comparisons, and other operations, that their user's instruction
    // computes; and the calls before each value in its block.
    std::unordered_set<std::uint32_t> fused_;
    std::unordered_set<std::uint32_t> folded_;
    std::vector<std::uint32_t> calls_;

    std::vector<std::optional<Register>> registers_;
    // The halves of each value in a pair of general registers, low first.
    std::unordered_map<std::uint32_t, std::pair<Register, Register>> wide_;
    std::unordered_map<std::uint32_t, std::array<Register, 4>> four_words_;
    // The registers of each vector that one register does not hold.
    std::unordered_map<std::uint32_t, std::vector<Register>> vector_parts_;
    // The frame slot of each record or array value.
    std::unordered_map<std::uint32_t, machine::StackSlotId> aggregates_;
    // Incoming objects that call and return copies can read by SP offset.
    std::unordered_map<std::uint32_t, machine::StackSlotId> incoming_records_;
    // Of each local, whether only accesses at constant offsets use its address.
    std::vector<bool> field_slots_;
    std::unordered_map<std::uint32_t, Register> hard_slots_;
    std::vector<std::vector<std::string_view>> exit_registers_;
    // Captures of incoming registers, which start the entry block, and slot
    // addresses that the entry computes after them.
    std::vector<Instruction> captures_;
    std::vector<Instruction> entry_code_;
    std::unordered_map<std::uint32_t, Register> entry_addresses_;
    std::unordered_map<std::uint32_t, std::uint32_t> incoming_units_;
    bool track_tail_inputs_{};
    bool moves_stack_{};
    // The incoming addresses of the function's result in memory.
    std::vector<std::pair<Register, const ValuePiece*>> result_addresses_;
    mir::RecordResultCaptures record_captures_;
    std::optional<machine::StackSlotId> variadic_save_;
    struct PhiCopy {
        Register source;
        machine::StackSlotId temporary;
        machine::StackSlotId destination;
        std::uint32_t size{};
    };
    std::vector<PhiCopy> pending_phi_copies_;
    bool large_copies_{};
    std::unordered_set<std::string> reported_;

    // Cells that planned functions return (plan_dynamic_interfaces). In
    // such a function: the parameter index of each channel value, the
    // register that receives each `inout` cell's initial value, and the
    // final cell that the copy-out of the block being lowered stores. In a
    // caller: the copy-ins and only copy-outs that vanish, the value each
    // copy-in passes, the only copy-out of a cell, whose value its call
    // defines, the call and argument that each other copy-out reads, the
    // value each call defines for such a cell, and the calls whose cells
    // several copy-outs read.
    std::unordered_map<std::uint32_t, std::uint32_t> returned_channels_;
    std::unordered_map<std::uint32_t, Register> cell_initials_;
    std::unordered_map<std::uint32_t, mir::ValueId> block_cells_;
    std::unordered_set<std::uint32_t> vanishing_values_;
    std::map<std::pair<std::uint32_t, std::size_t>, mir::ValueId> cell_inputs_;
    std::map<std::pair<std::uint32_t, std::size_t>, mir::ValueId> cell_definitions_;
    std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::size_t>> cell_loads_;
    std::map<std::pair<std::uint32_t, std::size_t>, Register> cell_outputs_;
    std::set<std::pair<std::uint32_t, std::size_t>> shared_cells_;

    std::unordered_map<std::uint32_t, CallPreservation> call_preservations_;
    std::optional<mir::AccessAnalysis> sibling_access_;
    bool sibling_frame_safe_{};
    CallPreservation sibling_preserved_;
    std::optional<mir::ValueId> sibling_candidate_;
    // A tail transfer leaves no work for this block's return.
    bool tail_call_{};
    std::vector<machine::BlockId> forwarded_returns_;
};

} // namespace cross::native
