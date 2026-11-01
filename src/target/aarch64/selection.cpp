// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/selection.hpp"

#include "backend/native/machine_transform.hpp"
#include "middle/mir_analysis.hpp"
#include "target/aarch64/abi.hpp"
#include "target/aarch64/atomic.hpp"
#include "target/aarch64/machine.hpp"
#include "target/operand_encoders.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace cross::aarch64 {
namespace {

using machine::Instruction;
using machine::Register;

machine::Operand register_operand(Register value) { return machine::RegisterOperand{value}; }

machine::Operand immediate_operand(std::uint64_t value, bool is_signed = false) {
    return machine::ImmediateOperand{value, 0, machine::i64, is_signed};
}

machine::Operand block_operand(std::uint32_t block) {
    return machine::BlockOperand{machine::BlockId{block}};
}

constexpr std::uint64_t low_mask(unsigned bits) {
    return bits >= 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << bits) - 1U;
}

constexpr std::uint64_t sign_extended(std::uint64_t value, unsigned bits) {
    if (bits >= 64) return value;
    const auto sign = std::uint64_t{1} << (bits - 1);
    value &= low_mask(bits);
    return (value ^ sign) - sign;
}

// The width an operation on a value of `bits` computes in: a w register for
// at most 32 bits, an x register above.
constexpr unsigned operation_bits(unsigned bits) { return bits > 32 ? 64U : 32U; }

machine::IntegerMode mode_of_bits(unsigned bits) {
    return {static_cast<std::uint16_t>(bits)};
}

bool preemptible(const hir::Function& function, const CompilerOptions& options) {
    if (function.linkage == Linkage::Static) return false;
    if (!function.definition) return true;
    if (function.linkage != Linkage::Global || options.pie) return false;
    return options.semantic_interposition;
}

bool preemptible(const hir::Object& object, const CompilerOptions& options) {
    if (object.linkage == Linkage::Static || options.direct_external_data) return false;
    if (!object.definition) return true;
    if (object.linkage != Linkage::Global || options.pie) return false;
    return options.semantic_interposition;
}

std::optional<Condition> comparison_condition(mir::BinaryOperation operation) {
    using mir::BinaryOperation;
    switch (operation) {
    case BinaryOperation::Equal: return Condition::Eq;
    case BinaryOperation::NotEqual: return Condition::Ne;
    case BinaryOperation::SignedLess: return Condition::Lt;
    case BinaryOperation::SignedLessEqual: return Condition::Le;
    case BinaryOperation::SignedGreater: return Condition::Gt;
    case BinaryOperation::SignedGreaterEqual: return Condition::Ge;
    case BinaryOperation::UnsignedLess: return Condition::Lo;
    case BinaryOperation::UnsignedLessEqual: return Condition::Ls;
    case BinaryOperation::UnsignedGreater: return Condition::Hi;
    case BinaryOperation::UnsignedGreaterEqual: return Condition::Hs;
    default: return std::nullopt;
    }
}

// The condition that holds with the operands exchanged.
Condition swapped(Condition condition) {
    switch (condition) {
    case Condition::Lt: return Condition::Gt;
    case Condition::Gt: return Condition::Lt;
    case Condition::Le: return Condition::Ge;
    case Condition::Ge: return Condition::Le;
    case Condition::Lo: return Condition::Hi;
    case Condition::Hi: return Condition::Lo;
    case Condition::Ls: return Condition::Hs;
    case Condition::Hs: return Condition::Ls;
    default: return condition;
    }
}

bool signed_condition(Condition condition) {
    return condition == Condition::Lt || condition == Condition::Le ||
           condition == Condition::Gt || condition == Condition::Ge;
}

// The condition after fcmp that holds where a floating comparison does: eq,
// mi, ls, gt, and ge are false for unordered operands and ne is true, and
// each one's inversion holds exactly where it does not.
std::optional<Condition> floating_condition(mir::BinaryOperation operation) {
    using mir::BinaryOperation;
    switch (operation) {
    case BinaryOperation::Equal: return Condition::Eq;
    case BinaryOperation::NotEqual: return Condition::Ne;
    case BinaryOperation::SignedLess: return Condition::Mi;
    case BinaryOperation::SignedLessEqual: return Condition::Ls;
    case BinaryOperation::SignedGreater: return Condition::Gt;
    case BinaryOperation::SignedGreaterEqual: return Condition::Ge;
    default: return std::nullopt;
    }
}

// The floating condition that holds with the operands exchanged.
Condition floating_swapped(Condition condition) {
    switch (condition) {
    case Condition::Mi: return Condition::Gt;
    case Condition::Gt: return Condition::Mi;
    case Condition::Ls: return Condition::Ge;
    case Condition::Ge: return Condition::Ls;
    default: return condition;
    }
}

// Whether an immediate offset fits a load or store of `bytes`: scaled and
// unsigned, or unscaled from -256 to 255.
bool encodable_offset(std::int64_t offset, unsigned bytes) {
    if (offset >= -256 && offset <= 255) return true;
    return offset >= 0 && offset % bytes == 0 && offset / bytes <= 4095;
}

// How an indexed address extends its index: not at all (an x register), or
// a w register zero- or sign-extended, in the order of the operand that
// follows the shift.
enum class IndexExtend : std::uint8_t { None, Unsigned, Signed };

// An address operand of a load or store: a frame slot plus an offset, a
// base plus an offset, a base plus a shifted index, or a base plus the low
// 12 bits of a symbol.
struct Address {
    enum class Kind { Slot, Base, Indexed, Symbol } kind{Kind::Base};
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
    static Address low(Register page, machine::SymbolOperand symbol) {
        Address result;
        result.kind = Kind::Symbol;
        result.base = page;
        result.symbol = std::move(symbol);
        return result;
    }
};

class Selector {
public:
    Selector(const hir::Module& hir_module, const Subtarget& subtarget,
             const CompilerOptions& options, Diagnostics& diagnostics)
        : hir_(hir_module), subtarget_(subtarget), target_(subtarget.target()),
          options_(options), diagnostics_(diagnostics) {}

    std::optional<SelectedFunction> select(const mir::ManagedFunction& source) {
        const auto errors = diagnostics_.errors();
        result_ = {};
        source_ = &source;
        reported_.clear();
        value_blocks_.clear();
        captures_.clear();
        wide_.clear();
        floating_bits_.clear();
        aggregates_.clear();
        result_addresses_.clear();
        entry_addresses_.clear();
        entry_code_.clear();
        pending_phi_copies_.clear();
        variadic_save_.reset();
        auto& function = result_.function;
        const auto& entity = hir_.function(source.source);
        function.source = source.source;
        function.source_entry = source.entry;
        function.location = source.location;
        function.symbol = entity.link_symbol;
        function.abi = entity.abi;
        function.entry = {source.entry.value};
        function.frame.stack_alignment = 16;
        function.frame.outgoing_argument_alignment = 16;
        function.frame.has_frame_pointer = true;
        result_.returns = mir::has_reachable_return(source);
        abi_ = abi_model(entity.abi);
        if (!abi_) {
            diagnostics_.error(source.location,
                               "the function's ABI has no AArch64 model entry");
            return std::nullopt;
        }
        layout_ = classify_function(hir_, entity, subtarget_, *abi_);
        if (!layout_) {
            diagnostics_.error(source.location,
                               "the AArch64 ABI '" + abi_->canonical_name +
                                   "' cannot place this function's parameters and result");
            return std::nullopt;
        }
        for (const auto& result : layout_->results) {
            if (result.indirect) continue;
            for (const auto& piece : result.pieces) {
                if (piece.location.kind != LocationKind::Register) continue;
                if (const auto physical = physical_register(piece.location.reg)) {
                    result_.result_registers.push_back(*physical);
                }
            }
        }
        count_uses();
        create_slots();
        capture_result_addresses();
        create_registers();
        find_fused_comparisons();
        find_folds();
        find_compare_chains();
        for (const auto& block : source.blocks) lower_block(block);
        for (const auto& label : source.labels) {
            function.labels.push_back({label.label, {label.block.value}});
        }
        expand_atomics(function, subtarget_, options_, *abi_, diagnostics_);
        // Incoming registers are captured before any other entry code can
        // overwrite them.
        for (auto& block : function.blocks) {
            if (block.id != function.entry) continue;
            block.instructions.insert(block.instructions.begin(),
                                      std::make_move_iterator(entry_code_.begin()),
                                      std::make_move_iterator(entry_code_.end()));
            block.instructions.insert(block.instructions.begin(),
                                      std::make_move_iterator(captures_.begin()),
                                      std::make_move_iterator(captures_.end()));
            block_ = &block;
            save_variadic_registers(entity);
        }
        if (diagnostics_.errors() != errors) return std::nullopt;
        return std::move(result_);
    }

private:
    // --- Registers and instructions ---

    Register new_register(unsigned bits,
                          machine::VirtualRegisterClass kind = machine::VirtualRegisterClass::Integer) {
        auto& function = result_.function;
        const machine::VirtualRegisterId id{
            static_cast<std::uint32_t>(function.virtual_registers.size())};
        const auto mode = mode_of_bits(bits);
        function.virtual_registers.push_back(mode);
        function.virtual_register_classes.push_back(kind);
        function.virtual_register_assignments.push_back(std::nullopt);
        function.rematerialized_immediates.push_back(std::nullopt);
        return Register::virtual_register(id, mode);
    }

    // A register of a SIMD and floating-point register's s or d view.
    Register new_floating(unsigned bits) {
        return new_register(bits, machine::VirtualRegisterClass::Floating);
    }

    // Whether `value` is, or is allocated to, a SIMD and floating-point
    // register.
    bool floating_register(Register value) const {
        if (value.kind == machine::RegisterKind::Physical) return vector_register(value.id);
        return result_.function.virtual_register_classes[value.id] ==
               machine::VirtualRegisterClass::Floating;
    }

    const mir::ManagedValue& value(mir::ValueId id) const { return source_->values[id.value]; }

    unsigned bits_of(mir::ValueId id) const { return type_bits(hir_, value(id).type); }

    Register reg(mir::ValueId id) {
        if (id.value < registers_.size() && registers_[id.value]) return *registers_[id.value];
        diagnostics_.error(value(id).location,
                           "AArch64 selection met a value without a register");
        return new_register(64);
    }

    Instruction target(Opcode opcode) const {
        Instruction result;
        result.kind = machine::InstructionKind::Target;
        result.opcode = machine_opcode(opcode);
        result.location = location_;
        result.inline_site = site_;
        return result;
    }

    Instruction& emit(Instruction instruction) {
        instruction.location = location_;
        instruction.inline_site = site_;
        block_->instructions.push_back(std::move(instruction));
        return block_->instructions.back();
    }

    // An instruction that defines `to` from registers and immediates. The
    // zero register is an operand that no value occupies.
    Instruction& define(Opcode opcode, Register to, std::initializer_list<Register> from,
                        std::initializer_list<std::uint64_t> immediates = {}) {
        auto result = target(opcode);
        for (const auto source : from) {
            result.operands.push_back(register_operand(source));
            if (!is_zero_register(source)) result.uses.push_back(source);
        }
        for (const auto immediate : immediates) result.operands.push_back(immediate_operand(immediate));
        result.defs.push_back(to);
        return emit(std::move(result));
    }

    Register compute(Opcode opcode, unsigned bits, std::initializer_list<Register> from,
                     std::initializer_list<std::uint64_t> immediates = {}) {
        const auto to = new_register(bits);
        define(opcode, to, from, immediates);
        return to;
    }

    Register compute_floating(Opcode opcode, unsigned bits, std::initializer_list<Register> from,
                              std::initializer_list<std::uint64_t> immediates = {}) {
        const auto to = new_floating(bits);
        define(opcode, to, from, immediates);
        return to;
    }

    static bool is_zero_register(Register value) {
        return value.kind == machine::RegisterKind::Physical && value.id == zero_register;
    }

    // The value that `id`, a zero or sign extension, extends, unless its
    // load defines it (find_folds).
    std::optional<mir::ValueId> extension_source(mir::ValueId id, bool& is_signed) const {
        const auto& cast = value(id);
        if (cast.kind != mir::ValueKind::Cast ||
            (cast.cast != mir::CastOperation::ZeroExtend && cast.cast != mir::CastOperation::SignExtend) ||
            load_extensions_.contains(id.value) || !held(cast.operands[0])) {
            return std::nullopt;
        }
        is_signed = cast.cast == mir::CastOperation::SignExtend;
        return cast.operands[0];
    }

    // The register of an integer operand, or the zero register where the
    // operand is the constant zero (-fmachine-combine): only where a
    // register field of 31 names the zero register, as a store's data and
    // the sources of csel.
    Register zero_or_register(mir::ValueId id) {
        const auto& source = value(id);
        const auto bits = bits_of(id);
        if (options_.machine_combine && bits <= 64 &&
            (source.kind == mir::ValueKind::ConstantInteger ||
             source.kind == mir::ValueKind::ConstantFloating) &&
            (source.integer & low_mask(bits)) == 0 && !wide_.contains(id.value)) {
            return gpr(zero_register, operation_bits(bits));
        }
        return reg(id);
    }

    void copy(Register to, Register from) {
        // A copy of a general register's low bits holds the bits it holds.
        if (const auto found = floating_bits(from);
            found && to.kind == machine::RegisterKind::Virtual && to.mode.bits <= from.mode.bits) {
            floating_bits_.insert_or_assign(to.id, *found);
        }
        Instruction result;
        result.kind = machine::InstructionKind::Copy;
        result.defs = {to};
        result.uses = {from};
        emit(std::move(result));
    }

    // The floating register whose low bits `value`, a general register that
    // fmov or copies of it defined, holds.
    std::optional<Register> floating_bits(Register value) const {
        if (value.kind != machine::RegisterKind::Virtual) return std::nullopt;
        const auto found = floating_bits_.find(value.id);
        if (found == floating_bits_.end()) return std::nullopt;
        return found->second;
    }

    // Moves `from` into `to`: a copy within a register class, fmov between
    // a general and a floating register. Bits that a general register took
    // from a floating one go back as a copy of that register.
    void move(Register to, Register from) {
        if (floating_register(to) == floating_register(from)) {
            copy(to, from);
            return;
        }
        if (floating_register(to)) {
            if (const auto found = floating_bits(from); found && to.mode.bits <= from.mode.bits) {
                copy(to, *found);
                return;
            }
            define(Opcode::FmovFromGeneral, to, {from});
            return;
        }
        define(Opcode::FmovToGeneral, to, {from});
        if (to.kind == machine::RegisterKind::Virtual && from.kind == machine::RegisterKind::Virtual) {
            floating_bits_.insert_or_assign(to.id, from);
        }
    }

    // `from` in a general register: itself, or its bits moved there.
    Register general(Register from) {
        if (!floating_register(from)) return from;
        const auto to = new_register(from.mode.bits);
        move(to, from);
        return to;
    }

    void constant(Register to, std::uint64_t bits_value) {
        define(Opcode::MovImmediate, to, {}, {bits_value & low_mask(operation_bits(to.mode.bits))});
    }

    Register constant(unsigned bits, std::uint64_t bits_value) {
        const auto to = new_register(bits);
        constant(to, bits_value);
        return to;
    }

    // The value of a constant integer operand, if it is one.
    std::optional<std::uint64_t> constant_of(mir::ValueId id) const {
        const auto& source = value(id);
        if (source.kind != mir::ValueKind::ConstantInteger) return std::nullopt;
        return source.integer;
    }

    // `from` of `bits` sign- or zero-extended to `to_bits`.
    Register extend(Register from, unsigned bits, bool is_signed, unsigned to_bits = 32) {
        if (bits >= to_bits) return from;
        const auto opcode = bits <= 8    ? (is_signed ? Opcode::Sxtb : Opcode::Uxtb)
                            : bits <= 16 ? (is_signed ? Opcode::Sxth : Opcode::Uxth)
                                         : (is_signed ? Opcode::Sxtw : Opcode::Uxtw);
        return compute(opcode, to_bits, {from});
    }

    // Reports each unsupported construct once per function, where it first
    // occurs.
    void unsupported(SourceLocation location, std::string_view what) {
        if (!reported_.insert(std::string(what)).second) return;
        diagnostics_.error(location,
                           "AArch64 code generation does not yet support " + std::string(what));
    }

    // A 128-bit integer, which MIR keeps only at interfaces and the casts,
    // shifts, and bitwise operations that join and split its halves.
    bool wide_integer(hir::TypeId type) const {
        const auto& entry = hir_.type(type);
        return entry.kind == hir::Type::Kind::Builtin &&
               (entry.builtin == BuiltinType::I128 || entry.builtin == BuiltinType::U128);
    }

    // An f32 or f64 value; fptr is f64 on AArch64.
    bool floating_scalar(hir::TypeId type) const {
        if (!is_floating(hir_, type)) return false;
        const auto bits = type_bits(hir_, type);
        return bits == 32 || bits == 64;
    }

    // Why the backend cannot hold a value of `type`, or empty.
    std::string_view unsupported_type(hir::TypeId type) const {
        if (is_void(hir_, type) || is_general_scalar(hir_, type) || wide_integer(type)) return {};
        if (is_floating(hir_, type)) {
            if (!floating_scalar(type)) return type_bits(hir_, type) == 80 ? "f80 values" : "f128 values";
            if (!subtarget_.has_feature("fp")) {
                return "floating-point values without the fp extension";
            }
            return {};
        }
        if (is_vector(hir_, type)) return "vector values";
        if (is_aggregate(hir_, type)) {
            return hir::natural_size(hir_, type, target_) ? std::string_view{}
                                                          : "record and array values without a size";
        }
        if (type_bits(hir_, type) > 64) return "128-bit integers";
        return "values of this type";
    }

    // --- Function setup ---

    void count_uses() {
        uses_.assign(source_->values.size(), 0);
        const auto use = [&](mir::ValueId id) {
            if (id.value < uses_.size()) ++uses_[id.value];
        };
        for (const auto& item : source_->values) {
            for (const auto operand : item.operands) use(operand);
            for (const auto& argument : item.call_arguments) {
                if (argument.value) use(*argument.value);
            }
            for (const auto& incoming : item.incoming) use(incoming.value);
        }
        for (const auto& block : source_->blocks) {
            if (block.terminator.value) use(*block.terminator.value);
        }
    }

    bool has_result(const mir::ManagedValue& item) const {
        if (is_void(hir_, item.type) || item.parameter_unused ||
            (item.kind == mir::ValueKind::Parameter && item.slot)) return false;
        return item.kind != mir::ValueKind::LifetimeStart &&
               item.kind != mir::ValueKind::LifetimeEnd && item.kind != mir::ValueKind::Store &&
               item.kind != mir::ValueKind::PointerStore &&
               item.kind != mir::ValueKind::GlobalStore && item.kind != mir::ValueKind::VoidValue;
    }

    void create_registers() {
        registers_.assign(source_->values.size(), std::nullopt);
        for (const auto& item : source_->values) {
            if (!has_result(item)) continue;
            if (const auto why = unsupported_type(item.type); !why.empty()) {
                unsupported(item.location, why);
                continue;
            }
            if (wide_integer(item.type)) {
                const auto low = new_register(64);
                wide_.emplace(item.id.value, std::pair{low, new_register(64)});
                continue;
            }
            if (is_aggregate(hir_, item.type)) {
                aggregates_.emplace(item.id.value,
                                    temporary_slot(aggregate_bytes(item.type), 16,
                                                   "$aggregate." + std::to_string(item.id.value),
                                                   item.location));
                continue;
            }
            registers_[item.id.value] = is_floating(hir_, item.type)
                                            ? new_floating(type_bits(hir_, item.type))
                                            : new_register(type_bits(hir_, item.type));
        }
    }

    bool held(mir::ValueId id) const {
        return registers_[id.value].has_value() || wide_.contains(id.value) ||
               aggregates_.contains(id.value);
    }

    // --- Aggregates ---

    // A record or array value lives in a frame slot of its own; operations
    // on it copy bytes, and interfaces move its pieces.
    std::uint32_t aggregate_bytes(hir::TypeId type) const {
        return static_cast<std::uint32_t>(hir::natural_size(hir_, type, target_).value_or(1));
    }

    unsigned aggregate_alignment(hir::TypeId type) const {
        return static_cast<unsigned>(hir::natural_alignment(hir_, type, target_).value_or(1));
    }

    machine::StackSlotId temporary_slot(std::uint32_t size, std::uint32_t alignment,
                                        std::string name, SourceLocation location) {
        auto& function = result_.function;
        machine::StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        slot.kind = machine::StackSlotKind::Local;
        slot.size = std::max<std::uint32_t>(size, 1);
        slot.alignment = alignment;
        slot.location = location;
        slot.name = std::move(name);
        function.stack_slots.push_back(std::move(slot));
        return function.stack_slots.back().id;
    }

    // `address` plus `delta`, in a form that reaches an access of `bytes`.
    Address advanced(const Address& address, std::int64_t delta, unsigned bytes) {
        switch (address.kind) {
        case Address::Kind::Slot: return Address::in_slot(address.slot, address.offset + delta);
        case Address::Kind::Base: {
            if (encodable_offset(address.offset + delta, bytes)) {
                return Address::at(address.base, address.offset + delta);
            }
            const auto sum = new_register(64);
            add_offset(sum, address.base, address.offset + delta);
            return Address::at(sum);
        }
        case Address::Kind::Indexed: {
            const auto sum = new_register(64);
            if (address.extend != IndexExtend::None) {
                define(Opcode::AddExtended, sum, {address.base, address.index},
                       {address.shift, static_cast<std::uint64_t>(address.extend)});
            } else {
                define(Opcode::AddShifted, sum, {address.base, address.index}, {address.shift});
            }
            return advanced(Address::at(sum), delta, bytes);
        }
        case Address::Kind::Symbol: {
            const auto sum = new_register(64);
            auto low = target(Opcode::AddLow);
            low.operands.push_back(register_operand(address.base));
            low.operands.push_back(address.symbol);
            low.uses.push_back(address.base);
            low.defs.push_back(sum);
            emit(std::move(low));
            return advanced(Address::at(sum), delta, bytes);
        }
        }
        return address;
    }

    // The largest access of at most 8 bytes that `alignment` allows.
    static unsigned chunk_bytes(std::uint64_t remaining, unsigned alignment) {
        unsigned bytes = 8;
        while (bytes > 1 && (bytes > remaining || bytes > alignment)) bytes /= 2;
        return bytes;
    }

    // Copies `size` bytes in accesses that both addresses' `alignment`
    // allows.
    void copy_bytes(const Address& to, const Address& from, std::uint64_t size,
                    unsigned alignment) {
        auto destination = to;
        auto source = from;
        // A register base and its index or symbol are folded first.
        if (destination.kind == Address::Kind::Indexed || destination.kind == Address::Kind::Symbol) {
            destination = advanced(destination, 0, 8);
        }
        if (source.kind == Address::Kind::Indexed || source.kind == Address::Kind::Symbol) {
            source = advanced(source, 0, 8);
        }
        for (std::uint64_t offset = 0; offset < size;) {
            const auto bytes = chunk_bytes(size - offset, alignment);
            const auto data = new_register(bytes * 8U > 32 ? 64 : 32);
            load_bytes(data, advanced(source, static_cast<std::int64_t>(offset), bytes), bytes,
                       false, false);
            store(data, advanced(destination, static_cast<std::int64_t>(offset), bytes), bytes);
            offset += bytes;
        }
    }

    // The low `bits` of the bytes at `address`, which is `alignment`
    // aligned, in a register; the bits above them are zero.
    Register load_piece(const Address& address, unsigned bits, unsigned alignment,
                        bool is_volatile = false) {
        const auto total = (bits + 7U) / 8U;
        std::optional<Register> value;
        for (unsigned offset = 0; offset < total;) {
            const auto bytes = chunk_bytes(total - offset, alignment);
            auto part = new_register(64);
            load_bytes(part, advanced(address, offset, bytes), bytes, false, is_volatile);
            if (offset != 0) part = compute(Opcode::LslImmediate, 64, {part}, {offset * 8U});
            value = value ? compute(Opcode::Orr, 64, {*value, part}) : part;
            offset += bytes;
        }
        return *value;
    }

    // Stores the low `bits` of `data` at `address`, which is `alignment`
    // aligned.
    void store_piece(Register data, const Address& address, unsigned bits, unsigned alignment) {
        const auto total = (bits + 7U) / 8U;
        for (unsigned offset = 0; offset < total;) {
            const auto bytes = chunk_bytes(total - offset, alignment);
            const auto part =
                offset == 0 ? data : compute(Opcode::LsrImmediate, 64, {data}, {offset * 8U});
            store(part, advanced(address, offset, bytes), bytes);
            offset += bytes;
        }
    }

    // The alignment that an offset into a 16-byte aligned slot keeps.
    static unsigned offset_alignment(std::uint64_t offset) {
        return offset == 0 ? 16U : std::min<unsigned>(16, static_cast<unsigned>(offset & (~offset + 1U)));
    }

    // Copies and interface moves of record and array values.
    void lower_aggregate(const mir::ManagedValue& item) {
        using mir::ValueKind;
        const auto type = item.kind == ValueKind::Store || item.kind == ValueKind::PointerStore ||
                                  item.kind == ValueKind::GlobalStore
                              ? value(item.operands.back()).type
                              : item.type;
        const auto size = aggregate_bytes(type);
        const auto alignment = std::min(16U, resolved_bool(options_, "m.strict-align")
            ? access_alignment(item, type) : aggregate_alignment(type));
        const auto own = [&](mir::ValueId id) { return Address::in_slot(aggregates_.at(id.value)); };
        switch (item.kind) {
        case ValueKind::Load:
            copy_bytes(own(item.id), Address::in_slot({item.slot->value}), size, alignment);
            return;
        case ValueKind::Store:
            copy_bytes(Address::in_slot({item.slot->value}), own(item.operands.front()), size,
                       alignment);
            return;
        case ValueKind::PointerLoad:
            copy_bytes(own(item.id), address_of(item.operands.front(), 8), size,
                       item.memory_alignment != 0 ? std::min(alignment, item.memory_alignment)
                                                  : alignment);
            return;
        case ValueKind::PointerStore:
            copy_bytes(address_of(item.operands[0], 8), own(item.operands[1]), size,
                       item.memory_alignment != 0 ? std::min(alignment, item.memory_alignment)
                                                  : alignment);
            return;
        case ValueKind::IndexedLoad:
            copy_bytes(own(item.id),
                       indexed_address(item.operands[0], item.operands[1],
                                       storage_size(hir_, item.type, target_), 8),
                       size, alignment);
            return;
        case ValueKind::GlobalLoad:
        case ValueKind::GlobalStore: {
            const auto& object = hir_.object(*item.object);
            if (object.is_thread_local) {
                unsupported(item.location, "thread-local objects");
                return;
            }
            const auto address = object_address(*item.object, 0, 1);
            if (item.kind == ValueKind::GlobalLoad) {
                copy_bytes(own(item.id), address, size, alignment);
            } else {
                copy_bytes(address, own(item.operands.front()), size, alignment);
            }
            return;
        }
        case ValueKind::Cast:
            if (item.cast == mir::CastOperation::Reinterpret &&
                aggregates_.contains(item.operands.front().value)) {
                copy_bytes(own(item.id), own(item.operands.front()), size, 16);
                return;
            }
            break;
        case ValueKind::Select: {
            // A copy from the selected value's slot.
            const auto truth = slot_address(aggregates_.at(item.operands[1].value), 0);
            const auto falsity = slot_address(aggregates_.at(item.operands[2].value), 0);
            const auto condition = set_flags(item.operands[0]);
            const auto chosen = new_register(64);
            define(Opcode::Csel, chosen, {truth, falsity}, {static_cast<std::uint64_t>(condition)})
                .uses.push_back(flags_register());
            copy_bytes(own(item.id), Address::at(chosen), size, 16);
            return;
        }
        case ValueKind::Phi: {
            // A PHI of the incoming values' slot addresses, which the entry
            // computes, and a copy from the chosen slot after the block's
            // PHIs, through a temporary so that PHIs may exchange values.
            auto instruction = target(Opcode::Phi);
            for (const auto& incoming : item.incoming) {
                const auto source = entry_address(aggregates_.at(incoming.value.value));
                instruction.operands.push_back(block_operand(incoming.predecessor.value));
                instruction.operands.push_back(register_operand(source));
                instruction.uses.push_back(source);
            }
            const auto chosen = new_register(64);
            instruction.defs.push_back(chosen);
            emit(std::move(instruction));
            pending_phi_copies_.push_back(
                {chosen, temporary_slot(size, 16, "$aggregate.phi", item.location),
                 aggregates_.at(item.id.value), size});
            return;
        }
        default: break;
        }
        unsupported(item.location, "record and array values that convert to other types");
    }

    // The address of a slot, computed once at the entry, where it holds
    // everywhere.
    Register entry_address(machine::StackSlotId slot) {
        if (const auto found = entry_addresses_.find(slot.value); found != entry_addresses_.end()) {
            return found->second;
        }
        const auto address = new_register(64);
        auto instruction = target(Opcode::StackAddress);
        instruction.operands.push_back(machine::StackSlotOperand{slot, 0, machine::i64});
        instruction.defs.push_back(address);
        entry_code_.push_back(std::move(instruction));
        entry_addresses_.emplace(slot.value, address);
        return address;
    }

    // Copies the values the block's aggregate PHIs chose, once every PHI
    // has read its source.
    void flush_phi_copies() {
        for (const auto& copy : pending_phi_copies_) {
            copy_bytes(Address::in_slot(copy.temporary), Address::at(copy.source), copy.size, 16);
        }
        for (const auto& copy : pending_phi_copies_) {
            copy_bytes(Address::in_slot(copy.destination), Address::in_slot(copy.temporary),
                       copy.size, 16);
        }
        pending_phi_copies_.clear();
    }

    // The registers of a value: its own, or the low and high halves of a
    // 128-bit integer.
    std::vector<Register> chunks(mir::ValueId id) {
        if (const auto found = wide_.find(id.value); found != wide_.end()) {
            return {found->second.first, found->second.second};
        }
        return {reg(id)};
    }

    // The register that holds ABI piece `piece` of a value with `parts`:
    // its bits shifted down to bit 0; the bits above them are unspecified.
    std::optional<Register> piece_of(const std::vector<Register>& parts, const ValuePiece& piece) {
        const auto chunk = piece.value_bit_offset / 64U;
        const auto inner = piece.value_bit_offset % 64U;
        if (chunk >= parts.size() || inner + piece.value_bits > 64U) return std::nullopt;
        const auto source = parts[chunk];
        if (inner == 0) return source;
        const auto width = operation_bits(source.mode.bits);
        return compute(Opcode::LsrImmediate, width, {source}, {inner});
    }

    // Defines `targets`, a value's registers, from the registers that hold
    // its ABI pieces.
    void compose(const std::vector<Register>& targets,
                 const std::vector<std::pair<Register, const ValuePiece*>>& parts) {
        for (std::size_t chunk = 0; chunk < targets.size(); ++chunk) {
            const auto to = targets[chunk];
            const auto width = operation_bits(to.mode.bits);
            std::optional<Register> value;
            for (const auto& [source, piece] : parts) {
                if (piece->value_bit_offset / 64U != chunk) continue;
                const auto inner = piece->value_bit_offset % 64U;
                auto part = source;
                // A narrower piece's carrier bits above it are unspecified.
                if (piece->value_bits < to.mode.bits && parts.size() > 1) {
                    part = compute(Opcode::AndImmediate, width, {part},
                                   {low_mask(piece->value_bits)});
                }
                if (inner != 0) part = compute(Opcode::LslImmediate, width, {part}, {inner});
                value = value ? compute(Opcode::Orr, width, {*value, part}) : part;
            }
            if (value) {
                move(to, *value);
            } else if (floating_register(to)) {
                floating_constant(to, 0);
            } else {
                constant(to, 0);
            }
        }
    }

    void create_slots() {
        auto& function = result_.function;
        for (const auto& slot : source_->slots) {
            machine::StackSlot target;
            target.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
            target.kind = machine::StackSlotKind::Local;
            target.size = storage_size(hir_, slot.type, target_);
            target.alignment = std::max(
                {static_cast<unsigned>(hir::layout_alignment(hir_, slot.type, target_).value_or(1)),
                 static_cast<unsigned>(hir::natural_alignment(hir_, slot.type, target_).value_or(1)),
                 slot.minimum_alignment, 1U});
            target.location = slot.location;
            target.name = slot.name;
            if (target.size == 0) {
                unsupported(slot.location, "stack objects without a fixed size");
                target.size = 1;
            }
            if (target.alignment > 16) {
                unsupported(slot.location, "stack objects aligned to more than 16 bytes");
                target.alignment = 16;
            }
            if (slot.physical_location && *slot.physical_location != "auto") {
                unsupported(slot.location, "register-bound local objects");
            }
            function.stack_slots.push_back(std::move(target));
        }
    }

    // A result in memory arrives as the addresses of its pieces, which the
    // entry captures; an ABI that returns the address takes it back.
    void capture_result_addresses() {
        if (layout_->results.empty() || !layout_->results.front().indirect) return;
        const auto& result = layout_->results.front();
        for (const auto& piece : result.pieces) {
            const auto physical = piece.location.kind == LocationKind::Register
                                      ? physical_register(piece.location.reg)
                                      : std::nullopt;
            if (!physical || *physical >= stack_pointer) {
                unsupported(source_->location, "result addresses that the ABI passes on the stack");
                return;
            }
            const auto address = new_register(64);
            Instruction capture;
            capture.kind = machine::InstructionKind::Copy;
            capture.location = source_->location;
            capture.defs = {address};
            capture.uses = {gpr(*physical, 64)};
            captures_.push_back(std::move(capture));
            result_addresses_.emplace_back(address, &piece);
        }
        if (!result.indirect_result_reg.empty()) {
            if (const auto physical = physical_register(result.indirect_result_reg)) {
                result_.result_registers.push_back(*physical);
            }
        }
    }

    machine::StackSlotId outgoing_slot(std::uint32_t size) {
        auto& function = result_.function;
        if (!result_.outgoing_arguments) {
            machine::StackSlot slot;
            slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
            slot.kind = machine::StackSlotKind::OutgoingArgument;
            slot.size = size;
            slot.alignment = 16;
            slot.location = function.location;
            slot.name = "$outgoing";
            result_.outgoing_arguments = slot.id;
            function.stack_slots.push_back(std::move(slot));
        }
        auto& slot = function.stack_slots[result_.outgoing_arguments->value];
        slot.size = std::max(slot.size, size);
        function.frame.outgoing_argument_size = slot.size;
        return *result_.outgoing_arguments;
    }

    machine::StackSlotId incoming_slot(std::uint32_t offset, std::uint32_t size,
                                       SourceLocation location) {
        auto& function = result_.function;
        machine::StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        slot.kind = machine::StackSlotKind::IncomingArgument;
        slot.size = size;
        // The frame size is a multiple of 16, so the offset's alignment holds.
        slot.alignment = std::min({std::bit_floor(size), 16U,
                                   offset == 0 ? 16U : (offset & (~offset + 1U))});
        slot.location = location;
        slot.name = "$incoming." + std::to_string(offset);
        result_.incoming_arguments.emplace_back(slot.id, offset);
        function.stack_slots.push_back(std::move(slot));
        return function.stack_slots.back().id;
    }

    void lower_variadic_state(const mir::ManagedValue& item) {
        if (item.variadic_state.value >= abi_->variadic_states.size()) {
            diagnostics_.error(item.location, "AArch64 variadic state has no ABI model state");
            return;
        }
        const auto resolved = variadic_state_value(
            abi_->variadic_states[item.variadic_state.value],
            layout_->call.named_cursors, layout_->call.variadic_stack_offset);
        if (resolved.base == VariadicStateBase::None) {
            constant(reg(item.id), static_cast<std::uint64_t>(resolved.offset));
            return;
        }
        machine::StackSlotId slot;
        auto offset = resolved.offset;
        if (resolved.base == VariadicStateBase::IncomingArguments) {
            if (offset < 0) {
                unsupported(item.location, "variadic home areas below the incoming arguments");
                return;
            }
            slot = incoming_slot(static_cast<std::uint32_t>(offset), 8, item.location);
            offset = 0;
        } else {
            if (!variadic_save_) {
                variadic_save_ = temporary_slot(
                    static_cast<std::uint32_t>(variadic_save_area_size(*abi_)),
                    abi_->variadic_save_alignment, "$variadic.save", item.location);
            }
            slot = *variadic_save_;
        }
        auto instruction = target(Opcode::StackAddress);
        instruction.defs = {reg(item.id)};
        instruction.operands = {machine::StackSlotOperand{slot, static_cast<std::int32_t>(offset), machine::i64}};
        emit(std::move(instruction));
    }

    void save_variadic_registers(const hir::Function& entity) {
        if (!variadic_save_) return;
        std::vector<Instruction> saves;
        for (const auto& name : abi_->variadic_save_banks) {
            const auto bank = std::find_if(abi_->banks.begin(), abi_->banks.end(),
                [&](const AbiRegisterBank& candidate) { return candidate.canonical_name == name; });
            if (bank == abi_->banks.end()) continue;
            const auto bytes = bank->register_bits / 8U;
            const auto base = variadic_save_bank_offset(*abi_, name);
            for (std::size_t index = 0; index < bank->arguments.size(); ++index) {
                const auto physical = physical_register(bank->arguments[index]);
                if (!physical || (bytes != 8 && bytes != 16)) {
                    unsupported(entity.location, "this variadic register-save bank");
                    return;
                }
                if (*physical >= first_vector && !subtarget_.has_feature("fp")) {
                    unsupported(entity.location, "variadic SIMD register saves without the fp feature");
                    return;
                }
                auto instruction = target(bytes == 16 ? Opcode::VariadicSave128 : Opcode::Store64);
                instruction.location = entity.location;
                const auto data = gpr(*physical, bank->register_bits);
                instruction.uses = {data};
                instruction.operands = {register_operand(data), machine::StackSlotOperand{
                    *variadic_save_, static_cast<std::int32_t>(base + index * bytes), data.mode}};
                instruction.may_store = true;
                instruction.has_side_effects = true;
                saves.push_back(std::move(instruction));
            }
        }
        block_->instructions.insert(block_->instructions.begin(),
                                    std::make_move_iterator(saves.begin()),
                                    std::make_move_iterator(saves.end()));
    }

    // Comparisons whose only use is a select or branch of their own block
    // are emitted with it; find_folds adds those that a zero extension, or
    // the negation of one, sets as cset or csetm.
    void find_fused_comparisons() {
        fused_.clear();
        const auto fusable = [&](mir::ValueId condition, std::uint32_t block) {
            const auto& compare = value(condition);
            return compare.kind == mir::ValueKind::Binary &&
                   comparison_condition(compare.binary) && uses_[condition.value] == 1 &&
                   block_of(condition) == block && compare.operands.size() == 2 &&
                   compared_type(value(compare.operands[0]).type);
        };
        for (const auto& block : source_->blocks) {
            for (const auto id : block.values) {
                const auto& item = value(id);
                if (options_.compare_select_fusion && item.kind == mir::ValueKind::Select &&
                    !item.operands.empty() && fusable(item.operands[0], block.id.value)) {
                    fused_.insert(item.operands[0].value);
                }
            }
            if (options_.compare_branch_fusion &&
                block.terminator.kind == mir::TerminatorKind::ConditionalBranch &&
                block.terminator.value && fusable(*block.terminator.value, block.id.value)) {
                fused_.insert(block.terminator.value->value);
            }
        }
    }

    // The comparisons of an or (`any`) or an and in their order.
    struct Chain {
        bool any{};
        std::vector<mir::ValueId> comparisons;
    };

    // A branch or select on an and or an or of comparisons, possibly
    // nested, each of which only it reads in its block, compares the first
    // and then each other one conditionally (ccmp, ccmn, fccmp, fccmpe):
    // where the chain is still undecided, and otherwise with flags that keep
    // its outcome. A comparison after the first claims no operand.
    void find_compare_chains() {
        chains_.clear();
        chained_.clear();
        const auto chain_of = [&](mir::ValueId condition, std::uint32_t block) -> std::optional<Chain> {
            const auto& top = value(condition);
            if (top.kind != mir::ValueKind::Binary ||
                (top.binary != mir::BinaryOperation::BitOr && top.binary != mir::BinaryOperation::BitAnd) ||
                bits_of(condition) > 8 || uses_[condition.value] != 1 || block_of(condition) != block ||
                fused_.contains(condition.value) || folded_.contains(condition.value)) {
                return std::nullopt;
            }
            Chain chain{top.binary == mir::BinaryOperation::BitOr, {}};
            std::vector<mir::ValueId> inner;
            const auto alone = [&](mir::ValueId id) {
                return uses_[id.value] == 1 && block_of(id) == block && !fused_.contains(id.value) &&
                       !folded_.contains(id.value);
            };
            std::vector<mir::ValueId> pending{condition};
            while (!pending.empty()) {
                const auto id = pending.back();
                pending.pop_back();
                const auto& item = value(id);
                if (item.kind == mir::ValueKind::Binary && item.binary == top.binary) {
                    if (id != condition && !alone(id)) return std::nullopt;
                    inner.push_back(id);
                    // Left operands come first.
                    pending.push_back(item.operands[1]);
                    pending.push_back(item.operands[0]);
                    continue;
                }
                if (item.kind != mir::ValueKind::Binary || !comparison_condition(item.binary) ||
                    item.operands.size() != 2 || !compared_type(value(item.operands[0]).type) ||
                    !alone(id) || !held(item.operands[0]) || !held(item.operands[1]) ||
                    mir::may_trap_floating(item, *source_, hir_, options_.floating_environment) ||
                    (!chain.comparisons.empty() &&
                     (folded_.contains(item.operands[0].value) || folded_.contains(item.operands[1].value))) ||
                    chain.comparisons.size() == 4) {
                    return std::nullopt;
                }
                chain.comparisons.push_back(id);
            }
            if (chain.comparisons.size() < 2) return std::nullopt;
            for (const auto id : inner) chained_.insert(id.value);
            for (const auto id : chain.comparisons) chained_.insert(id.value);
            return chain;
        };
        for (const auto& block : source_->blocks) {
            if (options_.compare_select_fusion) {
                for (const auto id : block.values) {
                    const auto& item = value(id);
                    if (item.kind != mir::ValueKind::Select || item.operands.empty()) continue;
                    if (auto chain = chain_of(item.operands[0], block.id.value)) {
                        chains_.emplace(item.operands[0].value, std::move(*chain));
                    }
                }
            }
            if (options_.compare_branch_fusion &&
                block.terminator.kind == mir::TerminatorKind::ConditionalBranch && block.terminator.value) {
                if (auto chain = chain_of(*block.terminator.value, block.id.value)) {
                    chains_.emplace(block.terminator.value->value, std::move(*chain));
                }
            }
        }
    }

    std::optional<std::uint32_t> block_of(mir::ValueId id) {
        if (value_blocks_.empty()) {
            value_blocks_.assign(source_->values.size(), std::numeric_limits<std::uint32_t>::max());
            for (const auto& block : source_->blocks) {
                for (const auto item : block.values) value_blocks_[item.value] = block.id.value;
            }
        }
        const auto block = value_blocks_[id.value];
        if (block == std::numeric_limits<std::uint32_t>::max()) return std::nullopt;
        return block;
    }

    // --- Folded operands ---

    // Single-use operations that their user's instruction computes too
    // (-fmachine-combine): a multiply that madd or msub adds, a shift by a
    // constant of a shifted register, a not that bic, orn, or eon applies,
    // an and or a sum that tst or cmn compares with zero, a negation that
    // cmn compares with, a shift that ubfx or sbfx extracts a field with,
    // an increment that csinc selects, and the zero extension of a
    // comparison whose negation csetm sets. Users claim operands from the
    // end of a block, so an operation that a user absorbs absorbs nothing.
    void find_folds() {
        folded_.clear();
        extended_loads_.clear();
        load_extensions_.clear();
        calls_.assign(source_->values.size(), 0);
        if (!options_.machine_combine) return;
        for (const auto& block : source_->blocks) {
            // The calls before each value; a fused comparison counts those
            // before its select or branch.
            std::uint32_t calls = 0;
            for (const auto id : block.values) {
                const auto& item = value(id);
                calls_[id.value] = calls;
                if (item.kind == mir::ValueKind::Select && fused_.contains(item.operands[0].value)) {
                    calls_[item.operands[0].value] = calls;
                }
                if (item.kind == mir::ValueKind::Call) ++calls;
            }
            if (block.terminator.value && fused_.contains(block.terminator.value->value)) {
                calls_[block.terminator.value->value] = calls;
            }
            for (auto at = block.values.rbegin(); at != block.values.rend(); ++at) {
                if (folded_.contains(at->value)) continue;
                const auto& item = value(*at);
                if (const auto operand = folded_operand(item)) folded_.insert(operand->value);
                // A comparison that cset sets as its zero extension, or that
                // csetm sets as the negation of that.
                auto extension = *at;
                if (unary_is(*at, mir::UnaryOperation::Negate)) extension = item.operands[0];
                const auto& cast = value(extension);
                if (cast.kind != mir::ValueKind::Cast || cast.cast != mir::CastOperation::ZeroExtend ||
                    !registers_[at->value] || (extension != *at && !foldable(extension, item)) ||
                    !compared(cast.operands[0], item)) {
                    continue;
                }
                if (extension != *at) folded_.insert(extension.value);
                fused_.insert(cast.operands[0].value);
            }
        }
        // A narrow load that only an extension reads loads the extended
        // value into the extension's register where the load is.
        for (const auto& item : source_->values) {
            if (item.kind != mir::ValueKind::Cast ||
                (item.cast != mir::CastOperation::ZeroExtend &&
                 item.cast != mir::CastOperation::SignExtend) ||
                fused_.contains(item.id.value) || folded_.contains(item.id.value) ||
                !registers_[item.id.value] || floating_register(*registers_[item.id.value])) {
                continue;
            }
            const auto operand = item.operands[0];
            const auto& loaded = value(operand);
            const auto bits = bits_of(operand);
            if ((loaded.kind != mir::ValueKind::Load && loaded.kind != mir::ValueKind::PointerLoad &&
                 loaded.kind != mir::ValueKind::IndexedLoad && loaded.kind != mir::ValueKind::GlobalLoad) ||
                uses_[operand.value] != 1 || !registers_[operand.value] ||
                !is_general_scalar(hir_, loaded.type) || (bits != 8 && bits != 16 && bits != 32) ||
                bits_of(item.id) <= bits || fused_.contains(operand.value) ||
                folded_.contains(operand.value)) {
                continue;
            }
            extended_loads_.emplace(operand.value, item.id);
            load_extensions_.insert(item.id.value);
        }
    }

    // Whether the instruction of `user` may compute `id` too: an integer
    // operation of its block that only it reads, with no call between them,
    // across which the operation's operands would stay live in its place.
    bool foldable(mir::ValueId id, const mir::ManagedValue& user) {
        const auto& item = value(id);
        return options_.machine_combine &&
               (item.kind == mir::ValueKind::Binary || item.kind == mir::ValueKind::Unary ||
                item.kind == mir::ValueKind::Cast) &&
               uses_[id.value] == 1 && registers_[id.value] && block_of(id) == block_of(user.id) &&
               calls_[id.value] == calls_[user.id.value] &&
               std::all_of(item.operands.begin(), item.operands.end(),
                           [&](mir::ValueId operand) { return held(operand); });
    }

    // Whether a comparison of values of `type` is one instruction.
    bool compared_type(hir::TypeId type) const {
        return is_general_scalar(hir_, type) || floating_scalar(type);
    }

    // Whether `id` is a comparison of scalars that `user` may emit.
    bool compared(mir::ValueId id, const mir::ManagedValue& user) {
        const auto& compare = value(id);
        return compare.kind == mir::ValueKind::Binary && comparison_condition(compare.binary) &&
               compared_type(value(compare.operands[0]).type) && foldable(id, user);
    }

    // Whether an operation reads floating values.
    bool floating_operands(const mir::ManagedValue& item) const {
        return std::any_of(item.operands.begin(), item.operands.end(), [&](mir::ValueId operand) {
            return is_floating(hir_, value(operand).type);
        });
    }

    bool binary_is(mir::ValueId id, mir::BinaryOperation operation) const {
        return value(id).kind == mir::ValueKind::Binary && value(id).binary == operation;
    }

    bool unary_is(mir::ValueId id, mir::UnaryOperation operation) const {
        return value(id).kind == mir::ValueKind::Unary && value(id).unary == operation;
    }

    // The operands of a binary operation; a commutative one takes a constant
    // second.
    std::pair<mir::ValueId, mir::ValueId> ordered_operands(const mir::ManagedValue& item) const {
        using mir::BinaryOperation;
        auto left = item.operands[0];
        auto right = item.operands[1];
        const bool commutative =
            item.binary == BinaryOperation::Add || item.binary == BinaryOperation::Multiply ||
            item.binary == BinaryOperation::BitAnd || item.binary == BinaryOperation::BitOr ||
            item.binary == BinaryOperation::BitXor;
        if (commutative && constant_of(left) && !constant_of(right)) std::swap(left, right);
        return {left, right};
    }

    // A shift by a constant below the operation width: its kind, in the
    // order of a shifted register's encoding, and its amount.
    enum class ShiftKind : std::uint8_t { Lsl, Lsr, Asr };
    struct Shift {
        ShiftKind kind{};
        unsigned amount{};
    };

    std::optional<Shift> constant_shift(mir::ValueId id) const {
        using mir::BinaryOperation;
        const auto& item = value(id);
        if (item.kind != mir::ValueKind::Binary) return std::nullopt;
        const auto count = constant_of(item.operands[1]);
        if (!count || *count >= operation_bits(bits_of(id))) return std::nullopt;
        const auto amount = static_cast<unsigned>(*count);
        switch (item.binary) {
        case BinaryOperation::ShiftLeft: return Shift{ShiftKind::Lsl, amount};
        case BinaryOperation::ShiftRightLogical: return Shift{ShiftKind::Lsr, amount};
        case BinaryOperation::ShiftRightArithmetic: return Shift{ShiftKind::Asr, amount};
        default: return std::nullopt;
        }
    }

    // The value that `id`, an increment by one, adds to.
    std::optional<mir::ValueId> increment_source(mir::ValueId id) const {
        if (!binary_is(id, mir::BinaryOperation::Add)) return std::nullopt;
        const auto [source, one] = ordered_operands(value(id));
        const auto known = constant_of(one);
        if (!known || constant_of(source) || (*known & low_mask(bits_of(id))) != 1) {
            return std::nullopt;
        }
        return source;
    }

    // A field that ubfx, or sbfx with `sign`, extracts: the register, lsb,
    // and width.
    struct Field {
        mir::ValueId source;
        unsigned lsb{};
        unsigned width{};
        bool sign{};
    };

    // The field that `user`, an and with `mask`, keeps of `shift`, a right
    // shift by a constant, when the mask is contiguous from bit 0 and keeps
    // no bit that an arithmetic shift copies from the sign.
    std::optional<Field> masked_field(mir::ValueId shift, std::uint64_t mask,
                                      const mir::ManagedValue& user) {
        const auto bits = bits_of(user.id);
        const auto found = constant_shift(shift);
        mask &= low_mask(bits);
        if (!found || found->kind == ShiftKind::Lsl || found->amount >= bits || mask == 0 ||
            (mask & (mask + 1U)) != 0 || !foldable(shift, user)) {
            return std::nullopt;
        }
        auto width = static_cast<unsigned>(std::countr_one(mask));
        if (found->kind == ShiftKind::Lsr) {
            width = std::min(width, bits - found->amount);
        } else if (found->amount + width > bits) {
            return std::nullopt;
        }
        return Field{value(shift).operands[0], found->amount, width};
    }

    // The field that `item`, a right shift by a constant, extracts of the
    // operand of a left shift by a constant no greater, or of an extension
    // of fewer bits than the amount: its zero extension, or for an
    // arithmetic shift its sign extension.
    std::optional<Field> shifted_field(const mir::ManagedValue& item) {
        const auto bits = bits_of(item.id);
        const auto right = constant_of(item.operands[1]);
        const auto inner = item.operands[0];
        const bool arithmetic = item.binary == mir::BinaryOperation::ShiftRightArithmetic;
        if (!right || *right >= bits || !foldable(inner, item)) return std::nullopt;
        const auto amount = static_cast<unsigned>(*right);
        const auto& source = value(inner);
        if (source.kind == mir::ValueKind::Cast) {
            const auto from = bits_of(source.operands[0]);
            const bool sign = source.cast == mir::CastOperation::SignExtend;
            if ((!sign && source.cast != mir::CastOperation::ZeroExtend) || (sign && !arithmetic) ||
                amount >= from) {
                return std::nullopt;
            }
            return Field{source.operands[0], amount, from - amount, sign};
        }
        const auto left = constant_shift(inner);
        if (!left || left->kind != ShiftKind::Lsl || left->amount > amount) return std::nullopt;
        return Field{source.operands[0], amount - left->amount, bits - amount, arithmetic};
    }

    // The and, extension, or sum that tst or cmn compares with zero, or the
    // negation that cmn compares with, in an equality comparison: they set
    // the zero flag as the comparison would, but not the carry and overflow
    // flags. Of a narrow value, tst compares only an and with a constant.
    std::optional<mir::ValueId> compared_operand(const mir::ManagedValue& compare) {
        using mir::BinaryOperation;
        if (compare.binary != BinaryOperation::Equal && compare.binary != BinaryOperation::NotEqual) {
            return std::nullopt;
        }
        auto left = compare.operands[0];
        auto right = compare.operands[1];
        if (constant_of(left) && !constant_of(right)) std::swap(left, right);
        const auto bits = bits_of(left);
        if (const auto known = constant_of(right)) {
            const auto& inner = value(left);
            if ((*known & low_mask(bits)) != 0 || !foldable(left, compare)) return std::nullopt;
            if (inner.kind == mir::ValueKind::Cast) {
                if (inner.cast == mir::CastOperation::ZeroExtend ||
                    inner.cast == mir::CastOperation::SignExtend) {
                    return left;
                }
                return std::nullopt;
            }
            const bool sum = binary_is(left, BinaryOperation::Add);
            if (!sum && !binary_is(left, BinaryOperation::BitAnd)) return std::nullopt;
            const auto mask = constant_of(ordered_operands(inner).second);
            if (sum ? bits >= 32 && !mask
                    : bits >= 32 || (mask && logical_immediate(*mask & low_mask(bits), 32))) {
                return left;
            }
            return std::nullopt;
        }
        if (bits < 32) return std::nullopt;
        for (const auto side : {right, left}) {
            if (unary_is(side, mir::UnaryOperation::Negate) && foldable(side, compare)) return side;
        }
        return std::nullopt;
    }

    // The operand that the instruction of `item` computes too, if any.
    std::optional<mir::ValueId> folded_operand(const mir::ManagedValue& item) {
        using mir::BinaryOperation;
        if (!registers_[item.id.value]) return std::nullopt;
        if (floating_operands(item)) {
            // A product that a fused multiply-add adds or subtracts, where
            // contraction is permitted.
            if (item.kind != mir::ValueKind::Binary || !floating_contraction(options_) ||
                (item.binary != BinaryOperation::Add && item.binary != BinaryOperation::Subtract)) {
                return std::nullopt;
            }
            for (const auto side : {item.operands[1], item.operands[0]}) {
                if (binary_is(side, BinaryOperation::Multiply) && foldable(side, item)) return side;
            }
            return std::nullopt;
        }
        if (item.kind == mir::ValueKind::Select) {
            for (const auto arm : {item.operands[2], item.operands[1]}) {
                if ((increment_source(arm) || unary_is(arm, mir::UnaryOperation::Negate) ||
                     unary_is(arm, mir::UnaryOperation::BitNot)) &&
                    foldable(arm, item)) {
                    return arm;
                }
            }
            return std::nullopt;
        }
        if (item.kind != mir::ValueKind::Binary) return std::nullopt;
        if (comparison_condition(item.binary)) return compared_operand(item);
        const auto [left, right] = ordered_operands(item);
        const auto known = constant_of(right);
        const auto width = operation_bits(bits_of(item.id));
        switch (item.binary) {
        case BinaryOperation::Add:
        case BinaryOperation::Subtract:
            // An immediate addend keeps the shift or multiply on its own.
            if (known && (arithmetic_immediate(*known & low_mask(width)) ||
                          arithmetic_immediate((~*known + 1U) & low_mask(width)))) {
                return std::nullopt;
            }
            for (const auto side : {right, left}) {
                if (side == left && item.binary == BinaryOperation::Subtract) break;
                if ((binary_is(side, BinaryOperation::Multiply) || constant_shift(side)) &&
                    foldable(side, item)) {
                    return side;
                }
            }
            return std::nullopt;
        case BinaryOperation::BitAnd:
        case BinaryOperation::BitOr:
        case BinaryOperation::BitXor:
            if (item.binary == BinaryOperation::BitAnd && known && masked_field(left, *known, item)) {
                return left;
            }
            if (known && logical_immediate(*known & low_mask(width), width)) return std::nullopt;
            for (const auto side : {right, left}) {
                if ((unary_is(side, mir::UnaryOperation::BitNot) || constant_shift(side)) &&
                    foldable(side, item)) {
                    return side;
                }
            }
            return std::nullopt;
        case BinaryOperation::ShiftRightLogical:
        case BinaryOperation::ShiftRightArithmetic:
            if (shifted_field(item)) return left;
            return std::nullopt;
        default: return std::nullopt;
        }
    }

    // --- Blocks ---

    void lower_block(const mir::ManagedBlock& block) {
        auto& function = result_.function;
        machine::Block target;
        target.id = {block.id.value};
        target.location = block.location;
        target.label = "mir.bb." + std::to_string(block.id.value);
        target.reachable = true;
        for (const auto predecessor : block.predecessors) {
            target.predecessors.push_back({predecessor.value});
        }
        for (const auto successor : block.terminator.successors) {
            target.successors.push_back({successor.value});
        }
        function.blocks.push_back(std::move(target));
        function.layout.push_back({block.id.value});
        block_ = &function.blocks.back();
        tail_call_ = false;
        for (const auto id : block.values) {
            const auto& item = value(id);
            location_ = item.location;
            site_ = item.inline_site;
            if (tail_call_) {
                // A tail transfer leaves the frame; what follows it in MIR
                // ends the lifetimes of its slots.
                if (item.kind == mir::ValueKind::LifetimeEnd) continue;
            }
            if (fused_.contains(id.value) || folded_.contains(id.value) ||
                load_extensions_.contains(id.value) || chained_.contains(id.value)) {
                continue;
            }
            if (item.kind != mir::ValueKind::Phi && !pending_phi_copies_.empty()) {
                flush_phi_copies();
            }
            const auto first = block_->instructions.size();
            lower_value(item);
            // A floating operation that may raise a trapped exception stays
            // where the source runs it, even when its result is unused.
            if (mir::may_trap_floating(item, *source_, hir_, options_.floating_environment)) {
                for (auto at = first; at < block_->instructions.size(); ++at) {
                    auto& instruction = block_->instructions[at];
                    if (instruction.kind == machine::InstructionKind::Target) {
                        instruction.has_side_effects = true;
                    }
                }
            }
        }
        location_ = block.terminator.location;
        site_ = block.terminator.inline_site;
        if (!pending_phi_copies_.empty()) flush_phi_copies();
        lower_terminator(block.terminator);
    }

    // --- Values ---

    void lower_value(const mir::ManagedValue& item) {
        using mir::ValueKind;
        if (item.parameter_unused) return;
        // A value of a type the backend cannot hold was reported where it
        // is defined.
        for (const auto operand : item.operands) {
            if (!held(operand)) return;
        }
        if (has_result(item) && !held(item.id)) return;
        if (item.kind != ValueKind::Call && item.kind != ValueKind::Parameter &&
            (aggregates_.contains(item.id.value) ||
             std::any_of(item.operands.begin(), item.operands.end(),
                         [&](mir::ValueId operand) { return aggregates_.contains(operand.value); }) ||
             std::any_of(item.incoming.begin(), item.incoming.end(),
                         [&](const mir::PhiIncoming& incoming) {
                             return aggregates_.contains(incoming.value.value);
                         }))) {
            lower_aggregate(item);
            return;
        }
        if (item.kind != ValueKind::Call && item.kind != ValueKind::Parameter &&
            (wide_.contains(item.id.value) ||
             std::any_of(item.operands.begin(), item.operands.end(),
                         [&](mir::ValueId operand) { return wide_.contains(operand.value); }) ||
             std::any_of(item.incoming.begin(), item.incoming.end(),
                         [&](const mir::PhiIncoming& incoming) {
                             return wide_.contains(incoming.value.value);
                         }))) {
            lower_wide(item);
            return;
        }
        switch (item.kind) {
        case ValueKind::Parameter: lower_parameter(item); return;
        case ValueKind::ConstantInteger: constant(reg(item.id), item.integer); return;
        case ValueKind::ConstantFloating: floating_constant(reg(item.id), item.integer); return;
        case ValueKind::LabelAddress: lower_label_address(item); return;
        case ValueKind::FunctionAddress:
            symbol_address(reg(item.id),
                           {hir_.function(*item.callee).link_symbol, 0, true, std::nullopt,
                            item.callee},
                           hir_.function(*item.callee).fixed_address);
            return;
        case ValueKind::GlobalAddress: {
            const auto& object = hir_.object(*item.object);
            if (object.is_thread_local) {
                unsupported(item.location, "thread-local objects");
                return;
            }
            symbol_address(reg(item.id), {object.link_symbol, 0, false, item.object},
                           object.fixed_address);
            return;
        }
        case ValueKind::SlotAddress: {
            auto instruction = target(Opcode::StackAddress);
            instruction.operands.push_back(
                machine::StackSlotOperand{{item.slot->value}, 0, machine::i64});
            instruction.defs.push_back(reg(item.id));
            emit(std::move(instruction));
            return;
        }
        case ValueKind::IndexedAddress: lower_indexed_address(item); return;
        case ValueKind::Unary: lower_unary(item); return;
        case ValueKind::Binary: lower_binary(item); return;
        case ValueKind::Cast: lower_cast(item); return;
        case ValueKind::Select: lower_select(item); return;
        case ValueKind::Phi: {
            auto instruction = target(Opcode::Phi);
            for (const auto& incoming : item.incoming) {
                const auto source = reg(incoming.value);
                instruction.operands.push_back(block_operand(incoming.predecessor.value));
                instruction.operands.push_back(register_operand(source));
                instruction.uses.push_back(source);
            }
            instruction.defs.push_back(reg(item.id));
            emit(std::move(instruction));
            return;
        }
        case ValueKind::LifetimeStart:
        case ValueKind::LifetimeEnd:
        case ValueKind::VoidValue: return;
        case ValueKind::Load: {
            const auto bytes = (bits_of(item.id) + 7U) / 8U;
            load(item, reg(item.id), Address::in_slot({item.slot->value}), bytes);
            return;
        }
        case ValueKind::Store: {
            const auto data = item.operands.front();
            store(zero_or_register(data), Address::in_slot({item.slot->value}),
                  (bits_of(data) + 7U) / 8U, access_alignment(item, value(data).type));
            return;
        }
        case ValueKind::PointerLoad: {
            const auto bytes = (bits_of(item.id) + 7U) / 8U;
            load(item, reg(item.id), address_of(item.operands.front(), bytes), bytes);
            return;
        }
        case ValueKind::PointerStore: {
            const auto data = item.operands[1];
            const auto bytes = (bits_of(data) + 7U) / 8U;
            store(zero_or_register(data), address_of(item.operands[0], bytes), bytes,
                  access_alignment(item, value(data).type));
            return;
        }
        case ValueKind::IndexedLoad: {
            const auto bytes = (bits_of(item.id) + 7U) / 8U;
            load(item, reg(item.id),
                 indexed_address(item.operands[0], item.operands[1],
                                 storage_size(hir_, item.type, target_), bytes),
                 bytes);
            return;
        }
        case ValueKind::GlobalLoad:
        case ValueKind::GlobalStore: {
            const auto& object = hir_.object(*item.object);
            if (object.is_thread_local) {
                unsupported(item.location, "thread-local objects");
                return;
            }
            const bool loads = item.kind == ValueKind::GlobalLoad;
            const auto data = loads ? item.id : item.operands.front();
            const auto bytes = (bits_of(data) + 7U) / 8U;
            const auto address = object_address(*item.object, 0, bytes);
            if (loads) {
                load(item, reg(item.id), address, bytes);
            } else {
                store(zero_or_register(data), address, bytes, access_alignment(item, value(data).type));
            }
            return;
        }
        case ValueKind::Call: lower_call(item); return;
        case ValueKind::Intrinsic: lower_intrinsic(item); return;
        case ValueKind::VariadicState: lower_variadic_state(item); return;
        case ValueKind::Splat:
        case ValueKind::ExtractElement:
        case ValueKind::InsertElement: unsupported(item.location, "vector values"); return;
        case ValueKind::DynamicStackSave:
        case ValueKind::DynamicAlloca:
        case ValueKind::DynamicStackRestore:
            unsupported(item.location, "variable-length arrays");
            return;
        case ValueKind::Atomic: lower_atomic(item); return;
        case ValueKind::PatchValue: unsupported(item.location, "$::patch values"); return;
        case ValueKind::MachineInstruction:
            unsupported(item.location, "machine instruction built-ins");
            return;
        }
    }

    // Fences and ordered accesses become barriers and acquire or release
    // forms; read-modify-write operations stay one pseudo until
    // expand_atomics builds their exclusive loops.
    void lower_atomic(const mir::ManagedValue& item) {
        using mir::AtomicOperation;
        const auto order = item.memory_order;
        if (item.atomic == AtomicOperation::ThreadFence || item.atomic == AtomicOperation::SignalFence) {
            auto instruction = target(Opcode::AtomicFence);
            instruction.operands = {immediate_operand(item.atomic == AtomicOperation::SignalFence
                ? 0U : order == MemoryOrder::Relaxed ? 0U : order == MemoryOrder::Acquire ? 1U : 2U)};
            instruction.has_side_effects = true;
            emit(std::move(instruction));
            return;
        }
        const auto& pointer = hir_.type(value(item.operands.front()).type);
        const auto type = *pointer.pointee;
        const auto bits = std::max(8U, type_bits(hir_, type));
        if (!is_general_scalar(hir_, type) || (bits != 8 && bits != 16 && bits != 32 && bits != 64)) {
            unsupported(item.location, "atomics other than 8-, 16-, 32-, or 64-bit integer and pointer operations");
            return;
        }
        const auto address = reg(item.operands.front());
        if (item.atomic == AtomicOperation::Load) {
            if (order == MemoryOrder::Relaxed) {
                load_bytes(reg(item.id), Address::at(address), bits / 8U, false, item.is_volatile_access);
            } else {
                define(Opcode::LoadAcquire, reg(item.id), {address}).may_load = true;
            }
            block_->instructions.back().has_side_effects = true;
            return;
        }
        if (item.atomic == AtomicOperation::Store) {
            if (order == MemoryOrder::Relaxed) {
                store(reg(item.operands[1]), Address::at(address), bits / 8U);
            } else {
                auto instruction = target(Opcode::StoreRelease);
                instruction.uses = {reg(item.operands[1]), address};
                instruction.operands = {register_operand(instruction.uses[0]), register_operand(address),
                                        immediate_operand(bits)};
                instruction.may_store = true;
                instruction.has_side_effects = true;
                emit(std::move(instruction));
            }
            return;
        }
        auto instruction = target(Opcode::AtomicRmw);
        instruction.defs = {reg(item.id)};
        for (const auto operand : item.operands) instruction.uses.push_back(reg(operand));
        instruction.operands = {immediate_operand(static_cast<unsigned>(item.atomic)),
            immediate_operand(bits), immediate_operand(static_cast<unsigned>(order)),
            immediate_operand(static_cast<unsigned>(item.failure_order)),
            immediate_operand(static_cast<unsigned>(item.binary))};
        instruction.may_load = instruction.may_store = instruction.has_side_effects = true;
        emit(std::move(instruction));
    }

    // The forms that join and split 128-bit integers, whose other
    // operations MIR has expanded into operations on the halves.
    void lower_wide(const mir::ManagedValue& item) {
        using mir::ValueKind;
        const auto halves = [&](mir::ValueId id) { return wide_.at(id.value); };
        switch (item.kind) {
        case ValueKind::ConstantInteger: {
            const auto [low, high] = halves(item.id);
            constant(low, item.integer);
            constant(high, item.integer_high);
            return;
        }
        case ValueKind::Cast: {
            const auto source = item.operands.front();
            const bool from_wide = wide_.contains(source.value);
            const bool to_wide = wide_.contains(item.id.value);
            if (from_wide && to_wide) {
                const auto [low, high] = halves(source);
                const auto [to_low, to_high] = halves(item.id);
                copy(to_low, low);
                copy(to_high, high);
                return;
            }
            if (from_wide) {
                if (item.cast != mir::CastOperation::Truncate &&
                    item.cast != mir::CastOperation::Reinterpret) {
                    break;
                }
                copy(reg(item.id), halves(source).first);
                return;
            }
            if (item.cast != mir::CastOperation::ZeroExtend &&
                item.cast != mir::CastOperation::SignExtend) {
                break;
            }
            const bool is_signed = item.cast == mir::CastOperation::SignExtend;
            const auto [low, high] = halves(item.id);
            const auto extended = extend(reg(source), bits_of(source), is_signed, 64);
            copy(low, extended);
            if (is_signed) {
                define(Opcode::AsrImmediate, high, {low}, {63});
            } else {
                constant(high, 0);
            }
            return;
        }
        case ValueKind::Binary: {
            const auto [left_low, left_high] = halves(item.operands[0]);
            const auto [low, high] = halves(item.id);
            if (item.binary == mir::BinaryOperation::BitAnd ||
                item.binary == mir::BinaryOperation::BitOr ||
                item.binary == mir::BinaryOperation::BitXor) {
                const auto opcode = item.binary == mir::BinaryOperation::BitAnd ? Opcode::And
                                    : item.binary == mir::BinaryOperation::BitOr ? Opcode::Orr
                                                                                 : Opcode::Eor;
                const auto [right_low, right_high] = halves(item.operands[1]);
                define(opcode, low, {left_low, right_low});
                define(opcode, high, {left_high, right_high});
                return;
            }
            const auto count = constant_of(item.operands[1]);
            const bool left_shift = item.binary == mir::BinaryOperation::ShiftLeft;
            const bool arithmetic = item.binary == mir::BinaryOperation::ShiftRightArithmetic;
            if (!count || (!left_shift && !arithmetic &&
                           item.binary != mir::BinaryOperation::ShiftRightLogical)) {
                break;
            }
            const auto amount = static_cast<unsigned>(*count % 128U);
            // The half the bits move from and into, and the other half.
            const auto from = left_shift ? left_low : left_high;
            const auto other = left_shift ? left_high : left_low;
            const auto near = left_shift ? high : low;
            const auto far = left_shift ? low : high;
            const auto shift = left_shift   ? Opcode::LslImmediate
                               : arithmetic ? Opcode::AsrImmediate
                                            : Opcode::LsrImmediate;
            if (amount == 0) {
                copy(low, left_low);
                copy(high, left_high);
            } else if (amount >= 64) {
                if (amount == 64) {
                    copy(near, from);
                } else {
                    define(shift, near, {from}, {amount - 64U});
                }
                if (arithmetic) {
                    define(Opcode::AsrImmediate, far, {from}, {63});
                } else {
                    constant(far, 0);
                }
            } else {
                const auto moved = compute(left_shift ? Opcode::LsrImmediate : Opcode::LslImmediate,
                                           64, {from}, {64U - amount});
                const auto kept = compute(left_shift ? Opcode::LslImmediate : Opcode::LsrImmediate,
                                          64, {other}, {amount});
                define(Opcode::Orr, near, {kept, moved});
                define(shift, far, {from}, {amount});
            }
            return;
        }
        case ValueKind::Phi:
            for (const bool high_half : {false, true}) {
                auto instruction = target(Opcode::Phi);
                for (const auto& incoming : item.incoming) {
                    const auto pair = halves(incoming.value);
                    const auto source = high_half ? pair.second : pair.first;
                    instruction.operands.push_back(block_operand(incoming.predecessor.value));
                    instruction.operands.push_back(register_operand(source));
                    instruction.uses.push_back(source);
                }
                const auto pair = halves(item.id);
                instruction.defs.push_back(high_half ? pair.second : pair.first);
                emit(std::move(instruction));
            }
            return;
        case ValueKind::Select: {
            const auto condition = set_flags(item.operands[0]);
            const auto truth = halves(item.operands[1]);
            const auto falsity = halves(item.operands[2]);
            const auto [low, high] = halves(item.id);
            for (const auto& [to, pick] : {std::pair{low, std::pair{truth.first, falsity.first}},
                                           std::pair{high, std::pair{truth.second, falsity.second}}}) {
                define(Opcode::Csel, to, {pick.first, pick.second},
                       {static_cast<std::uint64_t>(condition)})
                    .uses.push_back(flags_register());
            }
            return;
        }
        default: break;
        }
        diagnostics_.error(item.location,
                           "AArch64 selection met an unexpanded 128-bit integer operation");
    }

    void lower_parameter(const mir::ManagedValue& item) {
        const auto& arguments = layout_->call.arguments;
        if (item.parameter_index >= arguments.size()) {
            diagnostics_.error(item.location, "AArch64 parameter has no ABI placement");
            return;
        }
        const auto& assignment = arguments[item.parameter_index];
        if (item.slot) {
            lower_aggregate_parameter(item, assignment, {item.slot->value});
            return;
        }
        if (item.parameter_address) {
            const auto address = incoming_piece(assignment.pieces.front(), 64, item.location);
            if (address) copy(reg(item.id), *address);
            return;
        }
        if (item.parameter_byte_offset) {
            // A whole register piece, or an incoming stack unit read at its use.
            const auto offset = *item.parameter_byte_offset;
            const auto bits = type_bits(hir_, item.type);
            const auto* piece = record_parameter_piece(assignment.pieces, offset, 1, &diagnostics_,
                                                       item.location);
            if (!piece) return;
            if (piece->location.kind == LocationKind::Stack) {
                const auto bytes = (bits + 7U) / 8U;
                const auto slot = incoming_slot(static_cast<std::uint32_t>(
                    callee_stack_offset(*piece, *abi_) + offset - piece->value_bit_offset / 8U),
                    bytes, item.location);
                load_bytes(reg(item.id), Address::in_slot(slot), bytes,
                           is_signed_integer(hir_, item.type), false);
            } else if (const auto physical = physical_register(piece->location.reg);
                       physical && vector_register(*physical)) {
                // The unit's fmov dies where its reads take the floating
                // register.
                const auto unit = new_floating(bits);
                capture_into(unit, *physical);
                move(reg(item.id), unit);
            } else if (const auto part = incoming_piece(*piece, bits, item.location)) {
                copy(reg(item.id), *part);
            }
            return;
        }

        if (const auto found = aggregates_.find(item.id.value); found != aggregates_.end()) {
            lower_aggregate_parameter(item, assignment, found->second);
            return;
        }
        if (assignment.indirect) {
            unsupported(item.location, "parameters that the ABI passes by reference");
            return;
        }
        const auto targets = chunks(item.id);
        // One piece for the whole value goes straight to its register.
        const bool whole = targets.size() == 1 && assignment.pieces.size() == 1 &&
                           assignment.pieces.front().value_bit_offset == 0;
        std::vector<std::pair<Register, const ValuePiece*>> parts;
        for (const auto& piece : assignment.pieces) {
            const auto bits = std::min<unsigned>(64, std::max<unsigned>(piece.value_bits, 8));
            const auto to = whole ? targets.front() : new_register(bits);
            if (piece.location.kind == LocationKind::Register) {
                const auto physical = transport_register(piece.location.reg, item.location);
                if (!physical) return;
                capture_into(to, *physical);
            } else {
                const auto bytes = (to.mode.bits + 7U) / 8U;
                const auto slot = incoming_slot(
                    static_cast<std::uint32_t>(callee_stack_offset(piece, *abi_)), bytes,
                    item.location);
                load_bytes(to, Address::in_slot(slot), bytes,
                           is_signed_integer(hir_, item.type), false);
            }
            parts.emplace_back(to, &piece);
        }
        if (!whole) compose(targets, parts);
    }

    // The register that an ABI location names, if it can carry a value:
    // x0-x30 or v0-v31.
    std::optional<std::uint32_t> transport_register(const std::string& name,
                                                    SourceLocation location) {
        const auto physical = physical_register(name);
        if (physical && (*physical < stack_pointer || vector_register(*physical))) return physical;
        unsupported(location, "ABI locations in registers other than x0-x30 and v0-v31");
        return std::nullopt;
    }

    // Captures incoming register `physical` into `to` at entry. A value of
    // the other register class is captured in a register of the incoming
    // one and moved to `to` where the capture's user is.
    void capture_into(Register to, std::uint32_t physical) {
        auto into = to;
        if (vector_register(physical) != floating_register(to)) {
            into = vector_register(physical) ? new_floating(to.mode.bits) : new_register(to.mode.bits);
        }
        Instruction capture;
        capture.kind = machine::InstructionKind::Copy;
        capture.location = location_;
        capture.inline_site = site_;
        capture.defs = {into};
        capture.uses = {gpr(physical, into.mode.bits)};
        captures_.push_back(std::move(capture));
        if (into != to) move(to, into);
    }

    // The register or stack value of an incoming piece, captured at entry.
    std::optional<Register> incoming_piece(const ValuePiece& piece, unsigned bits,
                                           SourceLocation location) {
        const auto to = new_register(bits);
        if (piece.location.kind == LocationKind::Register) {
            const auto physical = transport_register(piece.location.reg, location);
            if (!physical) return std::nullopt;
            capture_into(to, *physical);
            return to;
        }
        const auto bytes = (bits + 7U) / 8U;
        const auto slot = incoming_slot(
            static_cast<std::uint32_t>(callee_stack_offset(piece, *abi_)), bytes, location);
        load_bytes(to, Address::in_slot(slot), bytes, false, false);
        return to;
    }

    // A record or array parameter: its pieces, or copies of what the
    // addresses that the ABI passes instead point at, fill its slot.
    void lower_aggregate_parameter(const mir::ManagedValue& item,
                                   const ArgumentAssignment& assignment,
                                   machine::StackSlotId slot) {
        const auto alignment = std::min(16U, aggregate_alignment(item.type));
        for (const auto& piece : assignment.pieces) {
            const auto offset = piece.value_bit_offset / 8U;
            if (piece.value_bit_offset % 8U != 0) {
                unsupported(item.location, "record pieces that do not start at a byte");
                return;
            }
            if (assignment.indirect) {
                const auto address = incoming_piece(piece, 64, item.location);
                if (!address) return;
                copy_bytes(Address::in_slot(slot, offset), Address::at(*address),
                           (piece.indirect_value_bits + 7U) / 8U, alignment);
                continue;
            }
            if (piece.location.kind == LocationKind::Stack) {
                const auto bytes = (piece.value_bits + 7U) / 8U;
                const auto stack_offset =
                    static_cast<std::uint32_t>(callee_stack_offset(piece, *abi_));
                const auto incoming = incoming_slot(stack_offset, bytes, item.location);
                copy_bytes(Address::in_slot(slot, offset), Address::in_slot(incoming), bytes,
                           std::min({result_.function.stack_slots[slot.value].alignment,
                                     offset_alignment(offset), offset_alignment(stack_offset)}));
                continue;
            }
            const auto bits = piece.value_bits > 32 ? 64U : 32U;
            const auto aligned =
                std::min(result_.function.stack_slots[slot.value].alignment, offset_alignment(offset));
            // A whole s or d view is stored from its register.
            if (floating_piece(piece, aligned)) {
                const auto part = new_floating(bits);
                capture_into(part, *physical_register(piece.location.reg));
                store(part, Address::in_slot(slot, offset), bits / 8U);
                continue;
            }
            const auto part = incoming_piece(piece, bits, item.location);
            if (!part) return;
            store_piece(*part, Address::in_slot(slot, offset), piece.value_bits, aligned);
        }
    }

    // Whether `piece` of a record travels in the whole s or d view of a SIMD
    // and floating-point register and its bytes in memory are `alignment`
    // aligned, so that one ldr or str of that view moves them.
    static bool floating_piece(const ValuePiece& piece, unsigned alignment) {
        if (piece.location.kind != LocationKind::Register) return false;
        const auto physical = physical_register(piece.location.reg);
        return physical && vector_register(*physical) &&
               (piece.value_bits == 32 || piece.value_bits == 64) &&
               alignment >= piece.value_bits / 8U;
    }

    // The bits of `piece` of a record at `address`, which is `alignment`
    // aligned: in a floating register for a floating piece, otherwise in a
    // general register.
    Register load_transported(const Address& address, const ValuePiece& piece,
                              unsigned alignment) {
        if (!floating_piece(piece, alignment)) return load_piece(address, piece.value_bits, alignment);
        const auto to = new_floating(piece.value_bits);
        load_bytes(to, address, piece.value_bits / 8U, false, false);
        return to;
    }

    void lower_label_address(const mir::ManagedValue& item) {
        const auto* entity = item.label ? &hir_.labels.at(item.label->value) : nullptr;
        if (entity && (entity->is_global || entity->owner != source_->source)) {
            const auto symbol = entity->is_global ? entity->link_symbol
                                                  : hir::local_label_symbol(hir_, *entity);
            symbol_address(reg(item.id),
                           {symbol, 0, true, std::nullopt, entity->owner, entity->id},
                           std::nullopt);
            return;
        }
        const auto found = std::find_if(source_->labels.begin(), source_->labels.end(),
                                        [&](const mir::ManagedLabel& label) {
                                            return item.label && label.label == *item.label;
                                        });
        if (found == source_->labels.end()) {
            diagnostics_.error(item.location, "AArch64 label address has no target block");
            return;
        }
        auto instruction = target(Opcode::Adr);
        instruction.operands.push_back(block_operand(found->block.value));
        instruction.defs.push_back(reg(item.id));
        emit(std::move(instruction));
    }

    // The address of a symbol: adrp and add, or adrp and a load of its GOT
    // entry; a fixed address is a constant.
    void symbol_address(Register to, machine::SymbolOperand symbol,
                        std::optional<std::uint64_t> fixed_address) {
        if (fixed_address) {
            constant(to, *fixed_address + static_cast<std::uint64_t>(symbol.addend));
            return;
        }
        const bool got = reaches_through_got(hir_, options_, symbol);
        const auto page = new_register(64);
        auto high = target(got ? Opcode::AdrpGot : Opcode::Adrp);
        high.operands.push_back(symbol);
        high.defs.push_back(page);
        emit(std::move(high));
        auto low = target(got ? Opcode::LoadGot : Opcode::AddLow);
        low.operands.push_back(register_operand(page));
        low.operands.push_back(std::move(symbol));
        low.uses.push_back(page);
        low.defs.push_back(to);
        low.may_load = got;
        emit(std::move(low));
    }

    // The address of `object` plus `offset` for an access of `bytes`.
    Address object_address(hir::ObjectId id, std::int64_t offset, unsigned bytes) {
        const auto& object = hir_.object(id);
        machine::SymbolOperand symbol{object.link_symbol, offset, false, id};
        const auto alignment = std::max<std::uint64_t>(
            {hir::layout_alignment(hir_, object.type, target_).value_or(1),
             object.minimum_alignment, 1});
        if (!object.fixed_address && !reaches_through_got(hir_, options_, symbol) &&
            alignment >= bytes && offset % static_cast<std::int64_t>(bytes) == 0) {
            const auto page = new_register(64);
            auto high = target(Opcode::Adrp);
            high.operands.push_back(symbol);
            high.defs.push_back(page);
            emit(std::move(high));
            return Address::low(page, std::move(symbol));
        }
        const auto address = new_register(64);
        symbol_address(address, std::move(symbol), object.fixed_address);
        return Address::at(address);
    }

    std::uint64_t element_size(const mir::ManagedValue& pointer) const {
        const auto& type = hir_.type(pointer.type);
        return type.pointee ? storage_size(hir_, *type.pointee, target_) : 0U;
    }

    // base + index * size into `to`.
    void scaled_sum(Register to, Register base, mir::ValueId index, std::uint64_t size) {
        if (const auto known = constant_of(index)) {
            add_offset(to, base, static_cast<std::int64_t>(*known * size));
            return;
        }
        const auto scaled = reg(index);
        const auto shift = static_cast<std::uint64_t>(std::countr_zero(size));
        bool is_signed = false;
        const auto source = extension_source(index, is_signed);
        if (size == 0) {
            copy(to, base);
        } else if (std::has_single_bit(size) && shift <= 4 && options_.machine_combine && source &&
                   bits_of(index) == 64 && bits_of(*source) == 32) {
            // An index that extends a 32-bit value, which the add extends.
            define(Opcode::AddExtended, to, {base, reg(*source)},
                   {shift, static_cast<std::uint64_t>(is_signed ? IndexExtend::Signed : IndexExtend::Unsigned)});
        } else if (std::has_single_bit(size)) {
            define(Opcode::AddShifted, to, {base, scaled}, {shift});
        } else {
            const auto factor = constant(64, size);
            define(Opcode::Madd, to, {scaled, factor, base});
        }
    }

    void add_offset(Register to, Register base, std::int64_t offset) {
        const auto magnitude = static_cast<std::uint64_t>(offset < 0 ? -offset : offset);
        if (offset == 0) {
            copy(to, base);
        } else if (arithmetic_immediate(magnitude)) {
            define(offset < 0 ? Opcode::SubImmediate : Opcode::AddImmediate, to, {base},
                   {magnitude});
        } else {
            define(Opcode::Add, to, {base, constant(64, static_cast<std::uint64_t>(offset))});
        }
    }

    void lower_indexed_address(const mir::ManagedValue& item) {
        scaled_sum(reg(item.id), reg(item.operands[0]), item.operands[1], element_size(item));
    }

    // The value a pointer reinterprets, through any chain of such casts.
    mir::ValueId through_casts(mir::ValueId id) const {
        while (value(id).kind == mir::ValueKind::Cast &&
               value(id).cast == mir::CastOperation::Reinterpret &&
               hir_.type(value(id).type).kind == hir::Type::Kind::Pointer &&
               hir_.type(value(value(id).operands.front()).type).kind ==
                   hir::Type::Kind::Pointer) {
            id = value(id).operands.front();
        }
        return id;
    }

    // The address an access of `bytes` through `pointer` uses, folding a
    // frame slot, a constant displacement, or a scaled index.
    Address address_of(mir::ValueId pointer, unsigned bytes) {
        const auto& source = value(through_casts(pointer));
        if (source.kind == mir::ValueKind::SlotAddress) {
            return Address::in_slot({source.slot->value});
        }
        if (source.kind == mir::ValueKind::IndexedAddress) {
            // An index that the access cannot scale reads the address's own
            // register, which its lowering computes once for every user.
            const auto size = element_size(source);
            if (!constant_of(source.operands[1]) && size != bytes && size != 1) {
                return Address::at(reg(through_casts(pointer)));
            }
            return indexed_address(source.operands[0], source.operands[1], size, bytes);
        }
        return Address::at(reg(through_casts(pointer)));
    }

    Address indexed_address(mir::ValueId base, mir::ValueId index, std::uint64_t size,
                            unsigned bytes) {
        if (const auto known = constant_of(index)) {
            auto offset = static_cast<std::int64_t>(*known * size);
            // A constant offset from a constant offset, such as a member of
            // a record element, adds to it while the sum stays encodable.
            auto root = base;
            while (true) {
                const auto& inner = value(through_casts(root));
                const auto inner_known = inner.kind == mir::ValueKind::IndexedAddress
                    ? constant_of(inner.operands[1]) : std::nullopt;
                if (!inner_known) break;
                const auto sum = offset + static_cast<std::int64_t>(
                                              *inner_known * element_size(inner));
                const bool slot =
                    value(through_casts(inner.operands[0])).kind ==
                        mir::ValueKind::SlotAddress &&
                    sum >= 0 && sum <= std::numeric_limits<std::int32_t>::max();
                if (!slot && !encodable_offset(sum, bytes)) break;
                offset = sum;
                root = inner.operands[0];
            }
            const auto& origin = value(through_casts(root));
            if (origin.kind == mir::ValueKind::SlotAddress && offset >= 0 &&
                offset <= std::numeric_limits<std::int32_t>::max()) {
                return Address::in_slot({origin.slot->value}, offset);
            }
            if (encodable_offset(offset, bytes)) {
                return Address::at(reg(through_casts(root)), offset);
            }
        } else if (size == bytes || size == 1) {
            const auto shift = size == 1 ? 0U : static_cast<unsigned>(std::countr_zero(size));
            // A 32-bit index that a cast extends, which the access extends.
            bool is_signed = false;
            const auto source = extension_source(index, is_signed);
            if (options_.machine_combine && source && bits_of(index) == 64 && bits_of(*source) == 32) {
                return Address::indexed(reg(base), reg(*source), shift,
                                        is_signed ? IndexExtend::Signed : IndexExtend::Unsigned);
            }
            return Address::indexed(reg(base), reg(index), shift);
        }
        const auto address = new_register(64);
        scaled_sum(address, reg(base), index, size);
        return Address::at(address);
    }

    void append_address(Instruction& instruction, const Address& address) {
        switch (address.kind) {
        case Address::Kind::Slot:
            instruction.operands.push_back(machine::StackSlotOperand{
                address.slot, static_cast<std::int32_t>(address.offset), machine::i64});
            break;
        case Address::Kind::Base:
            instruction.operands.push_back(register_operand(address.base));
            instruction.operands.push_back(
                immediate_operand(static_cast<std::uint64_t>(address.offset), true));
            instruction.uses.push_back(address.base);
            break;
        case Address::Kind::Indexed:
            instruction.operands.push_back(register_operand(address.base));
            instruction.operands.push_back(register_operand(address.index));
            instruction.operands.push_back(immediate_operand(address.shift));
            instruction.operands.push_back(immediate_operand(static_cast<unsigned>(address.extend)));
            instruction.uses.push_back(address.base);
            instruction.uses.push_back(address.index);
            break;
        case Address::Kind::Symbol:
            instruction.operands.push_back(register_operand(address.base));
            instruction.operands.push_back(address.symbol);
            instruction.uses.push_back(address.base);
            break;
        }
    }

    unsigned access_alignment(const mir::ManagedValue& item, hir::TypeId type) const {
        if (item.slot) return result_.function.stack_slots[item.slot->value].alignment;
        const auto alignment = static_cast<unsigned>(hir::layout_alignment(hir_, type, target_).value_or(1));
        if (item.object) return std::max(alignment, hir_.object(*item.object).minimum_alignment);
        return item.memory_alignment != 0 ? item.memory_alignment : alignment;
    }

    void load(const mir::ManagedValue& item, Register to, const Address& address,
              unsigned bytes) {
        auto is_signed = is_signed_integer(hir_, item.type);
        // A load that its only use extends defines the extension.
        if (const auto found = extended_loads_.find(item.id.value); found != extended_loads_.end()) {
            to = reg(found->second);
            is_signed = value(found->second).cast == mir::CastOperation::SignExtend;
        }
        const auto alignment = access_alignment(item, item.type);
        if (resolved_bool(options_, "m.strict-align") && alignment < bytes) {
            auto from = load_piece(address, bytes * 8U, alignment, item.is_volatile_access);
            // A floating value's bytes gather in a general register first.
            if (floating_register(to)) {
                move(to, to.mode.bits < 64 ? compute(Opcode::Uxtw, 32, {from}) : from);
                return;
            }
            from = extend(from, bytes * 8U, is_signed, to.mode.bits);
            if (to.mode.bits < 64) {
                define(to.mode.bits <= 8 ? Opcode::Uxtb : to.mode.bits <= 16 ? Opcode::Uxth : Opcode::Uxtw,
                       to, {from});
            } else {
                copy(to, from);
            }
            return;
        }
        load_bytes(to, address, bytes, is_signed, item.is_volatile_access);
    }

    void load_bytes(Register to, const Address& address, unsigned bytes, bool is_signed,
                    bool is_volatile) {
        const auto opcode = bytes == 1   ? (is_signed ? Opcode::LoadS8 : Opcode::LoadU8)
                            : bytes == 2 ? (is_signed ? Opcode::LoadS16 : Opcode::LoadU16)
                            : bytes == 4 ? (is_signed && to.mode.bits > 32 ? Opcode::LoadS32 : Opcode::Load32)
                                         : Opcode::Load64;
        auto instruction = target(opcode);
        append_address(instruction, address);
        instruction.defs.push_back(to);
        instruction.may_load = true;
        instruction.has_side_effects = is_volatile;
        emit(std::move(instruction));
    }

    void store(Register data, const Address& address, unsigned bytes, unsigned alignment = 16) {
        if (resolved_bool(options_, "m.strict-align") && alignment < bytes) {
            if (is_zero_register(data)) data = constant(data.mode.bits, 0);
            if (floating_register(data)) {
                const auto bits = new_register(data.mode.bits);
                move(bits, data);
                data = bits;
            }
            store_piece(data, address, bytes * 8U, alignment);
            return;
        }
        const auto opcode = bytes == 1   ? Opcode::Store8
                            : bytes == 2 ? Opcode::Store16
                            : bytes == 4 ? Opcode::Store32
                                         : Opcode::Store64;
        auto instruction = target(opcode);
        instruction.operands.push_back(register_operand(data));
        if (!is_zero_register(data)) instruction.uses.push_back(data);
        append_address(instruction, address);
        instruction.may_store = true;
        instruction.has_side_effects = true;
        emit(std::move(instruction));
    }

    // --- Integer operations ---

    void lower_unary(const mir::ManagedValue& item) {
        const auto operand = item.operands.front();
        const auto from = reg(operand);
        const auto to = reg(item.id);
        if (floating_operands(item)) {
            if (item.unary == mir::UnaryOperation::Negate) {
                define(Opcode::Fneg, to, {from});
                return;
            }
            // The truth value of a floating operand is its quiet comparison
            // with zero.
            flag_instruction(Opcode::FcmpZero, {from});
            define(Opcode::Cset, to, {}, {static_cast<std::uint64_t>(Condition::Eq)})
                .uses.push_back(flags_register());
            return;
        }
        switch (item.unary) {
        case mir::UnaryOperation::Negate:
            // The negation of a comparison's zero extension.
            if (folded_.contains(operand.value)) {
                const auto holds = emit_comparison(value(value(operand).operands[0]));
                define(Opcode::Csetm, to, {}, {static_cast<std::uint64_t>(holds)})
                    .uses.push_back(flags_register());
                return;
            }
            define(Opcode::Neg, to, {from});
            return;
        case mir::UnaryOperation::BitNot: define(Opcode::Mvn, to, {from}); return;
        case mir::UnaryOperation::IsZero: {
            const auto bits = bits_of(operand);
            compare_zero(from, bits);
            define(Opcode::Cset, to, {}, {static_cast<std::uint64_t>(Condition::Eq)})
                .uses.push_back(flags_register());
            return;
        }
        }
    }

    // Sets the flags as a comparison of `from` of `bits` with zero.
    void compare_zero(Register from, unsigned bits) {
        auto instruction =
            bits < 32 ? target(Opcode::TstImmediate) : target(Opcode::CmpImmediate);
        instruction.operands.push_back(register_operand(from));
        instruction.operands.push_back(immediate_operand(bits < 32 ? low_mask(bits) : 0));
        instruction.uses.push_back(from);
        instruction.defs.push_back(flags_register());
        emit(std::move(instruction));
    }

    void flag_instruction(Opcode opcode, std::initializer_list<Register> from,
                          std::optional<std::uint64_t> immediate = std::nullopt) {
        auto instruction = target(opcode);
        for (const auto source : from) {
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
        }
        if (immediate) instruction.operands.push_back(immediate_operand(*immediate));
        instruction.defs.push_back(flags_register());
        emit(std::move(instruction));
    }

    // Sets the flags as a comparison with zero of `conjunction`, an and of
    // `bits` that tst computes.
    void test(const mir::ManagedValue& conjunction, unsigned bits) {
        const auto [source, mask] = ordered_operands(conjunction);
        const auto known = constant_of(mask);
        if (known && logical_immediate(*known & low_mask(bits), operation_bits(bits))) {
            flag_instruction(Opcode::TstImmediate, {reg(source)}, *known & low_mask(bits));
            return;
        }
        flag_instruction(Opcode::Tst, {reg(source), reg(mask)});
    }

    // `opcode` of `to` from `first` and the register that `shift`, a shift
    // by a constant, shifts, which the instruction shifts as its second.
    void define_shifted(Opcode opcode, Register to, Register first, mir::ValueId shift) {
        const auto found = *constant_shift(shift);
        const auto source = value(shift).operands[0];
        // A right shift of a narrow value reads its extended bits.
        const auto second = found.kind == ShiftKind::Lsl
                                ? reg(source)
                                : extend(reg(source), bits_of(shift), found.kind == ShiftKind::Asr);
        define(opcode, to, {first, second}, {static_cast<std::uint64_t>(found.kind), found.amount});
    }

    void extract(Opcode opcode, Register to, const Field& field) {
        define(opcode, to, {reg(field.source)}, {field.lsb, field.width});
    }

    // Emits the comparison and returns the condition that is true when it
    // holds.
    Condition emit_comparison(const mir::ManagedValue& compare) {
        if (floating_operands(compare)) return emit_floating_comparison(compare);
        auto condition = *comparison_condition(compare.binary);
        auto left = compare.operands[0];
        auto right = compare.operands[1];
        if (constant_of(left) && !constant_of(right)) {
            std::swap(left, right);
            condition = swapped(condition);
        }
        const auto bits = bits_of(left);
        const auto width = operation_bits(bits);
        const bool is_signed = signed_condition(condition);
        const bool equality = condition == Condition::Eq || condition == Condition::Ne;
        auto known = constant_of(right);
        for (const auto side : {right, left}) {
            if (!folded_.contains(side.value)) continue;
            const auto& inner = value(side);
            if (inner.kind == mir::ValueKind::Cast) {
                compare_zero(reg(inner.operands[0]), bits_of(inner.operands[0]));
            } else if (binary_is(side, mir::BinaryOperation::BitAnd)) {
                test(inner, bits);
            } else if (binary_is(side, mir::BinaryOperation::Add)) {
                flag_instruction(Opcode::Cmn, {reg(inner.operands[0]), reg(inner.operands[1])});
            } else {
                flag_instruction(Opcode::Cmn, {reg(side == right ? left : right), reg(inner.operands[0])});
            }
            return condition;
        }
        auto a = reg(left);
        if (bits < 32 && equality && known && (*known & low_mask(bits)) == 0) {
            compare_zero(a, bits);
            return condition;
        }
        if (bits < 32) {
            a = extend(a, bits, is_signed);
            if (known) {
                known = is_signed ? sign_extended(*known, bits) & low_mask(32)
                                  : *known & low_mask(bits);
            }
        } else if (known) {
            known = *known & low_mask(width);
        }
        if (known) {
            const auto negated = (~*known + 1U) & low_mask(width);
            if (arithmetic_immediate(*known)) {
                flag_instruction(Opcode::CmpImmediate, {a}, *known);
            } else if (arithmetic_immediate(negated)) {
                flag_instruction(Opcode::CmnImmediate, {a}, negated);
            } else {
                flag_instruction(Opcode::Cmp, {a, constant(width, *known)});
            }
            return condition;
        }
        auto b = reg(right);
        if (bits < 32) b = extend(b, bits, is_signed);
        flag_instruction(Opcode::Cmp, {a, b});
        return condition;
    }

    // Sets the flags for a branch or select on `condition` and returns the
    // condition that holds where it is true.
    Condition set_flags(mir::ValueId condition) {
        if (const auto found = chains_.find(condition.value); found != chains_.end()) {
            return emit_chain(found->second);
        }
        if (fused_.contains(condition.value)) return emit_comparison(value(condition));
        compare_zero(reg(condition), 8);
        return Condition::Ne;
    }

    // Flags under which `condition` holds.
    static std::uint64_t flags_holding(Condition condition) {
        constexpr std::uint64_t n = 8, z = 4, c = 2, v = 1;
        switch (condition) {
        case Condition::Eq:
        case Condition::Ls:
        case Condition::Le: return z;
        case Condition::Hs:
        case Condition::Hi: return c;
        case Condition::Mi:
        case Condition::Lt: return n;
        case Condition::Vs: return v;
        default: return 0;
        }
    }

    Condition emit_chain(const Chain& chain) {
        auto holds = emit_comparison(value(chain.comparisons.front()));
        for (std::size_t index = 1; index < chain.comparisons.size(); ++index) {
            // An or compares where the chain fails so far, an and where it
            // holds; elsewhere the flags make the next condition hold or
            // fail alike.
            const auto when = chain.any ? invert(holds) : holds;
            holds = emit_conditional_comparison(value(chain.comparisons[index]), when, chain.any);
        }
        return holds;
    }

    // Compares as emit_comparison does where `when` holds and otherwise sets
    // flags under which the returned condition holds (`otherwise_holds`) or
    // fails.
    Condition emit_conditional_comparison(const mir::ManagedValue& compare, Condition when,
                                          bool otherwise_holds) {
        auto left = compare.operands[0];
        auto right = compare.operands[1];
        const auto finish = [&](Opcode opcode, Condition holds, std::initializer_list<Register> from,
                                std::optional<std::uint64_t> immediate) {
            auto instruction = target(opcode);
            for (const auto source : from) {
                instruction.operands.push_back(register_operand(source));
                instruction.uses.push_back(source);
            }
            if (immediate) instruction.operands.push_back(immediate_operand(*immediate));
            instruction.operands.push_back(
                immediate_operand(flags_holding(otherwise_holds ? holds : invert(holds))));
            instruction.operands.push_back(immediate_operand(static_cast<std::uint64_t>(when)));
            instruction.uses.push_back(flags_register());
            instruction.defs.push_back(flags_register());
            emit(std::move(instruction));
            return holds;
        };
        if (floating_operands(compare)) {
            auto holds = *floating_condition(compare.binary);
            if (zero_constant(left) && !zero_constant(right)) {
                std::swap(left, right);
                holds = floating_swapped(holds);
            }
            const bool quiet = holds == Condition::Eq || holds == Condition::Ne;
            auto b = reg(right);
            if (zero_constant(right)) {
                b = new_floating(bits_of(right));
                floating_constant(b, 0);
            }
            return finish(quiet ? Opcode::Fccmp : Opcode::Fccmpe, holds, {reg(left), b}, std::nullopt);
        }
        auto holds = *comparison_condition(compare.binary);
        if (constant_of(left) && !constant_of(right)) {
            std::swap(left, right);
            holds = swapped(holds);
        }
        const auto bits = bits_of(left);
        const auto width = operation_bits(bits);
        const bool is_signed = signed_condition(holds);
        auto a = bits < 32 ? extend(reg(left), bits, is_signed) : reg(left);
        if (auto known = constant_of(right)) {
            *known = bits < 32 ? (is_signed ? sign_extended(*known, bits) & low_mask(32) : *known & low_mask(bits))
                               : *known & low_mask(width);
            const auto negated = (~*known + 1U) & low_mask(width);
            if (*known <= 31) return finish(Opcode::CcmpImmediate, holds, {a}, *known);
            if (negated <= 31) return finish(Opcode::CcmnImmediate, holds, {a}, negated);
            return finish(Opcode::Ccmp, holds, {a, constant(width, *known)}, std::nullopt);
        }
        auto b = reg(right);
        if (bits < 32) b = extend(b, bits, is_signed);
        return finish(Opcode::Ccmp, holds, {a, b}, std::nullopt);
    }

    void lower_binary(const mir::ManagedValue& item) {
        using mir::BinaryOperation;
        const auto to = reg(item.id);
        if (floating_operands(item) && !comparison_condition(item.binary)) {
            lower_floating_binary(item);
            return;
        }
        if (comparison_condition(item.binary)) {
            const auto holds = emit_comparison(item);
            define(Opcode::Cset, to, {}, {static_cast<std::uint64_t>(holds)})
                .uses.push_back(flags_register());
            return;
        }
        const auto [left, right] = ordered_operands(item);
        const auto bits = bits_of(item.id);
        const auto width = operation_bits(bits);
        const auto known = constant_of(right);
        const auto value_of = [&](std::uint64_t bits_value) { return bits_value & low_mask(width); };
        // The operand that the instruction computes too, and the other.
        const auto folded = folded_.contains(right.value)  ? std::optional{right}
                            : folded_.contains(left.value) ? std::optional{left}
                                                           : std::nullopt;
        const auto other = folded == right ? left : right;
        switch (item.binary) {
        case BinaryOperation::Add:
        case BinaryOperation::Subtract: {
            const bool add = item.binary == BinaryOperation::Add;
            if (known) {
                const auto k = value_of(*known);
                const auto negated = value_of(~*known + 1U);
                if (arithmetic_immediate(k)) {
                    define(add ? Opcode::AddImmediate : Opcode::SubImmediate, to, {reg(left)},
                           {k});
                    return;
                }
                if (arithmetic_immediate(negated)) {
                    define(add ? Opcode::SubImmediate : Opcode::AddImmediate, to, {reg(left)},
                           {negated});
                    return;
                }
            }
            if (folded && binary_is(*folded, BinaryOperation::Multiply)) {
                const auto& product = value(*folded);
                if (const auto factors = long_product(product)) {
                    define(factors->is_signed ? (add ? Opcode::Smaddl : Opcode::Smsubl)
                                              : (add ? Opcode::Umaddl : Opcode::Umsubl),
                           to, {factors->left, factors->right, reg(other)});
                    return;
                }
                define(add ? Opcode::Madd : Opcode::Msub, to,
                       {reg(product.operands[0]), reg(product.operands[1]), reg(other)});
                return;
            }
            if (!add && !folded && constant_of(left) && value_of(*constant_of(left)) == 0) {
                define(Opcode::Neg, to, {reg(right)});
                return;
            }
            if (folded) {
                define_shifted(add ? Opcode::Add : Opcode::Sub, to, reg(other), *folded);
                return;
            }
            define(add ? Opcode::Add : Opcode::Sub, to, {reg(left), reg(right)});
            return;
        }
        case BinaryOperation::Multiply:
            if (const auto factors = long_product(item)) {
                define(factors->is_signed ? Opcode::Smull : Opcode::Umull, to,
                       {factors->left, factors->right});
                return;
            }
            define(Opcode::Mul, to, {reg(left), reg(right)});
            return;
        case BinaryOperation::SignedMultiplyHigh:
        case BinaryOperation::UnsignedMultiplyHigh:
            if (bits != 64) {
                unsupported(item.location, "a multiply-high at this width");
                return;
            }
            define(item.binary == BinaryOperation::SignedMultiplyHigh ? Opcode::Smulh
                                                                      : Opcode::Umulh,
                   to, {reg(left), reg(right)});
            return;
        case BinaryOperation::SignedDivide:
        case BinaryOperation::UnsignedDivide:
        case BinaryOperation::SignedRemainder:
        case BinaryOperation::UnsignedRemainder: {
            const bool is_signed = item.binary == BinaryOperation::SignedDivide ||
                                   item.binary == BinaryOperation::SignedRemainder;
            const bool remainder = item.binary == BinaryOperation::SignedRemainder ||
                                   item.binary == BinaryOperation::UnsignedRemainder;
            const auto dividend = extend(reg(left), bits, is_signed);
            const auto divisor = extend(reg(right), bits, is_signed);
            const auto opcode = is_signed ? Opcode::Sdiv : Opcode::Udiv;
            if (!remainder) {
                define(opcode, to, {dividend, divisor});
                return;
            }
            const auto quotient = compute(opcode, width, {dividend, divisor});
            define(Opcode::Msub, to, {quotient, divisor, dividend});
            return;
        }
        case BinaryOperation::BitAnd:
        case BinaryOperation::BitOr:
        case BinaryOperation::BitXor: {
            const auto immediate = item.binary == BinaryOperation::BitAnd ? Opcode::AndImmediate
                                   : item.binary == BinaryOperation::BitOr ? Opcode::OrrImmediate
                                                                           : Opcode::EorImmediate;
            const auto plain = item.binary == BinaryOperation::BitAnd ? Opcode::And
                               : item.binary == BinaryOperation::BitOr ? Opcode::Orr
                                                                       : Opcode::Eor;
            if (folded && item.binary == BinaryOperation::BitAnd && known) {
                if (const auto field = masked_field(left, *known, item)) {
                    extract(Opcode::Ubfx, to, *field);
                    return;
                }
            }
            if (known && logical_immediate(value_of(*known), width)) {
                define(immediate, to, {reg(left)}, {value_of(*known)});
                return;
            }
            if (folded && unary_is(*folded, mir::UnaryOperation::BitNot)) {
                const auto inverted = item.binary == BinaryOperation::BitAnd ? Opcode::Bic
                                      : item.binary == BinaryOperation::BitOr ? Opcode::Orn
                                                                              : Opcode::Eon;
                define(inverted, to, {reg(other), reg(value(*folded).operands[0])});
                return;
            }
            if (folded) {
                define_shifted(plain, to, reg(other), *folded);
                return;
            }
            define(plain, to, {reg(left), reg(right)});
            return;
        }
        case BinaryOperation::ShiftLeft:
        case BinaryOperation::ShiftRightLogical:
        case BinaryOperation::ShiftRightArithmetic: {
            const bool left_shift = item.binary == BinaryOperation::ShiftLeft;
            const bool arithmetic = item.binary == BinaryOperation::ShiftRightArithmetic;
            if (folded) {
                const auto field = *shifted_field(item);
                extract(field.sign ? Opcode::Sbfx : Opcode::Ubfx, to, field);
                return;
            }
            // A right shift of a narrow value reads its extended bits.
            const auto shifted =
                left_shift ? reg(left) : extend(reg(left), bits, arithmetic);
            if (known && *known < width) {
                define(left_shift   ? Opcode::LslImmediate
                       : arithmetic ? Opcode::AsrImmediate
                                    : Opcode::LsrImmediate,
                       to, {shifted}, {*known});
                return;
            }
            define(left_shift ? Opcode::Lslv : arithmetic ? Opcode::Asrv : Opcode::Lsrv, to,
                   {shifted, amount(right, width)});
            return;
        }
        case BinaryOperation::RotateLeft:
        case BinaryOperation::RotateRight: {
            // MIR leaves rotations at the widths that rorv has.
            const bool left_rotate = item.binary == BinaryOperation::RotateLeft;
            if (known) {
                const auto count = *known % width;
                define(Opcode::RorImmediate, to, {reg(left)},
                       {left_rotate ? (width - count) % width : count});
                return;
            }
            auto count = amount(right, width);
            if (left_rotate) count = compute(Opcode::Neg, width, {count});
            define(Opcode::Rorv, to, {reg(left), count});
            return;
        }
        default:
            unsupported(item.location, "this integer operation");
            return;
        }
    }

    // The w registers whose extensions a 64-bit product multiplies
    // (-fmachine-combine): two 32-bit values that casts extend alike, or one
    // and a constant that such an extension keeps.
    struct LongFactors {
        Register left;
        Register right;
        bool is_signed{};
    };

    std::optional<LongFactors> long_product(const mir::ManagedValue& product) {
        if (!options_.machine_combine || bits_of(product.id) != 64) return std::nullopt;
        struct Extended {
            mir::ValueId source;
            bool is_signed{};
        };
        const auto extended = [&](mir::ValueId id) -> std::optional<Extended> {
            bool is_signed = false;
            const auto source = extension_source(id, is_signed);
            if (!source || bits_of(*source) != 32) return std::nullopt;
            return Extended{*source, is_signed};
        };
        const auto left = extended(product.operands[0]);
        const auto right = extended(product.operands[1]);
        if (left && right && left->is_signed == right->is_signed) {
            return LongFactors{reg(left->source), reg(right->source), left->is_signed};
        }
        for (const auto& [factor, other] : {std::pair{left, product.operands[1]},
                                            std::pair{right, product.operands[0]}}) {
            const auto known = constant_of(other);
            if (!factor || !known) continue;
            const bool fits = factor->is_signed ? sign_extended(*known, 32) == *known
                                                : *known <= 0xffffffffU;
            if (!fits) continue;
            // The constant's own register holds the word in its w view.
            return LongFactors{reg(factor->source), reg(other), factor->is_signed};
        }
        return std::nullopt;
    }

    // A shift amount, which the instruction reads at the operation's width.
    Register amount(mir::ValueId id, unsigned width) {
        const auto bits = bits_of(id);
        return bits < width ? extend(reg(id), bits, false, width) : reg(id);
    }

    void lower_cast(const mir::ManagedValue& item) {
        using mir::CastOperation;
        const auto operand = item.operands.front();
        const auto from = reg(operand);
        const auto to = reg(item.id);
        const auto from_bits = bits_of(operand);
        const auto to_bits = bits_of(item.id);
        switch (item.cast) {
        case CastOperation::SignExtend:
        case CastOperation::ZeroExtend: {
            if (fused_.contains(operand.value)) {
                const auto holds = emit_comparison(value(operand));
                define(Opcode::Cset, to, {}, {static_cast<std::uint64_t>(holds)})
                    .uses.push_back(flags_register());
                return;
            }
            const bool is_signed = item.cast == CastOperation::SignExtend;
            if (from_bits >= to_bits) {
                copy(to, from);
                return;
            }
            const auto opcode = from_bits <= 8    ? (is_signed ? Opcode::Sxtb : Opcode::Uxtb)
                                : from_bits <= 16 ? (is_signed ? Opcode::Sxth : Opcode::Uxth)
                                                  : (is_signed ? Opcode::Sxtw : Opcode::Uxtw);
            define(opcode, to, {from});
            return;
        }
        case CastOperation::Truncate:
        case CastOperation::Reinterpret: move(to, from); return;
        case CastOperation::FloatExtend:
        case CastOperation::FloatTruncate: define(Opcode::Fcvt, to, {from}); return;
        // Narrow integers convert from their extension to 32 bits.
        case CastOperation::SignedIntegerToFloat:
            define(Opcode::Scvtf, to, {extend(from, from_bits, true)});
            return;
        case CastOperation::UnsignedIntegerToFloat:
            define(Opcode::Ucvtf, to, {extend(from, from_bits, false)});
            return;
        // Out of range, the result is undefined, and fcvtzs and fcvtzu
        // saturate; a narrow result's bits above it are unspecified.
        case CastOperation::FloatToSignedInteger: define(Opcode::Fcvtzs, to, {from}); return;
        case CastOperation::FloatToUnsignedInteger: define(Opcode::Fcvtzu, to, {from}); return;
        }
    }

    void lower_select(const mir::ManagedValue& item) {
        const auto condition_value = item.operands[0];
        const auto condition = set_flags(condition_value);
        const auto to = reg(item.id);
        const auto truth = item.operands[1];
        const auto falsity = item.operands[2];
        if (floating_register(to)) {
            define(Opcode::Fcsel, to, {reg(truth), reg(falsity)},
                   {static_cast<std::uint64_t>(condition)})
                .uses.push_back(flags_register());
            return;
        }
        const auto conditional = [&](Opcode opcode, Condition when,
                                     std::initializer_list<Register> from) {
            define(opcode, to, from, {static_cast<std::uint64_t>(when)})
                .uses.push_back(flags_register());
        };
        // Constants that differ by one: cset, csetm, or cinc of the smaller.
        const auto mask = low_mask(bits_of(item.id));
        const auto known_truth = constant_of(truth);
        const auto known_falsity = constant_of(falsity);
        if (options_.machine_combine && known_truth && known_falsity) {
            const auto t = *known_truth & mask;
            const auto f = *known_falsity & mask;
            if (t == mask && f == 0) return conditional(Opcode::Csetm, condition, {});
            if (t == 0 && f == mask) return conditional(Opcode::Csetm, invert(condition), {});
            if (t == 1 && f == 0) return conditional(Opcode::Cset, condition, {});
            if (t == 0 && f == 1) return conditional(Opcode::Cset, invert(condition), {});
            if (t == ((f + 1U) & mask)) return conditional(Opcode::Cinc, condition, {reg(falsity)});
            if (f == ((t + 1U) & mask)) {
                return conditional(Opcode::Cinc, invert(condition), {reg(truth)});
            }
        }
        // An increment that csinc adds where its condition fails, or cinc
        // where the other value is the incremented one; a negation or a
        // complement that csneg or csinv applies there.
        for (const auto arm : {falsity, truth}) {
            if (!folded_.contains(arm.value)) continue;
            const auto other = arm == falsity ? truth : falsity;
            const auto holds = arm == falsity ? condition : invert(condition);
            if (const auto source = increment_source(arm)) {
                if (other == *source) return conditional(Opcode::Cinc, invert(holds), {reg(*source)});
                return conditional(Opcode::Csinc, holds, {reg(other), reg(*source)});
            }
            return conditional(unary_is(arm, mir::UnaryOperation::Negate) ? Opcode::Csneg : Opcode::Csinv,
                               holds, {zero_or_register(other), reg(value(arm).operands[0])});
        }
        conditional(Opcode::Csel, condition, {zero_or_register(truth), zero_or_register(falsity)});
    }

    void lower_intrinsic(const mir::ManagedValue& item) {
        using mir::IntrinsicOperation;
        switch (item.intrinsic) {
        case IntrinsicOperation::Expect: copy(reg(item.id), reg(item.operands.front())); return;
        case IntrinsicOperation::Assume:
        case IntrinsicOperation::Unreachable: return;
        case IntrinsicOperation::MachineNop: {
            auto instruction = target(Opcode::Nop);
            instruction.has_side_effects = true;
            emit(std::move(instruction));
            return;
        }
        case IntrinsicOperation::Trap: {
            auto instruction = target(Opcode::Brk);
            instruction.operands.push_back(immediate_operand(1000));
            instruction.has_side_effects = true;
            emit(std::move(instruction));
            return;
        }
        // MIR leaves these at the widths that the cost model gives
        // instructions for.
        case IntrinsicOperation::Clz:
            define(Opcode::Clz, reg(item.id), {reg(item.operands.front())});
            return;
        case IntrinsicOperation::Ctz: {
            const auto operand = item.operands.front();
            const auto reversed = compute(Opcode::Rbit, bits_of(operand), {reg(operand)});
            define(Opcode::Clz, reg(item.id), {reversed});
            return;
        }
        case IntrinsicOperation::Bswap: {
            const auto operand = item.operands.front();
            define(bits_of(operand) <= 16 ? Opcode::Rev16 : Opcode::Rev, reg(item.id),
                   {reg(operand)});
            return;
        }
        case IntrinsicOperation::Sqrt:
            define(Opcode::Fsqrt, reg(item.id), {reg(item.operands.front())});
            return;
        case IntrinsicOperation::Fabs:
            define(Opcode::Fabs, reg(item.id), {reg(item.operands.front())});
            return;
        case IntrinsicOperation::Copysign: {
            // x's magnitude, negated where y's sign bit is set; fabs, fneg,
            // and fcsel copy NaNs unchanged and raise nothing.
            const auto bits = bits_of(item.id);
            const auto sign = general(reg(item.operands[1]));
            flag_instruction(Opcode::TstImmediate, {sign}, std::uint64_t{1} << (bits - 1U));
            const auto magnitude = compute_floating(Opcode::Fabs, bits, {reg(item.operands[0])});
            const auto negative = compute_floating(Opcode::Fneg, bits, {magnitude});
            define(Opcode::Fcsel, reg(item.id), {negative, magnitude},
                   {static_cast<std::uint64_t>(Condition::Ne)})
                .uses.push_back(flags_register());
            return;
        }
        case IntrinsicOperation::Fmin:
        case IntrinsicOperation::Fmax: lower_min_max(item); return;
        default: unsupported(item.location, "this intrinsic"); return;
        }
    }

    // --- Floating point ---

    // minNum and maxNum: y where x is a NaN or y orders strictly beyond x,
    // otherwise x, so equal operands such as zeros of opposite sign yield x
    // and the bits of the operand chosen are kept. fminnm and fmaxnm order
    // -0 below +0 and quiet a signaling NaN, so they serve only without
    // NaNs and signed zeros.
    void lower_min_max(const mir::ManagedValue& item) {
        const bool minimum = item.intrinsic == mir::IntrinsicOperation::Fmin;
        const auto x = reg(item.operands[0]);
        const auto y = reg(item.operands[1]);
        const auto to = reg(item.id);
        if (options_.finite_math_only && !options_.signed_zeros) {
            define(minimum ? Opcode::Fminnm : Opcode::Fmaxnm, to, {x, y});
            return;
        }
        const auto beyond = static_cast<std::uint64_t>(minimum ? Condition::Mi : Condition::Gt);
        if ((options_.floating_environment.traps &
             floating::exception_set(floating::Exception::Invalid)) != 0) {
            // A signaling NaN raises invalid whichever operand it is, which
            // fcmp y, x does; fcmp x, x then finds a NaN x.
            flag_instruction(Opcode::Fcmp, {y, x});
            const auto ordered = new_floating(bits_of(item.id));
            define(Opcode::Fcsel, ordered, {y, x}, {beyond}).uses.push_back(flags_register());
            flag_instruction(Opcode::Fcmp, {x, x});
            define(Opcode::Fcsel, to, {y, ordered}, {static_cast<std::uint64_t>(Condition::Vs)})
                .uses.push_back(flags_register());
            return;
        }
        // fcmp x, x finds a NaN x; fccmp then compares y with x, or sets
        // the flags so that `beyond` holds.
        flag_instruction(Opcode::Fcmp, {x, x});
        auto compare = target(Opcode::Fccmp);
        compare.operands = {register_operand(y), register_operand(x),
                            immediate_operand(minimum ? 8U : 0U),
                            immediate_operand(static_cast<std::uint64_t>(Condition::Vc))};
        compare.uses = {y, x, flags_register()};
        compare.defs = {flags_register()};
        emit(std::move(compare));
        define(Opcode::Fcsel, to, {y, x}, {beyond}).uses.push_back(flags_register());
    }

    // Whether `id` is the floating constant +0.0 or -0.0.
    bool zero_constant(mir::ValueId id) const {
        const auto& source = value(id);
        return source.kind == mir::ValueKind::ConstantFloating &&
               (source.integer & low_mask(bits_of(id) - 1U)) == 0;
    }

    // Puts the floating constant with `bits_value` in `to`: fmov of an 8-bit
    // immediate or, for +0.0, of the zero register; otherwise fmov of its
    // bits from a general register.
    void floating_constant(Register to, std::uint64_t bits_value) {
        const auto bits = to.mode.bits;
        bits_value &= low_mask(bits);
        const double number =
            bits == 32 ? static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(bits_value)))
                       : std::bit_cast<double>(bits_value);
        if (bits_value == 0 || encoders::fp8(number)) {
            define(Opcode::FmovImmediate, to, {}, {bits_value});
            return;
        }
        define(Opcode::FmovFromGeneral, to, {constant(bits, bits_value)});
    }

    // Emits fcmp, or for a relational operator fcmpe, which also signals a
    // quiet NaN, and returns the condition that holds when the comparison
    // does.
    Condition emit_floating_comparison(const mir::ManagedValue& compare) {
        auto condition = *floating_condition(compare.binary);
        const bool quiet = condition == Condition::Eq || condition == Condition::Ne;
        auto left = compare.operands[0];
        auto right = compare.operands[1];
        if (zero_constant(left) && !zero_constant(right)) {
            std::swap(left, right);
            condition = floating_swapped(condition);
        }
        if (zero_constant(right)) {
            flag_instruction(quiet ? Opcode::FcmpZero : Opcode::FcmpeZero, {reg(left)});
        } else {
            flag_instruction(quiet ? Opcode::Fcmp : Opcode::Fcmpe, {reg(left), reg(right)});
        }
        return condition;
    }

    void lower_floating_binary(const mir::ManagedValue& item) {
        using mir::BinaryOperation;
        const auto to = reg(item.id);
        const auto left = item.operands[0];
        const auto right = item.operands[1];
        // A product that the instruction adds or subtracts, rounding once:
        // fmadd adds it, fmsub subtracts it, and fnmsub subtracts from it.
        for (const auto side : {right, left}) {
            if (!folded_.contains(side.value)) continue;
            const auto& product = value(side);
            const auto other = side == right ? left : right;
            const auto opcode = item.binary == BinaryOperation::Add ? Opcode::Fmadd
                                : side == right                     ? Opcode::Fmsub
                                                                    : Opcode::Fnmsub;
            define(opcode, to, {reg(product.operands[0]), reg(product.operands[1]), reg(other)});
            return;
        }
        Opcode opcode{};
        switch (item.binary) {
        case BinaryOperation::Add: opcode = Opcode::Fadd; break;
        case BinaryOperation::Subtract: opcode = Opcode::Fsub; break;
        case BinaryOperation::Multiply: opcode = Opcode::Fmul; break;
        case BinaryOperation::SignedDivide: opcode = Opcode::Fdiv; break;
        default: unsupported(item.location, "this floating-point operation"); return;
        }
        define(opcode, to, {reg(left), reg(right)});
    }

    // --- Calls ---

    // An argument piece and the register that holds it.
    struct Placement {
        Register source;
        const ValuePiece* piece;
    };

    static std::vector<const ValuePiece*> argument_pieces(const ArgumentAssignment& assignment) {
        std::vector<const ValuePiece*> pieces;
        for (const auto& piece : assignment.pieces) pieces.push_back(&piece);
        for (const auto& piece : assignment.shadows) pieces.push_back(&piece);
        return pieces;
    }

    Register slot_address(machine::StackSlotId slot, std::int32_t offset) {
        const auto address = new_register(64);
        auto instruction = target(Opcode::StackAddress);
        instruction.operands.push_back(machine::StackSlotOperand{slot, offset, machine::i64});
        instruction.defs.push_back(address);
        emit(std::move(instruction));
        return address;
    }

    // The pieces of a record or array argument: loads from its slot, or the
    // addresses of a copy that the callee owns.
    bool aggregate_argument(const mir::ManagedValue& call, const mir::CallArgument& argument,
                            const ArgumentAssignment& assignment,
                            std::vector<Placement>& placements) {
        const auto slot = aggregates_.at(argument.value->value);
        const auto size = aggregate_bytes(argument.type);
        std::optional<machine::StackSlotId> copy_slot;
        // The copy would leave with the caller's frame.
        if (assignment.indirect && call.must_tail) {
            unsupported(call.location, "[[musttail]] calls that pass records by reference");
            return false;
        }
        if (assignment.indirect) {
            copy_slot = temporary_slot(size, 16, "$argument.copy", call.location);
            copy_bytes(Address::in_slot(*copy_slot), Address::in_slot(slot), size, 16);
        }
        for (const auto* part : argument_pieces(assignment)) {
            const auto& piece = *part;
            if (piece.value_bit_offset % 8U != 0) {
                unsupported(call.location, "record pieces that do not start at a byte");
                return false;
            }
            const auto offset = piece.value_bit_offset / 8U;
            if (copy_slot) {
                placements.push_back({slot_address(*copy_slot, static_cast<std::int32_t>(offset)),
                                      &piece});
                continue;
            }
            if (piece.location.kind == LocationKind::Stack) {
                if (call.must_tail) {
                    unsupported(call.location, "[[musttail]] calls with stack arguments");
                    return false;
                }
                copy_bytes(Address::in_slot(*result_.outgoing_arguments,
                                            static_cast<std::int64_t>(piece.location.stack_offset)),
                           Address::in_slot(slot, offset), (piece.value_bits + 7U) / 8U,
                           std::min(offset_alignment(offset),
                                    offset_alignment(piece.location.stack_offset)));
                continue;
            }
            placements.push_back(
                {load_transported(Address::in_slot(slot, offset), piece, offset_alignment(offset)),
                 &piece});
        }
        return true;
    }

    // Physical registers that a list of model register names gives.
    void append_clobbers(Instruction& call, const std::vector<std::string>& names) {
        for (const auto& name : names) {
            const auto physical = physical_register(name);
            if (!physical || *physical == stack_pointer) continue;
            const auto bits = *physical >= first_vector && *physical < flags ? 128U : 64U;
            const auto reg = machine::Register::physical_register({*physical}, mode_of_bits(bits));
            if (std::none_of(call.clobbers.begin(), call.clobbers.end(),
                             [&](const Register& present) { return present.id == reg.id; })) {
                call.clobbers.push_back(reg);
            }
        }
    }

    // `from` with the carrier bits above an ABI piece filled as it promotes
    // them.
    Register promote(Register from, const ValuePiece& piece) {
        if (piece.promotion == AbiExtensionKind::None || floating_register(from)) return from;
        return extend(from, piece.value_bits, piece.promotion == AbiExtensionKind::Sign,
                      piece.carrier_bits);
    }

    // `from` promoted, with the register bits above its carrier filled as
    // the ABI piece requires.
    Register extend_for_piece(Register from, const ValuePiece& piece) {
        from = promote(from, piece);
        if (piece.extension == AbiExtensionKind::None || piece.carrier_bits >= 64 ||
            floating_register(from)) {
            return from;
        }
        return extend(from, piece.carrier_bits, piece.extension == AbiExtensionKind::Sign, 64);
    }

    void lower_call(const mir::ManagedValue& item) {
        const auto signature = hir::call_signature(hir_, item.callee, item.call_signature);
        const hir::Function* callee = item.callee ? &hir_.function(*item.callee) : nullptr;
        const auto* abi = signature ? abi_model(signature->abi) : nullptr;
        if (!signature || !abi) {
            diagnostics_.error(item.location, "the callee's ABI has no AArch64 model entry");
            return;
        }
        if (hir::manual_interface(*signature) || (callee && callee->naked)) {
            unsupported(item.location, "calls through manual register endpoints");
            return;
        }
        if (item.must_tail && !hir_.function(source_->source).variadic_bindings.empty()) {
            unsupported(item.location, "[[musttail]] calls from functions with bound variadic state");
            return;
        }
        std::vector<hir::TypeId> actual;
        for (const auto& argument : item.call_arguments) actual.push_back(argument.type);
        const auto classified = classify_call(hir_, subtarget_, *signature, *abi, actual);
        if (!classified ||
            classified.layout.call.arguments.size() != item.call_arguments.size()) {
            diagnostics_.error(item.location, "the AArch64 ABI '" + abi->canonical_name +
                                                  "' cannot place this call's arguments");
            return;
        }
        const auto& layout = classified.layout;
        for (const auto& argument : item.call_arguments) {
            if (argument.value && !held(*argument.value)) return;
        }
        if (item.must_tail && has_result(item) && aggregates_.contains(item.id.value) &&
            (layout.results.size() != 1 || layout.results.front().indirect)) {
            unsupported(item.location, "[[musttail]] calls that return records in memory");
            return;
        }
        if (layout.call.outgoing_area_size != 0) {
            (void)outgoing_slot(static_cast<std::uint32_t>(layout.call.outgoing_area_size));
        }
        // Each argument piece's register, then stack stores before any
        // register placement, which no later instruction may overwrite.
        std::vector<Placement> placements;
        for (std::size_t index = 0; index < item.call_arguments.size(); ++index) {
            const auto& argument = item.call_arguments[index];
            const auto& assignment = layout.call.arguments[index];
            if (argument.value && aggregates_.contains(argument.value->value)) {
                if (!aggregate_argument(item, argument, assignment, placements)) return;
                continue;
            }
            if (assignment.indirect) {
                unsupported(item.location, "arguments that the ABI passes by reference");
                return;
            }
            std::vector<Register> parts;
            if (argument.value) {
                parts = chunks(*argument.value);
                // A floating value that the ABI splits travels as its bits.
                if (assignment.pieces.size() != 1) parts.front() = general(parts.front());
            } else if (argument.cell) {
                const auto address = new_register(64);
                auto instruction = target(Opcode::StackAddress);
                instruction.operands.push_back(
                    machine::StackSlotOperand{{argument.cell->value}, 0, machine::i64});
                instruction.defs.push_back(address);
                emit(std::move(instruction));
                parts = {address};
            } else {
                diagnostics_.error(item.location, "AArch64 call argument has no value");
                return;
            }
            for (const auto* part : argument_pieces(assignment)) {
                const auto& piece = *part;
                auto source = piece_of(parts, piece);
                if (!source) {
                    unsupported(item.location, "ABI pieces that straddle 64-bit halves");
                    return;
                }
                source = piece.location.kind == LocationKind::Register
                             ? extend_for_piece(*source, piece)
                             : promote(*source, piece);
                placements.push_back({*source, &piece});
            }
        }
        // A result in memory goes to its slot, whose addresses the call
        // passes.
        if (has_result(item) && aggregates_.contains(item.id.value) && !item.must_tail &&
            layout.results.size() == 1 && layout.results.front().indirect) {
            for (const auto& piece : layout.results.front().pieces) {
                placements.push_back({slot_address(aggregates_.at(item.id.value),
                                                   piece.value_bit_offset / 8U),
                                      &piece});
            }
        }
        Instruction call;
        call.kind = machine::InstructionKind::Call;
        call.must_tail = item.must_tail;
        call.has_side_effects = true;
        std::vector<std::pair<Register, Register>> implicit;
        for (const auto& value : layout.call.implicit_register_values) {
            const auto physical = physical_register(value.reg);
            if (!physical || *physical >= stack_pointer || value.bits > 64) {
                unsupported(item.location, "this variadic hidden register value");
                return;
            }
            if (item.must_tail && std::none_of(abi_->call_clobbers.begin(), abi_->call_clobbers.end(),
                [&](const std::string& name) { return physical_register(name) == *physical; })) {
                unsupported(item.location,
                    "[[musttail]] calls that pass arguments in registers the caller preserves");
                return;
            }
            implicit.emplace_back(gpr(*physical, value.bits), constant(value.bits, value.value));
        }
        for (const auto& placement : placements) {
            if (placement.piece->location.kind != LocationKind::Stack) continue;
            if (item.must_tail) {
                unsupported(item.location, "[[musttail]] calls with stack arguments");
                return;
            }
            // A promoted piece fills its carrier.
            const auto bits = placement.piece->promotion != AbiExtensionKind::None
                                  ? placement.piece->carrier_bits
                                  : placement.piece->value_bits;
            const auto bytes = (std::min<unsigned>(placement.source.mode.bits, bits) + 7U) / 8U;
            const auto address = Address::in_slot(
                *result_.outgoing_arguments,
                static_cast<std::int64_t>(placement.piece->location.stack_offset));
            auto instruction = target(bytes == 1   ? Opcode::Store8
                                      : bytes == 2 ? Opcode::Store16
                                      : bytes == 4 ? Opcode::Store32
                                                   : Opcode::Store64);
            instruction.operands.push_back(register_operand(placement.source));
            instruction.uses.push_back(placement.source);
            append_address(instruction, address);
            instruction.may_store = true;
            instruction.has_side_effects = true;
            emit(std::move(instruction));
        }
        if (callee) {
            if (callee->fixed_address) {
                const auto address = new_register(64);
                constant(address, *callee->fixed_address);
                call.operands.push_back(register_operand(address));
                call.uses.push_back(address);
                call.call_signature = item.call_signature;
            } else {
                call.operands.push_back(machine::SymbolOperand{callee->link_symbol, 0, true,
                                                               std::nullopt, callee->id});
                call.direct_callee = callee->id;
            }
        } else {
            const auto address = reg(item.operands.front());
            call.operands.push_back(register_operand(address));
            call.uses.push_back(address);
            call.call_signature = item.call_signature;
        }
        for (const auto& placement : placements) {
            if (placement.piece->location.kind != LocationKind::Register) continue;
            const auto physical = transport_register(placement.piece->location.reg, item.location);
            if (!physical) return;
            // The epilogue before a tail transfer restores the registers
            // the function's own ABI preserves.
            if (item.must_tail &&
                std::none_of(abi_->call_clobbers.begin(), abi_->call_clobbers.end(),
                             [&](const std::string& name) {
                                 return physical_register(name) == *physical;
                             })) {
                unsupported(item.location,
                            "[[musttail]] calls that pass arguments in registers the caller "
                            "preserves");
                return;
            }
            const auto destination = gpr(*physical, placement.source.mode.bits);
            move(destination, placement.source);
            call.uses.push_back(destination);
        }
        for (const auto& [destination, source] : implicit) {
            copy(destination, source);
            call.uses.push_back(destination);
        }
        append_clobbers(call, abi->call_clobbers);
        append_clobbers(call, signature->clobbers);
        // The result pieces' registers, which copies take after the call.
        std::vector<std::pair<Register, const ValuePiece*>> results;
        const bool aggregate_result = has_result(item) && aggregates_.contains(item.id.value);
        if (has_result(item) && held(item.id) && !item.must_tail) {
            if (layout.results.size() != 1) {
                unsupported(item.location, "results that the ABI returns in memory");
                return;
            }
            if (layout.results.front().indirect && !aggregate_result) {
                unsupported(item.location, "results that the ABI returns in memory");
                return;
            }
        }
        if (aggregate_result && !item.must_tail && layout.results.front().indirect) {
            // The callee writes the result to its slot.
        } else if (has_result(item) && held(item.id) && !item.must_tail) {
            const auto bits = aggregate_result ? 64U : chunks(item.id).front().mode.bits;
            for (const auto& piece : layout.results.front().pieces) {
                if (piece.location.kind != LocationKind::Register) {
                    unsupported(item.location, "results that the ABI returns in memory");
                    return;
                }
                const auto physical = transport_register(piece.location.reg, item.location);
                if (!physical) return;
                const auto view = gpr(*physical, std::min<unsigned>(bits, 64));
                call.defs.push_back(view);
                results.emplace_back(view, &piece);
            }
        }
        if (item.must_tail) {
            tail_call_ = true;
            if (std::holds_alternative<machine::RegisterOperand>(call.operands.front())) {
                using C = machine::OperandConstraint;
                call.constraints.push_back({C::Role::Use, 0, C::Kind::Subset, 0, {}});
            }
        }
        const auto [cached, inserted] = call_preservations_.try_emplace(abi->id.value);
        if (inserted) {
            const auto registers = allocation_register_file(subtarget_, options_, *abi);
            cached->second = preservation(registers, subtarget_, options_, *abi);
        }
        auto kept = cached->second;
        for (const auto& name : signature->clobbers) {
            if (auto unit = physical_register(name)) kept.preserved_bits[*unit] = 0;
        }
        for (std::size_t unit = 0; unit < kept.preserved_bits.size(); ++unit) {
            if (kept.preserved_bits[unit]) call.call_preserved_views.push_back(
                machine::Register::physical_register({static_cast<std::uint32_t>(unit)}, {kept.preserved_bits[unit]}));
        }
        emit(std::move(call));
        if (results.empty()) return;
        if (aggregate_result) {
            const auto slot = aggregates_.at(item.id.value);
            for (const auto& [physical, piece] : results) {
                const auto offset = piece->value_bit_offset / 8U;
                if (floating_piece(*piece, offset_alignment(offset))) {
                    const auto part = new_floating(piece->value_bits);
                    copy(part, gpr(physical.id, piece->value_bits));
                    store(part, Address::in_slot(slot, offset), piece->value_bits / 8U);
                    continue;
                }
                const auto part = new_register(64);
                move(part, gpr(physical.id, 64));
                store_piece(part, Address::in_slot(slot, offset), piece->value_bits,
                            offset_alignment(offset));
            }
            return;
        }
        const auto targets = chunks(item.id);
        if (targets.size() == 1 && results.size() == 1 &&
            results.front().second->value_bit_offset == 0) {
            move(targets.front(), results.front().first);
            return;
        }
        std::vector<std::pair<Register, const ValuePiece*>> parts;
        for (const auto& [physical, piece] : results) {
            const auto part = new_register(64);
            move(part, gpr(physical.id, 64));
            parts.emplace_back(part, piece);
        }
        compose(targets, parts);
    }

    // --- Terminators ---

    // Returns a record or array value: its pieces in the result registers,
    // or a copy at the addresses the caller passed, which an ABI that
    // returns the address takes back.
    bool return_aggregate(const mir::ManagedTerminator& terminator, Instruction& result) {
        if (layout_->results.size() != 1) return false;
        const auto& assignment = layout_->results.front();
        const auto slot = aggregates_.at(terminator.value->value);
        const auto type = value(*terminator.value).type;
        if (assignment.indirect) {
            for (const auto& [address, piece] : result_addresses_) {
                copy_bytes(Address::at(address), Address::in_slot(slot, piece->value_bit_offset / 8U),
                           (piece->indirect_value_bits + 7U) / 8U,
                           std::min(16U, aggregate_alignment(type)));
            }
            if (!assignment.indirect_result_reg.empty() && !result_addresses_.empty()) {
                if (const auto physical = physical_register(assignment.indirect_result_reg)) {
                    const auto destination = gpr(*physical, 64);
                    Instruction place;
                    place.kind = machine::InstructionKind::Copy;
                    place.defs = {destination};
                    place.uses = {result_addresses_.front().first};
                    emit(std::move(place));
                    result.uses.push_back(destination);
                }
            }
            return true;
        }
        std::vector<std::pair<Register, std::uint32_t>> placed;
        for (const auto& piece : assignment.pieces) {
            if (piece.location.kind != LocationKind::Register) {
                unsupported(terminator.location, "results that the ABI returns in memory");
                return false;
            }
            const auto physical = transport_register(piece.location.reg, terminator.location);
            if (!physical) return false;
            const auto offset = piece.value_bit_offset / 8U;
            placed.emplace_back(
                load_transported(Address::in_slot(slot, offset), piece, offset_alignment(offset)),
                *physical);
        }
        for (const auto& [source, physical] : placed) {
            const auto destination = gpr(physical, source.mode.bits);
            move(destination, source);
            result.uses.push_back(destination);
        }
        return true;
    }

    // Branches on one register (-fcompare-branch-fusion): cbz or cbnz on a
    // 32- or 64-bit value's equality with zero, tbz or tbnz on its sign bit
    // or on the one bit that a claimed and keeps, and tbnz on bit 0 of a
    // bool, which holds 0 or 1. Their operands precede the two targets.
    bool register_branch(mir::ValueId condition, Instruction& result) {
        if (!options_.compare_branch_fusion) return false;
        // A bit of an extension is a bit of its source: the same one, or
        // for a sign extension the source's sign bit.
        const auto on_bit = [&](mir::ValueId tested, unsigned bit, bool set) {
            bool is_signed = false;
            if (const auto source = extension_source(tested, is_signed)) {
                const auto from = bits_of(*source);
                if (bit < from) {
                    tested = *source;
                } else if (is_signed) {
                    tested = *source;
                    bit = from - 1U;
                }
            }
            const auto source = reg(tested);
            result.condition_predicate = machine_opcode(Opcode::BranchBit);
            result.operands = {register_operand(source), immediate_operand(bit),
                               immediate_operand(set ? 1U : 0U)};
            result.uses = {source};
            return true;
        };
        const auto on_zero = [&](Register tested, bool nonzero) {
            result.condition_predicate = machine_opcode(Opcode::BranchZero);
            result.operands = {register_operand(tested), immediate_operand(nonzero ? 1U : 0U)};
            result.uses = {tested};
            return true;
        };
        if (chains_.contains(condition.value)) return false;
        if (!fused_.contains(condition.value)) return on_bit(condition, 0, true);
        const auto& compare = value(condition);
        if (floating_operands(compare)) return false;
        auto holds = *comparison_condition(compare.binary);
        auto left = compare.operands[0];
        auto right = compare.operands[1];
        if (constant_of(left) && !constant_of(right)) {
            std::swap(left, right);
            holds = swapped(holds);
        }
        const auto known = constant_of(right);
        if (!known) return false;
        const auto bits = bits_of(left);
        const auto k = *known & low_mask(bits);
        const bool equality = holds == Condition::Eq || holds == Condition::Ne;
        if (folded_.contains(left.value)) {
            if (!equality || k != 0) return false;
            const auto& inner = value(left);
            if (inner.kind == mir::ValueKind::Cast) {
                const auto source = inner.operands[0];
                if (bits_of(source) < 32) return false;
                return on_zero(reg(source), holds == Condition::Ne);
            }
            if (!binary_is(left, mir::BinaryOperation::BitAnd)) return false;
            const auto [source, mask] = ordered_operands(inner);
            const auto m = constant_of(mask);
            if (!m || std::popcount(*m & low_mask(bits)) != 1) return false;
            return on_bit(source, static_cast<unsigned>(std::countr_zero(*m & low_mask(bits))),
                          holds == Condition::Ne);
        }
        // Unsigned x > 0 and x >= 1 test x != 0, and their inversions x == 0.
        if (bits >= 32 && ((k == 0 && (equality || holds == Condition::Hi || holds == Condition::Ls)) ||
                           (k == 1 && (holds == Condition::Hs || holds == Condition::Lo)))) {
            return on_zero(reg(left), holds == Condition::Ne || holds == Condition::Hi ||
                                          holds == Condition::Hs);
        }
        // x < 0 and x <= -1 test the sign bit, x >= 0 and x > -1 its clear.
        if ((k == 0 && (holds == Condition::Lt || holds == Condition::Ge)) ||
            (k == low_mask(bits) && (holds == Condition::Le || holds == Condition::Gt))) {
            return on_bit(left, bits - 1U, holds == Condition::Lt || holds == Condition::Le);
        }
        return false;
    }

    void lower_terminator(const mir::ManagedTerminator& terminator) {
        Instruction result;
        switch (terminator.kind) {
        case mir::TerminatorKind::Return:
            result.kind = machine::InstructionKind::Return;
            if (terminator.value && !tail_call_ &&
                aggregates_.contains(terminator.value->value)) {
                if (!return_aggregate(terminator, result)) return;
            } else if (terminator.value && !tail_call_) {
                if (!held(*terminator.value)) return;
                if (layout_->results.size() != 1 || layout_->results.front().indirect) {
                    unsupported(terminator.location, "results that the ABI returns in memory");
                    return;
                }
                auto parts = chunks(*terminator.value);
                // A floating value that the ABI splits travels as its bits.
                if (layout_->results.front().pieces.size() != 1) {
                    parts.front() = general(parts.front());
                }
                std::vector<std::pair<Register, std::uint32_t>> placed;
                for (const auto& piece : layout_->results.front().pieces) {
                    if (piece.location.kind != LocationKind::Register) {
                        unsupported(terminator.location, "results that the ABI returns in memory");
                        return;
                    }
                    const auto physical = transport_register(piece.location.reg, terminator.location);
                    if (!physical) return;
                    const auto source = piece_of(parts, piece);
                    if (!source) {
                        unsupported(terminator.location, "ABI pieces that straddle 64-bit halves");
                        return;
                    }
                    placed.emplace_back(extend_for_piece(*source, piece), *physical);
                }
                for (const auto& [source, physical] : placed) {
                    const auto destination = gpr(physical, source.mode.bits);
                    move(destination, source);
                    result.uses.push_back(destination);
                }
            }
            break;
        case mir::TerminatorKind::Branch:
            result.kind = machine::InstructionKind::Branch;
            result.operands.push_back(block_operand(terminator.successors.front().value));
            break;
        case mir::TerminatorKind::ConditionalBranch: {
            result.kind = machine::InstructionKind::ConditionalBranch;
            if (register_branch(*terminator.value, result)) {
                for (const auto successor : terminator.successors) {
                    result.operands.push_back(block_operand(successor.value));
                }
                break;
            }
            const auto condition = set_flags(*terminator.value);
            result.operands.push_back(immediate_operand(static_cast<std::uint64_t>(condition)));
            for (const auto successor : terminator.successors) {
                result.operands.push_back(block_operand(successor.value));
            }
            result.uses.push_back(flags_register());
            break;
        }
        case mir::TerminatorKind::IndirectBranch: {
            result.kind = machine::InstructionKind::IndirectBranch;
            const auto destination = reg(*terminator.value);
            result.operands.push_back(register_operand(destination));
            result.uses.push_back(destination);
            for (const auto successor : terminator.successors) {
                result.operands.push_back(block_operand(successor.value));
            }
            break;
        }
        case mir::TerminatorKind::Unreachable:
            result.kind = machine::InstructionKind::Unreachable;
            result.has_side_effects = true;
            break;
        case mir::TerminatorKind::Trap:
            result.kind = machine::InstructionKind::Trap;
            result.has_side_effects = true;
            break;
        case mir::TerminatorKind::None:
            diagnostics_.error(terminator.location,
                               "managed MIR block has no terminator during AArch64 selection");
            result.kind = machine::InstructionKind::Unreachable;
            break;
        }
        emit(std::move(result));
    }

    const hir::Module& hir_;
    const Subtarget& subtarget_;
    const TargetInfo& target_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    SelectedFunction result_;
    const mir::ManagedFunction* source_{};
    const AbiEntry* abi_{};
    std::unordered_map<std::uint32_t, native::CallPreservation> call_preservations_;
    std::optional<SignatureLayout> layout_;
    std::optional<machine::StackSlotId> variadic_save_;
    std::vector<std::optional<Register>> registers_;
    std::vector<std::uint32_t> uses_;
    std::vector<std::uint32_t> value_blocks_;
    std::unordered_set<std::uint32_t> fused_;
    // Conditions that compare a chain of comparisons, by value, and the
    // values that such chains emit.
    std::unordered_map<std::uint32_t, Chain> chains_;
    std::unordered_set<std::uint32_t> chained_;
    // Operations that their user's instruction computes, and the calls
    // before each value in its block.
    std::unordered_set<std::uint32_t> folded_;
    std::vector<std::uint32_t> calls_;
    // Narrow loads that define the extension that is their only use, and
    // those extensions.
    std::unordered_map<std::uint32_t, mir::ValueId> extended_loads_;
    std::unordered_set<std::uint32_t> load_extensions_;
    // The low and high halves of each 128-bit integer.
    std::unordered_map<std::uint32_t, std::pair<Register, Register>> wide_;
    // General registers that hold the bits of a floating register, by id.
    std::unordered_map<std::uint32_t, Register> floating_bits_;
    // The frame slot of each record or array value.
    std::unordered_map<std::uint32_t, machine::StackSlotId> aggregates_;
    // The incoming addresses of the function's result in memory.
    std::vector<std::pair<Register, const ValuePiece*>> result_addresses_;
    // Slot addresses that the entry computes, after its captures.
    std::unordered_map<std::uint32_t, Register> entry_addresses_;
    std::vector<Instruction> entry_code_;
    struct PhiCopy {
        Register source;
        machine::StackSlotId temporary;
        machine::StackSlotId destination;
        std::uint32_t size{};
    };
    std::vector<PhiCopy> pending_phi_copies_;
    std::unordered_set<std::string> reported_;
    // Captures of incoming registers, which start the entry block.
    std::vector<Instruction> captures_;
    machine::Block* block_{};
    SourceLocation location_;
    std::optional<mir::InlineSiteId> site_;
    // The block makes a [[musttail]] call: the return after it transfers
    // nothing more.
    bool tail_call_{};
};

} // namespace

bool reaches_through_got(const hir::Module& module, const CompilerOptions& options,
                         const machine::SymbolOperand& symbol) {
    if (!options.position_independent) return false;
    if (symbol.label && !module.labels.at(symbol.label->value).is_global) return false;
    if (symbol.function) return preemptible(module.function(*symbol.function), options);
    if (symbol.object) return preemptible(module.object(*symbol.object), options);
    return false;
}

std::vector<SelectedFunction> select_module(const mir::ManagedModule& managed,
                                            const hir::Module& hir_module,
                                            const Subtarget& subtarget,
                                            const CompilerOptions& options,
                                            Diagnostics& diagnostics) {
    std::vector<SelectedFunction> result;
    Selector selector(hir_module, subtarget, options, diagnostics);
    for (const auto& function : managed.functions) {
        if (auto selected = selector.select(function)) result.push_back(std::move(*selected));
    }
    return result;
}

} // namespace cross::aarch64
