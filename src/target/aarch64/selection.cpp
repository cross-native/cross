// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/aarch64/selection.hpp"
#include "target/tail_transport.hpp"
#include "backend/native/tls.hpp"

#include "backend/native/function_jobs.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_carry.hpp"
#include "middle/mir_transform.hpp"
#include "middle/mir_profile.hpp"
#include "target/aarch64/abi.hpp"
#include "target/aarch64/atomic.hpp"
#include "target/aarch64/costs.hpp"
#include "target/aarch64/final_words.hpp"
#include "target/aarch64/frame.hpp"
#include "target/aarch64/machine.hpp"
#include "target/operand_encoders.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <ranges>
#include <set>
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

// Use the same 4 KiB window for every width. The signed unscaled range
// lets neighbours on either side of a page boundary use the same base,
// including pairs whose first element precedes it.
std::int64_t address_bias(std::int64_t offset, unsigned bytes) {
    constexpr std::int64_t limit = max_arithmetic_immediate;
    if (offset < -limit - 256 || offset > limit + 4095 * bytes) return 0;
    const auto bias = std::min(limit, (offset + 256) & ~std::int64_t{4095});
    return encodable_memory_offset(offset - bias, bytes) ? bias : 0;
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
        sibling_access_.reset();
        reported_.clear();
        large_copies_ = false;
        value_blocks_.clear();
        captures_.clear();
        incoming_units_.clear();
        track_tail_inputs_ = std::ranges::any_of(source.values, &mir::ManagedValue::must_tail);
        hard_slots_.clear();
        wide_.clear();
        vector_parts_.clear();
        quad_transfer_.reset();
        floating_bits_.clear();
        record_captures_ = mir::record_result_captures(source);
        aggregates_.clear();
        result_addresses_.clear();
        entry_addresses_.clear();
        entry_code_.clear();
        pending_phi_copies_.clear();
        variadic_save_.reset();
        carried_.clear();
        pooled_.clear();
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
        layout_ = classify_function(hir_, entity, subtarget_, *abi_, &parameter_outputs_);
        if (!layout_) {
            diagnostics_.error(source.location,
                               "the AArch64 ABI '" + abi_->canonical_name +
                                   "' cannot place this function's parameters and result");
            return std::nullopt;
        }
        result_.result_registers = result_registers(*layout_);
        popped_bytes_ = !parameter_outputs_.empty() && hir::call_signature(hir_, entity.id, std::nullopt)->stack_cleanup == "callee"
            ? layout_->call.outgoing_area_size : 0;
        count_uses();
        create_slots();
        if (!entity.naked) capture_result_addresses();
        create_registers();
        prepare_returned_cells();
        if (!entity.naked) machine::share_frame_slots(function, mir::slot_conflicts(source, hir_, options_.stack_reuse));
        carry_steps_ = {};
        if (!entity.naked && options_.machine_combine &&
            options_.optimize_for == OptimizationGoal::Speed) {
            carry_steps_ = mir::recognize_carry_steps(source, hir_, subtarget_,
                [](const Subtarget& subtarget, unsigned bits, bool subtract) {
                    if (bits != 8 && bits != 16 && bits != 32 && bits != 64) return false;
                    const auto cost = find_instruction_cost(subtarget.target(), subtract ? "sbcs" : "adcs");
                    // Narrow source operations include the promotions and
                    // truncations of the two wrapping arithmetic results.
                    const auto setup = bits >= 32 ? 2U : subtract ? 6U : 7U;
                    const auto original = bits >= 32 ? 7U : 10U;
                    return cost && subtarget.has_instruction(*cost) && subtarget.latency(*cost) + setup < original;
                }, carry_preserving_value);
        }
        accesses_.reset();
        if (!entity.naked && options_.peephole2 && options_.register_allocation) {
            accesses_.emplace(source, hir_, target_, nullptr,
                             machine::frame_slot_alias_roots(function, source.slots.size()));
        }
        find_fused_comparisons();
        find_folds();
        find_compare_chains();
        find_vector_reductions();
        find_lane_accesses();
        find_store_bases(entity.naked);
        native::DebugBindingSelection debug(source, function);
        debug_selection_ = debug.active() ? &debug : nullptr;
        for (const auto& block : source.blocks) lower_block(block);
        for (const auto id : forwarded_returns_) {
            auto& head = function.blocks[id.value];
            native::detach_return_edge(head, function.blocks[head.successors.front().value],
                [](const auto& instruction) { return instruction.opcode == Opcode::Phi; });
        }
        forwarded_returns_.clear();
        debug_selection_ = nullptr;
        debug.finish(hir_, subtarget_.target(), [&](mir::ValueId id) -> std::optional<Register> {
            if (id.value >= registers_.size() || !registers_[id.value]) return std::nullopt;
            return *registers_[id.value];
        }, [&](unsigned parameter, std::uint64_t bytes) -> std::optional<Register> {
            const auto* piece = native::debug_entry_piece(&layout_->call, parameter, bytes);
            if (!piece) return {};
            const auto physical = physical_register(piece->location.reg);
            if (!physical) return {};
            return Register::physical_register({*physical}, machine::IntegerMode{piece->carrier_bits});
        });
        for (const auto& label : source.labels) {
            function.labels.push_back({label.label, {label.block.value}});
        }
        expose_indirect_phi_edges();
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
        if (large_copies_) expand_record_copy_loops();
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
        if (vector_part_) {
            if (const auto padded = padded_inputs_.find(id.value); padded != padded_inputs_.end())
                return padded->second;
        }
        if (const auto found = vector_parts_.find(id.value); found != vector_parts_.end()) {
            if (vector_part_) return found->second.at(*vector_part_);
            if (found->second.front().mode.bits < 128) return found->second.front();
        }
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
    // load defines it (find_folds) or the value has no register, as a
    // comparison that cset sets as the extension.
    std::optional<mir::ValueId> extension_source(mir::ValueId id, bool& is_signed) const {
        const auto& cast = value(id);
        if (cast.kind != mir::ValueKind::Cast ||
            (cast.cast != mir::CastOperation::ZeroExtend && cast.cast != mir::CastOperation::SignExtend) ||
            load_extensions_.contains(id.value) || !held(cast.operands[0]) || claimed(cast.operands[0])) {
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

    void read_stack_pointer(Register to) {
        auto read = target(Opcode::ReadStackPointer);
        read.defs = {to};
        read.uses = {gpr(stack_pointer, 64)};
        read.has_side_effects = true;
        emit(std::move(read));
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

    bool soft_quad(hir::TypeId type) const {
        return !subtarget_.has_feature("fp") && is_floating(hir_, type) &&
               type_bits(hir_, type) == 128;
    }

    // An f32 or f64 value; fptr is f64 on AArch64.
    bool floating_scalar(hir::TypeId type) const {
        if (!is_floating(hir_, type)) return false;
        const auto bits = type_bits(hir_, type);
        return bits == 32 || bits == 64;
    }

    // A fixed source vector, or the lanes of one packed instruction.
    struct VectorShape {
        unsigned bits{};
        unsigned element_bits{};
        unsigned lanes{};
        bool floating{};
        // Its index in vector_arrangements, and that of the bytes of its
        // width, which bitwise operations name.
        [[nodiscard]] unsigned arrangement() const {
            return 2U * static_cast<unsigned>(std::countr_zero(element_bits / 8U)) +
                   (bits == 128 ? 1U : 0U);
        }
        [[nodiscard]] unsigned bytes() const { return bits == 128 ? 1U : 0U; }
    };

    std::optional<VectorShape> full_vector_shape(hir::TypeId type) const {
        if (!is_vector(hir_, type)) return std::nullopt;
        const auto& entry = hir_.type(type);
        if (!entry.element || entry.scalable || entry.lanes == 0) return std::nullopt;
        const auto& element = hir_.type(*entry.element);
        const auto element_bits = type_bits(hir_, *entry.element);
        const bool floating = floating_scalar(*entry.element);
        const bool integer = element.kind == hir::Type::Kind::Builtin && !floating &&
                             element.builtin != BuiltinType::Bool &&
                             element.builtin != BuiltinType::Label &&
                             is_general_scalar(hir_, *entry.element);
        const auto bits = type_bits(hir_, type);
        // Wide integer lanes reach selection as opaque pairs of words.
        if (wide_integer(*entry.element) && bits != 0)
            return VectorShape{bits, 64, bits / 64, false};
        if ((!floating && !integer) || bits == 0 || element_bits > 64) return std::nullopt;
        return VectorShape{bits, element_bits, static_cast<unsigned>(entry.lanes), floating};
    }

    std::optional<VectorShape> vector_shape(hir::TypeId type) const {
        auto shape = full_vector_shape(type);
        if (!shape || ((shape->bits == 64 || shape->bits == 128) && shape->lanes >= 2)) return shape;
        if (!vector_part_) return std::nullopt;
        shape->bits = 128;
        shape->lanes = 128 / shape->element_bits;
        return shape;
    }

    std::optional<VectorShape> shape_of(mir::ValueId id) const { return vector_shape(value(id).type); }

    // Whether `item` computes or reads a vector, other than through the
    // memory, call, and PHI paths that every value takes.
    bool vector_operation(const mir::ManagedValue& item) const {
        using mir::ValueKind;
        switch (item.kind) {
        case ValueKind::Unary:
        case ValueKind::Binary:
        case ValueKind::Cast:
        case ValueKind::Select:
        case ValueKind::Splat:
        case ValueKind::ExtractElement:
        case ValueKind::InsertElement:
        case ValueKind::Intrinsic:
            return is_vector(hir_, item.type) ||
                   std::any_of(item.operands.begin(), item.operands.end(),
                               [&](mir::ValueId operand) { return is_vector(hir_, value(operand).type); });
        default: return false;
        }
    }

    // Why the backend cannot hold a value of `type`, or empty.
    std::string_view unsupported_type(hir::TypeId type) const {
        if (is_void(hir_, type) || is_general_scalar(hir_, type) || wide_integer(type)) return {};
        if (is_floating(hir_, type)) {
            if (type_bits(hir_, type) == 80) return "f80 values";
            return {};
        }
        if (is_vector(hir_, type)) {
            if (!full_vector_shape(type)) {
                return "vectors other than fixed vectors of 8- to 128-bit integer, f32, or f64 lanes";
            }
            if (!subtarget_.has_feature("simd")) return "vector values without the simd extension";
            return {};
        }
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
        phi_addresses_.clear();
        pair_bases_.clear();
        const auto use = [&](mir::ValueId id) {
            if (id.value < uses_.size()) ++uses_[id.value];
        };
        for (const auto& item : source_->values) {
            for (const auto operand : item.operands) use(operand);
            for (const auto& argument : item.call_arguments) {
                if (argument.value) use(*argument.value);
            }
            for (const auto& incoming : item.incoming) {
                use(incoming.value);
                const auto id = through_casts(incoming.value);
                if (value(id).kind == mir::ValueKind::IndexedAddress)
                    phi_addresses_.insert(id.value);
            }
        }
        for (const auto& block : source_->blocks) {
            if (block.terminator.value && !naked_jump(block.terminator)) use(*block.terminator.value);
        }
    }

    void naked_tail_inputs(const hir::Function& callee, SourceLocation location, Instruction& jump) {
        const auto* abi = abi_model(callee.abi);
        const auto signature = hir::call_signature(hir_, callee.id, {});
        const auto layout = abi ? classify_function(hir_, callee, subtarget_, *abi) : std::nullopt;
        if (!signature || !layout) {
            diagnostics_.error(location, "cannot classify the naked tail callee's interface");
            return;
        }
        if (const auto hidden = naked_tail_hidden_input(layout->call); !hidden.empty()) {
            diagnostics_.error(location, "musttail in a naked function cannot supply the implicit ABI "
                                         "value in '" + std::string(hidden) + "'");
            return;
        }
        const auto popped = hir::manual_interface(*signature) && signature->stack_cleanup == "callee"
            ? layout->call.outgoing_area_size : 0;
        if (const auto failure = tail_stack_failure(*abi_, layout_->call, popped_bytes_, *abi, layout->call, popped);
            !failure.empty()) {
            diagnostics_.error(location, "musttail in a naked function cannot reach '" + callee.source_name +
                                         "': " + std::string(failure));
            return;
        }
        const auto& caller = hir_.function(source_->source);
        const auto separate = [&](const hir::Function& f) {
            return f.mergeable || (!f.section && own_section(f, options_));
        };
        // A branch to a replaceable symbol or across independently placed
        // sections can go through a PLT entry or a range-extension veneer.
        const bool veneer = !callee.definition || callee.weak ||
            (callee.visibility == hir::SymbolVisibility::Default && preemptible(callee, options_)) ||
            (options_.code_model != CodeModel::Tiny && caller.id != callee.id &&
             (caller.section != callee.section || separate(caller) || separate(callee)));
        for (const auto& arg : layout->call.arguments) {
            for (const auto& piece : arg.pieces) {
                if (piece.location.kind != LocationKind::Register) continue;
                if (const auto unit = physical_register(piece.location.reg)) {
                    if (veneer && (*unit == 16 || *unit == 17)) {
                        diagnostics_.error(location, "naked musttail argument in x" + std::to_string(*unit) +
                            " may be overwritten by a linker veneer or PLT entry");
                        return;
                    }
                    jump.uses.push_back(gpr(*unit, piece.value_bits));
                }
            }
        }
    }

    // The callee of a naked body's musttail, which the body jumps to by name.
    const hir::Function* naked_jump(const mir::ManagedTerminator& terminator) const {
        if (terminator.kind != mir::TerminatorKind::IndirectBranch || !terminator.successors.empty() ||
            !terminator.value || !hir_.function(source_->source).naked) return nullptr;
        const auto& address = source_->values[terminator.value->value];
        return address.kind == mir::ValueKind::FunctionAddress && address.callee
                   ? &hir_.function(*address.callee) : nullptr;
    }

    bool has_result(const mir::ManagedValue& item) const {
        if (is_void(hir_, item.type) || item.parameter_unused || item.register_record_result() ||
            item.kind == mir::ValueKind::RecordPieces ||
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
            if (const auto shape = full_vector_shape(item.type); shape && !vector_shape(item.type)) {
                auto& parts = vector_parts_[item.id.value];
                if (shape->lanes == 1) {
                    parts.push_back(shape->floating ? new_floating(shape->bits) : new_register(shape->bits));
                    continue;
                }
                for (unsigned part = 0; part <= (shape->bits - 1) / 128; ++part)
                    parts.push_back(new_floating(128));
                continue;
            }
            if (wide_integer(item.type) || soft_quad(item.type)) {
                const auto low = new_register(64);
                wide_.emplace(item.id.value, std::pair{low, new_register(64)});
                continue;
            }
            if (is_floating(hir_, item.type) && type_bits(hir_, item.type) == 128 &&
                !subtarget_.has_feature("simd") && !quad_transfer_) {
                quad_transfer_ = temporary_slot(16, 16, "$quad.transfer", item.location);
            }
            if (is_aggregate(hir_, item.type)) {
                aggregates_.emplace(item.id.value,
                                    temporary_slot(aggregate_bytes(item.type), std::max(16U, aggregate_alignment(item.type)),
                                                   "$aggregate." + std::to_string(item.id.value),
                                                   item.location));
                continue;
            }
            registers_[item.id.value] = (subtarget_.has_feature("fp") && is_floating(hir_, item.type)) ||
                                        is_vector(hir_, item.type)
                                            ? new_floating(type_bits(hir_, item.type))
                                            : new_register(type_bits(hir_, item.type));
        }
    }

    bool held(mir::ValueId id) const {
        return registers_[id.value].has_value() || wide_.contains(id.value) || vector_parts_.contains(id.value) ||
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

    Address distant_address(Register base, std::int64_t offset, unsigned bytes) {
        const auto bias = options_.combine_addresses ? address_bias(offset, bytes) : 0;
        const auto sum = new_register(64);
        add_offset(sum, base, bias ? bias : offset);
        return Address::at(sum, bias ? offset - bias : 0);
    }

    // `address` plus `delta`, in a form that reaches an access of `bytes`.
    Address advanced(const Address& address, std::int64_t delta, unsigned bytes) {
        switch (address.kind) {
        case Address::Kind::Slot: return Address::in_slot(address.slot, address.offset + delta);
        case Address::Kind::Base: {
            const auto offset = address.offset + delta;
            if (encodable_memory_offset(offset, bytes)) return Address::at(address.base, offset);
            return distant_address(address.base, offset, bytes);
        }
        case Address::Kind::Indexed: {
            const auto sum = new_register(64);
            if (address.extend != IndexExtend::None) {
                define(Opcode::AddExtended, sum, {address.base, address.index},
                       {address.shift, static_cast<std::uint64_t>(address.extend == IndexExtend::Signed
                                                                    ? Extend::Sxtw : Extend::Uxtw)});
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

    // The largest access of at most `limit` bytes that `alignment` allows.
    static unsigned chunk_bytes(std::uint64_t remaining, unsigned alignment, unsigned limit = 8) {
        unsigned bytes = limit;
        while (bytes > 1 && (bytes > remaining || bytes > alignment)) bytes /= 2;
        return bytes;
    }

    // Copies `size` bytes in accesses of up to 16 bytes, a q register's,
    // at any alignment, or under -mstrict-align at what both addresses'
    // `alignment` allows.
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
        const bool strict = resolved_bool(options_, "m.strict-align");
        const unsigned limit = subtarget_.has_feature("simd") ? 16U : 8U;
        std::uint64_t offset = 0;
        if (size > large_record_copy_threshold) {
            const auto bytes = chunk_bytes(size, strict ? alignment : limit, limit);
            const auto count = size / bytes;
            auto loop = target(Opcode::RecordCopyLoop);
            loop.uses = {address_register(destination), address_register(source)};
            loop.operands = {immediate_operand(bytes), immediate_operand(count)};
            loop.may_load = loop.may_store = loop.has_side_effects = true;
            emit(std::move(loop));
            large_copies_ = true;
            offset = count * bytes;
        }
        for (; offset < size;) {
            const auto bytes = chunk_bytes(size - offset, strict ? alignment : limit, limit);
            const auto data = bytes == 16 ? new_floating(128) : new_register(bytes * 8U > 32 ? 64 : 32);
            load_bytes(data, advanced(source, static_cast<std::int64_t>(offset), bytes), bytes,
                       false, false);
            store(data, advanced(destination, static_cast<std::int64_t>(offset), bytes), bytes);
            offset += bytes;
        }
    }

    // The copy can occur during entry capture as well as in a selected
    // MIR block. Split the complete machine CFG after both are placed.
    void expand_record_copy_loops() {
        using Id = machine::BlockId;
        using Kind = machine::InstructionKind;
        auto& function = result_.function;
        unsigned next_block = 0;
        for (const auto& block : function.blocks) next_block = std::max(next_block, block.id.value + 1U);
        for (std::size_t index = 0; index < function.blocks.size(); ++index) {
            auto& before = function.blocks[index];
            const auto copy = std::ranges::find_if(before.instructions,
                [](const auto& instruction) { return instruction.opcode == Opcode::RecordCopyLoop; });
            if (copy == before.instructions.end()) continue;
            const auto item = *copy;
            const auto before_id = before.id;
            const Id loop_id{next_block++};
            const Id done_id{next_block++};
            machine::Block loop, done;
            loop.id = loop_id;
            done.id = done_id;
            for (auto* block : {&loop, &done}) {
                block->location = item.location;
                block->reachable = before.reachable;
                block->origins = before.origins;
            }
            done.successors = std::move(before.successors);
            done.instructions.assign(std::make_move_iterator(copy + 1),
                                     std::make_move_iterator(before.instructions.end()));
            before.instructions.erase(copy, before.instructions.end());

            // The continuation inherits all old outgoing edges, including
            // any backedge into the block that contains the copy.
            for (const auto successor : done.successors) {
                auto& target = *std::ranges::find(function.blocks, successor, &machine::Block::id);
                std::ranges::replace(target.predecessors, before_id, done_id);
                for (auto& instruction : target.instructions) {
                    if (instruction.opcode != Opcode::Phi) continue;
                    for (auto& operand : instruction.operands) {
                        if (auto* edge = std::get_if<machine::BlockOperand>(&operand);
                            edge && edge->target == before_id) edge->target = done_id;
                    }
                }
            }
            done.predecessors = {loop_id};
            loop.predecessors = {before_id, loop_id};
            loop.successors = {loop_id, done_id};
            before.successors = {loop_id};
            location_ = item.location;
            site_ = item.inline_site;
            const auto bytes = static_cast<unsigned>(
                std::get<machine::ImmediateOperand>(item.operands[0]).value);
            const auto count = std::get<machine::ImmediateOperand>(item.operands[1]).value;
            const auto current = new_register(64);
            const auto next = new_register(64);
            block_ = &before;
            const auto first = constant(64, 0);
            const auto end = constant(64, count);
            Instruction enter;
            enter.kind = Kind::Branch;
            enter.operands = {block_operand(loop_id.value)};
            emit(std::move(enter));
            block_ = &loop;
            auto phi = target(Opcode::Phi);
            phi.defs = {current};
            phi.uses = {first, next};
            phi.operands = {block_operand(before_id.value), register_operand(first),
                            block_operand(loop_id.value), register_operand(next)};
            emit(std::move(phi));
            const auto shift = static_cast<unsigned>(std::countr_zero(bytes));
            const auto data = bytes == 16 ? new_floating(128) : new_register(bytes > 4 ? 64 : 32);
            load_bytes(data, Address::indexed(item.uses[1], current, shift), bytes, false, false);
            store(data, Address::indexed(item.uses[0], current, shift), bytes);
            define(Opcode::AddImmediate, next, {current}, {1});
            define(Opcode::Cmp, flags_register(), {next, end});
            Instruction repeat;
            repeat.kind = Kind::ConditionalBranch;
            repeat.uses = {flags_register()};
            repeat.operands = {immediate_operand(static_cast<unsigned>(Condition::Ne)),
                               block_operand(loop_id.value), block_operand(done_id.value)};
            emit(std::move(repeat));
            const auto position = std::ranges::find(function.layout, before_id);
            function.layout.insert(position + 1, {loop_id, done_id});
            function.blocks.push_back(std::move(loop));
            function.blocks.push_back(std::move(done));
        }
        block_ = nullptr;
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
    void store_piece(Register data, const Address& address, unsigned bits, unsigned alignment,
                     bool is_volatile = false) {
        const auto total = (bits + 7U) / 8U;
        for (unsigned offset = 0; offset < total;) {
            const auto bytes = chunk_bytes(total - offset, alignment);
            const auto part =
                offset == 0 ? data : compute(Opcode::LsrImmediate, 64, {data}, {offset * 8U});
            store(part, advanced(address, offset, bytes), bytes, bytes, is_volatile);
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
    // 128-bit value carried in general registers.
    std::vector<Register> chunks(mir::ValueId id) {
        if (const auto found = vector_parts_.find(id.value); found != vector_parts_.end()) return found->second;
        if (const auto found = wide_.find(id.value); found != wide_.end()) {
            return {found->second.first, found->second.second};
        }
        return {reg(id)};
    }

    bool vector_register_pieces(mir::ValueId id, const auto& assignment) const {
        if (assignment.indirect || !vector_parts_.contains(id.value)) return false;
        if constexpr (requires { assignment.shadows; })
            if (!assignment.shadows.empty()) return false;
        const auto bits = bits_of(id);
        return !assignment.pieces.empty() && std::ranges::all_of(assignment.pieces, [&](const ValuePiece& piece) {
            const auto offset = piece.value_bit_offset;
            const auto unit = physical_register(piece.location.reg);
            return piece.location.kind == LocationKind::Register && unit && (vector_register(*unit) ||
                   (vector_parts_.at(id.value).front().mode.bits < 128 && *unit < stack_pointer)) &&
                   offset < bits && offset % 128 == 0 && piece.value_bits == std::min(128U, bits - offset);
        });
    }

    // The register that holds ABI piece `piece` of a value with `parts`:
    // its bits shifted down to bit 0; the bits above them are unspecified.
    std::optional<Register> piece_of(const std::vector<Register>& parts, const ValuePiece& piece) {
        // A vector travels whole, or as lanes of its pieces' width.
        if (parts.size() == 1 && floating_register(parts.front()) && parts.front().mode.bits == 128) {
            if (piece.value_bit_offset == 0 && piece.value_bits == 128) return parts.front();
            const std::uint64_t bits = piece.value_bits;
            if ((bits != 8 && bits != 16 && bits != 32 && bits != 64) || piece.value_bit_offset % bits != 0) {
                return std::nullopt;
            }
            return compute(Opcode::VectorExtract, operation_bits(static_cast<unsigned>(bits)), {parts.front()},
                           {piece.value_bit_offset / bits, bits});
        }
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
        // A vector from pieces: each the lane of its width at its offset.
        if (targets.size() == 1 && floating_register(targets.front()) && targets.front().mode.bits == 128) {
            auto current = new_floating(128);
            define(Opcode::VectorMovi, current, {}, {0, 1});
            for (std::size_t index = 0; index < parts.size(); ++index) {
                const auto& [source, piece] = parts[index];
                const std::uint64_t bits = piece->value_bits;
                if ((bits != 8 && bits != 16 && bits != 32 && bits != 64) || piece->value_bit_offset % bits != 0) {
                    unsupported(location_, "vectors in ABI pieces that are not lanes");
                    return;
                }
                const auto next = index + 1 == parts.size() ? targets.front() : new_floating(128);
                if (floating_register(source)) {
                    define(Opcode::VectorInsertLane, next, {current, source},
                           {piece->value_bit_offset / bits, 0, bits});
                } else {
                    define(Opcode::VectorInsert, next, {current, source}, {piece->value_bit_offset / bits, bits});
                }
                current = next;
            }
            return;
        }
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
            const auto size = hir::layout_size(hir_, slot.type, target_).value_or(0);
            target.alignment = std::max(
                {static_cast<unsigned>(hir::layout_alignment(hir_, slot.type, target_).value_or(1)),
                 static_cast<unsigned>(hir::natural_alignment(hir_, slot.type, target_).value_or(1)),
                 slot.minimum_alignment, 1U});
            // An object aligned beyond the stack sits at the slot's address
            // rounded up, within the room the rounding needs.
            std::uint32_t padding = 0;
            if (slot.rounded_alignment) {
                target.alignment = function.frame.stack_alignment;
                padding = slot.rounded_alignment - target.alignment;
            }
            if (size > max_frame_offset || padding > max_frame_offset - size) {
                unsupported(slot.location, "stack objects outside the signed 32-bit offset range");
                target.size = 1;
            } else {
                target.size = static_cast<std::uint32_t>(size + padding);
            }
            target.location = slot.location;
            target.name = slot.name;
            if (target.size == 0) {
                unsupported(slot.location, "stack objects without a fixed size");
                target.size = 1;
            }
            if (const auto location = manual_register(slot.physical_location)) {
                const auto unit = physical_register(*location);
                const auto* view = find_register(target_, *location);
                if (!unit || (!hir_.function(source_->source).naked && !(view && view->managed_read_only()))) {
                    unsupported(slot.location, "register-bound local objects outside a naked function");
                } else {
                    hard_slots_.emplace(slot.id.value, gpr(*unit, type_bits(hir_, slot.type)));
                    target.elided = true;
                }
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
            incoming_units_.emplace(address.id, *physical);
            result_addresses_.emplace_back(address, &piece);
        }
        if (!result.indirect_result_reg.empty()) {
            if (const auto physical = physical_register(result.indirect_result_reg)) {
                result_.result_registers.push_back(*physical);
            }
        }
    }

    machine::StackSlotId outgoing_slot(std::uint32_t size, unsigned alignment) {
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
        slot.alignment = std::max(slot.alignment, alignment);
        function.frame.outgoing_argument_alignment = slot.alignment;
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

    // The comparisons of an or (`any`) or an and in emission order.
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
        materialized_chains_.clear();
        const auto chain_of = [&](mir::ValueId condition, std::uint32_t block,
                                  bool materialized = false) -> std::optional<Chain> {
            const auto& top = value(condition);
            if (carry_steps_.suppressed.contains(condition.value) || top.kind != mir::ValueKind::Binary ||
                (top.binary != mir::BinaryOperation::BitOr && top.binary != mir::BinaryOperation::BitAnd) ||
                bits_of(condition) > 8 || block_of(condition) != block ||
                (materialized ? uses_[condition.value] < 2 : uses_[condition.value] != 1) ||
                fused_.contains(condition.value) || folded_.contains(condition.value) ||
                chained_.contains(condition.value)) {
                return std::nullopt;
            }
            Chain chain{top.binary == mir::BinaryOperation::BitOr, {}};
            std::optional<std::size_t> first;
            std::vector<mir::ValueId> inner;
            const auto alone = [&](mir::ValueId id) {
                return uses_[id.value] == 1 && block_of(id) == block && !fused_.contains(id.value) &&
                       !folded_.contains(id.value);
            };
            const auto limit = materialized ? options_.if_conversion_limit : 4U;
            std::vector<std::pair<mir::ValueId, unsigned>> pending{{condition, 0}};
            unsigned depth = 0;
            while (!pending.empty()) {
                const auto [id, level] = pending.back();
                pending.pop_back();
                const auto& item = value(id);
                if (item.kind == mir::ValueKind::Binary && item.binary == top.binary) {
                    if (id != condition && !alone(id)) return std::nullopt;
                    inner.push_back(id);
                    // Left operands come first.
                    pending.emplace_back(item.operands[1], level + 1);
                    pending.emplace_back(item.operands[0], level + 1);
                    continue;
                }
                if (item.kind != mir::ValueKind::Binary || !comparison_condition(item.binary) ||
                    item.operands.size() != 2 || !compared_type(value(item.operands[0]).type) ||
                    !alone(id) || !held(item.operands[0]) || !held(item.operands[1]) ||
                    mir::traps_where_speculated(item, *source_, hir_, options_.floating_environment) ||
                    chain.comparisons.size() == limit) {
                    return std::nullopt;
                }
                if (materialized && (floating_operands(item) || bits_of(item.operands[0]) < 32))
                    return std::nullopt;
                depth = std::max(depth, level);
                // Only the unconditional compare can absorb a mask, sum or cast.
                if (folded_.contains(item.operands[0].value) || folded_.contains(item.operands[1].value)) {
                    if (first) return std::nullopt;
                    first = chain.comparisons.size();
                }
                chain.comparisons.push_back(id);
            }
            if (chain.comparisons.size() < 2) return std::nullopt;
            if (materialized) {
                // Each conditional compare takes the place of one CSET
                // and one logical operation. Keep the parallel form when
                // the serialization would lengthen the result path.
                using I = aarch64::Instruction;
                const auto logic = chain.any ? I::Orr : I::And;
                if ((chain.comparisons.size() - 1) * subtarget_.latency(I::Ccmp) >
                    depth * subtarget_.latency(logic)) return std::nullopt;
            }
            if (first) std::swap(chain.comparisons.front(), chain.comparisons[*first]);
            for (const auto id : inner)
                if (!materialized || id != condition) chained_.insert(id.value);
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
            if (options_.machine_combine && options_.compare_select_fusion &&
                options_.optimize_for == OptimizationGoal::Speed) {
                for (auto at = block.values.rbegin(); at != block.values.rend(); ++at) {
                    if (auto chain = chain_of(*at, block.id.value, true))
                        materialized_chains_.emplace(at->value, std::move(*chain));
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
    struct WideningProduct {
        mir::ValueId left, right;
        bool sign;
    };

    std::optional<WideningProduct> widening_product(const mir::ManagedValue& item) const {
        if (options_.optimize_for != OptimizationGoal::Speed || !options_.machine_combine ||
            item.kind != mir::ValueKind::Binary || item.binary != mir::BinaryOperation::Multiply)
            return {};
        const auto shape = vector_shape(item.type);
        if (!shape || shape->floating || shape->bits != 128) return {};
        const auto& left = value(item.operands[0]);
        const auto& right = value(item.operands[1]);
        if (left.kind != mir::ValueKind::Cast || right.kind != mir::ValueKind::Cast ||
            left.cast != right.cast || (left.cast != mir::CastOperation::SignExtend &&
            left.cast != mir::CastOperation::ZeroExtend)) return {};
        for (const auto operand : {left.operands[0], right.operands[0]}) {
            const auto narrow = shape_of(operand);
            if (!narrow || narrow->floating || narrow->bits != 64 ||
                narrow->lanes != shape->lanes || !held(operand)) return {};
        }
        return WideningProduct{left.operands[0], right.operands[0], left.cast == mir::CastOperation::SignExtend};
    }

    void find_folds() {
        folded_.clear();
        halfword_reversals_.clear();
        fields_.clear();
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
                if (carry_steps_.suppressed.contains(at->value) || carry_steps_.steps.contains(at->value)) continue;
                const auto& item = value(*at);
                if (widening_product(item)) {
                    for (const auto operand : item.operands)
                        if (foldable(operand, item)) folded_.insert(operand.value);
                }
                if (folded_.contains(at->value)) continue;
                if (fold_halfword_reverse(item) || fold_fields(item) || fold_shifted_difference(item)) continue;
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
        // Load directly into an extended result. Other narrow readers can
        // take its W view when the load keeps its original signedness.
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
                !registers_[operand.value] ||
                !is_general_scalar(hir_, loaded.type) || (bits != 8 && bits != 16 && bits != 32) ||
                bits_of(item.id) <= bits || fused_.contains(operand.value) ||
                folded_.contains(operand.value)) {
                continue;
            }
            if (cell_loads_.contains(operand.value) || vanishing_values_.contains(operand.value) ||
                (loaded.kind == mir::ValueKind::PointerLoad &&
                 returned_channels_.contains(loaded.operands.front().value))) {
                continue;
            }
            if (uses_[operand.value] != 1 &&
                (bits_of(item.id) != 32 || item.cast != mir::CastOperation::SignExtend ||
                 !is_signed_integer(hir_, loaded.type) || block_of(operand) != block_of(item.id) ||
                 calls_[operand.value] != calls_[item.id.value])) continue;
            if (extended_loads_.emplace(operand.value, item.id).second)
                load_extensions_.insert(item.id.value);
        }
    }

    // Whether the instruction of `user` may compute `id` too: an integer
    // operation of its block that only it reads, with no call between them,
    // across which the operation's operands would stay live in its place.
    bool foldable(mir::ValueId id, const mir::ManagedValue& user) {
        const auto& item = value(id);
        return options_.machine_combine && !carry_steps_.steps.contains(id.value) &&
               !carry_steps_.suppressed.contains(id.value) &&
               (item.kind == mir::ValueKind::Binary || item.kind == mir::ValueKind::Unary ||
                item.kind == mir::ValueKind::Cast || low_floating_lane(id)) &&
               uses_[id.value] == 1 && registers_[id.value] && block_of(id) == block_of(user.id) &&
               calls_[id.value] == calls_[user.id.value] &&
               std::all_of(item.operands.begin(), item.operands.end(),
                           [&](mir::ValueId operand) { return held(operand); });
    }

    // z + ((x << k) - y) uses SUB z,y and ADD with a shifted second
    // operand. The shift in the first operand of SUB needs its own word.
    bool fold_shifted_difference(const mir::ManagedValue& sum) {
        using mir::BinaryOperation;
        if (!binary_is(sum.id, BinaryOperation::Add) || !is_general_scalar(hir_, sum.type) ||
            bits_of(sum.id) < 32 || bits_of(sum.id) > 64) return false;
        for (unsigned i = 0; i < 2; ++i) {
            const auto diff = sum.operands[i], other = sum.operands[1 - i];
            if (!binary_is(diff, BinaryOperation::Subtract) || !foldable(diff, sum) ||
                constant_of(other) || !held(other)) continue;
            const auto& sub = value(diff);
            const auto left = sub.operands[0], right = sub.operands[1];
            const auto shift = constant_shift(left);
            if (!shift || shift->kind != ShiftKind::Lsl || !foldable(left, sub) ||
                constant_of(right) || constant_shift(right)) continue;
            folded_.insert(diff.value);
            folded_.insert(left.value);
            return true;
        }
        return false;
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

    // REV16 exchanges the two bytes of every halfword. Prove which bits
    // each shift contributes, whether its mask is before or after it.
    bool fold_halfword_reverse(const mir::ManagedValue& item) {
        using B = mir::BinaryOperation;
        if (item.kind != mir::ValueKind::Binary || (item.binary != B::BitOr && item.binary != B::BitXor) ||
            !registers_[item.id.value]) return false;
        const auto shape = shape_of(item.id);
        if (shape ? shape->floating || !subtarget_.has_feature("simd") : !is_general_scalar(hir_, item.type))
            return false;
        const auto bits = shape ? shape->element_bits : bits_of(item.id);
        if (bits != 16 && bits != 32 && bits != 64) return false;
        const auto constant = [&](mir::ValueId id) {
            if (const auto scalar = constant_of(id)) return scalar;
            return splat_constant(id);
        };
        const auto masked = [&](mir::ValueId id, std::uint64_t& mask) -> std::optional<mir::ValueId> {
            if (!binary_is(id, B::BitAnd)) return std::nullopt;
            const auto& inputs = value(id).operands;
            for (unsigned side = 0; side != 2; ++side) {
                if (const auto k = constant(inputs[side])) {
                    mask = *k & low_mask(bits);
                    return inputs[1 - side];
                }
            }
            return std::nullopt;
        };
        const auto low = UINT64_C(0x00ff00ff00ff00ff) & low_mask(bits);
        std::optional<mir::ValueId> input;
        bool first_left{};
        std::array<mir::ValueId, 2> inner;
        for (unsigned side = 0; side != 2; ++side) {
            const auto arm = item.operands[side];
            if (!foldable(arm, item)) return false;
            std::uint64_t mask{};
            const auto shift = masked(arm, mask);
            const auto& op = value(shift.value_or(arm));
            const bool left = op.kind == mir::ValueKind::Binary && op.binary == B::ShiftLeft;
            if ((!left && !binary_is(op.id, B::ShiftRightLogical)) || constant(op.operands[1]) != 8)
                return false;
            auto source = op.operands[0];
            inner[side] = shift.value_or(source);
            if (!foldable(inner[side], value(arm))) return false;
            if (!shift) {
                const auto unmasked = masked(source, mask);
                if (!unmasked) return false;
                source = *unmasked;
            }
            const auto moved = [&](std::uint64_t v) { return left ? (v << 8) & low_mask(bits) : v >> 8; };
            const auto contribution = shift ? mask & moved(low_mask(bits)) : moved(mask);
            if (contribution != (left ? low << 8 : low)) return false;
            if (side == 0) first_left = left;
            else if (left == first_left || source != *input) return false;
            input = source;
        }
        if (!registers_[input->value]) return false;
        for (const auto id : inner) folded_.insert(id.value);
        for (const auto id : item.operands) folded_.insert(id.value);
        halfword_reversals_.emplace(item.id.value, *input);
        return true;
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
    enum class ShiftKind : std::uint8_t { Lsl, Lsr, Asr, Ror };
    struct Shift {
        ShiftKind kind{};
        unsigned amount{};
    };

    std::optional<Shift> constant_shift(mir::ValueId id, bool logical = false) const {
        using mir::BinaryOperation;
        const auto& item = value(id);
        if (item.kind != mir::ValueKind::Binary) return std::nullopt;
        const auto count = constant_of(item.operands[1]);
        if (!count) return std::nullopt;
        const auto bits = bits_of(id);
        if (logical && (bits == 32 || bits == 64) &&
            (item.binary == BinaryOperation::RotateLeft || item.binary == BinaryOperation::RotateRight)) {
            const auto right = item.binary == BinaryOperation::RotateRight ? *count : 0U - *count;
            return Shift{ShiftKind::Ror, static_cast<unsigned>(right % bits)};
        }
        if (*count >= operation_bits(bits)) return std::nullopt;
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

    struct ShiftedBits {
        mir::ValueId source;
        std::uint64_t mask; // Bits contributed to the result.
        int shift;          // Left displacement from the source bits.
    };
    struct FieldForm {
        Opcode opcode;
        mir::ValueId base;
        mir::ValueId source;
        unsigned start;
        unsigned width;
        std::uint64_t mask;
    };
    std::unordered_map<std::uint32_t, FieldForm> fields_;

    // Follow single-use masks, shifts, and integer views. Dropped bits
    // remain clear even when a later shift reverses an earlier one.
    ShiftedBits shifted_bits(mir::ValueId id, const mir::ManagedValue& user,
                             std::vector<mir::ValueId>& consumed) {
        using K = mir::ValueKind;
        const auto bits = bits_of(id);
        const auto all = low_mask(std::min(bits, 64U));
        const ShiftedBits leaf{id, all, 0};
        if (!bits || bits > 64 || !is_general_scalar(hir_, value(id).type) ||
            !foldable(id, user)) return leaf;
        const auto& v = value(id);
        auto mask = all;
        auto shift = 0;
        mir::ValueId input;
        if (v.kind == K::Cast && (v.cast == mir::CastOperation::Truncate ||
            v.cast == mir::CastOperation::ZeroExtend || v.cast == mir::CastOperation::Reinterpret)) {
            input = v.operands[0];
        } else if (binary_is(id, mir::BinaryOperation::BitAnd)) {
            const auto [data, literal] = ordered_operands(v);
            const auto constant = constant_of(literal);
            if (!constant) return leaf;
            mask &= *constant;
            input = data;
        } else if (const auto amount = constant_shift(id); amount && amount->kind != ShiftKind::Asr) {
            shift = static_cast<int>(amount->amount);
            if (amount->kind == ShiftKind::Lsr) shift = -shift;
            input = v.operands[0];
        } else return leaf;
        if (!registers_[input.value] || bits_of(input) > 64 || !is_general_scalar(hir_, value(input).type))
            return leaf;
        auto part = shifted_bits(input, v, consumed);
        part.mask = mask & (shift >= 0 ? part.mask << shift : part.mask >> -shift);
        part.shift += shift;
        consumed.push_back(id);
        return part;
    }

    bool fold_fields(const mir::ManagedValue& item) {
        using B = mir::BinaryOperation;
        const auto bits = bits_of(item.id);
        if ((bits != 32 && bits != 64) || !registers_[item.id.value] ||
            !is_general_scalar(hir_, item.type)) return false;
        const bool join = binary_is(item.id, B::BitOr);
        const bool extend = item.kind == mir::ValueKind::Cast &&
                            item.cast == mir::CastOperation::ZeroExtend;
        const bool subtract_from_zero = binary_is(item.id, B::Subtract) &&
                                        constant_of(item.operands[0]) == 0;
        const bool negate = subtract_from_zero || unary_is(item.id, mir::UnaryOperation::Negate);
        const auto shift = constant_shift(item.id);
        const bool insert = shift && shift->kind == ShiftKind::Lsl && shift->amount != 0;
        if (!join && !extend && !negate && !insert) return false;
        std::vector<mir::ValueId> consumed;
        auto a = shifted_bits(item.operands[subtract_from_zero ? 1 : 0], item, consumed);
        FieldForm form{};
        if (negate) {
            // The modular negation of an isolated bit is its sign extension.
            // Comparisons already have their own CSETM form.
            if (a.mask != 1 || a.shift > 0 || static_cast<unsigned>(-a.shift) >= bits ||
                bits_of(a.source) < 32) return false;
            form = {Opcode::Sbfx, {}, a.source, static_cast<unsigned>(-a.shift), 1, 0};
        } else if (extend) {
            const auto width = static_cast<unsigned>(std::countr_one(a.mask));
            if (!width || a.shift >= 0 || a.mask != low_mask(width) ||
                static_cast<unsigned>(-a.shift) + width > bits) return false;
            form = {Opcode::Ubfx, {}, a.source, static_cast<unsigned>(-a.shift), width, 0};
        } else if (insert) {
            // UBFIZ shifts a low field into an otherwise zero word.
            const auto width = static_cast<unsigned>(std::countr_one(a.mask));
            if (a.shift != 0 || !width || a.mask != low_mask(width) || width >= bits - shift->amount)
                return false;
            // UBFIZ and UBFX are aliases of UBFM.
            if (options_.optimize_for == OptimizationGoal::Speed &&
                subtarget_.latency(aarch64::Instruction::Ubfx) >
                    subtarget_.latency(aarch64::Instruction::And) +
                    subtarget_.latency(aarch64::Instruction::Lsl))
                return false;
            form = {Opcode::Ubfiz, {}, a.source, shift->amount, width, 0};
        } else {
            auto b = shifted_bits(item.operands[1], item, consumed);
            const auto all = low_mask(bits);
            const auto mask = a.mask | b.mask;
            if (a.source == b.source && !a.shift && !b.shift && logical_immediate(mask, bits)) {
                form = {Opcode::AndImmediate, {}, a.source, 0, 0, mask};
            } else {
                if (a.shift || !b.shift) std::swap(a, b);
                if (a.shift || b.shift < 0 || b.shift >= static_cast<int>(bits) ||
                    !b.mask || (a.mask & b.mask) || mask != all) return false;
                // A narrower zero-extended base already clears the field.
                // ORR then folds the shift without a destructive destination.
                if (a.mask == low_mask(bits_of(a.source))) return false;
                const auto start = static_cast<unsigned>(b.shift);
                const auto width = static_cast<unsigned>(std::countr_one(b.mask >> start));
                if (width == 0 || (low_mask(width) << start) != b.mask) return false;
                form = {Opcode::Bfi, a.source, b.source, start, width, 0};
            }
        }
        if (consumed.empty()) return false;
        for (const auto id : consumed) folded_.insert(id.value);
        fields_.emplace(item.id.value, form);
        return true;
    }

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
    // The operand whose value integer lanes keep when they add, or, or
    // exclusive-or zero, or subtract it (-fmachine-combine), as a peeled
    // reduction's first step does.
    std::optional<mir::ValueId> kept_lanes(const mir::ManagedValue& item) const {
        using mir::BinaryOperation;
        if (!options_.machine_combine || item.kind != mir::ValueKind::Binary || item.operands.size() != 2) {
            return std::nullopt;
        }
        const auto shape = shape_of(item.operands[0]);
        if (!shape || shape->floating) return std::nullopt;
        const auto zero = [&](mir::ValueId id) {
            const auto known = splat_constant(id);
            return known && (*known & low_mask(shape->element_bits)) == 0;
        };
        const bool keeps = item.binary == BinaryOperation::Add || item.binary == BinaryOperation::BitOr ||
                           item.binary == BinaryOperation::BitXor;
        if ((keeps || item.binary == BinaryOperation::Subtract) && zero(item.operands[1])) {
            return item.operands[0];
        }
        if (keeps && zero(item.operands[0])) return item.operands[1];
        return std::nullopt;
    }

    std::optional<mir::ValueId> folded_operand(const mir::ManagedValue& item) {
        using mir::BinaryOperation;
        if (!registers_[item.id.value]) return std::nullopt;
        if (vector_operation(item)) {
            if (item.kind == mir::ValueKind::Select && vector_extreme(item) &&
                foldable(item.operands[0], item)) {
                return item.operands[0];
            }
            // A product that mla or fmla adds, or mls or fmls subtracts: of
            // integer lanes up to 32 bits, or of floating lanes where
            // contraction is permitted.
            // An operation that keeps one operand is a copy of it, which
            // folds nothing.
            const auto shape = vector_shape(item.type);
            if (!shape || item.kind != mir::ValueKind::Binary ||
                (shape->floating && !floating_contraction(options_)) ||
                (item.binary != BinaryOperation::Add && item.binary != BinaryOperation::Subtract) ||
                kept_lanes(item)) {
                return std::nullopt;
            }
            for (const auto side : {item.operands[1], item.operands[0]}) {
                if (side == item.operands[0] && item.binary == BinaryOperation::Subtract) break;
                if (binary_is(side, BinaryOperation::Multiply) && foldable(side, item) &&
                    (shape->floating || shape->element_bits <= 32 || widening_product(value(side)))) return side;
            }
            return std::nullopt;
        }
        if (floating_operands(item)) {
            if (const auto fixed = fixed_conversion(item); fixed && foldable(fixed->first, item)) return fixed->first;
            if (!floating_reassociation(options_) && item.kind == mir::ValueKind::Binary &&
                (item.binary == BinaryOperation::Add || item.binary == BinaryOperation::Subtract ||
                 item.binary == BinaryOperation::Multiply || item.binary == BinaryOperation::SignedDivide)) {
                for (const auto operand : item.operands) {
                    if (low_floating_lane(operand) && foldable(operand, item)) return operand;
                }
            }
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
                if ((unary_is(side, mir::UnaryOperation::BitNot) || constant_shift(side, true)) &&
                    foldable(side, item)) {
                    return side;
                }
            }
            return std::nullopt;
        case BinaryOperation::ShiftRightLogical:
        case BinaryOperation::ShiftRightArithmetic:
            if (known && *known < 32 && high_word(left) && foldable(left, item)) return left;
            if (shifted_field(item)) return left;
            return std::nullopt;
        default: return std::nullopt;
        }
    }

    // The channels of the function's returned cells, and its calls'
    // copy-ins and copy-outs of the cells that their callees return, which
    // plan_dynamic_interfaces found in these places: each copy-in just
    // before its call in its block, and each copy-out after it. A returned
    // cell's register is live where the function returns.
    void prepare_returned_cells() {
        returned_channels_.clear();
        cell_initials_.clear();
        block_cells_.clear();
        vanishing_values_.clear();
        cell_inputs_.clear();
        cell_definitions_.clear();
        cell_loads_.clear();
        cell_outputs_.clear();
        shared_cells_.clear();
        const auto& entity = hir_.function(source_->source);
        for (const auto& name : entity.dynamic_outputs) {
            if (name.empty()) continue;
            if (const auto physical = physical_register(name)) {
                result_.result_registers.push_back(*physical);
            }
        }
        std::unordered_set<std::uint32_t> channels;
        for (const auto& item : source_->values) {
            if (item.kind == mir::ValueKind::Parameter &&
                planned_output(entity, item.parameter_index) &&
                item.parameter_index < entity.parameters.size()) {
                const auto& parameter = entity.parameters[item.parameter_index];
                returned_channels_.emplace(item.id.value, item.parameter_index);
                if (parameter.mode == ParameterMode::InOut) {
                    cell_initials_.emplace(item.parameter_index,
                                           new_register(type_bits(hir_, parameter.type)));
                }
            }
            if (item.kind != mir::ValueKind::Call || !item.callee) continue;
            const auto& callee = hir_.function(*item.callee);
            for (std::size_t index = 0; index < item.call_arguments.size(); ++index) {
                const auto& channel = item.call_arguments[index].cell;
                if (planned_output(callee, index) && channel) channels.insert(channel->value);
            }
        }
        for (const auto& block : source_->blocks) {
            std::unordered_map<std::uint32_t, std::uint32_t> copied_in;
            std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::size_t>> called;
            for (const auto id : block.values) {
                const auto& item = value(id);
                if (item.kind == mir::ValueKind::Store && item.slot &&
                    channels.contains(item.slot->value)) {
                    copied_in[item.slot->value] = id.value;
                    vanishing_values_.insert(id.value);
                } else if (item.kind == mir::ValueKind::Load && item.slot &&
                           channels.contains(item.slot->value)) {
                    if (const auto found = called.find(item.slot->value); found != called.end()) {
                        cell_loads_.emplace(id.value, found->second);
                    }
                } else if (item.kind == mir::ValueKind::Call && item.callee) {
                    const auto& callee = hir_.function(*item.callee);
                    for (std::size_t index = 0; index < item.call_arguments.size(); ++index) {
                        const auto& channel = item.call_arguments[index].cell;
                        if (!planned_output(callee, index) || !channel) continue;
                        if (const auto found = copied_in.find(channel->value);
                            found != copied_in.end()) {
                            cell_inputs_.emplace(std::pair{id.value, index},
                                                 value(mir::ValueId{found->second}).operands.front());
                            copied_in.erase(found);
                        }
                        called[channel->value] = {id.value, index};
                    }
                }
            }
        }
        // A call defines the value of its cell's only copy-out itself.
        std::map<std::pair<std::uint32_t, std::size_t>, std::vector<std::uint32_t>> copies;
        for (const auto& [load, call] : cell_loads_) copies[call].push_back(load);
        for (const auto& [call, loads] : copies) {
            if (loads.size() != 1) {
                shared_cells_.insert(call);
                continue;
            }
            cell_definitions_.emplace(call, mir::ValueId{loads.front()});
            cell_loads_.erase(loads.front());
            vanishing_values_.insert(loads.front());
        }
        // Nothing addresses a vanished channel, whose slot stays, elided,
        // only so that slots keep MIR's numbering.
        for (const auto slot : channels) {
            if (slot < result_.function.stack_slots.size()) {
                result_.function.stack_slots[slot].elided = true;
            }
        }
    }

    // --- Blocks ---

    std::optional<mir::ValueId> returned_call(const mir::ManagedBlock& block) const {
        const auto last = std::ranges::find_if(block.values | std::views::reverse,
            [&](mir::ValueId id) { return value(id).kind != mir::ValueKind::LifetimeEnd; });
        if (last == block.values.rend() || value(*last).kind != mir::ValueKind::Call) return {};
        const auto& end = block.terminator;
        const auto result = has_result(value(*last)) ? std::optional(*last) : std::nullopt;
        if (end.kind == mir::TerminatorKind::Return)
            return end.value == result ? std::optional(*last) : std::nullopt;
        if (end.kind != mir::TerminatorKind::Branch || end.successors.size() != 1) return {};
        const auto& tail = source_->blocks[end.successors.front().value];
        if (tail.terminator.kind != mir::TerminatorKind::Return || tail.id == source_->entry ||
            std::ranges::any_of(source_->labels, [&](const auto& label) { return label.block == tail.id; }))
            return {};
        if (tail.values.empty())
            return tail.terminator.value == result ? std::optional(*last) : std::nullopt;
        if (!result || tail.values.size() != 1 || tail.terminator.value != tail.values.front()) return {};
        const auto& phi = value(tail.values.front());
        if (phi.kind == mir::ValueKind::Phi && std::ranges::any_of(phi.incoming, [&](const auto& edge) {
                return edge.predecessor == block.id && edge.value == *last;
            })) return *last;
        return {};
    }

    static bool carry_preserving_value(const mir::ManagedFunction& function, const hir::Module& hir,
                                       const mir::ManagedValue& item) {
        using K = mir::ValueKind;
        using B = mir::BinaryOperation;
        if (item.kind == K::Binary)
            return is_general_scalar(hir, item.type) &&
                   (item.binary == B::Add || item.binary == B::Subtract);
        if (item.kind == K::Store || item.kind == K::PointerStore)
            return is_general_scalar(hir, function.values[item.operands.back().value].type);
        if (item.kind == K::Cast)
            return is_general_scalar(hir, item.type) &&
                   is_general_scalar(hir, function.values[item.operands.front().value].type);
        if (item.kind == K::Load || item.kind == K::PointerLoad || item.kind == K::IndexedLoad)
            return is_general_scalar(hir, item.type);
        return item.kind == K::ConstantInteger || item.kind == K::IndexedAddress ||
               item.kind == K::SlotAddress;
    }

    void lower_carry_step(mir::ValueId id, const mir::CarryStep& step) {
        const auto bits = bits_of(id);
        const auto width = operation_bits(bits);
        if (!step.input_in_flags) {
            auto input = reg(step.input);
            if (bits < width) input = compute(Opcode::AndImmediate, width, {input}, {1});
            if (step.subtract)
                flag_instruction(Opcode::Cmp, {gpr(zero_register, width), input});
            else
                flag_instruction(Opcode::CmpImmediate, {input}, 1);
        }
        auto left = reg(step.left);
        auto right = reg(step.right);
        auto result = reg(id);
        if (bits < width) {
            const auto amount = width - bits;
            left = compute(Opcode::LslImmediate, width, {left}, {amount});
            right = compute(Opcode::LslImmediate, width, {right}, {amount});
            // For addition, the low field reaches the narrow word exactly
            // when C is set. Subtraction needs a zero low field so an
            // incoming borrow always reaches the narrow word.
            if (!step.subtract)
                right = compute(Opcode::OrrImmediate, width, {right}, {low_mask(amount)});
            result = new_register(width);
        }
        auto& operation = define(step.subtract ? Opcode::Sbcs : Opcode::Adcs, result, {left, right});
        operation.uses.push_back(flags_register());
        operation.defs.push_back(flags_register());
        if (bits < width)
            define(Opcode::LsrImmediate, reg(id), {result}, {width - bits});
        if (!step.output_in_flags) {
            const auto condition = step.subtract ? Condition::Lo : Condition::Hs;
            define(Opcode::Cset, reg(step.output), {}, {static_cast<unsigned>(condition)})
                .uses.push_back(flags_register());
        }
    }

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
        sibling_candidate_ = options_.optimize_sibling_calls ? returned_call(block) : std::nullopt;
        block_cells_.clear();
        if (debug_selection_) debug_selection_->begin_block(block, *block_);
        // The instructions selected for a value, which the next value or
        // the terminator follows.
        std::size_t marked = 0;
        std::optional<mir::ValueId> previous;
        const auto selected = [&] {
            if (!debug_selection_) return;
            debug_selection_->mark(block_->instructions, marked);
            if (previous) debug_selection_->after_value(*previous);
            marked = block_->instructions.size();
        };
        for (const auto id : block.values) {
            selected();
            previous = id;
            const auto& item = value(id);
            location_ = item.location;
            site_ = item.inline_site;
            // A returned cell's copy-in and only copy-out vanish, and its
            // copy-out names the cell that the block's return delivers.
            if (vanishing_values_.contains(id.value)) continue;
            if (item.kind == mir::ValueKind::PointerStore && item.operands.size() == 2) {
                if (const auto found = returned_channels_.find(item.operands.front().value);
                    found != returned_channels_.end()) {
                    block_cells_[found->second] = item.operands[1];
                    continue;
                }
            }
            if (tail_call_) {
                // A tail transfer leaves the frame; what follows it in MIR
                // ends the lifetimes of its slots.
                if (item.kind == mir::ValueKind::LifetimeEnd) continue;
            }
            if (fused_.contains(id.value) || folded_.contains(id.value) ||
                load_extensions_.contains(id.value) || chained_.contains(id.value) ||
                reduced_.contains(id.value) || carried_.contains(id.value)) {
                continue;
            }
            if (item.kind != mir::ValueKind::Phi && !pending_phi_copies_.empty()) {
                flush_phi_copies();
            }
            if (carry_steps_.suppressed.contains(id.value)) continue;
            if (const auto step = carry_steps_.steps.find(id.value); step != carry_steps_.steps.end()) {
                lower_carry_step(id, step->second);
                continue;
            }
            const auto first = block_->instructions.size();
            lower_value(item);
            // A floating operation that may raise a trapped exception runs
            // only where the source runs it, and under `strict` stays there
            // even when its result is unused.
            const bool speculated = mir::traps_where_speculated(
                item, *source_, hir_, options_.floating_environment);
            const bool in_place =
                mir::traps_in_place(item, *source_, hir_, options_.floating_environment);
            Instruction* access = nullptr;
            unsigned memory_instructions = 0;
            for (auto at = first; at < block_->instructions.size(); ++at) {
                auto& instruction = block_->instructions[at];
                if (instruction.may_load || instruction.may_store) {
                    access = &instruction;
                    ++memory_instructions;
                }
                if (instruction.kind == machine::InstructionKind::Target) {
                    instruction.may_trap = instruction.may_trap || speculated;
                    instruction.has_side_effects = instruction.has_side_effects || in_place;
                }
            }
            if (accesses_ && memory_instructions == 1 && !access->has_side_effects) {
                auto memory = accesses_->access(item);
                using Base = mir::MemoryAddress::Base;
                if (memory) {
                    const auto& address = memory->address;
                    const auto origin = address.origin.value_or(std::pair{address.base, address.id});
                    if (origin.first == Base::Slot && !source_->slots[origin.second].result)
                        access->memory = std::move(memory);
                }
            }
        }
        selected();
        location_ = block.terminator.location;
        site_ = block.terminator.inline_site;
        if (!pending_phi_copies_.empty()) flush_phi_copies();
        if (tail_call_ && block.terminator.kind == mir::TerminatorKind::Branch) {
            Instruction terminal;
            terminal.kind = machine::InstructionKind::Return;
            emit(std::move(terminal));
            forwarded_returns_.push_back(block_->id);
        } else {
            lower_terminator(block.terminator);
        }
        if (debug_selection_) debug_selection_->mark(block_->instructions, marked);
    }

    // --- Values ---

    void lower_value(const mir::ManagedValue& item) {
        using mir::ValueKind;
        if (item.parameter_unused) return;
        if (const auto it = fields_.find(item.id.value); it != fields_.end()) {
            const auto& f = it->second;
            if (f.opcode == Opcode::AndImmediate) define(f.opcode, reg(item.id), {reg(f.source)}, {f.mask});
            else if (f.opcode == Opcode::Ubfx || f.opcode == Opcode::Sbfx || f.opcode == Opcode::Ubfiz)
                define(f.opcode, reg(item.id), {reg(f.source)}, {f.start, f.width});
            else define(f.opcode, reg(item.id), {reg(f.base), reg(f.source)}, {f.start, f.width});
            return;
        }
        if (const auto found = halfword_reversals_.find(item.id.value); found != halfword_reversals_.end()) {
            if (const auto shape = shape_of(item.id))
                define(Opcode::VectorRev16, reg(item.id), {reg(found->second)}, {shape->bytes()});
            else define(Opcode::Rev16, reg(item.id), {reg(found->second)});
            return;
        }
        if (item.slot) {
            if (const auto hard = hard_slots_.find(item.slot->value); hard != hard_slots_.end()) {
                if (item.kind == ValueKind::Load) {
                    if (hard->second.id == stack_pointer) read_stack_pointer(reg(item.id));
                    else move(reg(item.id), hard->second);
                }
                if (item.kind == ValueKind::Store) move(hard->second, reg(item.operands.front()));
                if (item.kind == ValueKind::SlotAddress)
                    unsupported(item.location, "addresses of hard-bound registers");
                return;
            }
        }
        // A value of a type the backend cannot hold was reported where it
        // is defined.
        for (const auto operand : item.operands) {
            if (!held(operand)) return;
        }
        if (has_result(item) && !held(item.id)) return;
        if (item.kind == ValueKind::Atomic) {
            lower_atomic(item);
            return;
        }
        if (item.kind != ValueKind::Call && item.kind != ValueKind::Parameter &&
            (vector_parts_.contains(item.id.value) ||
             std::ranges::any_of(item.operands, [&](auto id) { return vector_parts_.contains(id.value); }))) {
            lower_vector_parts(item);
            return;
        }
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
        if (const auto found = reductions_.find(item.id.value); found != reductions_.end()) {
            lower_reduction(item, found->second);
            return;
        }
        if (const auto found = any_lanes_.find(item.id.value); found != any_lanes_.end()) {
            compare_zero(any_lane(found->second), 64);
            define(Opcode::Cset, reg(item.id), {}, {static_cast<std::uint64_t>(Condition::Eq)})
                .uses.push_back(flags_register());
            return;
        }
        if (vector_operation(item)) {
            lower_vector(item);
            return;
        }
        if (options_.combine_addresses && !options_.position_independent &&
            (item.kind == ValueKind::IndexedAddress || item.kind == ValueKind::Cast ||
             item.kind == ValueKind::IndexedLoad)) {
            if (const auto path = mir::object_offset(*source_, hir_, subtarget_, item.id, uses_)) {
                if (item.kind == ValueKind::IndexedLoad) {
                    const auto bytes = (bits_of(item.id) + 7U) / 8U;
                    const auto address = object_address(path->object, path->bytes, bytes);
                    load(item, reg(item.id), address, bytes);
                } else {
                    const auto& object = hir_.object(path->object);
                    symbol_address(reg(item.id), {object.link_symbol, path->bytes, false, path->object}, {});
                }
                return;
            }
        }
        switch (item.kind) {
        case ValueKind::Undefined: emit(machine::implicit_def(reg(item.id), item.location)); return;
        case ValueKind::Parameter: lower_parameter(item); return;
        case ValueKind::ConstantInteger: constant(reg(item.id), item.integer); return;
        case ValueKind::ConstantFloating:
            if (bits_of(item.id) == 128)
                literal(reg(item.id), {128, 64, 2, false}, {item.integer, item.integer_high});
            else if (floating_register(reg(item.id))) floating_constant(reg(item.id), item.integer);
            else constant(reg(item.id), item.integer);
            return;
        case ValueKind::LabelAddress: lower_label_address(item); return;
        case ValueKind::FunctionAddress:
            if (uses_[item.id.value] == 0 && hir_.function(source_->source).naked) return;
            symbol_address(reg(item.id),
                           {hir_.function(*item.callee).link_symbol, 0, true, std::nullopt,
                            item.callee},
                           hir_.function(*item.callee).fixed_address);
            return;
        case ValueKind::GlobalAddress: {
            const auto& object = hir_.object(*item.object);
            if (object.is_thread_local) {
                thread_local_address(reg(item.id), *item.object);
            } else {
                symbol_address(reg(item.id), {object.link_symbol, 0, false, item.object},
                               object.fixed_address);
            }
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
        case ValueKind::Binary:
            if (const auto chain = materialized_chains_.find(item.id.value);
                chain != materialized_chains_.end()) {
                const auto condition = emit_chain(chain->second);
                define(Opcode::Cset, reg(item.id), {}, {static_cast<std::uint64_t>(condition)})
                    .uses.push_back(flags_register());
            } else {
                lower_binary(item);
            }
            return;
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
        case ValueKind::RecordPieces:
        case ValueKind::RecordResultPiece:
        case ValueKind::VoidValue: return;
        case ValueKind::RecordFloatPair:
        case ValueKind::RecordFloatLane:
            unsupported(item.location, "packed floating record pieces");
            return;
        case ValueKind::Load: {
            // The copy-out of a returned cell reads what its call defined.
            if (const auto found = cell_loads_.find(item.id.value); found != cell_loads_.end()) {
                const auto output = cell_outputs_.find(found->second);
                if (output == cell_outputs_.end()) {
                    diagnostics_.error(item.location,
                                       "AArch64 copy-out precedes the call that returns its cell");
                    return;
                }
                copy(reg(item.id), output->second);
                return;
            }
            const auto bytes = (bits_of(item.id) + 7U) / 8U;
            load(item, reg(item.id), Address::in_slot({item.slot->value}), bytes);
            return;
        }
        case ValueKind::Store:
            store_value(item, item.operands.front(), Address::in_slot({item.slot->value}));
            return;
        case ValueKind::PointerLoad: {
            // A returned `inout` cell's copy-in reads its initial value.
            if (const auto found = returned_channels_.find(item.operands.front().value);
                found != returned_channels_.end()) {
                copy(reg(item.id), cell_initials_.at(found->second));
                return;
            }
            const auto bytes = (bits_of(item.id) + 7U) / 8U;
            load(item, reg(item.id), address_of(item.operands.front(), bytes), bytes);
            return;
        }
        case ValueKind::PointerStore: {
            const auto data = item.operands[1];
            store_value(item, data, store_address(item, (bits_of(data) + 7U) / 8U));
            return;
        }
        case ValueKind::IndexedLoad: {
            const auto bytes = (bits_of(item.id) + 7U) / 8U;
            // A vector's lanes start at an element of the pointer.
            const auto scale = is_vector(hir_, item.type) ? element_size(value(item.operands[0]))
                                                           : storage_size(hir_, item.type, target_);
            load(item, reg(item.id), indexed_address(item.operands[0], item.operands[1], scale, bytes),
                 bytes);
            return;
        }
        case ValueKind::GlobalLoad:
        case ValueKind::GlobalStore: {
            const bool loads = item.kind == ValueKind::GlobalLoad;
            const auto data = loads ? item.id : item.operands.front();
            const auto bytes = (bits_of(data) + 7U) / 8U;
            const auto address = object_address(*item.object, 0, bytes);
            if (loads) {
                load(item, reg(item.id), address, bytes);
            } else {
                store_value(item, data, address);
            }
            return;
        }
        case ValueKind::Call: lower_call(item); return;
        case ValueKind::Intrinsic: lower_intrinsic(item); return;
        case ValueKind::VariadicState: lower_variadic_state(item); return;
        case ValueKind::Splat:
        case ValueKind::ExtractElement:
        case ValueKind::InsertElement: lower_vector(item); return;
        case ValueKind::ReturnAddress:
            capture_into(reg(item.id), link_register);
            return;
        case ValueKind::StackAddress: read_stack_pointer(reg(item.id)); return;
        case ValueKind::DynamicStackSave:
        case ValueKind::DynamicAlloca:
        case ValueKind::DynamicStackRestore: {
            auto instruction = target(item.kind == ValueKind::DynamicStackSave ? Opcode::StackSave
                : item.kind == ValueKind::DynamicAlloca ? Opcode::StackAllocate : Opcode::StackRestore);
            if (item.kind != ValueKind::DynamicStackRestore) instruction.defs = {reg(item.id)};
            for (const auto operand : item.operands) {
                instruction.uses.push_back(reg(operand));
                instruction.operands.push_back(register_operand(reg(operand)));
            }
            instruction.has_side_effects = true;
            result_.function.frame.dynamic_stack = true;
            if (item.kind != ValueKind::DynamicStackSave) instruction.clobbers.push_back(gpr(stack_pointer, 64));
            if (item.kind == ValueKind::DynamicAlloca) {
                instruction.operands.push_back(immediate_operand(item.integer));
                instruction.operands.push_back(immediate_operand(item.integer_high));
                instruction.operands.push_back(immediate_operand(is_signed_integer(hir_, value(item.operands.front()).type)));
                instruction.clobbers.push_back(gpr(16, 64));
                instruction.clobbers.push_back(gpr(17, 64));
                instruction.clobbers.push_back(flags_register());
            }
            emit(std::move(instruction));
            return;
        }
        case ValueKind::Atomic: return;
        case ValueKind::PatchValue: lower_patch(item); return;
        case ValueKind::MachineInstruction: lower_builtin(item); return;
        }
    }

    void lower_patch(const mir::ManagedValue& item) {
        const auto bits = bits_of(item.id);
        const auto address = new_register(64);
        machine::SymbolOperand cell{patch_cell_label(item.patch_id), 0, false, {}};
        cell.patch_cell = item.patch_id;
        symbol_address(address, std::move(cell), {});
        auto load = target(Opcode::PatchLoad);
        load.operands = {register_operand(address), immediate_operand(item.integer)};
        if (item.patch_initial_address) {
            const auto& initial = *item.patch_initial_address;
            machine::SymbolOperand symbol;
            symbol.object = initial.object;
            symbol.function = initial.function;
            symbol.label = initial.label;
            symbol.is_function = initial.function.has_value() || initial.label.has_value();
            if (initial.object) symbol.name = hir_.object(*initial.object).link_symbol;
            else if (initial.function) symbol.name = hir_.function(*initial.function).link_symbol;
            else {
                const auto& label = hir_.labels.at(initial.label->value);
                symbol.name = label.is_global ? label.link_symbol : hir::local_label_symbol(hir_, label);
                symbol.function = label.owner;
            }
            symbol.addend = initial.addend;
            load.operands.back() = std::move(symbol);
        }
        load.defs = {reg(item.id)};
        load.uses = {address};
        load.patch = machine::PatchSite{item.patch_id, bits, item.patch_sink};
        load.may_load = true;
        load.has_side_effects = true;
        emit(std::move(load));
    }

    void lower_builtin(const mir::ManagedValue& item) {
        const auto& form = instruction_form(target_, item.instruction_form);
        auto instruction = target(Opcode::Builtin);
        instruction.operands.emplace_back(immediate_operand(item.instruction_form.value));
        const auto effects = [](const auto& resources, std::string_view name) {
            return std::ranges::find(resources, name) != resources.end();
        };
        instruction.may_load = effects(form.implicit_reads, "memory");
        instruction.may_store = effects(form.implicit_writes, "memory");
        instruction.has_side_effects = !mir::pure_instruction_form(form);
        std::size_t next = 0;
        for (std::size_t index = 0; index < form.operands.size(); ++index) {
            const auto& field = form.operands[index];
            if (item.zero_register_input(index)) {
                const auto zero = gpr(*physical_register(field.zero_register), field.value_bits);
                instruction.operands.emplace_back(register_operand(zero));
                continue;
            }
            if (field.allow_register && field.role != InstructionOperandRole::Input) {
                const auto output = reg(item.id);
                instruction.operands.emplace_back(register_operand(output));
                instruction.defs.push_back(output);
                if (field.role == InstructionOperandRole::Output) continue;
                instruction.ties.push_back({0, static_cast<std::uint16_t>(instruction.uses.size())});
                instruction.uses.push_back(reg(item.operands[next++]));
                continue;
            }
            const auto input = item.operands[next++];
            if (field.allow_register || field.allow_memory) {
                const auto source = reg(input);
                instruction.operands.emplace_back(register_operand(source));
                instruction.uses.push_back(source);
            } else if (field.symbolic_label) {
                const auto& label = hir_.labels.at(value(input).label->value);
                instruction.operands.emplace_back(machine::SymbolOperand{
                    hir::local_label_symbol(hir_, label), 0, true, std::nullopt, label.owner, label.id});
            } else {
                instruction.operands.emplace_back(immediate_operand(value(input).integer));
            }
        }
        for (const auto name : form.implicit_reads) {
            if (const auto unit = physical_register(name)) instruction.uses.push_back(gpr(*unit, 64));
        }
        for (const auto name : form.implicit_writes) {
            if (const auto unit = physical_register(name)) instruction.clobbers.push_back(gpr(*unit, 64));
        }
        if (form.control == InstructionControlEffect::RawReturn) {
            const auto& entity = hir_.function(source_->source);
            for (const auto& parameter : entity.parameters) {
                if (parameter.mode == ParameterMode::In) continue;
                if (const auto location = manual_register(parameter.physical_location))
                    instruction.uses.push_back(gpr(*physical_register(*location), type_bits(hir_, parameter.type)));
            }
            for (const auto& result : layout_->results)
                if (!result.indirect)
                    for (const auto& piece : result.pieces)
                        if (piece.location.kind == LocationKind::Register)
                            instruction.uses.push_back(gpr(*physical_register(piece.location.reg), piece.value_bits));
        }
        emit(std::move(instruction));
    }

    // Fences and ordered accesses become barriers and acquire or release
    // forms. Read-modify-write operations without a suitable LSE form
    // keep an atomic pseudo until CFG expansion.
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
        if (wide_integer(type)) {
            auto instruction = target(Opcode::AtomicRmw);
            for (const auto operand : item.operands) {
                if (const auto pair = wide_.find(operand.value); pair != wide_.end()) {
                    instruction.uses.insert(instruction.uses.end(),
                                            {pair->second.first, pair->second.second});
                } else {
                    instruction.uses.push_back(reg(operand));
                }
            }
            if (const auto pair = wide_.find(item.id.value); pair != wide_.end()) {
                instruction.defs = {pair->second.first, pair->second.second};
            } else if (has_result(item)) {
                instruction.defs = {reg(item.id)};
            }
            instruction.operands = {immediate_operand(static_cast<unsigned>(item.atomic)),
                immediate_operand(bits), immediate_operand(static_cast<unsigned>(order)),
                immediate_operand(static_cast<unsigned>(item.failure_order))};
            instruction.may_load = instruction.may_store = instruction.has_side_effects = true;
            emit(std::move(instruction));
            return;
        }
        const bool floating = floating_scalar(type) && subtarget_.has_feature("fp");
        if (!floating && (!is_general_scalar(hir_, type) ||
                          (bits != 8 && bits != 16 && bits != 32 && bits != 64))) {
            unsupported(item.location, "this atomic type");
            return;
        }
        const auto address = reg(item.operands.front());
        // The memory instructions operate on the representation. A floating
        // compound assignment already has its arithmetic outside the CAS in MIR.
        const bool float_result = floating && item.atomic != AtomicOperation::CompareExchange &&
                                  item.atomic != AtomicOperation::Store;
        const auto output = [&]() { return float_result ? new_register(bits) : reg(item.id); };
        const auto finish = [&](Register result) {
            if (float_result) move(reg(item.id), result);
        };
        if (item.atomic == AtomicOperation::Load) {
            const auto result = output();
            if (order == MemoryOrder::Relaxed) {
                load_bytes(result, Address::at(address), bits / 8U, false, item.is_volatile_access);
            } else {
                define(Opcode::LoadAcquire, result, {address}).may_load = true;
            }
            block_->instructions.back().has_side_effects = true;
            finish(result);
            return;
        }
        if (item.atomic == AtomicOperation::Store) {
            // An atomic access keeps its place and width, as a volatile one.
            const auto data = general(reg(item.operands[1]));
            if (order == MemoryOrder::Relaxed) {
                store(data, Address::at(address), bits / 8U, 16, true);
            } else {
                auto instruction = target(Opcode::StoreRelease);
                instruction.uses = {data, address};
                instruction.operands = {register_operand(instruction.uses[0]), register_operand(address),
                                        immediate_operand(bits)};
                instruction.may_store = true;
                instruction.has_side_effects = true;
                emit(std::move(instruction));
            }
            return;
        }
        if (subtarget_.has_feature("lse")) {
            auto opcode = Opcode::None;
            switch (item.atomic) {
            case AtomicOperation::Exchange: opcode = Opcode::Swp; break;
            case AtomicOperation::FetchAdd:
            case AtomicOperation::FetchSub: opcode = Opcode::Ldadd; break;
            case AtomicOperation::FetchAnd: opcode = Opcode::Ldclr; break;
            case AtomicOperation::FetchXor: opcode = Opcode::Ldeor; break;
            case AtomicOperation::FetchOr: opcode = Opcode::Ldset; break;
            default: break;
            }
            if (opcode != Opcode::None) {
                auto rhs = general(reg(item.operands[1]));
                if (item.atomic == AtomicOperation::FetchSub || item.atomic == AtomicOperation::FetchAnd) {
                    rhs = compute(item.atomic == AtomicOperation::FetchSub ? Opcode::Neg : Opcode::Mvn,
                                  bits, {rhs});
                }
                const auto result = output();
                auto& selected = define(opcode, result, {rhs, address},
                                        {bits, acquire(order), release(order)});
                selected.may_load = selected.may_store = selected.has_side_effects = true;
                finish(result);
                return;
            }
        }
        auto instruction = target(Opcode::AtomicRmw);
        const auto result = output();
        instruction.defs = {result};
        for (const auto operand : item.operands) instruction.uses.push_back(general(reg(operand)));
        instruction.operands = {immediate_operand(static_cast<unsigned>(item.atomic)),
            immediate_operand(bits), immediate_operand(static_cast<unsigned>(order)),
            immediate_operand(static_cast<unsigned>(item.failure_order)),
            immediate_operand(static_cast<unsigned>(item.binary))};
        instruction.may_load = instruction.may_store = instruction.has_side_effects = true;
        emit(std::move(instruction));
        finish(result);
    }

    // The forms that join and split 128-bit integers, whose other
    // operations MIR has expanded into operations on the halves.
    void lower_wide(const mir::ManagedValue& item) {
        using mir::ValueKind;
        const auto halves = [&](mir::ValueId id) { return wide_.at(id.value); };
        switch (item.kind) {
        case ValueKind::Undefined: {
            const auto [low, high] = halves(item.id);
            emit(machine::implicit_def(low, item.location));
            emit(machine::implicit_def(high, item.location));
            return;
        }
        case ValueKind::ConstantFloating:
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
            if (item.cast == mir::CastOperation::Reinterpret && from_wide && !to_wide &&
                is_floating(hir_, item.type) && bits_of(item.id) == 128) {
                const auto [low, high] = halves(source);
                if (quad_transfer_) {
                    store(low, Address::in_slot(*quad_transfer_), 8);
                    store(high, Address::in_slot(*quad_transfer_, 8), 8);
                    load_bytes(reg(item.id), Address::in_slot(*quad_transfer_), 16, false, false);
                    return;
                }
                const auto bottom = new_floating(64);
                move(bottom, low);
                define(Opcode::VectorInsert, reg(item.id), {bottom, high}, {1, 64});
                return;
            }
            if (item.cast == mir::CastOperation::Reinterpret && to_wide && !from_wide &&
                is_floating(hir_, value(source).type) && bits_of(source) == 128) {
                const auto [low, high] = halves(item.id);
                if (quad_transfer_) {
                    store(reg(source), Address::in_slot(*quad_transfer_), 16);
                    load_bytes(low, Address::in_slot(*quad_transfer_), 8, false, false);
                    load_bytes(high, Address::in_slot(*quad_transfer_, 8), 8, false, false);
                    return;
                }
                define(Opcode::VectorExtract, low, {reg(source)}, {0, 64});
                define(Opcode::VectorExtract, high, {reg(source)}, {1, 64});
                return;
            }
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
        case ValueKind::Load:
            load_quad(item, Address::in_slot({item.slot->value}));
            return;
        case ValueKind::PointerLoad:
            load_quad(item, address_of(item.operands[0], 16));
            return;
        case ValueKind::IndexedLoad:
            load_quad(item, indexed_address(item.operands[0], item.operands[1], 16, 16));
            return;
        case ValueKind::GlobalLoad:
            load_quad(item, object_address(*item.object, 0, 16));
            return;
        case ValueKind::Store:
            store_value(item, item.operands[0], Address::in_slot({item.slot->value}));
            return;
        case ValueKind::PointerStore:
            store_value(item, item.operands[1], address_of(item.operands[0], 16));
            return;
        case ValueKind::GlobalStore:
            store_value(item, item.operands[0], object_address(*item.object, 0, 16));
            return;
        default: break;
        }
        diagnostics_.error(item.location,
                           "AArch64 selection met an unexpanded 128-bit integer operation");
    }

    void memory_value(mir::ValueId id, const Address& address, bool read) {
        const auto type = value(id).type;
        const auto alignment = aggregate_alignment(type);
        if (const auto found = aggregates_.find(id.value); found != aggregates_.end()) {
            const auto home = Address::in_slot(found->second);
            copy_bytes(read ? home : address, read ? address : home, aggregate_bytes(type), alignment);
        } else if (vector_parts_.contains(id.value)) {
            vector_memory(id, address, read, alignment);
        } else {
            unsigned offset = 0;
            for (const auto part : chunks(id)) {
                const auto bytes = std::min<unsigned>((bits_of(id) + 7U) / 8U - offset,
                                                      (part.mode.bits + 7U) / 8U);
                const auto at = advanced(address, offset, bytes);
                if (read) load_bytes(part, at, bytes, is_signed_integer(hir_, type), false);
                else store(part, at, bytes);
                offset += bytes;
            }
        }
    }

    Address incoming_endpoint(const ValuePiece& piece) {
        if (piece.indirect_value_bits) {
            if (piece.location.kind == LocationKind::Register)
                return Address::at(*incoming_piece(piece, 64, location_));
            // A tail call can reuse the stack slot carrying this address.
            const auto slot = incoming_slot(static_cast<unsigned>(callee_stack_offset(piece, *abi_)), 8, location_);
            const auto pointer = new_register(64);
            auto capture = target(Opcode::Load64);
            capture.defs = {pointer};
            capture.operands = {machine::StackSlotOperand{slot, 0, machine::i64}};
            capture.may_load = true;
            entry_code_.push_back(std::move(capture));
            return Address::at(pointer);
        }
        return Address::in_slot(incoming_slot(static_cast<unsigned>(callee_stack_offset(piece, *abi_)),
                                             (piece.value_bits + 7U) / 8U, location_));
    }

    void lower_parameter(const mir::ManagedValue& item) {
        const auto& arguments = layout_->call.arguments;
        if (item.parameter_index >= arguments.size()) {
            diagnostics_.error(item.location, "AArch64 parameter has no ABI placement");
            return;
        }
        const auto& assignment = arguments[item.parameter_index];
        // A parameter that the plan leaves unread, and an `out` one whose
        // cell the function returns, arrive nowhere.
        const auto& entity = hir_.function(source_->source);
        if (assignment.pieces.empty() || planned_unread(entity, item.parameter_index) ||
            (planned_output(entity, item.parameter_index) &&
             item.parameter_index < entity.parameters.size() &&
             entity.parameters[item.parameter_index].mode == ParameterMode::Out)) {
            return;
        }
        // An `inout` one whose cell the function returns arrives as the
        // cell's initial value.
        if (const auto found = cell_initials_.find(item.parameter_index);
            found != cell_initials_.end()) {
            const auto& piece = assignment.pieces.front();
            const auto physical = transport_register(piece.location.reg, item.location);
            if (physical) capture_into(found->second, *physical);
            return;
        }
        if (!parameter_outputs_.empty() && !item.slot && !item.parameter_address &&
            !item.parameter_byte_offset && assignment.pieces.size() == 1 &&
            (assignment.indirect || assignment.pieces.front().location.kind == LocationKind::Stack) &&
            (entity.parameters[item.parameter_index].mode != ParameterMode::In ||
             manual_register(entity.parameters[item.parameter_index].physical_location))) {
            memory_value(item.id, incoming_endpoint(assignment.pieces.front()), true);
            return;
        }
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
                const auto destination = reg(item.id);
                const auto unit = floating_register(destination) ? destination : new_floating(bits);
                capture_into(unit, *physical);
                if (unit != destination) move(destination, unit);
            } else if (const auto part = incoming_piece(*piece, bits, item.location)) {
                copy(reg(item.id), *part);
            }
            return;
        }

        if (const auto found = aggregates_.find(item.id.value); found != aggregates_.end()) {
            lower_aggregate_parameter(item, assignment, found->second);
            return;
        }
        if (const auto parts = vector_parts_.find(item.id.value); parts != vector_parts_.end()) {
            if (assignment.indirect && assignment.pieces.size() == 1 &&
                assignment.pieces.front().indirect_value_bits == bits_of(item.id)) {
                const auto address = incoming_piece(assignment.pieces.front(), 64, item.location);
                if (address) vector_memory(item.id, Address::at(*address), true, aggregate_alignment(item.type));
            } else if (vector_register_pieces(item.id, assignment)) {
                for (const auto& piece : assignment.pieces)
                    capture_into(parts->second[piece.value_bit_offset / 128], *physical_register(piece.location.reg));
            } else {
                const auto slot = vector_slot(item.id, false);
                lower_aggregate_parameter(item, assignment, slot);
                vector_memory(item.id, Address::in_slot(slot), true, 16);
            }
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
        if (into == to && (track_tail_inputs_ || !parameter_outputs_.empty()))
            incoming_units_.emplace(to.id, physical);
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
            const auto bits = piece.value_bits > 64 ? 128U : piece.value_bits > 32 ? 64U : 32U;
            const auto aligned =
                std::min(result_.function.stack_slots[slot.value].alignment, offset_alignment(offset));
            if (bits == 128 && !floating_piece(piece, aligned)) {
                unsupported(item.location, "record pieces wider than 64 bits below their alignment");
                return;
            }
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
               (piece.value_bits == 32 || piece.value_bits == 64 || piece.value_bits == 128) &&
               alignment >= piece.value_bits / 8U;
    }

    // The bits of `piece` of a record at `address`, which is `alignment`
    // aligned: in a floating register for a floating piece, otherwise in a
    // general register.
    Register load_transported(const Address& address, const ValuePiece& piece,
                              unsigned alignment) {
        if (piece.value_bits > 64 && !floating_piece(piece, alignment)) {
            unsupported(location_, "record pieces wider than 64 bits below their alignment");
            return new_register(64);
        }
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
        auto instruction = target(options_.code_model == CodeModel::Large ? Opcode::AbsoluteAddress : Opcode::Adr);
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
        if (options_.code_model != CodeModel::Small) {
            auto address = target(options_.code_model == CodeModel::Large ? Opcode::AbsoluteAddress :
                                  got ? Opcode::LoadGotLiteral : Opcode::Adr);
            address.operands = {std::move(symbol)};
            address.defs = {to};
            address.may_load = got;
            emit(std::move(address));
            return;
        }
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

    void thread_local_address(Register to, hir::ObjectId id) {
        const auto& object = hir_.object(id);
        const auto model = native::elf_tls_model(object, options_);
        const machine::SymbolOperand symbol{object.link_symbol, 0, false, id};
        const auto tp = new_register(64);
        define(Opcode::ReadThreadPointer, tp, {}, {});
        if (native::uses_tls_descriptor(model)) {
            const auto result = gpr(0, 64);
            auto& resolve = define(Opcode::TlsDescriptor, result, {}, {});
            resolve.operands = {symbol};
            resolve.clobbers = {gpr(1, 64), gpr(link_register, 64), flags_register()};
            resolve.may_load = resolve.has_side_effects = true;
            define(Opcode::Add, to, {tp, result}, {});
            return;
        }
        const auto intermediate = new_register(64);
        if (model == native::TlsModel::LocalExec) {
            const auto add = [&](Opcode opcode, Register dst, Register src) {
                auto& word = define(opcode, dst, {src}, {});
                word.operands.push_back(symbol);
            };
            add(Opcode::AddTprelHigh, intermediate, tp);
            add(Opcode::AddTprelLow, to, intermediate);
        } else {
            auto& load = define(Opcode::LoadTprel, intermediate, {}, {});
            load.operands.push_back(symbol);
            load.may_load = true;
            define(Opcode::Add, to, {tp, intermediate}, {});
        }
    }

    // The address of `object` plus `offset` for an access of `bytes`.
    Address object_address(hir::ObjectId id, std::int64_t offset, unsigned bytes) {
        const auto& object = hir_.object(id);
        if (object.is_thread_local) {
            const auto address = new_register(64);
            thread_local_address(address, id);
            return Address::at(address, offset);
        }
        machine::SymbolOperand symbol{object.link_symbol, offset, false, id};
        const auto alignment = std::max<std::uint64_t>(
            {hir::layout_alignment(hir_, object.type, target_).value_or(1),
             object.minimum_alignment, 1});
        if (options_.code_model == CodeModel::Small && !object.fixed_address && !reaches_through_got(hir_, options_, symbol) &&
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
        // Pointer strides can exceed the size of an ABI transfer.
        return type.pointee ? hir::layout_size(hir_, *type.pointee, target_).value_or(0) : 0;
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
        const bool word = options_.machine_combine && source &&
            bits_of(index) == 64 && bits_of(*source) == 32;
        if (size == 0) {
            copy(to, base);
        } else if (std::has_single_bit(size) && shift <= 4 && word) {
            // An index that extends a 32-bit value, which the add extends.
            define(Opcode::AddExtended, to, {base, reg(*source)},
                   {shift, static_cast<std::uint64_t>(is_signed ? Extend::Sxtw : Extend::Uxtw)});
        } else if (std::has_single_bit(size)) {
            define(Opcode::AddShifted, to, {base, scaled}, {shift});
        } else {
            // A long multiply extends both W inputs. The positive stride
            // must survive the same extension as the index.
            using I = aarch64::Instruction;
            const auto op = is_signed ? I::Smaddl : I::Umaddl;
            if (word && size <= low_mask(is_signed ? 31 : 32) && subtarget_.has_instruction(op) &&
                (options_.optimize_for != OptimizationGoal::Speed ||
                 subtarget_.latency(op) <= subtarget_.latency(I::Madd))) {
                const auto factor = constant(32, size);
                define(is_signed ? Opcode::Smaddl : Opcode::Umaddl, to, {reg(*source), factor, base});
            } else {
                const auto factor = constant(64, size);
                define(Opcode::Madd, to, {scaled, factor, base});
            }
        }
    }

    void add_offset(Register to, Register base, std::int64_t offset) {
        const auto bits = static_cast<std::uint64_t>(offset);
        const auto magnitude = offset < 0 ? -bits : bits;
        if (offset == 0) {
            copy(to, base);
        } else if (arithmetic_immediate(magnitude)) {
            define(offset < 0 ? Opcode::SubImmediate : Opcode::AddImmediate, to, {base},
                   {magnitude});
        } else {
            define(Opcode::Add, to, {base, constant(64, bits)});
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

    struct StoreBase {
        mir::ValueId base;
        mir::ValueId index;
        unsigned shift;
        std::optional<Register> address;
    };

    struct StoreOffset {
        unsigned group;
        std::uint64_t offset;
    };

    // Share one extended base across a run of stores with constant offsets.
    void find_store_bases(bool naked) {
        store_bases_.clear();
        store_offsets_.clear();
        if (naked || !options_.machine_combine || !options_.machine_dce ||
            !options_.register_allocation || options_.optimize_for != OptimizationGoal::Speed) return;
        for (const auto& block : source_->blocks) {
            using Key = std::tuple<std::uint32_t, std::uint32_t, unsigned>;
            std::map<Key, std::vector<std::pair<mir::ValueId, std::uint64_t>>> groups;
            const auto finish = [&] {
                for (const auto& [key, stores] : groups) {
                    // Each nonzero lane replaces its own index add. One
                    // ADD (extended register) supplies the shared address.
                    if (std::ranges::count_if(stores, [](const auto& store) {
                            return store.second != 0;
                        }) < 2) continue;
                    const auto [base, index, shift] = key;
                    const auto group = static_cast<unsigned>(store_bases_.size());
                    store_bases_.push_back({mir::ValueId{base}, mir::ValueId{index}, shift, {}});
                    for (const auto& [id, offset] : stores)
                        store_offsets_.emplace(id.value, StoreOffset{group, offset});
                }
                groups.clear();
            };
            for (const auto id : block.values) {
                const auto& store = value(id);
                if (store.kind == mir::ValueKind::Call || store.kind == mir::ValueKind::MachineInstruction)
                    finish();
                if (store.kind != mir::ValueKind::PointerStore || store.is_volatile_access ||
                    !is_general_scalar(hir_, value(store.operands[1]).type)) continue;
                const auto pointer = through_casts(store.operands[0]);
                const auto& indexed = value(pointer);
                if (indexed.kind != mir::ValueKind::IndexedAddress || phi_addresses_.contains(pointer.value)) continue;
                const auto scale = element_size(indexed);
                const auto bytes = (bits_of(store.operands[1]) + 7U) / 8U;
                if (scale != bytes || !std::has_single_bit(scale) || scale > 8) continue;
                const auto base = indexed.operands[0];
                const auto& root = value(through_casts(base));
                if (root.kind != mir::ValueKind::SlotAddress) continue;
                const auto& slot = source_->slots[root.slot->value];
                if (slot.physical_location || slot.result) continue;
                const auto extent = result_.function.stack_slots[slot.id.value].size;
                const auto index = indexed.operands[1];
                bool is_signed = false;
                const auto narrow = extension_source(index, is_signed);
                if (!narrow || is_signed || bits_of(*narrow) != 32 || bits_of(index) != 64) continue;
                const auto shift = static_cast<unsigned>(std::countr_zero(scale));
                const auto& sum = value(*narrow);
                if (sum.kind != mir::ValueKind::Binary || sum.binary != mir::BinaryOperation::Add)
                    groups.try_emplace({base.value, narrow->value, shift}).first->second.emplace_back(id, 0);
                else {
                    const auto constant = constant_of(sum.operands[1]);
                    if (!constant || !*constant || uses_[pointer.value] != 1 ||
                        uses_[index.value] != 1 || uses_[narrow->value] != 1 ||
                        *constant > std::numeric_limits<std::uint32_t>::max() - extent / scale ||
                        !encodable_memory_offset(static_cast<std::int64_t>(*constant * scale), bytes)) continue;
                    const auto found = groups.find({base.value, sum.operands[0].value, shift});
                    // The earlier zero-offset store requires a valid index
                    // into this frame object. Its extent bounds the unsigned
                    // index, so adding this lane's offset cannot wrap a W.
                    if (found != groups.end()) found->second.emplace_back(id, *constant * scale);
                }
            }
            finish();
        }
    }

    Address store_address(const mir::ManagedValue& item, unsigned bytes) {
        const auto found = store_offsets_.find(item.id.value);
        if (found == store_offsets_.end()) return address_of(item.operands[0], bytes);
        const auto [group, offset] = found->second;
        auto& base = store_bases_[group];
        if (!base.address) {
            const auto root = reg(base.base);
            const auto index = reg(base.index);
            base.address = compute(Opcode::AddExtended, 64, {root, index},
                                   {base.shift, static_cast<unsigned>(Extend::Uxtw)});
        }
        return Address::at(*base.address, static_cast<std::int64_t>(offset));
    }

    // The address an access of `bytes` through `pointer` uses, folding a
    // frame slot, a constant displacement, or a scaled index.
    Address address_of(mir::ValueId pointer, unsigned bytes) {
        if (options_.combine_addresses && !options_.position_independent) {
            if (const auto path = mir::object_offset(*source_, hir_, subtarget_, pointer, uses_))
                return object_address(path->object, path->bytes, bytes);
        }
        const auto& source = value(through_casts(pointer));
        if (source.kind == mir::ValueKind::SlotAddress) {
            return Address::in_slot({source.slot->value});
        }
        if (source.kind == mir::ValueKind::IndexedAddress) {
            // An index that the access cannot scale reads the address's own
            // register, which its lowering computes once for every user.
            const auto size = element_size(source);
            // A PHI already needs this computed pointer. Reusing it allows
            // the preceding access to advance its base with writeback.
            // A shared pair base also lets all fields use the same
            // register when selecting interleaved loads.
            if ((options_.peephole2 && phi_addresses_.contains(source.id.value)) ||
                pair_bases_.contains(source.id.value))
                return Address::at(reg(source.id));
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
                if (options_.peephole2 && phi_addresses_.contains(inner.id.value)) break;
                const auto inner_known = inner.kind == mir::ValueKind::IndexedAddress
                    ? constant_of(inner.operands[1]) : std::nullopt;
                if (!inner_known) break;
                const auto sum = static_cast<std::int64_t>(
                    static_cast<std::uint64_t>(offset) + *inner_known * element_size(inner));
                const bool slot =
                    value(through_casts(inner.operands[0])).kind ==
                        mir::ValueKind::SlotAddress &&
                    sum >= 0 && sum <= std::numeric_limits<std::int32_t>::max();
                if (!slot && !encodable_memory_offset(sum, bytes)) break;
                offset = sum;
                root = inner.operands[0];
            }
            const auto& origin = value(through_casts(root));
            if (origin.kind == mir::ValueKind::SlotAddress && offset >= 0 &&
                offset <= std::numeric_limits<std::int32_t>::max()) {
                return Address::in_slot({origin.slot->value}, offset);
            }
            if (encodable_memory_offset(offset, bytes)) {
                return Address::at(reg(through_casts(root)), offset);
            }
            return distant_address(reg(base), offset, bytes);
        } else if (size == bytes || size == 1) {
            const auto shift = size == 1 ? 0U : static_cast<unsigned>(std::countr_zero(size));
            // A 32-bit index that a cast extends, which the access extends.
            bool is_signed = false;
            const auto source = extension_source(index, is_signed);
            if (options_.machine_combine && source && bits_of(index) == 64) {
                const auto& input = value(*source);
                const auto bits = bits_of(*source);
                const bool zero_extending_load = !is_signed && !is_signed_integer(hir_, input.type) &&
                    (bits == 8 || bits == 16) && !extended_loads_.contains(source->value) &&
                    !cell_loads_.contains(source->value) && !vanishing_values_.contains(source->value) &&
                    (!input.slot || !hard_slots_.contains(input.slot->value)) &&
                    (input.kind == mir::ValueKind::Load || input.kind == mir::ValueKind::GlobalLoad ||
                     input.kind == mir::ValueKind::IndexedLoad ||
                     (input.kind == mir::ValueKind::PointerLoad &&
                      !returned_channels_.contains(input.operands.front().value)));
                if (bits == 32 || zero_extending_load)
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

    // The proven alignment of a vector access: its slot's or object's, or
    // through a pointer that of the pointer's element type, as the lanes of
    // a vectorized loop keep their elements' alignment.
    unsigned vector_alignment(const mir::ManagedValue& item) const {
        if (item.slot || item.object) {
            return access_alignment(item, item.kind == mir::ValueKind::Store ||
                                                  item.kind == mir::ValueKind::GlobalStore
                                              ? value(item.operands.front()).type
                                              : item.type);
        }
        if (item.memory_alignment != 0) return item.memory_alignment;
        const auto& pointer = hir_.type(value(item.operands.front()).type);
        return pointer.pointee ? static_cast<unsigned>(
                                     hir::natural_alignment(hir_, *pointer.pointee, target_).value_or(1))
                               : 1U;
    }

    // An address in one register.
    Register address_register(const Address& address) {
        if (address.kind == Address::Kind::Slot) {
            return slot_address(address.slot, static_cast<std::int32_t>(address.offset));
        }
        if (address.kind == Address::Kind::Base && address.offset != 0) {
            const auto sum = new_register(64);
            add_offset(sum, address.base, address.offset);
            return sum;
        }
        return advanced(address, 0, 16).base;
    }

    // A vector access below its natural alignment (-mstrict-align): ld1 or
    // st1 of its bytes, which need no alignment and leave the lanes in
    // little-endian order.
    void load_vector_split(Register to, const Address& address, const VectorShape& shape,
                           bool is_volatile) {
        const auto base = address_register(address);
        auto instruction = target(Opcode::VectorLd1);
        instruction.operands = {register_operand(base), immediate_operand(shape.bytes())};
        instruction.uses = {base};
        instruction.defs = {to};
        instruction.may_load = true;
        instruction.has_side_effects = is_volatile;
        emit(std::move(instruction));
    }

    void store_vector(Register data, const Address& address, const VectorShape& shape,
                      unsigned alignment, bool is_volatile) {
        const auto bytes = shape.bits / 8U;
        if (!resolved_bool(options_, "m.strict-align") || alignment >= bytes) {
            store(data, address, bytes, 16, is_volatile);
            return;
        }
        const auto base = address_register(address);
        auto instruction = target(Opcode::VectorSt1);
        instruction.operands = {register_operand(data), register_operand(base), immediate_operand(shape.bytes())};
        instruction.uses = {data, base};
        instruction.may_store = true;
        instruction.has_side_effects = is_volatile;
        emit(std::move(instruction));
    }

    // Stores the value `data` of `item`, a store, at `address`.
    void store_value(const mir::ManagedValue& item, mir::ValueId data, const Address& address) {
        if (carried_.contains(data.value)) {
            store_lane(item, value(through_copies(data)), address);
            return;
        }
        const auto bytes = (bits_of(data) + 7U) / 8U;
        if (is_floating(hir_, value(data).type) && bytes == 16) {
            const auto alignment = access_alignment(item, value(data).type);
            if (soft_quad(value(data).type)) {
                const auto base = advanced(address, 0, 8);
                const auto [low, high] = wide_.at(data.value);
                const auto aligned = resolved_bool(options_, "m.strict-align") ? alignment : 8U;
                store_piece(low, base, 64, aligned, item.is_volatile_access);
                store_piece(high, advanced(base, 8, 8), 64, aligned, item.is_volatile_access);
                return;
            }
            if (quad_transfer_ && resolved_bool(options_, "m.strict-align") && alignment < 16) {
                store(reg(data), Address::in_slot(*quad_transfer_), 16);
                for (unsigned offset : {0U, 8U}) {
                    const auto half = new_register(64);
                    load_bytes(half, Address::in_slot(*quad_transfer_, offset), 8, false, false);
                    store_piece(half, advanced(address, offset, 8), 64, alignment, item.is_volatile_access);
                }
                return;
            }
            store_vector(reg(data), address, {128, 64, 2, false}, alignment,
                         item.is_volatile_access);
            return;
        }
        if (const auto shape = shape_of(data)) {
            store_vector(reg(data), address, *shape, vector_alignment(item), item.is_volatile_access);
            return;
        }
        auto source = data;
        const auto& cast = value(data);
        if (options_.machine_dce && cast.kind == mir::ValueKind::Cast &&
            cast.cast == mir::CastOperation::Truncate && foldable(data, item)) {
            const auto input = cast.operands.front();
            // Integer stores read only the low bytes of their data register.
            if (registers_[input.value] && is_general_scalar(hir_, value(input).type) &&
                !claimed(input)) source = input;
        }
        store(zero_or_register(source), address, bytes, access_alignment(item, value(data).type),
              item.is_volatile_access);
    }

    void load_quad(const mir::ManagedValue& item, const Address& address) {
        const auto base = advanced(address, 0, 8);
        const auto alignment = resolved_bool(options_, "m.strict-align")
            ? access_alignment(item, item.type) : 8U;
        const auto [low, high] = wide_.at(item.id.value);
        copy(low, load_piece(base, 64, alignment, item.is_volatile_access));
        copy(high, load_piece(advanced(base, 8, 8), 64, alignment, item.is_volatile_access));
    }

    void load(const mir::ManagedValue& item, Register to, const Address& address,
              unsigned bytes) {
        if (is_floating(hir_, item.type) && bytes == 16 && resolved_bool(options_, "m.strict-align") &&
            access_alignment(item, item.type) < bytes) {
            if (quad_transfer_) {
                for (unsigned offset : {0U, 8U}) {
                    const auto half = load_piece(advanced(address, offset, 8), 64,
                        access_alignment(item, item.type), item.is_volatile_access);
                    store(half, Address::in_slot(*quad_transfer_, offset), 8);
                }
                load_bytes(to, Address::in_slot(*quad_transfer_), 16, false, false);
                return;
            }
            load_vector_split(to, address, {128, 64, 2, false}, item.is_volatile_access);
            return;
        }
        if (const auto shape = vector_shape(item.type)) {
            if (resolved_bool(options_, "m.strict-align") && vector_alignment(item) < bytes) {
                load_vector_split(to, address, *shape, item.is_volatile_access);
                return;
            }
            load_bytes(to, address, bytes, false, item.is_volatile_access);
            return;
        }
        auto is_signed = is_signed_integer(hir_, item.type);
        const auto narrow = to;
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
        } else {
            load_bytes(to, address, bytes, is_signed, item.is_volatile_access);
        }
        if (to != narrow && uses_[item.id.value] != 1) copy(narrow, to);
    }

    void load_bytes(Register to, const Address& address, unsigned bytes, bool is_signed,
                    bool is_volatile) {
        const auto opcode = bytes == 1   ? (is_signed ? Opcode::LoadS8 : Opcode::LoadU8)
                            : bytes == 2 ? (is_signed ? Opcode::LoadS16 : Opcode::LoadU16)
                            : bytes == 4 ? (is_signed && to.mode.bits > 32 ? Opcode::LoadS32 : Opcode::Load32)
                            : bytes == 16 ? Opcode::Load128
                                          : Opcode::Load64;
        auto instruction = target(opcode);
        append_address(instruction, address);
        instruction.defs.push_back(to);
        instruction.may_load = true;
        instruction.has_side_effects = is_volatile;
        emit(std::move(instruction));
    }

    // A store has side effects only where it is volatile.
    void store(Register data, const Address& address, unsigned bytes, unsigned alignment = 16,
               bool is_volatile = false) {
        if (resolved_bool(options_, "m.strict-align") && alignment < bytes) {
            if (is_zero_register(data)) data = constant(data.mode.bits, 0);
            if (floating_register(data)) {
                const auto bits = new_register(data.mode.bits);
                move(bits, data);
                data = bits;
            }
            store_piece(data, address, bytes * 8U, alignment, is_volatile);
            return;
        }
        const auto opcode = bytes == 1   ? Opcode::Store8
                            : bytes == 2 ? Opcode::Store16
                            : bytes == 4 ? Opcode::Store32
                            : bytes == 16 ? Opcode::Store128
                                          : Opcode::Store64;
        auto instruction = target(opcode);
        instruction.operands.push_back(register_operand(data));
        if (!is_zero_register(data)) instruction.uses.push_back(data);
        append_address(instruction, address);
        instruction.may_store = true;
        instruction.has_side_effects = is_volatile;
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
        const auto found = *constant_shift(shift, true);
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

    // In an unsigned comparison with a nonnegative bound that fits the
    // signed field, either extension places a negative input above it.
    // A W compare of the unsigned field can consume a zero-extending load
    // or UMOV directly. Keep an extension which another user already needs.
    mir::ValueId comparison_input(mir::ValueId left, mir::ValueId right, Condition holds) const {
        if (!options_.machine_combine || signed_condition(holds) || folded_.contains(left.value) ||
            folded_.contains(right.value)) return left;
        const auto bound = constant_of(right);
        if (!bound) return left;
        const auto view = through_copies(left);
        bool sign = false;
        const auto field = extension_source(view, sign);
        if (field && sign && uses_[view.value] == 1) {
            const auto bits = bits_of(*field);
            if ((bits == 8 || bits == 16 || bits == 32) && *bound <= low_mask(bits - 1)) return *field;
        }
        return left;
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
        left = comparison_input(left, right, condition);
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

    // x > r || x < -r, and the corresponding inclusive or inside tests,
    // compare the magnitude once. This holds for either sign of r and
    // both ordered comparisons fail when either operand is NaN.
    std::optional<Condition> magnitude_comparison(const Chain& chain) {
        if (!options_.machine_combine || chain.comparisons.size() != 2 ||
            options_.floating_environment.behavior != floating::ExceptionBehavior::Ignore) return std::nullopt;
        for (unsigned first = 0; first < 2; ++first) {
            const auto& upper = value(chain.comparisons[first]);
            const auto& lower = value(chain.comparisons[1 - first]);
            if (!floating_operands(upper) || !floating_operands(lower)) return std::nullopt;
            const auto subject = upper.operands[0], bound = upper.operands[1], negative = lower.operands[1];
            if (subject != lower.operands[0] || folded_.contains(subject.value) || folded_.contains(bound.value))
                continue;
            const auto holds = *floating_condition(upper.binary);
            if (chain.any ? (holds != Condition::Gt && holds != Condition::Ge)
                          : (holds != Condition::Mi && holds != Condition::Ls)) continue;
            if (floating_condition(lower.binary) != floating_swapped(holds)) continue;
            const auto& neg = value(negative);
            const auto& rhs = value(bound);
            const auto bits = bits_of(subject);
            if (bits != 32 && bits != 64) continue;
            const bool opposite = neg.kind == mir::ValueKind::Unary && neg.unary == mir::UnaryOperation::Negate &&
                                  neg.operands[0] == bound;
            const bool constants = neg.kind == mir::ValueKind::ConstantFloating &&
                                   rhs.kind == mir::ValueKind::ConstantFloating &&
                                   (rhs.integer ^ neg.integer) == (std::uint64_t{1} << (bits - 1));
            if ((!opposite && !constants) || (!zero_constant(bound) && !registers_[bound.value])) continue;
            const auto magnitude = compute_floating(Opcode::Fabs, bits, {reg(subject)});
            if (zero_constant(bound)) flag_instruction(Opcode::FcmpeZero, {magnitude});
            else flag_instruction(Opcode::Fcmpe, {magnitude, reg(bound)});
            return holds;
        }
        return std::nullopt;
    }

    Condition emit_chain(const Chain& chain) {
        if (const auto magnitude = magnitude_comparison(chain)) return *magnitude;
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
        left = comparison_input(left, right, holds);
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

    bool high_word(mir::ValueId id) const {
        return bits_of(id) == 32 && (binary_is(id, mir::BinaryOperation::UnsignedMultiplyHigh) ||
                                     binary_is(id, mir::BinaryOperation::SignedMultiplyHigh));
    }

    // Extract the high word and any following right shift in one X shift.
    // Its low word is the result, even for a negative signed product.
    void extract_high_word(Register to, const mir::ManagedValue& product,
                           bool arithmetic, unsigned shift) {
        const bool sign = product.binary == mir::BinaryOperation::SignedMultiplyHigh;
        const auto wide = compute(sign ? Opcode::Smull : Opcode::Umull, 64,
                                  {reg(product.operands[0]), reg(product.operands[1])});
        const auto shifted = compute(arithmetic ? Opcode::AsrImmediate : Opcode::LsrImmediate,
                                     64, {wide}, {32U + shift});
        copy(to, shifted);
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
            if (add && folded && binary_is(*folded, BinaryOperation::Subtract)) {
                const auto& difference = value(*folded);
                const auto base = compute(Opcode::Sub, width, {reg(other), reg(difference.operands[1])});
                define_shifted(Opcode::Add, to, base, difference.operands[0]);
                return;
            }
            if (folded && binary_is(*folded, BinaryOperation::Multiply)) {
                const auto& product = value(*folded);
                if (const auto factors = long_product(product)) {
                    using I = aarch64::Instruction;
                    const auto cost = factors->is_signed ? (add ? I::Smaddl : I::Smsubl)
                                                         : (add ? I::Umaddl : I::Umsubl);
                    if (price_long_product(product, cost, add ? I::Madd : I::Msub)) {
                        define(factors->is_signed ? (add ? Opcode::Smaddl : Opcode::Smsubl)
                                                  : (add ? Opcode::Umaddl : Opcode::Umsubl),
                               to, {factors->left, factors->right, reg(other)});
                        return;
                    }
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
                using I = aarch64::Instruction;
                if (price_long_product(item, factors->is_signed ? I::Smull : I::Umull, I::Mul)) {
                    define(factors->is_signed ? Opcode::Smull : Opcode::Umull, to,
                           {factors->left, factors->right});
                    return;
                }
            }
            if (options_.machine_combine && known) {
                const auto factor = value_of(*known);
                if (factor > 2 && std::has_single_bit(factor - 1)) {
                    const auto x = reg(left);
                    define(Opcode::Add, to, {x, x}, {0, static_cast<unsigned>(std::countr_zero(factor - 1))});
                    return;
                }
            }
            define(Opcode::Mul, to, {reg(left), reg(right)});
            return;
        case BinaryOperation::SignedMultiplyHigh:
        case BinaryOperation::UnsignedMultiplyHigh:
            if (bits == 32) {
                extract_high_word(to, item, false, 0);
                return;
            }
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
            if (folded && high_word(left)) {
                extract_high_word(to, value(left), arithmetic, static_cast<unsigned>(*known));
                return;
            }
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

    bool price_long_product(const mir::ManagedValue& product, InstructionCostId long_form,
                            InstructionCostId ordinary) const {
        // Where a load has already extended a factor, the long form need
        // not save a separate extension. Favor it only at equal or lower cost.
        return options_.optimize_for != OptimizationGoal::Speed ||
               std::ranges::none_of(product.operands,
                   [&](mir::ValueId id) { return load_extensions_.contains(id.value); }) ||
               subtarget_.latency(long_form) <= subtarget_.latency(ordinary);
    }

    std::optional<LongFactors> long_product(const mir::ManagedValue& product) {
        if (!options_.machine_combine || bits_of(product.id) != 64) return std::nullopt;
        struct Extended {
            mir::ValueId source;
            bool is_signed{};
        };
        const auto extended = [&](mir::ValueId id) -> std::optional<Extended> {
            if (load_extensions_.contains(id.value)) {
                const auto& cast = value(id);
                if (bits_of(cast.operands.front()) != 32) return std::nullopt;
                // The extending load defines this register. Its W view
                // recovers the word regardless of the extension it used.
                return Extended{id, cast.cast == mir::CastOperation::SignExtend};
            }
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
        if ((item.cast == CastOperation::SignExtend || item.cast == CastOperation::ZeroExtend) &&
            fused_.contains(operand.value)) {
            const auto holds = emit_comparison(value(operand));
            define(Opcode::Cset, to, {}, {static_cast<std::uint64_t>(holds)})
                .uses.push_back(flags_register());
            return;
        }
        // Truncation followed by extension can keep the original word
        // when all the discarded bits already equal the extension.
        if (options_.machine_combine &&
            (item.cast == CastOperation::ZeroExtend || item.cast == CastOperation::SignExtend) &&
            value(operand).kind == mir::ValueKind::Cast &&
            value(operand).cast == CastOperation::Truncate) {
            const auto wide = value(operand).operands.front();
            const auto width = bits_of(wide);
            if (width == to_bits && width > from_bits && registers_[wide.value] &&
                !folded_.contains(wide.value)) {
                auto zeros = mir::known_leading_zeros(*source_, hir_, wide);
                // A signed remainder of a nonnegative dividend is between
                // zero and the dividend, even for a negative divisor.
                if (binary_is(wide, mir::BinaryOperation::SignedRemainder))
                    zeros = mir::known_leading_zeros(*source_, hir_, value(wide).operands.front());
                if (zeros >= width - from_bits + (item.cast == CastOperation::SignExtend)) {
                    move(to, reg(wide));
                    return;
                }
            }
        }
        scalar_cast(item.cast, to, from, to_bits, from_bits);
    }

    void scalar_cast(mir::CastOperation cast, Register to, Register from, unsigned to_bits, unsigned from_bits) {
        using mir::CastOperation;
        switch (cast) {
        case CastOperation::SignExtend:
        case CastOperation::ZeroExtend: {
            const bool is_signed = cast == CastOperation::SignExtend;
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
        // Select related constants with one literal and a conditional operation.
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
            const bool negate = t != f && ((t + f) & mask) == 0;
            if (negate || (t ^ f) == mask) {
                const auto cost = [&](mir::ValueId id, std::uint64_t literal) {
                    return uses_[id.value] > 1 ? 0U : subtarget_.integer_constant_materialization_cost(
                        {operation_bits(bits_of(id)), literal, 0, false});
                };
                const bool keep_truth = cost(truth, t) <= cost(falsity, f);
                const auto base = reg(keep_truth ? truth : falsity);
                return conditional(negate ? Opcode::Csneg : Opcode::Csinv,
                                   keep_truth ? condition : invert(condition), {base, base});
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

    // Immediate FMOV, a load including its literal's storage when cheaper
    // for size, or FMOV from materialized bits in a general register.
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
        const bool size = options_.optimize_for == OptimizationGoal::Size ||
                          options_.optimize_for == OptimizationGoal::MinimumSize;
        const auto load_words = options_.code_model == CodeModel::Tiny ? 1U : 2U;
        if (size && (bits == 32 || bits == 64) && options_.code_model != CodeModel::Large &&
            constant_instructions(bits_value, bits) + 1U > load_words + bits / 32U) {
            pool_constant(Opcode::ScalarPoolConstant, to, bits_value, 0, bits / 8U);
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

    // Lane zero already occupies the register's scalar view.
    std::optional<mir::ValueId> low_floating_lane(mir::ValueId id) const {
        const auto& extract = value(id);
        if (extract.kind != mir::ValueKind::ExtractElement ||
            constant_of(extract.operands[1]) != 0) return std::nullopt;
        const auto source = extract.operands[0];
        const auto shape = shape_of(source);
        if (!shape || !shape->floating || shape->bits > 128 || shape->lanes < 2) return std::nullopt;
        return source;
    }

    // Scaling the rounded conversion by an exact power of two changes
    // only its exponent. Even 2^-64 stays normal at both FP widths.
    std::optional<std::pair<mir::ValueId, unsigned>> fixed_conversion(const mir::ManagedValue& item) const {
        using mir::BinaryOperation;
        if (item.kind != mir::ValueKind::Binary ||
            (item.binary != BinaryOperation::Multiply && item.binary != BinaryOperation::SignedDivide) ||
            options_.floating_environment.behavior != floating::ExceptionBehavior::Ignore) return std::nullopt;
        for (unsigned i = 0; i < 2; ++i) {
            if (i && item.binary == BinaryOperation::SignedDivide) break;
            const auto id = item.operands[i];
            const auto& cast = value(id);
            const auto& scale = value(item.operands[1 - i]);
            if (cast.kind != mir::ValueKind::Cast || scale.kind != mir::ValueKind::ConstantFloating ||
                (cast.cast != mir::CastOperation::SignedIntegerToFloat &&
                 cast.cast != mir::CastOperation::UnsignedIntegerToFloat)) continue;
            const auto bits = bits_of(cast.operands.front());
            if (bits > 64 || (bits_of(id) != 32 && bits_of(id) != 64)) continue;
            const double factor = bits_of(id) == 32 ?
                static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(scale.integer))) :
                std::bit_cast<double>(scale.integer);
            int exponent{};
            if (std::frexp(factor, &exponent) != 0.5) continue;
            const auto shift = item.binary == BinaryOperation::Multiply ? 1 - exponent : exponent - 1;
            if (shift > 0 && static_cast<unsigned>(shift) <= operation_bits(bits))
                return std::pair{id, static_cast<unsigned>(shift)};
        }
        return std::nullopt;
    }

    void lower_floating_binary(const mir::ManagedValue& item) {
        using mir::BinaryOperation;
        const auto to = reg(item.id);
        const auto left = item.operands[0];
        const auto right = item.operands[1];
        const auto input = [&](mir::ValueId id) {
            if (folded_.contains(id.value)) {
                if (const auto source = low_floating_lane(id)) return reg(*source);
            }
            return reg(id);
        };
        if (const auto fixed = fixed_conversion(item); fixed && folded_.contains(fixed->first.value)) {
            const auto& cast = value(fixed->first);
            const auto source = cast.operands.front();
            const bool sign = cast.cast == mir::CastOperation::SignedIntegerToFloat;
            define(sign ? Opcode::Scvtf : Opcode::Ucvtf, to, {extend(reg(source), bits_of(source), sign)},
                   {fixed->second});
            return;
        }
        // A product that the instruction adds or subtracts, rounding once:
        // fmadd adds it, fmsub subtracts it, and fnmsub subtracts from it.
        for (const auto side : {right, left}) {
            if (!folded_.contains(side.value) || low_floating_lane(side)) continue;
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
        define(opcode, to, {input(left), input(right)});
    }

    // --- Vectors ---

    Register new_vector(const VectorShape& shape) { return new_floating(shape.bits); }

    // The scalar constant that splat `id` repeats in every lane, if any.
    std::optional<std::uint64_t> splat_constant(mir::ValueId id) const {
        const auto& source = value(id);
        if (source.kind != mir::ValueKind::Splat) return std::nullopt;
        const auto& scalar = value(source.operands.front());
        if (scalar.kind != mir::ValueKind::ConstantInteger &&
            scalar.kind != mir::ValueKind::ConstantFloating) {
            return std::nullopt;
        }
        return scalar.integer;
    }

    // Whether `id` repeats +0.0 or -0.0 in every lane of `shape`.
    bool floating_zero_splat(mir::ValueId id, const VectorShape& shape) const {
        const auto known = splat_constant(id);
        return known && (*known & low_mask(shape.element_bits - 1U)) == 0;
    }

    // A vector of `shape` whose every lane holds the low element bits of
    // `bits_value`: movi of 0, all ones, or a byte, halfword, or word of up
    // to 8 bits; fmov of an 8-bit floating immediate; otherwise dup of a
    // general register.
    void vector_constant(Register to, const VectorShape& shape, std::uint64_t bits_value) {
        const auto all = low_mask(shape.element_bits);
        bits_value &= all;
        if (bits_value == 0 || bits_value == all) {
            define(Opcode::VectorMovi, to, {}, {bits_value == 0 ? 0U : 0xffU, shape.bytes()});
            return;
        }
        if (shape.element_bits <= 32 && bits_value <= 0xffU) {
            define(Opcode::VectorMovi, to, {}, {bits_value, shape.arrangement()});
            return;
        }
        if (shape.floating) {
            const double number =
                shape.element_bits == 32
                    ? static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(bits_value)))
                    : std::bit_cast<double>(bits_value);
            if (encoders::fp8(number)) {
                define(Opcode::VectorFmov, to, {}, {bits_value, shape.arrangement()});
                return;
            }
        }
        // A constant of two or more instructions and its dup take more than
        // the literal pool's adrp and load when optimizing for speed.
        const auto bits = shape.element_bits > 32 ? 64U : 32U;
        if (options_.optimize_for == OptimizationGoal::Speed && constant_instructions(bits_value, bits) >= 2) {
            literal(to, shape, std::vector<std::uint64_t>(shape.lanes, bits_value));
            return;
        }
        define(Opcode::VectorDup, to, {constant(bits, bits_value)}, {shape.arrangement()});
    }

    void lower_vector(const mir::ManagedValue& item) {
        using mir::ValueKind;
        switch (item.kind) {
        case ValueKind::Splat: lower_splat(item); return;
        case ValueKind::ExtractElement: lower_extract(item); return;
        case ValueKind::InsertElement: lower_insert(item); return;
        case ValueKind::Unary: lower_vector_unary(item); return;
        case ValueKind::Binary: lower_vector_binary(item); return;
        case ValueKind::Cast: lower_vector_cast(item); return;
        case ValueKind::Select: lower_vector_select(item); return;
        default: unsupported(item.location, "this vector operation"); return;
        }
    }

    // Transfer exactly the object's bytes. A partial last register can contain
    // padding, but neither a load nor a store may touch an adjacent object.
    void vector_memory(mir::ValueId id, Address base, bool read, unsigned alignment,
                       bool is_volatile = false) {
        const auto& parts = vector_parts_.at(id.value);
        const auto size = bits_of(id) / 8U;
        const bool strict = resolved_bool(options_, "m.strict-align");
        if (parts.front().mode.bits < 128) {
            const auto lane = parts.front();
            base = advanced(base, 0, size);
            if (!read) store(lane, base, size, alignment, is_volatile);
            else if (strict && alignment < size) move(lane, load_piece(base, size * 8, alignment, is_volatile));
            else load_bytes(lane, base, size, false, is_volatile);
            return;
        }
        base = advanced(base, 0, 16);
        for (unsigned offset = 0; offset < size; offset += 16) {
            const auto part = parts[offset / 16];
            const auto bytes = std::min(16U, size - offset);
            if (bytes == 16) {
                const auto address = advanced(base, offset, 16);
                const VectorShape shape{128, 8, 16, false};
                if (!read) store_vector(part, address, shape, alignment, is_volatile);
                else if (strict && alignment < 16) load_vector_split(part, address, shape, is_volatile);
                else load_bytes(part, address, 16, false, is_volatile);
                continue;
            }
            Register accumulated{};
            for (unsigned inner = 0; inner < bytes;) {
                const auto unit = chunk_bytes(bytes - inner, strict ? alignment : 8U);
                const auto bits = unit * 8;
                const auto lane = inner / unit;
                const auto address = advanced(base, offset + inner, unit);
                if (read) {
                    const auto word = new_register(operation_bits(bits));
                    load_bytes(word, address, unit, false, is_volatile);
                    const auto next = inner + unit == bytes ? part : new_floating(128);
                    if (inner == 0) define(Opcode::VectorDup, next, {word}, {VectorShape{128, bits}.arrangement()});
                    else define(Opcode::VectorInsert, next, {accumulated, word}, {lane, bits});
                    accumulated = next;
                } else {
                    const auto word = compute(Opcode::VectorExtract, operation_bits(bits), {part}, {lane, bits});
                    store(word, address, unit, alignment, is_volatile);
                }
                inner += unit;
            }
        }
    }

    machine::StackSlotId vector_slot(mir::ValueId id, bool spill) {
        const auto slot = temporary_slot(bits_of(id) / 8, 16, "$vector", location_);
        if (spill) vector_memory(id, Address::in_slot(slot), false, 16);
        return slot;
    }

    void vector_lane(const mir::ManagedValue& item, bool insert) {
        const auto input = item.operands[0];
        const auto shape = *full_vector_shape(value(input).type);
        const auto bits = shape.element_bits;
        const auto& parts = vector_parts_.at(input.value);
        const auto known = constant_of(item.operands[1]);
        if (known && *known < shape.lanes) {
            const auto index = *known / (128 / bits);
            const auto lane = *known % (128 / bits);
            if (!insert) {
                define(shape.floating ? Opcode::VectorExtractLane : Opcode::VectorExtract,
                       reg(item.id), {parts[index]}, {lane, bits});
                return;
            }
            const auto& targets = vector_parts_.at(item.id.value);
            for (unsigned i = 0; i < parts.size(); ++i) {
                if (i != index) copy(targets[i], parts[i]);
                else if (shape.floating)
                    define(Opcode::VectorInsertLane, targets[i], {parts[i], reg(item.operands[2])}, {lane, 0, bits});
                else define(Opcode::VectorInsert, targets[i], {parts[i], reg(item.operands[2])}, {lane, bits});
            }
            return;
        }
        const auto slot = vector_slot(input, true);
        const auto bytes = bits / 8;
        const auto base = slot_address(slot, 0);
        const auto address = Address::indexed(base, lane_index(item.operands[1]),
                                              static_cast<unsigned>(std::countr_zero(bytes)));
        if (insert) {
            store(reg(item.operands[2]), address, bytes);
            vector_memory(item.id, Address::in_slot(slot), true, 16);
        } else {
            load_bytes(reg(item.id), address, bytes, false, false);
        }
    }

    // Each doubling consumes one D half. Each halving produces a D half.
    // Repeat for conversions spanning more than one element width.
    void resize_vector_parts(const mir::ManagedValue& item, VectorShape from, const VectorShape& to) {
        using mir::CastOperation;
        auto inputs = chunks(item.operands.front());
        const bool widens = from.element_bits < to.element_bits;
        const auto opcode = widens ? from.floating ? Opcode::VectorFcvtl :
                                     item.cast == CastOperation::SignExtend ? Opcode::VectorSxtl : Opcode::VectorUxtl
                                   : from.floating ? Opcode::VectorFcvtn : Opcode::VectorXtn;
        while (from.element_bits != to.element_bits) {
            const auto bits = widens ? from.element_bits * 2 : from.element_bits / 2;
            const auto count = (from.lanes - 1) / (128 / bits) + 1;
            std::vector<Register> outputs;
            if (bits == to.element_bits) outputs = chunks(item.id);
            else {
                for (unsigned i = 0; i < count; ++i) outputs.push_back(new_floating(128));
            }
            const auto arrangement = VectorShape{widens ? 128U : 64U, bits}.arrangement();
            for (unsigned i = 0; i < count; ++i) {
                if (widens) {
                    auto input = inputs[i / 2];
                    if (i % 2) input = compute_floating(Opcode::VectorDupLane, 128, {input}, {1, 7});
                    define(opcode, outputs[i], {input}, {arrangement});
                } else if (2 * i + 1 == inputs.size()) {
                    define(opcode, outputs[i], {inputs[2 * i]}, {arrangement});
                } else {
                    const auto low = compute_floating(opcode, 128, {inputs[2 * i]}, {arrangement});
                    const auto high = compute_floating(opcode, 64, {inputs[2 * i + 1]}, {arrangement});
                    define(Opcode::VectorInsertLane, outputs[i], {low, high}, {1, 0, 64});
                }
            }
            inputs = std::move(outputs);
            from.element_bits = bits;
        }
    }

    // Lane-width changes regroup elements across physical register boundaries.
    void convert_vector_parts(const mir::ManagedValue& item, const VectorShape& from, const VectorShape& to) {
        const auto inputs = chunks(item.operands.front());
        const auto outputs = chunks(item.id);
        Register accumulated{};
        for (unsigned lane = 0; lane < to.lanes; ++lane) {
            const auto source = inputs[lane * from.element_bits / 128];
            const auto destination = outputs[lane * to.element_bits / 128];
            const auto i = lane % (128 / from.element_bits);
            const auto j = lane % (128 / to.element_bits);
            const auto a = from.floating ? new_floating(from.element_bits) : new_register(operation_bits(from.element_bits));
            const auto b = to.floating ? new_floating(to.element_bits) : new_register(operation_bits(to.element_bits));
            define(from.floating ? Opcode::VectorExtractLane : Opcode::VectorExtract, a, {source}, {i, from.element_bits});
            scalar_cast(item.cast, b, a, to.element_bits, from.element_bits);
            const auto last = j + 1 == 128 / to.element_bits || lane + 1 == to.lanes;
            const auto next = last ? destination : new_floating(destination.mode.bits);
            if (j == 0) {
                const VectorShape piece{destination.mode.bits, to.element_bits};
                if (to.floating) define(Opcode::VectorDupLane, next, {b}, {0, piece.arrangement()});
                else define(Opcode::VectorDup, next, {b}, {piece.arrangement()});
            } else if (to.floating) {
                define(Opcode::VectorInsertLane, next, {accumulated, b}, {j, 0, to.element_bits});
            } else {
                define(Opcode::VectorInsert, next, {accumulated, b}, {j, to.element_bits});
            }
            accumulated = next;
        }
    }

    // A one-lane vector has no inactive lanes to evaluate. Keep its scalar
    // value in the register class of the element, including across PHIs.
    void lower_single_lane(const mir::ManagedValue& item) {
        using mir::ValueKind;
        if (item.operands.empty()) {
            unsupported(item.location, "this one-lane vector operation");
            return;
        }
        const auto to = reg(item.id);
        const auto operand = item.operands.front();
        const auto from = reg(operand);
        switch (item.kind) {
        case ValueKind::ExtractElement: case ValueKind::Splat: move(to, from); return;
        case ValueKind::InsertElement: move(to, reg(item.operands[2])); return;
        case ValueKind::Cast: lower_cast(item); return;
        case ValueKind::Select:
            if (is_vector(hir_, value(operand).type)) {
                compare_zero(from, bits_of(operand));
                define(floating_register(to) ? Opcode::Fcsel : Opcode::Csel, to,
                       {reg(item.operands[1]), reg(item.operands[2])}, {static_cast<unsigned>(Condition::Ne)})
                    .uses.push_back(flags_register());
            } else lower_select(item);
            return;
        case ValueKind::Unary:
            if (item.unary == mir::UnaryOperation::IsZero) {
                if (floating_register(from)) flag_instruction(Opcode::FcmpZero, {from});
                else compare_zero(from, bits_of(operand));
                define(Opcode::Csetm, to, {}, {static_cast<unsigned>(Condition::Eq)}).uses.push_back(flags_register());
            } else if (floating_register(from)) define(Opcode::Fneg, to, {from});
            else lower_unary(item);
            return;
        case ValueKind::Binary:
            if (comparison_condition(item.binary)) {
                const auto holds = floating_register(from) ? emit_floating_comparison(item) : emit_comparison(item);
                define(Opcode::Csetm, to, {}, {static_cast<unsigned>(holds)}).uses.push_back(flags_register());
            } else if (floating_register(from)) lower_floating_binary(item);
            else lower_binary(item);
            return;
        default: unsupported(item.location, "this one-lane vector operation"); return;
        }
    }

    void lower_vector_parts(const mir::ManagedValue& item) {
        using mir::ValueKind;
        const auto transfer = [&](mir::ValueId id, const Address& address, bool read) {
            vector_memory(id, address, read, vector_alignment(item), item.is_volatile_access);
        };
        if (vector_operation(item)) {
            const auto one = [&](mir::ValueId id) {
                const auto& type = hir_.type(value(id).type);
                return type.kind == hir::Type::Kind::Vector && type.lanes == 1;
            };
            if (one(item.id) || std::ranges::any_of(item.operands, one)) {
                lower_single_lane(item);
                return;
            }
        }
        switch (item.kind) {
        case ValueKind::Load: transfer(item.id, Address::in_slot({item.slot->value}), true); return;
        case ValueKind::Store: transfer(item.operands.front(), Address::in_slot({item.slot->value}), false); return;
        case ValueKind::PointerLoad: transfer(item.id, address_of(item.operands[0], 16), true); return;
        case ValueKind::PointerStore: transfer(item.operands[1], address_of(item.operands[0], 16), false); return;
        case ValueKind::GlobalLoad: transfer(item.id, object_address(*item.object, 0, 16), true); return;
        case ValueKind::GlobalStore: transfer(item.operands.front(), object_address(*item.object, 0, 16), false); return;
        case ValueKind::IndexedLoad:
            transfer(item.id, indexed_address(item.operands[0], item.operands[1],
                                               element_size(value(item.operands[0])), 16), true);
            return;
        case ValueKind::ExtractElement: vector_lane(item, false); return;
        case ValueKind::InsertElement: vector_lane(item, true); return;
        case ValueKind::Cast: {
            const auto from = full_vector_shape(value(item.operands[0]).type);
            const auto to = full_vector_shape(item.type);
            if (!from || !to || from->lanes != to->lanes) {
                unsupported(item.location, "conversions between vectors and other types");
                return;
            }
            if (from->element_bits != to->element_bits) {
                // Partial FP groups use only their active lanes.
                if (from->floating == to->floating &&
                    (!from->floating || std::min(from->bits, to->bits) % 64 == 0))
                    resize_vector_parts(item, *from, *to);
                else convert_vector_parts(item, *from, *to);
                return;
            }
            break;
        }
        case ValueKind::Phi: case ValueKind::Select: case ValueKind::Splat:
        case ValueKind::Unary: case ValueKind::Binary: break;
        default: unsupported(item.location, "this multi-register vector operation"); return;
        }
        const auto& parts = vector_parts_.at(item.id.value);
        for (unsigned part = 0; part < parts.size(); ++part) {
            vector_part_ = part;
            if (item.kind == ValueKind::Phi) {
                auto phi = target(Opcode::Phi);
                for (const auto& incoming : item.incoming) {
                    const auto source = reg(incoming.value);
                    phi.operands.push_back(block_operand(incoming.predecessor.value));
                    phi.operands.push_back(register_operand(source));
                    phi.uses.push_back(source);
                }
                phi.defs.push_back(parts[part]);
                emit(std::move(phi));
            } else {
                // Replicate an active lane for FP arithmetic on a partial
                // register so inactive lanes cannot raise extra exceptions.
                for (const auto operand : item.operands) {
                    const auto shape = full_vector_shape(value(operand).type);
                    if (!shape || (!shape->floating && item.cast != mir::CastOperation::SignedIntegerToFloat &&
                                   item.cast != mir::CastOperation::UnsignedIntegerToFloat) || shape->bits % 128 == 0 ||
                        part != shape->bits / 128 || padded_inputs_.contains(operand.value)) continue;
                    const auto bits = shape->element_bits;
                    auto padded = reg(operand);
                    for (unsigned i = (shape->bits % 128) / bits; i < 128 / bits; ++i)
                        padded = compute_floating(Opcode::VectorInsertLane, 128, {padded, padded}, {i, 0, bits});
                    padded_inputs_.emplace(operand.value, padded);
                }
                lower_vector(item);
                padded_inputs_.clear();
            }
        }
        vector_part_.reset();
    }

    void lower_splat(const mir::ManagedValue& item) {
        const auto shape = *shape_of(item.id);
        const auto to = reg(item.id);
        const auto scalar = item.operands.front();
        const auto& source = value(scalar);
        if (carried_.contains(scalar.value)) {
            const auto base = reg(through_casts(value(through_copies(scalar)).operands.front()));
            auto instruction = target(Opcode::VectorLd1r);
            instruction.operands = {register_operand(base), immediate_operand(shape.arrangement())};
            instruction.uses = {base};
            instruction.defs = {to};
            instruction.may_load = true;
            emit(std::move(instruction));
            return;
        }
        if (source.kind == mir::ValueKind::ConstantInteger ||
            source.kind == mir::ValueKind::ConstantFloating) {
            vector_constant(to, shape, source.integer);
            return;
        }
        if (shape.floating) {
            define(Opcode::VectorDupLane, to, {reg(scalar)}, {0, shape.arrangement()});
            return;
        }
        define(Opcode::VectorDup, to, {general(reg(scalar))}, {shape.arrangement()});
    }

    // The 64-bit index of a lane that a variable selects.
    Register lane_index(mir::ValueId id) { return extend(reg(id), bits_of(id), false, 64); }

    // A frame slot that holds the bytes of `vector`, of `shape`, for an access
    // of a lane that a variable selects, and the slot's address.
    std::pair<machine::StackSlotId, Register> spilled_vector(Register vector, const VectorShape& shape,
                                                             SourceLocation location) {
        const auto slot = temporary_slot(shape.bits / 8U, 16, "$vector.lanes", location);
        store(vector, Address::in_slot(slot), shape.bits / 8U);
        return {slot, slot_address(slot, 0)};
    }

    void lower_extract(const mir::ManagedValue& item) {
        const auto shape = *shape_of(item.operands[0]);
        const auto to = reg(item.id);
        const auto vector = reg(item.operands[0]);
        if (const auto lane = constant_of(item.operands[1]); lane && *lane < shape.lanes) {
            // Lane 0 of a floating vector is its s or d view.
            if (shape.floating && *lane == 0) {
                copy(to, vector);
            } else {
                define(shape.floating ? Opcode::VectorExtractLane : Opcode::VectorExtract, to, {vector},
                       {*lane, shape.element_bits});
            }
            return;
        }
        const auto bytes = shape.element_bits / 8U;
        const auto [slot, base] = spilled_vector(vector, shape, item.location);
        load_bytes(to, Address::indexed(base, lane_index(item.operands[1]),
                                        static_cast<unsigned>(std::countr_zero(bytes))),
                   bytes, false, false);
    }

    // Two extracts of even or odd positions per source (one for .2s).
    // The splat and intermediate inserts can still have other readers.
    bool lower_unzip(const mir::ManagedValue& item, const VectorShape& shape) {
        using K = mir::ValueKind;
        if (!options_.vector_combine || !options_.machine_dce || shape.floating ||
            shape.element_bits != 32 || (shape.lanes != 2 && shape.lanes != 4)) return false;
        const auto* part = &item;
        std::array<mir::ValueId, 2> inputs;
        unsigned odd = 0;
        for (unsigned i = shape.lanes; i--;) {
            if (i ? part->kind != K::InsertElement || constant_of(part->operands[1]) != i
                  : part->kind != K::Splat) return false;
            const auto& lane = value(part->operands[i ? 2 : 0]);
            if (lane.kind != K::ExtractElement || value(lane.operands[0]).type != item.type) return false;
            const auto index = constant_of(lane.operands[1]);
            if (!index) return false;
            if (i == shape.lanes - 1) odd = *index & 1;
            if (*index != (2 * i + odd) % shape.lanes) return false;
            auto& input = inputs[2 * i / shape.lanes];
            if ((i + 1) % (shape.lanes / 2) == 0) input = lane.operands[0];
            else if (input != lane.operands[0]) return false;
            part = &value(part->operands[0]);
        }
        using I = aarch64::Instruction;
        if (!subtarget_.has_instruction(odd ? I::VectorUzp2 : I::VectorUzp1) ||
            !registers_[inputs[0].value] || !registers_[inputs[1].value]) return false;
        define(odd ? Opcode::VectorUzp2 : Opcode::VectorUzp1, reg(item.id),
               {reg(inputs[0]), reg(inputs[1])}, {shape.arrangement()});
        return true;
    }

    void lower_insert(const mir::ManagedValue& item) {
        const auto shape = *shape_of(item.id);
        const auto to = reg(item.id);
        if (pooled_.contains(item.id.value)) {
            literal(to, shape, *constant_lanes(item.id));
            return;
        }
        if (options_.vector_combine && options_.machine_dce && shape.bits == 128 && !shape.floating &&
            subtarget_.has_instruction(aarch64::Instruction::VectorExt)) {
            if (const auto splice = mir::match_previous_lane(*source_, hir_, item);
                splice && registers_[splice->first.value] && registers_[splice->second.value]) {
                define(Opcode::VectorExt, to, {reg(splice->first), reg(splice->second)},
                       {16 - shape.element_bits / 8, 1});
                return;
            }
        }
        if (lower_unzip(item, shape)) return;
        const auto vector = reg(item.operands[0]);
        const auto scalar = item.operands[2];
        if (const auto lane = constant_of(item.operands[1]); lane && *lane < shape.lanes) {
            // Rebuilding the low pair of a vector only changes the
            // register view. Both extracts must come from the same vector.
            const auto& base = value(item.operands[0]);
            const auto& high = value(scalar);
            if (options_.machine_combine && shape.lanes == 2 && shape.bits == 64 && *lane == 1 &&
                base.kind == mir::ValueKind::Splat && high.kind == mir::ValueKind::ExtractElement &&
                constant_of(high.operands[1]) == 1) {
                const auto low = low_floating_lane(base.operands[0]);
                if (low && *low == high.operands[0] && registers_[low->value]) {
                    copy(to, reg(*low));
                    return;
                }
            }
            if (shape.floating) {
                define(Opcode::VectorInsertLane, to, {vector, reg(scalar)}, {*lane, 0, shape.element_bits});
            } else {
                define(Opcode::VectorInsert, to, {vector, zero_or_register(scalar)},
                       {*lane, shape.element_bits});
            }
            return;
        }
        const auto bytes = shape.element_bits / 8U;
        const auto [slot, base] = spilled_vector(vector, shape, item.location);
        store(shape.floating ? reg(scalar) : zero_or_register(scalar),
              Address::indexed(base, lane_index(item.operands[1]),
                               static_cast<unsigned>(std::countr_zero(bytes))),
              bytes);
        load_bytes(to, Address::in_slot(slot), shape.bits / 8U, false, false);
    }

    void lower_vector_unary(const mir::ManagedValue& item) {
        const auto shape = *shape_of(item.operands[0]);
        const auto from = reg(item.operands[0]);
        const auto to = reg(item.id);
        switch (item.unary) {
        case mir::UnaryOperation::Negate:
            define(shape.floating ? Opcode::VectorFneg : Opcode::VectorNeg, to, {from}, {shape.arrangement()});
            return;
        case mir::UnaryOperation::BitNot: define(Opcode::VectorNot, to, {from}, {shape.bytes()}); return;
        case mir::UnaryOperation::IsZero:
            // A lane's truth is its comparison with zero, a mask of the
            // operand's width.
            if (!shape_of(item.id) || shape_of(item.id)->bits != shape.bits) {
                unsupported(item.location, "vector truth values of another width than their operand");
                return;
            }
            define(shape.floating ? Opcode::VectorFcmeqZero : Opcode::VectorCmeqZero, to, {from},
                   {shape.arrangement()});
            return;
        }
    }

    // The register and lane that a multiply by an element reads for `id`, a
    // splat of a floating scalar (-fmachine-combine): the vector and lane
    // that the scalar extracts, or the scalar's own register at lane 0.
    std::optional<std::pair<Register, std::uint64_t>> element_of(mir::ValueId id, const VectorShape& shape) const {
        const auto& splat = value(id);
        if (!options_.machine_combine || splat.kind != mir::ValueKind::Splat) return std::nullopt;
        const auto scalar = splat.operands.front();
        if (!registers_[scalar.value] || bits_of(scalar) != shape.element_bits || carried_.contains(scalar.value) ||
            !floating_scalar(value(scalar).type)) {
            return std::nullopt;
        }
        const auto& extract = value(scalar);
        if (extract.kind == mir::ValueKind::ExtractElement && registers_[extract.operands[0].value]) {
            const auto source = shape_of(extract.operands[0]);
            const auto lane = constant_of(extract.operands[1]);
            if (source && source->floating && source->element_bits == shape.element_bits && lane &&
                *lane < source->lanes) {
                return std::pair{*registers_[extract.operands[0].value], *lane};
            }
        }
        return std::pair{*registers_[scalar.value], std::uint64_t{0}};
    }

    // The value that `id`, an exclusive or with the sign bit of every lane,
    // flips: MIR orders unsigned lanes as signed ones that way.
    std::optional<mir::ValueId> unbiased(mir::ValueId id, unsigned element_bits) const {
        const auto& item = value(id);
        if (item.kind != mir::ValueKind::Binary || item.binary != mir::BinaryOperation::BitXor) {
            return std::nullopt;
        }
        const auto sign = std::uint64_t{1} << (element_bits - 1U);
        for (const auto& [bias, other] : {std::pair{item.operands[1], item.operands[0]},
                                          std::pair{item.operands[0], item.operands[1]}}) {
            const auto known = splat_constant(bias);
            if (known && (*known & low_mask(element_bits)) == sign && held(other)) return other;
        }
        return std::nullopt;
    }

    // A comparison into a mask: lanes of all ones where it holds.
    void lower_vector_comparison(const mir::ManagedValue& item, const VectorShape& shape) {
        using mir::BinaryOperation;
        auto left = item.operands[0];
        auto right = item.operands[1];
        auto operation = item.binary;
        const auto to = reg(item.id);
        const auto arrangement = shape.arrangement();
        // Signed orders of operands that both flip their sign bits are
        // unsigned orders of what they flip (-fmachine-combine).
        if (!shape.floating && options_.machine_combine) {
            const auto a = unbiased(left, shape.element_bits);
            const auto b = unbiased(right, shape.element_bits);
            if (a && b) {
                switch (operation) {
                case BinaryOperation::SignedLess: operation = BinaryOperation::UnsignedLess; break;
                case BinaryOperation::SignedLessEqual: operation = BinaryOperation::UnsignedLessEqual; break;
                case BinaryOperation::SignedGreater: operation = BinaryOperation::UnsignedGreater; break;
                case BinaryOperation::SignedGreaterEqual:
                    operation = BinaryOperation::UnsignedGreaterEqual;
                    break;
                default: break;
                }
                if (operation != item.binary) {
                    left = *a;
                    right = *b;
                }
            }
        }
        const auto zero = [&](mir::ValueId id) {
            if (shape.floating) return floating_zero_splat(id, shape);
            const auto known = splat_constant(id);
            return known && (*known & low_mask(shape.element_bits)) == 0;
        };
        // A comparison with zero on the left holds as the swapped one.
        if (zero(left) && !zero(right)) {
            std::swap(left, right);
            switch (operation) {
            case BinaryOperation::SignedLess: operation = BinaryOperation::SignedGreater; break;
            case BinaryOperation::SignedLessEqual: operation = BinaryOperation::SignedGreaterEqual; break;
            case BinaryOperation::SignedGreater: operation = BinaryOperation::SignedLess; break;
            case BinaryOperation::SignedGreaterEqual: operation = BinaryOperation::SignedLessEqual; break;
            case BinaryOperation::UnsignedLess: operation = BinaryOperation::UnsignedGreater; break;
            case BinaryOperation::UnsignedLessEqual: operation = BinaryOperation::UnsignedGreaterEqual; break;
            case BinaryOperation::UnsignedGreater: operation = BinaryOperation::UnsignedLess; break;
            case BinaryOperation::UnsignedGreaterEqual: operation = BinaryOperation::UnsignedLessEqual; break;
            default: break;
            }
        }
        const bool against_zero = zero(right);
        const auto emit_into = [&](Register target, Opcode with_zero, Opcode registers, mir::ValueId a,
                                   mir::ValueId b) {
            if (against_zero && a == left) {
                define(with_zero, target, {reg(a)}, {arrangement});
            } else {
                define(registers, target, {reg(a), reg(b)}, {arrangement});
            }
        };
        const bool floating = shape.floating;
        switch (operation) {
        case BinaryOperation::Equal:
        case BinaryOperation::NotEqual: {
            // Integer lanes that differ from zero are those cmtst finds bits
            // in, of an and's operands (-fmachine-combine) or of the lane.
            if (operation == BinaryOperation::NotEqual && against_zero && !floating) {
                auto tested = std::pair{left, left};
                if (options_.machine_combine && binary_is(left, BinaryOperation::BitAnd) &&
                    held(value(left).operands[0]) && held(value(left).operands[1])) {
                    tested = {value(left).operands[0], value(left).operands[1]};
                }
                define(Opcode::VectorCmtst, to, {reg(tested.first), reg(tested.second)}, {arrangement});
                return;
            }
            const auto equal = operation == BinaryOperation::Equal ? to : new_vector(shape);
            emit_into(equal, floating ? Opcode::VectorFcmeqZero : Opcode::VectorCmeqZero,
                      floating ? Opcode::VectorFcmeq : Opcode::VectorCmeq, left, right);
            if (operation == BinaryOperation::NotEqual) define(Opcode::VectorNot, to, {equal}, {shape.bytes()});
            return;
        }
        // a < b is b > a, a <= b is b >= a; with zero, the zero forms.
        case BinaryOperation::SignedLess:
            if (against_zero) {
                define(floating ? Opcode::VectorFcmltZero : Opcode::VectorCmltZero, to, {reg(left)},
                       {arrangement});
            } else {
                define(floating ? Opcode::VectorFcmgt : Opcode::VectorCmgt, to, {reg(right), reg(left)},
                       {arrangement});
            }
            return;
        case BinaryOperation::SignedLessEqual:
            if (against_zero) {
                define(floating ? Opcode::VectorFcmleZero : Opcode::VectorCmleZero, to, {reg(left)},
                       {arrangement});
            } else {
                define(floating ? Opcode::VectorFcmge : Opcode::VectorCmge, to, {reg(right), reg(left)},
                       {arrangement});
            }
            return;
        case BinaryOperation::SignedGreater:
            emit_into(to, floating ? Opcode::VectorFcmgtZero : Opcode::VectorCmgtZero,
                      floating ? Opcode::VectorFcmgt : Opcode::VectorCmgt, left, right);
            return;
        case BinaryOperation::SignedGreaterEqual:
            emit_into(to, floating ? Opcode::VectorFcmgeZero : Opcode::VectorCmgeZero,
                      floating ? Opcode::VectorFcmge : Opcode::VectorCmge, left, right);
            return;
        default: break;
        }
        if (floating) {
            unsupported(item.location, "this floating vector comparison");
            return;
        }
        switch (operation) {
        case BinaryOperation::UnsignedLess:
            define(Opcode::VectorCmhi, to, {reg(right), reg(left)}, {arrangement});
            return;
        case BinaryOperation::UnsignedLessEqual:
            define(Opcode::VectorCmhs, to, {reg(right), reg(left)}, {arrangement});
            return;
        case BinaryOperation::UnsignedGreater:
            define(Opcode::VectorCmhi, to, {reg(left), reg(right)}, {arrangement});
            return;
        case BinaryOperation::UnsignedGreaterEqual:
            define(Opcode::VectorCmhs, to, {reg(left), reg(right)}, {arrangement});
            return;
        default: unsupported(item.location, "this vector comparison"); return;
        }
    }

    // An integer operation that A64 has no lane-wise instruction for, a
    // lane at a time in general registers: umov, the scalar operation, ins.
    void lanewise(const mir::ManagedValue& item, const VectorShape& shape) {
        using mir::BinaryOperation;
        const auto bits = shape.element_bits;
        const auto width = operation_bits(bits);
        const bool is_signed = item.binary == BinaryOperation::SignedDivide ||
                               item.binary == BinaryOperation::SignedRemainder;
        auto current = reg(item.operands[0]);
        for (unsigned lane = 0; lane < shape.lanes; ++lane) {
            const auto a = compute(Opcode::VectorExtract, width, {reg(item.operands[0])}, {lane, bits});
            const auto b = compute(Opcode::VectorExtract, width, {reg(item.operands[1])}, {lane, bits});
            Register result;
            switch (item.binary) {
            case BinaryOperation::Multiply: result = compute(Opcode::Mul, width, {a, b}); break;
            case BinaryOperation::SignedDivide:
            case BinaryOperation::UnsignedDivide:
            case BinaryOperation::SignedRemainder:
            case BinaryOperation::UnsignedRemainder: {
                const auto dividend = extend(a, bits, is_signed);
                const auto divisor = extend(b, bits, is_signed);
                const auto quotient = compute(is_signed ? Opcode::Sdiv : Opcode::Udiv, width, {dividend, divisor});
                result = item.binary == BinaryOperation::SignedDivide ||
                                 item.binary == BinaryOperation::UnsignedDivide
                             ? quotient
                             : compute(Opcode::Msub, width, {quotient, divisor, dividend});
                break;
            }
            default: unsupported(item.location, "this vector operation"); return;
            }
            const auto next = lane + 1 == shape.lanes ? reg(item.id) : new_vector(shape);
            define(Opcode::VectorInsert, next, {current, result}, {lane, bits});
            current = next;
        }
    }

    // Reinterpretations left by lane narrowing preserve the bit pattern.
    mir::ValueId vector_bits(mir::ValueId id) const {
        while (value(id).kind == mir::ValueKind::Cast && value(id).cast == mir::CastOperation::Reinterpret) {
            const auto from = value(id).operands.front();
            if (!is_vector(hir_, value(from).type) || bits_of(from) != bits_of(id) ||
                hir_.type(value(from).type).lanes != hir_.type(value(id).type).lanes) break;
            id = from;
        }
        return id;
    }

    // (a & m) | (b & ~m), including XOR of the disjoint arms, and
    // b ^ ((a ^ b) & m). VectorSelect chooses its tied operand after RA.
    bool bitwise_select(const mir::ManagedValue& item, const VectorShape& shape) {
        using mir::BinaryOperation;
        if (!options_.machine_combine ||
            (item.binary != BinaryOperation::BitOr && item.binary != BinaryOperation::BitXor)) return false;
        const auto select = [&](mir::ValueId mask, mir::ValueId truth, mir::ValueId falsity) {
            if (unary_is(mask, mir::UnaryOperation::BitNot)) {
                mask = vector_bits(value(mask).operands.front());
                std::swap(truth, falsity);
            }
            for (const auto input : {mask, truth, falsity})
                if (!held(input) || claimed(input) || reduced_.contains(input.value)) return false;
            define(Opcode::VectorSelect, reg(item.id), {reg(mask), reg(truth), reg(falsity)}, {shape.bytes()});
            return true;
        };
        for (unsigned side = 0; side < 2; ++side) {
            const auto masked = vector_bits(item.operands[side]);
            const auto other = vector_bits(item.operands[1 - side]);
            if (!binary_is(masked, BinaryOperation::BitAnd)) continue;
            const auto& arms = value(masked).operands;
            for (unsigned i = 0; i < 2; ++i) {
                const auto expr = vector_bits(arms[i]);
                const auto mask = vector_bits(arms[1 - i]);
                if (item.binary == BinaryOperation::BitXor && binary_is(expr, BinaryOperation::BitXor)) {
                    const auto& difference = value(expr).operands;
                    for (unsigned j = 0; j < 2; ++j)
                        if (vector_bits(difference[j]) == other)
                            return select(mask, difference[1 - j], other);
                }
                if (!binary_is(other, BinaryOperation::BitAnd)) continue;
                const auto& complement = value(other).operands;
                for (unsigned j = 0; j < 2; ++j) {
                    const auto inv = vector_bits(complement[j]);
                    if (unary_is(inv, mir::UnaryOperation::BitNot) &&
                        vector_bits(value(inv).operands.front()) == mask)
                        return select(mask, expr, complement[1 - j]);
                }
            }
        }
        return false;
    }

    void lower_vector_binary(const mir::ManagedValue& item) {
        using mir::BinaryOperation;
        const auto shape = *shape_of(item.operands[0]);
        if (comparison_condition(item.binary)) {
            if (!shape_of(item.id) || shape_of(item.id)->bits != shape.bits) {
                unsupported(item.location, "vector comparisons into masks of another width");
                return;
            }
            lower_vector_comparison(item, shape);
            return;
        }
        const auto to = reg(item.id);
        const auto left = item.operands[0];
        const auto right = item.operands[1];
        const auto arrangement = shape.arrangement();
        const auto two = [&](Opcode opcode) { define(opcode, to, {reg(left), reg(right)}, {arrangement}); };
        if (const auto kept = kept_lanes(item)) {
            copy(to, reg(*kept));
            return;
        }
        if (item.binary == BinaryOperation::BitAnd || item.binary == BinaryOperation::BitOr ||
            item.binary == BinaryOperation::BitXor) {
            if (bitwise_select(item, shape)) return;
            // A complement that bic or orn applies (-fmachine-combine).
            if (options_.machine_combine && item.binary != BinaryOperation::BitXor) {
                for (const auto& [inverted, other] : {std::pair{right, left}, std::pair{left, right}}) {
                    if (!unary_is(inverted, mir::UnaryOperation::BitNot) ||
                        !held(value(inverted).operands[0])) {
                        continue;
                    }
                    define(item.binary == BinaryOperation::BitAnd ? Opcode::VectorBic : Opcode::VectorOrn, to,
                           {reg(other), reg(value(inverted).operands[0])}, {shape.bytes()});
                    return;
                }
            }
            define(item.binary == BinaryOperation::BitAnd  ? Opcode::VectorAnd
                   : item.binary == BinaryOperation::BitOr ? Opcode::VectorOrr
                                                           : Opcode::VectorEor,
                   to, {reg(left), reg(right)}, {shape.bytes()});
            return;
        }
        if (shape.floating) {
            // A product that fmla adds or fmls subtracts, rounding once,
            // and a product by a splat, of one lane (by element).
            const auto by_element = [&](mir::ValueId first, mir::ValueId second, Opcode opcode,
                                        std::optional<Register> accumulator) {
                for (const auto& [factor, other] : {std::pair{second, first}, std::pair{first, second}}) {
                    const auto element = element_of(factor, shape);
                    if (!element) continue;
                    if (accumulator) {
                        define(opcode, to, {*accumulator, reg(other), element->first}, {element->second, arrangement});
                    } else {
                        define(opcode, to, {reg(other), element->first}, {element->second, arrangement});
                    }
                    return true;
                }
                return false;
            };
            for (const auto side : {right, left}) {
                if (!folded_.contains(side.value)) continue;
                const auto& product = value(side);
                const auto other = side == right ? left : right;
                const bool adds = item.binary == BinaryOperation::Add;
                if (by_element(product.operands[0], product.operands[1],
                               adds ? Opcode::VectorFmlaElement : Opcode::VectorFmlsElement, reg(other))) {
                    return;
                }
                define(adds ? Opcode::VectorFmla : Opcode::VectorFmls, to,
                       {reg(other), reg(product.operands[0]), reg(product.operands[1])}, {arrangement});
                return;
            }
            if (item.binary == BinaryOperation::Multiply &&
                by_element(left, right, Opcode::VectorFmulElement, std::nullopt)) {
                return;
            }
            switch (item.binary) {
            case BinaryOperation::Add: two(Opcode::VectorFadd); return;
            case BinaryOperation::Subtract: two(Opcode::VectorFsub); return;
            case BinaryOperation::Multiply: two(Opcode::VectorFmul); return;
            case BinaryOperation::SignedDivide: two(Opcode::VectorFdiv); return;
            default: unsupported(item.location, "this floating vector operation"); return;
            }
        }
        if (const auto wide = widening_product(item)) {
            define(wide->sign ? Opcode::VectorSmull : Opcode::VectorUmull, to,
                   {reg(wide->left), reg(wide->right)}, {arrangement});
            return;
        }
        for (const auto side : {right, left}) {
            if (!folded_.contains(side.value)) continue;
            const auto& product = value(side);
            const auto other = side == right ? left : right;
            if (const auto wide = widening_product(product)) {
                const auto opcode = item.binary == BinaryOperation::Add
                    ? (wide->sign ? Opcode::VectorSmlal : Opcode::VectorUmlal)
                    : (wide->sign ? Opcode::VectorSmlsl : Opcode::VectorUmlsl);
                define(opcode, to, {reg(other), reg(wide->left), reg(wide->right)}, {arrangement});
                return;
            }
            define(item.binary == BinaryOperation::Add ? Opcode::VectorMla : Opcode::VectorMls, to,
                   {reg(other), reg(product.operands[0]), reg(product.operands[1])}, {arrangement});
            return;
        }
        switch (item.binary) {
        case BinaryOperation::Add: two(Opcode::VectorAdd); return;
        case BinaryOperation::Subtract: two(Opcode::VectorSub); return;
        case BinaryOperation::Multiply:
            if (shape.element_bits <= 32) {
                two(Opcode::VectorMul);
                return;
            }
            if (shape.element_bits == 64) {
                for (const auto operand : {right, left}) {
                    const auto constant = splat_constant(operand);
                    if (!constant) continue;
                    const auto shift = vector_multiply_add_shift(*constant);
                    if (!shift) continue;
                    const auto input = reg(operand == right ? left : right);
                    const auto scaled = compute_floating(Opcode::VectorShl, shape.bits,
                                                         {input}, {*shift, arrangement});
                    define(Opcode::VectorAdd, to, {input, scaled}, {arrangement});
                    return;
                }
            }
            lanewise(item, shape);
            return;
        case BinaryOperation::SignedDivide:
        case BinaryOperation::UnsignedDivide:
        case BinaryOperation::SignedRemainder:
        case BinaryOperation::UnsignedRemainder: lanewise(item, shape); return;
        case BinaryOperation::ShiftLeft:
        case BinaryOperation::ShiftRightLogical:
        case BinaryOperation::ShiftRightArithmetic: {
            const bool left_shift = item.binary == BinaryOperation::ShiftLeft;
            const bool arithmetic = item.binary == BinaryOperation::ShiftRightArithmetic;
            const auto bits = shape.element_bits;
            // A shift of every lane by one constant in range takes it as an
            // immediate; another amount shifts by the lanes of a register,
            // ushl and sshl shifting right by negative ones.
            if (const auto known = splat_constant(right)) {
                const auto amount = *known & low_mask(bits);
                if (amount == 0) {
                    copy(to, reg(left));
                    return;
                }
                if (amount < bits || (!left_shift && amount == bits)) {
                    define(left_shift ? Opcode::VectorShl : arithmetic ? Opcode::VectorSshr : Opcode::VectorUshr,
                           to, {reg(left)}, {amount, arrangement});
                    return;
                }
            }
            auto amounts = reg(right);
            if (!left_shift) amounts = compute_floating(Opcode::VectorNeg, shape.bits, {amounts}, {arrangement});
            define(arithmetic ? Opcode::VectorSshl : Opcode::VectorUshl, to, {reg(left), amounts}, {arrangement});
            return;
        }
        default: unsupported(item.location, "this integer vector operation"); return;
        }
    }

    void lower_vector_cast(const mir::ManagedValue& item) {
        using mir::CastOperation;
        const auto operand = item.operands.front();
        const auto from = reg(operand);
        const auto to = reg(item.id);
        // The bits of a vector of the same width, or of a 64-bit scalar.
        if (item.cast == CastOperation::Reinterpret && bits_of(operand) == bits_of(item.id)) {
            move(to, from);
            return;
        }
        const auto source = shape_of(operand);
        const auto target = shape_of(item.id);
        if (!source || !target || source->lanes != target->lanes) {
            unsupported(item.location, "conversions between vectors and other types");
            return;
        }
        // A conversion between lanes of one width; an integer lane that
        // conversion to a wider float extends first; a wider float than the
        // integer it converts to, narrowed after.
        const auto same = [&](Opcode opcode) { define(opcode, to, {from}, {target->arrangement()}); };
        const bool widens = source->bits == 64 && target->bits == 128 &&
                            target->element_bits == 2 * source->element_bits;
        const bool narrows = source->bits == 128 && target->bits == 64 &&
                             source->element_bits == 2 * target->element_bits;
        switch (item.cast) {
        case CastOperation::ZeroExtend:
        case CastOperation::SignExtend:
            if (!widens) break;
            same(item.cast == CastOperation::ZeroExtend ? Opcode::VectorUxtl : Opcode::VectorSxtl);
            return;
        case CastOperation::Truncate:
            if (!narrows) break;
            same(Opcode::VectorXtn);
            return;
        case CastOperation::FloatExtend:
            if (!widens) break;
            same(Opcode::VectorFcvtl);
            return;
        case CastOperation::FloatTruncate:
            if (!narrows) break;
            same(Opcode::VectorFcvtn);
            return;
        case CastOperation::SignedIntegerToFloat:
        case CastOperation::UnsignedIntegerToFloat: {
            const bool is_signed = item.cast == CastOperation::SignedIntegerToFloat;
            const auto convert = is_signed ? Opcode::VectorScvtf : Opcode::VectorUcvtf;
            if (source->element_bits == target->element_bits) {
                same(convert);
                return;
            }
            // Extended first, each lane converts exactly from the wider
            // integer.
            if (!widens) break;
            const auto extended = compute_floating(is_signed ? Opcode::VectorSxtl : Opcode::VectorUxtl, 128,
                                                   {from}, {target->arrangement()});
            define(convert, to, {extended}, {target->arrangement()});
            return;
        }
        case CastOperation::FloatToSignedInteger:
        case CastOperation::FloatToUnsignedInteger: {
            const auto convert = item.cast == CastOperation::FloatToSignedInteger ? Opcode::VectorFcvtzs
                                                                                  : Opcode::VectorFcvtzu;
            if (source->element_bits == target->element_bits) {
                same(convert);
                return;
            }
            // Out of range the result is undefined, so a narrower integer
            // is the truncation of the wider conversion; a wider one
            // converts the exactly widened float.
            if (narrows) {
                const auto wide = compute_floating(convert, 128, {from}, {source->arrangement()});
                define(Opcode::VectorXtn, to, {wide}, {target->arrangement()});
                return;
            }
            if (!widens) break;
            const auto wide = compute_floating(Opcode::VectorFcvtl, 128, {from}, {target->arrangement()});
            define(convert, to, {wide}, {target->arrangement()});
            return;
        }
        default: break;
        }
        unsupported(item.location, "this vector conversion");
    }

    void lower_vector_select(const mir::ManagedValue& item) {
        const auto shape = *shape_of(item.id);
        const auto condition = item.operands[0];
        if (folded_.contains(condition.value)) {
            if (const auto choice = vector_extreme(item)) {
                const auto kind = (choice->minimum ? 0U : 1U) | (choice->is_signed ? 2U : 0U);
                define(Opcode::VectorExtremum, reg(item.id),
                       {reg(choice->first), reg(choice->second)}, {kind, shape.arrangement()});
                return;
            }
        }
        Register mask;
        if (const auto lanes = shape_of(condition)) {
            if (lanes->bits != shape.bits) {
                unsupported(item.location, "vector selects by masks of another width");
                return;
            }
            mask = reg(condition);
        } else {
            // A scalar condition chooses whole vectors: its csetm in every
            // lane.
            const auto holds = set_flags(condition);
            const auto all = new_register(64);
            define(Opcode::Csetm, all, {}, {static_cast<std::uint64_t>(holds)}).uses.push_back(flags_register());
            mask = compute_floating(Opcode::VectorDup, 128, {all}, {7});
        }
        define(Opcode::VectorSelect, reg(item.id), {mask, reg(item.operands[1]), reg(item.operands[2])},
               {shape.bytes()});
    }

    // --- Horizontal reductions ---

    // The minimum or maximum that a select chooses between the two
    // operands of a comparison of integers: whether the lesser, whether by
    // a signed order, and the operands.
    struct Choice {
        bool minimum{};
        bool is_signed{};
        mir::ValueId first;
        mir::ValueId second;
        // How a tree of choices extends narrow lanes to compare them.
        std::optional<mir::CastOperation> extension;
    };

    // A sum, or an and, or, or exclusive or, of every lane of a vector,
    // with `initial` where the chain has one, which its last operation
    // computes; or the minimum or maximum of every lane.
    struct Reduction {
        mir::ValueId vector;
        std::optional<mir::ValueId> initial;
        mir::BinaryOperation operation{mir::BinaryOperation::Add};
        std::optional<Choice> extreme;
    };

    // The choice of `id`, a select of one operand of a comparison of
    // integers that only it reads where the comparison holds and of the
    // other one elsewhere.
    std::optional<Choice> choice_of(mir::ValueId id) const {
        using mir::BinaryOperation;
        const auto& item = value(id);
        if (item.kind != mir::ValueKind::Select || item.operands.size() != 3) return std::nullopt;
        const auto& compare = value(item.operands[0]);
        if (compare.kind != mir::ValueKind::Binary || compare.operands.size() != 2 ||
            uses_[item.operands[0].value] != 1) {
            return std::nullopt;
        }
        bool less = false;
        bool is_signed = false;
        switch (compare.binary) {
        case BinaryOperation::SignedLess:
        case BinaryOperation::SignedLessEqual: less = is_signed = true; break;
        case BinaryOperation::SignedGreater:
        case BinaryOperation::SignedGreaterEqual: is_signed = true; break;
        case BinaryOperation::UnsignedLess:
        case BinaryOperation::UnsignedLessEqual: less = true; break;
        case BinaryOperation::UnsignedGreater:
        case BinaryOperation::UnsignedGreaterEqual: break;
        default: return std::nullopt;
        }
        const auto x = compare.operands[0];
        const auto y = compare.operands[1];
        if (item.operands[1] == x && item.operands[2] == y) return Choice{less, is_signed, x, y, std::nullopt};
        if (item.operands[1] == y && item.operands[2] == x) return Choice{!less, is_signed, x, y, std::nullopt};
        return std::nullopt;
    }

    std::optional<Choice> vector_extreme(const mir::ManagedValue& item) const {
        const auto shape = shape_of(item.id);
        if (!shape || shape->floating || shape->element_bits > 32 ||
            !shape_of(item.operands[0])) return std::nullopt;
        return choice_of(item.id);
    }

    // The vector whose every lane a tree of choices of the root's kind
    // combines once, where each node and lane is of the root's block and
    // only its parent's comparison and select read it, and the order of
    // the choices: narrow lanes compare as their extensions, in the order
    // of the comparison for sign extensions (which keep both orders) and
    // unsigned for zero extensions; a node of a narrowed choice compares
    // as the extension of its truncation, which is the node itself. The
    // tree's other nodes, comparisons, conversions, and lane extracts are
    // `members`.
    std::optional<std::pair<mir::ValueId, Choice>> choice_tree(mir::ValueId root, std::vector<mir::ValueId>& members) {
        auto kind = choice_of(root);
        if (!kind) return std::nullopt;
        const auto block = block_of(root);
        std::optional<mir::ValueId> vector;
        std::vector<bool> seen;
        unsigned count = 0;
        std::vector<mir::ValueId> pending{root};
        while (!pending.empty()) {
            const auto node = pending.back();
            pending.pop_back();
            const auto choice = choice_of(node);
            if (!choice || choice->minimum != kind->minimum || choice->is_signed != kind->is_signed ||
                block_of(node) != block || (node != root && claimed(node))) {
                return std::nullopt;
            }
            members.push_back(value(node).operands[0]);
            if (node != root) members.push_back(node);
            for (auto child : {choice->first, choice->second}) {
                if (uses_[child.value] != 2 || block_of(child) != block) return std::nullopt;
                // Steps to the operand of a conversion that only `child` reads.
                const auto through = [&](mir::CastOperation operation) {
                    const auto& cast = value(child);
                    if (cast.kind != mir::ValueKind::Cast || cast.cast != operation ||
                        uses_[cast.operands.front().value] != 1 ||
                        (operation == mir::CastOperation::Reinterpret &&
                         bits_of(cast.operands.front()) != bits_of(child))) {
                        return false;
                    }
                    members.push_back(child);
                    child = cast.operands.front();
                    return true;
                };
                // A reinterpretation of one width names a value.
                while (through(mir::CastOperation::Reinterpret)) {
                }
                const auto& cast = value(child);
                if (cast.kind == mir::ValueKind::Cast &&
                    (cast.cast == mir::CastOperation::SignExtend || cast.cast == mir::CastOperation::ZeroExtend)) {
                    if (kind->extension && *kind->extension != cast.cast) return std::nullopt;
                    kind->extension = cast.cast;
                    const auto wide = bits_of(child);
                    (void)through(cast.cast);
                    const auto& narrowed = value(child);
                    if (narrowed.kind == mir::ValueKind::Cast && narrowed.cast == mir::CastOperation::Truncate &&
                        bits_of(narrowed.operands.front()) == wide && through(mir::CastOperation::Truncate)) {
                        pending.push_back(child);
                        continue;
                    }
                }
                const auto& item = value(child);
                if (item.kind != mir::ValueKind::ExtractElement) {
                    pending.push_back(child);
                    continue;
                }
                const auto shape = shape_of(item.operands[0]);
                const auto lane = constant_of(item.operands[1]);
                if (!shape || !lane || *lane >= shape->lanes || claimed(child) ||
                    (vector && item.operands[0] != *vector)) {
                    return std::nullopt;
                }
                if (!vector) {
                    vector = item.operands[0];
                    seen.assign(shape->lanes, false);
                }
                if (seen[*lane]) return std::nullopt;
                seen[*lane] = true;
                ++count;
                members.push_back(child);
            }
        }
        if (!vector || count != seen.size()) return std::nullopt;
        if (kind->extension == mir::CastOperation::ZeroExtend) kind->is_signed = false;
        return std::pair{*vector, *kind};
    }

    // The extract of a lane of `vector` (or of any vector, when unset) that
    // only `block` reads once, and its lane.
    std::optional<std::pair<mir::ValueId, unsigned>> lane_extract(mir::ValueId id, std::uint32_t block,
                                                                 std::optional<mir::ValueId> vector) {
        const auto& item = value(id);
        if (item.kind != mir::ValueKind::ExtractElement || uses_[id.value] != 1 || block_of(id) != block ||
            (vector && item.operands[0] != *vector) || !shape_of(item.operands[0])) {
            return std::nullopt;
        }
        const auto lane = constant_of(item.operands[1]);
        if (!lane || *lane >= shape_of(item.operands[0])->lanes) return std::nullopt;
        return std::pair{item.operands[0], static_cast<unsigned>(*lane)};
    }

    // The chain of `operation` that ends at `root` and combines one extract
    // of every lane of one vector, and what else it combines; the chain's
    // operations other than the root and its extracts are `members`.
    std::optional<Reduction> lane_chain(mir::ValueId root, mir::BinaryOperation operation,
                                        std::vector<mir::ValueId>& members) {
        const auto block = block_of(root);
        if (!block) return std::nullopt;
        std::optional<mir::ValueId> vector;
        std::vector<bool> seen;
        unsigned count = 0;
        const auto take = [&](mir::ValueId id) {
            const auto extract = lane_extract(id, *block, vector);
            if (!extract) return false;
            if (!vector) {
                vector = extract->first;
                seen.assign(shape_of(*vector)->lanes, false);
            }
            if (seen[extract->second]) return false;
            seen[extract->second] = true;
            ++count;
            members.push_back(id);
            return true;
        };
        auto node = root;
        std::optional<mir::ValueId> initial;
        for (;;) {
            const auto& item = value(node);
            if (item.kind != mir::ValueKind::Binary || item.binary != operation || item.operands.size() != 2 ||
                block_of(node) != block || (node != root && uses_[node.value] != 1)) {
                return std::nullopt;
            }
            if (node != root) members.push_back(node);
            mir::ValueId rest;
            if (take(item.operands[1])) {
                rest = item.operands[0];
            } else if (take(item.operands[0])) {
                rest = item.operands[1];
            } else {
                return std::nullopt;
            }
            const auto& next = value(rest);
            if (next.kind == mir::ValueKind::Binary && next.binary == operation && uses_[rest.value] == 1 &&
                block_of(rest) == block) {
                node = rest;
                continue;
            }
            if (!take(rest)) initial = rest;
            break;
        }
        if (!vector || count != seen.size()) return std::nullopt;
        if (initial && (!held(*initial) || claimed(*initial))) return std::nullopt;
        if (std::any_of(members.begin(), members.end(), [&](mir::ValueId id) { return claimed(id); })) {
            return std::nullopt;
        }
        return Reduction{*vector, initial, operation, std::nullopt};
    }

    // Whether another combination emits `id` with its user, so that it has
    // no register of its own.
    bool claimed(mir::ValueId id) const {
        return fused_.contains(id.value) || folded_.contains(id.value) || chained_.contains(id.value) ||
               carried_.contains(id.value);
    }

    // Horizontal reductions that MIR spells as an extract of every lane and
    // a chain of scalar operations (-fmachine-combine): a sum of integer
    // lanes, or of floating ones where reassociation is permitted, computed
    // in the chain's last addition (addv, addp, faddp); an and, or, or
    // exclusive or of integer lanes, by halves of the vector and then of a
    // general register; the minimum or maximum of integer lanes of up to 32
    // bits, which a tree of selects spells, in its root (uminv, umaxv,
    // sminv, smaxv, or the pairwise forms for two lanes); and whether any
    // lane is nonzero, an or of every lane that only a test for zero reads,
    // computed there (umaxp), or by its block's branch.
    void find_vector_reductions() {
        reductions_.clear();
        any_lanes_.clear();
        reduced_.clear();
        if (!options_.machine_combine) return;
        for (const auto& block : source_->blocks) {
            for (auto at = block.values.rbegin(); at != block.values.rend(); ++at) {
                const auto id = *at;
                if (reduced_.contains(id.value) || claimed(id)) continue;
                const auto& item = value(id);
                std::vector<mir::ValueId> members;
                if (item.kind == mir::ValueKind::Binary && registers_[id.value] &&
                    (item.binary == mir::BinaryOperation::Add || item.binary == mir::BinaryOperation::BitAnd ||
                     item.binary == mir::BinaryOperation::BitOr || item.binary == mir::BinaryOperation::BitXor)) {
                    const auto chain = lane_chain(id, item.binary, members);
                    if (!chain) continue;
                    const auto shape = *shape_of(chain->vector);
                    if (shape.floating && (item.binary != mir::BinaryOperation::Add ||
                                           !floating_reassociation(options_))) {
                        continue;
                    }
                    reductions_.emplace(id.value, *chain);
                    for (const auto member : members) reduced_.insert(member.value);
                    continue;
                }
                if (item.kind == mir::ValueKind::Select && registers_[id.value]) {
                    const auto tree = choice_tree(id, members);
                    const auto shape = tree ? shape_of(tree->first) : std::nullopt;
                    if (!shape || shape->floating || shape->element_bits > 32 ||
                        (shape->lanes == 2 && shape->element_bits != 32) ||
                        (shape->element_bits < bits_of(id) && !tree->second.extension)) {
                        continue;
                    }
                    reductions_.emplace(id.value, Reduction{tree->first, std::nullopt, {}, tree->second});
                    for (const auto member : members) reduced_.insert(member.value);
                    continue;
                }
                if (!unary_is(id, mir::UnaryOperation::IsZero)) continue;
                const auto operand = item.operands[0];
                if (uses_[operand.value] != 1 || block_of(operand) != block.id.value) continue;
                const auto chain = lane_chain(operand, mir::BinaryOperation::BitOr, members);
                if (!chain || chain->initial || shape_of(chain->vector)->floating) continue;
                any_lanes_.emplace(id.value, chain->vector);
                reduced_.insert(operand.value);
                for (const auto member : members) reduced_.insert(member.value);
                // The test of the block's branch.
                if (options_.compare_branch_fusion && uses_[id.value] == 1 &&
                    block.terminator.kind == mir::TerminatorKind::ConditionalBranch &&
                    block.terminator.value == id) {
                    reduced_.insert(id.value);
                }
            }
        }
    }

    // --- Lane accesses ---

    // Whether `id` loads one scalar through a pointer in a register, which
    // no volatile access, other use, or other block shares, at an alignment
    // that its access keeps under -mstrict-align.
    bool lone_load(mir::ValueId id, std::uint32_t block, unsigned bytes) {
        const auto& item = value(id);
        if (item.kind != mir::ValueKind::PointerLoad || item.is_volatile_access || uses_[id.value] != 1 ||
            block_of(id) != block || !registers_[id.value] || claimed(id) || extended_loads_.contains(id.value)) {
            return false;
        }
        const auto& pointer = value(through_casts(item.operands.front()));
        return pointer.kind != mir::ValueKind::IndexedAddress && pointer.kind != mir::ValueKind::SlotAddress &&
               (!resolved_bool(options_, "m.strict-align") || access_alignment(item, item.type) >= bytes);
    }

    // `id` through the reinterpretations of one width, such as qualifier
    // conversions, that only their user reads.
    mir::ValueId through_copies(mir::ValueId id) const {
        while (value(id).kind == mir::ValueKind::Cast && value(id).cast == mir::CastOperation::Reinterpret &&
               uses_[id.value] == 1 && bits_of(value(id).operands.front()) == bits_of(id) &&
               registers_[value(id).operands.front().value]) {
            id = value(id).operands.front();
        }
        return id;
    }

    // Claims `id` and the reinterpretations that through_copies passes on
    // the way to it from `from`.
    void carry(mir::ValueId from, mir::ValueId id) {
        for (auto at = from; at != id; at = value(at).operands.front()) carried_.insert(at.value);
        carried_.insert(id.value);
    }

    // Keep a scalar load for element multiplies and two-lane pairs. A
    // replicated load would hide the first field from structure selection.
    bool scalar_lane_uses(mir::ValueId id) const {
        if (!shape_of(id) || !shape_of(id)->floating) return false;
        for (const auto& item : source_->values) {
            for (const auto operand : item.operands) {
                if (operand != id) continue;
                if (item.kind == mir::ValueKind::InsertElement && item.operands.front() == id &&
                    shape_of(id)->lanes == 2 && shape_of(id)->element_bits == 32 &&
                    constant_of(item.operands[1]) == 1) continue;
                if (item.kind != mir::ValueKind::Binary || item.binary != mir::BinaryOperation::Multiply) {
                    return false;
                }
            }
        }
        return true;
    }

    // Lane accesses (-fmachine-combine): a store of a lane of a vector that
    // only it reads stores the lane itself (str of the b, h, s, or d view
    // for lane 0, st1 of the lane from a base register, or the lane's dup),
    // and a splat of a load through a pointer in a register that only it
    // reads loads every lane (ld1r), unless users read just one lane.
    void find_lane_accesses() {
        find_constant_vectors();
        if (!options_.machine_combine) return;
        const bool strict = resolved_bool(options_, "m.strict-align");
        for (const auto& block : source_->blocks) {
            for (const auto id : block.values) {
                const auto& item = value(id);
                if (item.kind == mir::ValueKind::Splat && registers_[id.value]) {
                    const auto shape = shape_of(id);
                    const auto scalar = item.operands.front();
                    const auto loaded = through_copies(scalar);
                    if (shape && shape->lanes == 2 && shape->element_bits == 32 && shape->floating &&
                        options_.tree_slp_vectorize && !strict && value(loaded).kind == mir::ValueKind::PointerLoad) {
                        const auto base = through_casts(value(loaded).operands.front());
                        if (uses_[base.value] > 1 && value(base).kind == mir::ValueKind::IndexedAddress &&
                            !constant_of(value(base).operands[1]) && scalar_lane_uses(id))
                            pair_bases_.insert(base.value);
                    }
                    if (shape && bits_of(scalar) == shape->element_bits &&
                        lone_load(loaded, block.id.value, shape->element_bits / 8U) && !scalar_lane_uses(id)) {
                        carry(scalar, loaded);
                    }
                    continue;
                }
                if ((item.kind != mir::ValueKind::Store && item.kind != mir::ValueKind::PointerStore &&
                     item.kind != mir::ValueKind::GlobalStore) ||
                    item.is_volatile_access) {
                    continue;
                }
                const auto stored = item.kind == mir::ValueKind::PointerStore ? item.operands[1] : item.operands[0];
                const auto data = through_copies(stored);
                const auto& extract = value(data);
                if (extract.kind != mir::ValueKind::ExtractElement || uses_[data.value] != 1 ||
                    block_of(data) != block.id.value || !registers_[data.value] || claimed(data) ||
                    !held(extract.operands[0])) {
                    continue;
                }
                const auto shape = shape_of(extract.operands[0]);
                const auto lane = constant_of(extract.operands[1]);
                if (!shape || !lane || *lane >= shape->lanes ||
                    (strict && access_alignment(item, extract.type) < shape->element_bits / 8U)) {
                    continue;
                }
                carry(stored, data);
            }
        }
    }

    // The lanes of `id`, a vector, where a chain of lane insertions into a
    // splat sets each of them to a constant.
    std::optional<std::vector<std::uint64_t>> constant_lanes(mir::ValueId id) const {
        const auto shape = shape_of(id);
        if (!shape) return std::nullopt;
        const auto& item = value(id);
        const auto mask = low_mask(shape->element_bits);
        if (const auto known = splat_constant(id)) return std::vector<std::uint64_t>(shape->lanes, *known & mask);
        if (item.kind != mir::ValueKind::InsertElement) return std::nullopt;
        auto lanes = constant_lanes(item.operands[0]);
        const auto lane = constant_of(item.operands[1]);
        const auto& scalar = value(item.operands[2]);
        if (!lanes || !lane || *lane >= shape->lanes ||
            (scalar.kind != mir::ValueKind::ConstantInteger && scalar.kind != mir::ValueKind::ConstantFloating)) {
            return std::nullopt;
        }
        (*lanes)[*lane] = scalar.integer & mask;
        return lanes;
    }

    // Constant vectors that a chain of lane insertions builds, which load
    // from the literal pool: when optimizing for speed, or for size when
    // the chain takes more bytes than the load and the literal, at about
    // two instructions an insertion. The chain's earlier values that only
    // its next insertion reads are not emitted.
    void find_constant_vectors() {
        const bool size = options_.optimize_for == OptimizationGoal::Size ||
                          options_.optimize_for == OptimizationGoal::MinimumSize;
        for (const auto& block : source_->blocks) {
            for (const auto id : block.values) {
                const auto& item = value(id);
                if (item.kind != mir::ValueKind::InsertElement || !registers_[id.value] || !constant_lanes(id)) {
                    continue;
                }
                std::vector<mir::ValueId> chain;
                auto previous = item.operands[0];
                while (uses_[previous.value] == 1 && registers_[previous.value] && block_of(previous) == block.id.value &&
                       (value(previous).kind == mir::ValueKind::InsertElement || splat_constant(previous))) {
                    chain.push_back(previous);
                    if (value(previous).kind != mir::ValueKind::InsertElement) break;
                    previous = value(previous).operands[0];
                }
                const auto bytes = shape_of(id)->bits / 8U;
                if (size && 4U * (2U * static_cast<unsigned>(chain.size()) + 2U) <= 8U + bytes) continue;
                pooled_.insert(id.value);
                for (const auto link : chain) carried_.insert(link.value);
            }
        }
    }

    // `to`, a vector of `shape` with `lanes`, from the literal pool.
    void literal(Register to, const VectorShape& shape, const std::vector<std::uint64_t>& lanes) {
        std::uint64_t words[2]{};
        for (unsigned lane = 0; lane < shape.lanes; ++lane) {
            const auto bit = lane * shape.element_bits;
            words[bit / 64U] |= (lanes[lane] & low_mask(shape.element_bits)) << (bit % 64U);
        }
        pool_constant(Opcode::VectorConstant, to, words[0], words[1], shape.bytes());
    }

    void pool_constant(Opcode opcode, Register to, std::uint64_t low,
                       std::uint64_t high, unsigned width) {
        auto instruction = target(opcode);
        instruction.operands = {immediate_operand(low), immediate_operand(high),
                                immediate_operand(width)};
        instruction.defs = {to, new_register(64)};
        instruction.may_load = true;
        emit(std::move(instruction));
    }

    // Stores `extract`, a lane that find_lane_accesses gave its store `item`,
    // at `address`.
    void store_lane(const mir::ManagedValue& item, const mir::ManagedValue& extract, const Address& address) {
        const auto vector = reg(extract.operands[0]);
        const auto shape = *shape_of(extract.operands[0]);
        const auto lane = *constant_of(extract.operands[1]);
        const auto bytes = shape.element_bits / 8U;
        const auto alignment = access_alignment(item, extract.type);
        if (lane == 0) {
            store(vector, address, bytes, alignment);
            return;
        }
        if (address.kind == Address::Kind::Base && address.offset == 0) {
            auto instruction = target(Opcode::VectorSt1Lane);
            instruction.operands = {register_operand(vector), register_operand(address.base),
                                    immediate_operand(shape.element_bits), immediate_operand(lane)};
            instruction.uses = {vector, address.base};
            instruction.may_store = true;
            emit(std::move(instruction));
            return;
        }
        store(compute_floating(Opcode::VectorExtractLane, shape.element_bits, {vector}, {lane, shape.element_bits}),
              address, bytes, alignment);
    }

    // A general register that is nonzero exactly where a lane of `vector`
    // is: its bits, the 64-bit maxima of its words for a q view.
    Register any_lane(mir::ValueId vector) {
        const auto shape = *shape_of(vector);
        auto source = reg(vector);
        if (shape.bits == 128) source = compute_floating(Opcode::VectorUmaxp, 128, {source, source}, {5});
        const auto bits = new_register(64);
        define(Opcode::FmovToGeneral, bits, {source});
        return bits;
    }

    void lower_reduction(const mir::ManagedValue& root, const Reduction& reduction) {
        const auto shape = *shape_of(reduction.vector);
        const auto vector = reg(reduction.vector);
        const auto to = reg(root.id);
        const auto bits = shape.element_bits;
        if (reduction.extreme) {
            const auto kind = (reduction.extreme->minimum ? 0U : 1U) + (reduction.extreme->is_signed ? 2U : 0U);
            Register lowest;
            if (shape.lanes == 2) {
                lowest = compute_floating(Opcode::VectorMinMaxPair, 64, {vector, vector}, {kind, 4});
            } else {
                lowest = new_floating(bits);
                define(Opcode::VectorMinMax, lowest, {vector}, {kind, shape.arrangement()});
            }
            // umov zero-extends the lane; a choice of sign-extended lanes is
            // their sign extension.
            if (reduction.extreme->extension == mir::CastOperation::SignExtend && bits < to.mode.bits) {
                define(bits == 8 ? Opcode::Sxtb : bits == 16 ? Opcode::Sxth : Opcode::Sxtw, to,
                       {compute(Opcode::VectorExtract, 32, {lowest}, {0, bits})});
            } else {
                define(Opcode::VectorExtract, to, {lowest}, {0, bits});
            }
            return;
        }
        if (reduction.operation != mir::BinaryOperation::Add) {
            // The halves of a q view combine into a d view, which a general
            // register then folds in halves down to one lane.
            const auto opcode = reduction.operation == mir::BinaryOperation::BitAnd  ? Opcode::And
                                : reduction.operation == mir::BinaryOperation::BitOr ? Opcode::Orr
                                                                                     : Opcode::Eor;
            auto half = vector;
            if (shape.bits == 128) {
                const auto high = compute_floating(Opcode::VectorExtractLane, 64, {vector}, {1, 64});
                half = compute_floating(opcode == Opcode::And   ? Opcode::VectorAnd
                                        : opcode == Opcode::Orr ? Opcode::VectorOrr
                                                                : Opcode::VectorEor,
                                        64, {vector, high}, {0});
            }
            auto folded = new_register(64);
            define(Opcode::FmovToGeneral, folded, {half});
            for (unsigned width = 64; width > bits; width /= 2) {
                // A shift by 32 needs x registers.
                const auto shift = width / 2;
                const bool last = shift == bits && shift < 32 && !reduction.initial;
                const auto next = last ? to : new_register(shift >= 32 ? 64 : 32);
                define(opcode, next, {folded, folded}, {1, shift});
                folded = next;
            }
            if (reduction.initial) {
                define(opcode, to, {reg(*reduction.initial), folded});
            } else if (folded != to) {
                copy(to, folded);
            }
            return;
        }
        if (shape.floating) {
            auto pair = vector;
            auto arrangement = shape.arrangement();
            // Four f32 lanes add in pairs into two first.
            if (shape.lanes == 4) {
                pair = compute_floating(Opcode::VectorFaddp, 128, {vector, vector}, {arrangement});
                arrangement = 4;
            }
            const auto sum = reduction.initial ? new_floating(bits) : to;
            define(Opcode::VectorFaddpScalar, sum, {pair}, {arrangement});
            if (reduction.initial) define(Opcode::Fadd, to, {reg(*reduction.initial), sum});
            return;
        }
        // The sum in the lowest lane of a SIMD register: addp of two 64-bit
        // lanes, addp of a pair of 32-bit ones, addv of more.
        Register lowest;
        if (bits == 64) {
            lowest = new_floating(64);
            define(Opcode::VectorAddpScalar, lowest, {vector}, {7});
        } else if (shape.lanes == 2) {
            lowest = compute_floating(Opcode::VectorAddp, 64, {vector, vector}, {4});
        } else {
            lowest = new_floating(bits);
            define(Opcode::VectorAddv, lowest, {vector}, {shape.arrangement()});
        }
        const auto width = operation_bits(bits);
        const auto sum = reduction.initial ? new_register(width) : to;
        define(Opcode::VectorExtract, sum, {lowest}, {0, bits});
        if (reduction.initial) define(Opcode::Add, to, {reg(*reduction.initial), sum});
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

    // Each outgoing indirect piece needs writable storage beyond this frame.
    // Reuse a distinct owned incoming piece, or unused incoming stack space.
    bool tail_record_buffers(const mir::ManagedValue& call, const CallLayout& layout, const ParameterOutputs& outputs,
                             std::unordered_map<const ValuePiece*, Register>& buffers) {
        TailCopyStorage storage(layout_->call, layout);
        std::vector<const ValuePiece*> incoming;
        for (const auto& arg : layout_->call.arguments) {
            if (!arg.indirect || arg.value.transport != ValueTransport::Direct ||
                (arg.argument_index < parameter_outputs_.size() && parameter_outputs_[arg.argument_index])) continue;
            for (const auto& piece : arg.pieces) {
                if (piece.callee_copies) continue;
                const auto alignment = std::max(1U, piece.value_bit_offset == 0 ? arg.value.alignment_bits / 8U :
                    std::min<unsigned>(arg.value.alignment_bits / 8, offset_alignment(piece.value_bit_offset / 8)));
                storage.buffers.push_back({(piece.indirect_value_bits + 7U) / 8U, alignment});
                incoming.push_back(&piece);
            }
        }
        for (const auto& out : parameter_outputs_) {
            if (out && !out->indirect_value_bits && out->location.kind == LocationKind::Stack)
                storage.reserve_through(out->location.stack_offset + (out->value_bits + 7U) / 8U);
        }
        for (const auto& arg : layout.arguments) {
            if (!arg.indirect) continue;
            for (const auto& piece : arg.pieces) {
                if (arg.argument_index < outputs.size() && outputs[arg.argument_index] &&
                    same_channel(piece, *outputs[arg.argument_index])) continue;
                const auto bytes = (piece.indirect_value_bits + 7U) / 8U;
                const auto alignment = std::max(1U, piece.value_bit_offset == 0 ? arg.value.alignment_bits / 8U :
                    std::min<unsigned>(arg.value.alignment_bits / 8, offset_alignment(piece.value_bit_offset / 8)));
                const auto found = storage.take(bytes, alignment);
                if (!found) {
                    unsupported(call.location, "[[musttail]] by-address arguments without surviving copy storage");
                    return false;
                }
                if (found->buffer) {
                    const auto address = incoming_piece(*incoming[*found->buffer], 64, call.location);
                    if (!address) return false;
                    buffers.emplace(&piece, *address);
                } else {
                    buffers.emplace(&piece, slot_address(incoming_slot(static_cast<std::uint32_t>(found->stack_offset),
                                                                      bytes, call.location), 0));
                }
            }
        }
        return true;
    }

    // The pieces of a record or array argument: loads from its slot, or the
    // addresses of a copy that the callee owns.
    bool aggregate_argument(const mir::ManagedValue& call, const mir::CallArgument& argument, machine::StackSlotId slot,
                            const ArgumentAssignment& assignment,
                            std::optional<machine::StackSlotId> argument_area,
                            const std::unordered_map<const ValuePiece*, Register>& buffers,
                            std::vector<Placement>& placements) {
        const auto size = aggregate_bytes(argument.type);
        std::optional<machine::StackSlotId> copy_slot;
        if (assignment.indirect && !call.must_tail) {
            copy_slot = temporary_slot(size, std::max(16U, aggregate_alignment(argument.type)),
                                       "$argument.copy", call.location);
            copy_bytes(Address::in_slot(*copy_slot), Address::in_slot(slot), size, 16);
        }
        for (const auto* part : argument_pieces(assignment)) {
            const auto& piece = *part;
            if (piece.value_bit_offset % 8U != 0) {
                unsupported(call.location, "record pieces that do not start at a byte");
                return false;
            }
            const auto offset = piece.value_bit_offset / 8U;
            if (const auto found = buffers.find(part); found != buffers.end()) {
                copy_bytes(Address::at(found->second), Address::in_slot(slot, offset),
                           (piece.indirect_value_bits + 7U) / 8U,
                           std::min(aggregate_alignment(argument.type), offset_alignment(offset)));
                placements.push_back({found->second, part});
                continue;
            }
            if (copy_slot) {
                placements.push_back({slot_address(*copy_slot, static_cast<std::int32_t>(offset)),
                                      &piece});
                continue;
            }
            if (piece.location.kind == LocationKind::Stack) {
                copy_bytes(Address::in_slot(*argument_area,
                                            static_cast<std::int64_t>(piece.location.stack_offset)),
                           Address::in_slot(slot, offset), (piece.value_bits + 7U) / 8U,
                           std::min(offset_alignment(offset),
                                    offset_alignment(piece.location.stack_offset)));
                continue;
            }
            auto carrier = load_transported(Address::in_slot(slot, offset), piece, offset_alignment(offset));
            if (!call.must_tail) carrier = extend_record_piece(carrier, piece);
            placements.push_back({carrier, &piece});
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

    Register extend_record_piece(Register from, const ValuePiece& piece) {
        if (floating_register(from)) return from;
        const auto fill = [&](AbiExtensionKind kind, unsigned bits, unsigned width) {
            if (kind == AbiExtensionKind::None || bits >= width) return;
            if (bits == 8 || bits == 16 || bits == 32)
                from = extend(from, bits, kind == AbiExtensionKind::Sign, width);
            else
                from = compute(kind == AbiExtensionKind::Sign ? Opcode::Sbfx : Opcode::Ubfx,
                               operation_bits(width), {from}, {0, bits});
        };
        fill(piece.promotion, piece.value_bits, piece.carrier_bits);
        fill(piece.extension, piece.carrier_bits, 64);
        return from;
    }

    native::CallPreservation call_preservation(const hir::FunctionSignature& signature,
                                              const AbiEntry& abi) {
        const auto [cached, inserted] = call_preservations_.try_emplace(abi.id.value);
        if (inserted) {
            const auto registers = allocation_register_file(subtarget_, options_, abi);
            cached->second = preservation(registers, subtarget_, options_, abi);
        }
        auto kept = cached->second;
        for (const auto& name : signature.clobbers) {
            if (auto unit = physical_register(name)) kept.preserved_bits[*unit] = 0;
        }
        return kept;
    }

    static bool same_register(std::string_view a, std::string_view b) {
        return physical_register(a) == physical_register(b);
    }

    static bool same_channel(const ValuePiece& a, const ValuePiece& b) {
        return same_tail_piece(a, b, same_register);
    }

    std::string_view tail_layout_failure(const hir::FunctionSignature& signature, const AbiEntry& abi,
                                        const SignatureLayout& layout) const {
        const auto popped = hir::manual_interface(signature) && signature.stack_cleanup == "callee"
            ? layout.call.outgoing_area_size : 0;
        if (const auto failure = tail_stack_failure(*abi_, layout_->call, popped_bytes_, abi, layout.call, popped);
            !failure.empty()) return failure;
        if (hir_.function(source_->source).result_type != signature.result_type ||
            !compatible_tail_results(layout_->results, layout.results, same_register, same_channel))
            return "caller and callee result locations are incompatible";
        return {};
    }

    const mir::ManagedValue* single_store(mir::SlotId slot, std::optional<mir::ValueId> call = {}) const {
        const mir::ManagedValue* stored = nullptr;
        for (const auto& user : source_->values) {
            if (user.id != call && std::ranges::any_of(user.call_arguments, [&](const auto& arg) { return arg.cell == slot; }))
                return nullptr;
            if (user.slot != slot) continue;
            if (user.kind == mir::ValueKind::SlotAddress) return nullptr;
            if (user.kind == mir::ValueKind::Store) {
                if (stored) return nullptr;
                stored = &value(user.operands.front());
            }
        }
        return stored;
    }

    bool forwarded_input(mir::ValueId id, const ValuePiece& destination) const {
        const auto* input = &value(id);
        while (input->kind == mir::ValueKind::Cast && input->cast == mir::CastOperation::Reinterpret &&
               bits_of(input->id) == bits_of(input->operands.front())) input = &value(input->operands.front());
        if (input->kind == mir::ValueKind::Load && input->slot && !input->is_volatile_access) {
            const auto* stored = single_store(*input->slot);
            if (!stored) return false;
            input = stored;
        }
        if (input->kind != mir::ValueKind::Parameter || input->parameter_address || input->parameter_byte_offset)
            return false;
        const auto& source = layout_->call.arguments[input->parameter_index];
        return !source.indirect && std::ranges::any_of(source.pieces,
            [&](const ValuePiece& piece) { return same_channel(piece, destination); });
    }

    bool can_sibling_call(const mir::ManagedValue& item, const hir::FunctionSignature& signature,
                          const AbiEntry& abi, const SignatureLayout& layout,
                          const native::CallPreservation& kept) {
        const auto& caller = hir_.function(source_->source);
        const auto* callee = item.callee ? &hir_.function(*item.callee) : nullptr;
        const auto in_only = [](const hir::Parameter& parameter) {
            return parameter.mode == ParameterMode::In;
        };
        const auto special = [](const hir::Function& entity) {
            const auto has_attribute = [&](const FunctionDecl* decl) {
                return decl && (decl->attribute("returns_twice") || decl->attribute("interrupt"));
            };
            return has_attribute(entity.definition) ||
                   std::ranges::any_of(entity.declarations, has_attribute);
        };
        if (caller.naked || !caller.variadic_bindings.empty() || signature.variadic ||
            special(caller) || (callee && special(*callee)) ||
            !std::ranges::all_of(caller.parameters, in_only) ||
            !std::ranges::all_of(signature.parameters, in_only)) {
            return false;
        }
        // The two ABIs must agree on the return address and the callee's
        // argument area must fit at the caller's entry SP.
        if (!tail_layout_failure(signature, abi, layout).empty() ||
            std::ranges::any_of(layout.results, [](const auto& result) { return result.indirect; })) return false;
        const auto clobbered = [&](std::string_view reg) {
            const auto unit = physical_register(reg);
            return unit && *unit != link_register && std::ranges::any_of(abi_->call_clobbers, [&](const std::string& name) {
                return physical_register(name) == unit;
            });
        };
        for (const auto& assignment : layout.call.arguments) {
            if (assignment.indirect) return false;
            for (const auto* piece : argument_pieces(assignment)) {
                if (piece->location.kind == LocationKind::Register &&
                    !clobbered(piece->location.reg)) return false;
            }
        }
        for (const auto& hidden : layout.call.implicit_register_values) {
            if (!clobbered(hidden.reg)) return false;
        }

        if (!sibling_access_) {
            // Without callee summaries every address argument counts as
            // captured by the call itself, even for a read-only callee.
            sibling_access_.emplace(*source_, hir_, target_);
            sibling_frame_safe_ = std::ranges::none_of(source_->values, [](const mir::ManagedValue& value) {
                return value.kind == mir::ValueKind::DynamicAlloca;
            });
            const auto file = allocation_register_file(subtarget_, options_, *abi_);
            sibling_preserved_ = function_preservation(file, subtarget_, options_, hir_, caller);
        }
        return sibling_frame_safe_ &&
            std::ranges::none_of(source_->slots, [&](const mir::ManagedSlot& slot) {
                return slot.physical_location || sibling_access_->captured(slot.id, item.id);
            }) &&
            std::ranges::equal(sibling_preserved_.preserved_bits, kept.preserved_bits,
                [](auto required, auto preserved) { return required <= preserved; });
    }

    void lower_call(const mir::ManagedValue& item) {
        const auto signature = hir::call_signature(hir_, item.callee, item.call_signature);
        const hir::Function* callee = item.callee ? &hir_.function(*item.callee) : nullptr;
        const auto* abi = signature ? abi_model(signature->abi) : nullptr;
        if (!signature || !abi) {
            diagnostics_.error(item.location, "the callee's ABI has no AArch64 model entry");
            return;
        }
        const bool manual = hir::manual_interface(*signature);
        if (item.must_tail && !hir_.function(source_->source).variadic_bindings.empty()) {
            unsupported(item.location, "[[musttail]] calls from functions with bound variadic state");
            return;
        }
        std::vector<hir::TypeId> actual;
        for (const auto& argument : item.call_arguments) actual.push_back(argument.type);
        ParameterOutputs outputs;
        auto classified = classify_call(hir_, subtarget_, *signature, *abi, actual, &outputs);
        // A direct call places what its callee's plan takes.
        if (classified && callee) apply_dynamic_plan(hir_, *callee, classified.layout);
        if (!classified ||
            classified.layout.call.arguments.size() != item.call_arguments.size()) {
            diagnostics_.error(item.location, "the AArch64 ABI '" + abi->canonical_name +
                                                  "' cannot place this call's arguments");
            return;
        }
        auto& layout = classified.layout;
        const bool tail_cells = item.must_tail && (manual || !parameter_outputs_.empty());
        if (tail_cells && !manual) {
            // An automatic output is a single incoming channel address.
            outputs.resize(signature->parameters.size());
            for (std::size_t i = 0; i < outputs.size(); ++i) {
                const auto& p = signature->parameters[i];
                if (p.mode == ParameterMode::In) continue;
                auto& arg = layout.call.arguments[i];
                if (arg.pieces.size() != 1 || (callee && planned_output(*callee, i))) {
                    unsupported(item.location, "tail transfers through split output addresses");
                    return;
                }
                arg.pieces.front().indirect_value_bits = type_bits(hir_, p.type);
                outputs[i] = arg.pieces.front();
                arg.indirect = true;
                if (p.mode == ParameterMode::Out) arg.pieces.clear();
            }
        }
        for (const auto& argument : item.call_arguments) {
            if (argument.value && !held(*argument.value)) return;
        }
        auto kept = callee && hir::fully_custom(hir_, *callee)
            ? function_preservation(allocation_register_file(subtarget_, options_, *abi), subtarget_, options_, hir_, *callee)
            : call_preservation(*signature, *abi);
        for (const auto& output : outputs) {
            if (output && !output->indirect_value_bits && output->location.kind == LocationKind::Register)
                kept.preserved_bits[*physical_register(output->location.reg)] = 0;
        }
        if (const auto name = output_register(target_, signature->result_location))
            kept.preserved_bits[*physical_register(*name)] = 0;
        native::CallPreservation own;
        if (item.must_tail) {
            if (const auto failure = tail_layout_failure(*signature, *abi, layout); !failure.empty()) {
                diagnostics_.error(item.location, "AArch64 cannot satisfy musttail: " + std::string(failure));
                return;
            }
            const auto file = allocation_register_file(subtarget_, options_, *abi_);
            own = function_preservation(file, subtarget_, options_, hir_, hir_.function(source_->source));
            if (!(callee && callee->noreturn()) && !std::ranges::equal(own.preserved_bits, kept.preserved_bits,
                    [](auto required, auto preserved) { return required <= preserved; })) {
                unsupported(item.location, "[[musttail]] calls whose callee preserves fewer register bits");
                return;
            }
        }
        const bool sibling = !manual && !(callee && callee->naked) && !item.must_tail && sibling_candidate_ == item.id &&
            can_sibling_call(item, *signature, *abi, layout, kept);
        const bool tail = item.must_tail || sibling;
        std::optional<machine::StackSlotId> argument_area;
        if (layout.call.outgoing_area_size != 0) {
            const auto size = static_cast<std::uint32_t>(layout.call.outgoing_area_size);
            argument_area = tail ? incoming_slot(0, size, item.location) : outgoing_slot(size, manual ? static_cast<unsigned>(layout.call.outgoing_area_alignment) : 16U);
        }
        // Each argument piece's register, then stack stores before any
        // register placement, which no later instruction may overwrite.
        std::vector<Placement> placements;
        std::unordered_map<const ValuePiece*, Register> buffers;
        if (item.must_tail && !tail_record_buffers(item, layout.call, outputs, buffers)) return;
        std::vector<Register> delivered;
        if (tail_cells) {
            for (const auto& slot : source_->slots) {
                if (!slot.live_on_return || !slot.source_parameter || parameter_outputs_.empty()) continue;
                if (std::ranges::any_of(item.call_arguments, [&](const auto& arg) { return arg.cell == slot.id; }))
                    continue;
                const auto& out = *parameter_outputs_[*slot.source_parameter];
                if (!out.indirect_value_bits) {
                    const auto unit = physical_register(out.location.reg);
                    if ((unit && (kept.preserved_bits[*unit] < out.value_bits ||
                                  layout_uses_register(layout, out.location.reg))) ||
                        (!unit && out.location.stack_offset < layout.call.outgoing_area_size)) {
                        unsupported(item.location, "[[musttail]] calls that overwrite a delivered output");
                        return;
                    }
                }
                deliver_cell(slot, out, delivered);
            }
        }
        std::size_t input = item.call_signature.has_value();
        for (std::size_t index = 0; index < item.call_arguments.size(); ++index) {
            const auto& argument = item.call_arguments[index];
            const auto& assignment = layout.call.arguments[index];
            if (argument.native_piece_count) {
                for (const auto& piece : assignment.pieces)
                    placements.push_back({extend_record_piece(reg(item.operands[input++]), piece), &piece});
                continue;
            }
            input += argument.value.has_value();
            const bool forwarded = tail_cells && index < signature->parameters.size() &&
                                   signature->parameters[index].mode != ParameterMode::In;
            if (forwarded || (manual && argument.cell && index < signature->parameters.size())) {
                const auto home = argument.cell ? Address::in_slot({argument.cell->value}) : Address::at(reg(*argument.value));
                const auto* out = outputs[index] ? &*outputs[index] : nullptr;
                std::optional<Register> channel;
                if (forwarded) {
                    const ValuePiece* incoming = nullptr;
                    if (argument.cell) {
                        const auto owner = *source_->slots[argument.cell->value].source_parameter;
                        incoming = &*parameter_outputs_[owner];
                    }
                    if (out->indirect_value_bits && (!incoming || incoming->indirect_value_bits ||
                                                       incoming->location.kind == LocationKind::Stack)) {
                        channel = incoming ? address_register(incoming_endpoint(*incoming)) : home.base;
                    } else if (!incoming || !same_channel(*incoming, *out)) {
                        unsupported(item.location, "[[musttail]] calls with incompatible parameter output channels");
                        return;
                    }
                }
                for (const auto* piece : argument_pieces(assignment)) {
                    if (assignment.indirect) {
                        auto pointer = address_register(home);
                        if (channel && out && same_channel(*piece, *out)) {
                            if (argument.cell) copy_bytes(Address::at(*channel), home, aggregate_bytes(argument.type),
                                                          aggregate_alignment(argument.type));
                            pointer = *channel;
                        } else if (const auto found = buffers.find(piece); found != buffers.end()) {
                            copy_bytes(Address::at(found->second), advanced(home, piece->value_bit_offset / 8U, 8),
                                       (piece->indirect_value_bits + 7U) / 8U, aggregate_alignment(argument.type));
                            pointer = found->second;
                        }
                        placements.push_back({pointer, piece});
                        if (out && same_channel(*piece, *out)) out = nullptr;
                    } else if (piece->location.kind == LocationKind::Stack) {
                        copy_bytes(Address::in_slot(*argument_area, static_cast<std::int64_t>(piece->location.stack_offset)),
                                   advanced(home, piece->value_bit_offset / 8U, 8), (piece->value_bits + 7U) / 8U, aggregate_alignment(argument.type));
                    } else {
                        const auto unit = *physical_register(piece->location.reg);
                        const auto source = advanced(home, piece->value_bit_offset / 8U, 8);
                        if (item.must_tail && own.preserved_bits[unit] >= piece->value_bits && argument.cell) {
                            const auto* stored = single_store(*argument.cell, item.id);
                            if (stored && forwarded_input(stored->id, *piece)) {
                                placements.push_back({gpr(unit, piece->value_bits), piece});
                                continue;
                            }
                        }
                        placements.push_back({load_transported(source, *piece, 16), piece});
                    }
                }
                if (out && out->indirect_value_bits)
                    placements.push_back({channel ? *channel : address_register(home), out});
                continue;
            }
            if (argument.value) {
                const auto id = *argument.value;
                if (vector_register_pieces(id, assignment)) {
                    for (const auto& piece : assignment.pieces)
                        placements.push_back({vector_parts_.at(id.value)[piece.value_bit_offset / 128], &piece});
                    continue;
                }
                if (vector_parts_.contains(id.value) && assignment.indirect && !item.must_tail) {
                    const auto slot = vector_slot(id, true);
                    for (const auto* piece : argument_pieces(assignment))
                        placements.push_back({slot_address(slot, piece->value_bit_offset / 8), piece});
                    continue;
                }
                std::optional<machine::StackSlotId> slot;
                if (vector_parts_.contains(id.value)) slot = vector_slot(id, true);
                else if (const auto found = aggregates_.find(id.value); found != aggregates_.end()) slot = found->second;
                if (slot) {
                    if (!aggregate_argument(item, argument, *slot, assignment, argument_area, buffers, placements)) return;
                    continue;
                }
            }
            if (assignment.indirect) {
                unsupported(item.location, "arguments that the ABI passes by reference");
                return;
            }
            std::vector<Register> parts;
            // The cell that a callee returns: nothing for an `out` one, the
            // copy-in's value for an `inout` one.
            if (callee && planned_output(*callee, index) && index < callee->parameters.size()) {
                if (callee->parameters[index].mode == ParameterMode::Out) continue;
                const auto found = cell_inputs_.find({item.id.value, index});
                if (found == cell_inputs_.end()) {
                    diagnostics_.error(item.location,
                                       "AArch64 call of a returned inout cell has no copy-in");
                    return;
                }
                if (!held(found->second)) return;
                parts = chunks(found->second);
            } else if (argument.value) {
                parts = chunks(*argument.value);
                // A floating value that the ABI splits travels as its bits.
                if (assignment.pieces.size() != 1 && !is_vector(hir_, argument.type)) {
                    parts.front() = general(parts.front());
                }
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
                if (item.must_tail && piece.location.kind == LocationKind::Register) {
                    const auto physical = physical_register(piece.location.reg);
                    if (physical && own.preserved_bits[*physical] && argument.value &&
                        piece.value_bits <= own.preserved_bits[*physical] && forwarded_input(*argument.value, piece)) {
                        placements.push_back({gpr(*physical, source->mode.bits), &piece});
                        continue;
                    }
                }
                placements.push_back({*source, &piece});
            }
        }
        // A result in memory goes to its slot, whose addresses the call
        // passes.
        std::optional<machine::StackSlotId> result_slot;
        const bool vector_result = vector_parts_.contains(item.id.value);
        if (has_result(item) && !tail && layout.results.size() == 1) {
            if (const auto found = aggregates_.find(item.id.value); found != aggregates_.end()) result_slot = found->second;
            else if (vector_result && !vector_register_pieces(item.id, layout.results.front()))
                result_slot = vector_slot(item.id, false);
        }
        const bool memory_result = manual_register(signature->result_location) && !layout.results.empty() &&
            (layout.results.front().indirect || layout.results.front().pieces.front().location.kind == LocationKind::Stack);
        if (memory_result && !tail && layout.results.front().indirect && !result_slot)
            result_slot = temporary_slot(aggregate_bytes(item.type), aggregate_alignment(item.type), "$result", item.location);
        if (result_slot && layout.results.front().indirect) {
            for (const auto& piece : layout.results.front().pieces) {
                placements.push_back({slot_address(*result_slot,
                                                   piece.value_bit_offset / 8U),
                                      &piece});
            }
        }
        if (item.must_tail && !result_addresses_.empty()) {
            for (std::size_t index = 0; index < result_addresses_.size(); ++index)
                placements.push_back({result_addresses_[index].first, &layout.results.front().pieces[index]});
        }
        Instruction call;
        call.kind = machine::InstructionKind::Call;
        if (options_.debug_info && options_.debug_info->variables) call.debug_call = item.id;
        call.must_tail = item.must_tail;
        call.noreturn_call = callee && callee->noreturn();
        call.tail_transfer = sibling;
        call.has_side_effects = true;
        std::vector<std::pair<Register, Register>> implicit;
        for (const auto& value : layout.call.implicit_register_values) {
            const auto physical = physical_register(value.reg);
            if (!physical || *physical >= stack_pointer || value.bits > 64) {
                unsupported(item.location, "this variadic hidden register value");
                return;
            }
            if (item.must_tail && own.preserved_bits[*physical]) {
                unsupported(item.location,
                    "[[musttail]] calls that pass arguments in registers the caller preserves");
                return;
            }
            implicit.emplace_back(gpr(*physical, value.bits), constant(value.bits, value.value));
        }
        for (const auto& placement : placements) {
            if (placement.piece->location.kind != LocationKind::Stack) continue;
            // A promoted piece fills its carrier.
            const auto bits = placement.piece->promotion != AbiExtensionKind::None
                                  ? placement.piece->carrier_bits
                                  : placement.piece->value_bits;
            const auto bytes = (std::min<unsigned>(placement.source.mode.bits, bits) + 7U) / 8U;
            const auto address = Address::in_slot(
                *argument_area, static_cast<std::int64_t>(placement.piece->location.stack_offset));
            auto instruction = target(bytes == 1    ? Opcode::Store8
                                      : bytes == 2  ? Opcode::Store16
                                      : bytes == 4  ? Opcode::Store32
                                      : bytes == 16 ? Opcode::Store128
                                                    : Opcode::Store64);
            instruction.operands.push_back(register_operand(placement.source));
            instruction.uses.push_back(placement.source);
            append_address(instruction, address);
            instruction.may_store = true;
            instruction.has_side_effects = true;
            emit(std::move(instruction));
        }
        if (callee) {
            if (callee->fixed_address || options_.code_model == CodeModel::Large) {
                const auto address = new_register(64);
                symbol_address(address, {callee->link_symbol, 0, true, std::nullopt, callee->id},
                               callee->fixed_address);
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
        call.uses.insert(call.uses.end(), delivered.begin(), delivered.end());
        if (!tail && manual && signature->stack_cleanup == "callee" && layout.call.outgoing_area_size) {
            call.operands.push_back(immediate_operand(layout.call.outgoing_area_size));
            result_.function.frame.cfa_anchor_register = machine::PhysicalRegisterId{frame_pointer};
        }
        for (const auto& placement : placements) {
            if (placement.piece->location.kind != LocationKind::Register) continue;
            const auto physical = transport_register(placement.piece->location.reg, item.location);
            if (!physical) return;
            // The epilogue before a tail transfer restores the registers
            // the function's own ABI preserves.
            const auto destination = gpr(*physical, placement.source.mode.bits);
            if (item.must_tail && own.preserved_bits[*physical] && placement.source != destination) {
                const auto entry = incoming_units_.find(placement.source.id);
                if (placement.source.kind == machine::RegisterKind::Virtual && entry != incoming_units_.end() &&
                    entry->second == *physical && own.preserved_bits[*physical] >= placement.piece->value_bits) {
                    call.uses.push_back(destination);
                    continue;
                }
                unsupported(item.location,
                            "[[musttail]] calls that pass arguments in registers the caller "
                            "preserves");
                return;
            }
            if (placement.source != destination) move(destination, placement.source);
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
        std::vector<std::pair<Register, Register>> record_results;
        const bool aggregate_result = result_slot.has_value();
        if (has_result(item) && held(item.id) && !tail) {
            if (layout.results.size() != 1) {
                unsupported(item.location, "results that the ABI returns in memory");
                return;
            }
            if (layout.results.front().indirect && !aggregate_result) {
                unsupported(item.location, "results that the ABI returns in memory");
                return;
            }
        }
        if (item.register_record_result()) {
            const auto found = record_captures_.find(item.id.value);
            const auto captures = found == record_captures_.end()
                ? std::span<const std::pair<unsigned, mir::ValueId>>{} : std::span(found->second);
            auto capture = captures.begin();
            const auto& pieces = layout.results.front().pieces;
            for (std::size_t index = 0; index < pieces.size(); ++index) {
                const auto physical = transport_register(pieces[index].location.reg, item.location);
                if (!physical) return;
                if (capture != captures.end() && capture->first == index) {
                    const auto to = reg(capture++->second);
                    const auto from = gpr(*physical, to.mode.bits);
                    call.defs.push_back(from);
                    record_results.emplace_back(to, from);
                } else {
                    call.defs.push_back(gpr(*physical, std::max(32U, std::bit_ceil(pieces[index].value_bits))));
                }
            }
        } else if (memory_result || (aggregate_result && !tail && layout.results.front().indirect)) {
            // The callee writes the result to its slot.
        } else if (has_result(item) && held(item.id) && !tail) {
            const auto bits = aggregate_result ? 64U : chunks(item.id).front().mode.bits;
            for (const auto& piece : layout.results.front().pieces) {
                if (piece.location.kind != LocationKind::Register) {
                    unsupported(item.location, "results that the ABI returns in memory");
                    return;
                }
                const auto physical = transport_register(piece.location.reg, item.location);
                if (!physical) return;
                // A q view keeps a whole vector or a record's vector member.
                const bool quad = vector_register(*physical) &&
                                  ((!aggregate_result && bits == 128 && piece.value_bits == 128) ||
                                   (aggregate_result && piece.value_bits == 128) || (vector_result && !aggregate_result && bits == 128));
                const auto view = gpr(*physical, quad ? 128U : std::min<unsigned>(bits, 64));
                call.defs.push_back(view);
                results.emplace_back(view, &piece);
            }
        }
        if (tail) {
            tail_call_ = true;
            if (std::holds_alternative<machine::RegisterOperand>(call.operands.front())) {
                using C = machine::OperandConstraint;
                call.constraints.push_back({C::Role::Use, 0, C::Kind::Subset, 0, {}});
            }
        }
        // The registers of the cells that the callee returns.
        std::vector<std::pair<std::size_t, Register>> cells;
        if (callee && returns_cells(*callee)) {
            for (std::size_t index = 0; index < item.call_arguments.size(); ++index) {
                const auto name = planned_output(*callee, index);
                if (!name || index >= callee->parameters.size()) continue;
                const auto physical = transport_register(std::string{*name}, item.location);
                if (!physical) return;
                const auto bits = type_bits(hir_, callee->parameters[index].type);
                const auto view = gpr(*physical, bits);
                call.defs.push_back(view);
                cells.emplace_back(index, view);
            }
        }
        for (const auto& output : outputs) {
            if (output && !output->indirect_value_bits && output->location.kind == LocationKind::Register)
                call.defs.push_back(gpr(*physical_register(output->location.reg), output->value_bits));
        }
        for (std::size_t unit = 0; unit < kept.preserved_bits.size(); ++unit) {
            if (kept.preserved_bits[unit]) call.call_preserved_views.push_back(
                machine::Register::physical_register({static_cast<std::uint32_t>(unit)}, {kept.preserved_bits[unit]}));
        }
        emit(std::move(call));
        if (tail) return;
        for (const auto& [to, from] : record_results) move(to, from);
        for (std::size_t i = 0; i < outputs.size(); ++i) {
            if (!outputs[i] || outputs[i]->indirect_value_bits || !item.call_arguments[i].cell) continue;
            const auto& piece = *outputs[i];
            const auto cell = Address::in_slot({item.call_arguments[i].cell->value});
            if (piece.location.kind == LocationKind::Stack) {
                copy_bytes(cell, Address::in_slot(*argument_area, static_cast<std::int64_t>(piece.location.stack_offset)),
                           (piece.value_bits + 7U) / 8U, aggregate_alignment(signature->parameters[i].type));
            } else {
                const auto view = gpr(*physical_register(piece.location.reg), piece.value_bits);
                if (vector_register(view.id)) store(view, cell, (piece.value_bits + 7U) / 8U);
                else store_piece(view, cell, piece.value_bits, 16);
            }
        }
        if (memory_result && !tail) {
            const auto& result = layout.results.front();
            if (result.indirect && aggregates_.contains(item.id.value)) return;
            memory_value(item.id, result.indirect ? Address::in_slot(*result_slot)
                : Address::in_slot(*argument_area, static_cast<std::int64_t>(result.pieces.front().location.stack_offset)), true);
            return;
        }
        // The only copy-out of a cell takes its register, which other
        // copy-outs read through a register of their own.
        for (const auto& [index, view] : cells) {
            const std::pair key{item.id.value, index};
            if (const auto found = cell_definitions_.find(key); found != cell_definitions_.end()) {
                move(reg(found->second), view);
            } else if (shared_cells_.contains(key)) {
                const auto output = new_register(view.mode.bits);
                move(output, view);
                cell_outputs_.insert_or_assign(key, output);
            }
        }
        if (results.empty()) {
            if (vector_result && result_slot) vector_memory(item.id, Address::in_slot(*result_slot), true, 16);
            return;
        }
        if (vector_result && !result_slot) {
            for (const auto& [physical, piece] : results)
                move(vector_parts_.at(item.id.value)[piece->value_bit_offset / 128], physical);
            return;
        }
        if (result_slot) {
            const auto slot = *result_slot;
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
            if (vector_result) vector_memory(item.id, Address::in_slot(slot), true, 16);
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

    void deliver_cell(const mir::ManagedSlot& slot, const ValuePiece& output, std::vector<Register>& uses) {
        const auto source = Address::in_slot({slot.id.value});
        if (output.indirect_value_bits || output.location.kind == LocationKind::Stack) {
            copy_bytes(incoming_endpoint(output), source, aggregate_bytes(slot.type), aggregate_alignment(slot.type));
        } else {
            const auto from = load_transported(source, output, 16);
            const auto to = gpr(*physical_register(output.location.reg), from.mode.bits);
            move(to, from);
            uses.push_back(to);
        }
    }

    // The final cells that the function returns: what the block's copy-out
    // stores, or an `inout` cell's initial value where it stores nothing.
    bool return_cells(const mir::ManagedTerminator& terminator, Instruction& result) {
        const auto& entity = hir_.function(source_->source);
        if (hir::manual_interface(entity)) {
            for (const auto& slot : source_->slots) {
                if (!slot.live_on_return || !slot.source_parameter) continue;
                const auto& output = parameter_outputs_[*slot.source_parameter];
                if (!output) continue;
                deliver_cell(slot, *output, result.uses);
            }
        }
        if (!returns_cells(entity)) return true;
        for (std::size_t index = 0; index < entity.parameters.size(); ++index) {
            const auto name = planned_output(entity, index);
            if (!name) continue;
            std::optional<Register> source;
            if (const auto found = block_cells_.find(static_cast<std::uint32_t>(index));
                found != block_cells_.end()) {
                if (!held(found->second)) return false;
                source = reg(found->second);
            } else if (const auto initial = cell_initials_.find(static_cast<std::uint32_t>(index));
                       initial != cell_initials_.end()) {
                source = initial->second;
            }
            if (!source) continue;
            const auto physical = transport_register(std::string{*name}, terminator.location);
            if (!physical) return false;
            const auto destination = gpr(*physical, source->mode.bits);
            move(destination, *source);
            result.uses.push_back(destination);
        }
        return true;
    }

    // Returns a record or array value: its pieces in the result registers,
    // or a copy at the addresses the caller passed, which an ABI that
    // returns the address takes back.
    bool return_aggregate(const mir::ManagedTerminator& terminator, Instruction& result, machine::StackSlotId slot) {
        if (layout_->results.size() != 1) return false;
        const auto& assignment = layout_->results.front();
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
        // Whether no lane of a vector is nonzero, tested in its bits.
        if (const auto found = any_lanes_.find(condition.value);
            found != any_lanes_.end() && reduced_.contains(condition.value)) {
            return on_zero(any_lane(found->second), false);
        }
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
        if (!known) {
            // An unsigned value and its masked version differ exactly when
            // a cleared bit was set. For a one-element remainder, test that
            // bit directly, even when the rounded bound is also live.
            const auto masked = [&](mir::ValueId rounded, mir::ValueId source,
                                    Condition relation) {
                if (relation != Condition::Eq && relation != Condition::Ne &&
                    relation != Condition::Lo && relation != Condition::Hs) {
                    return false;
                }
                if (!binary_is(rounded, mir::BinaryOperation::BitAnd)) return false;
                const auto [input, mask] = ordered_operands(value(rounded));
                if (input != source) return false;
                const auto width = bits_of(input);
                if (width != 32 && width != 64) return false;
                const auto kept = constant_of(mask);
                if (!kept) return false;
                const auto removed = ~*kept & low_mask(width);
                return std::has_single_bit(removed) &&
                    on_bit(input, static_cast<unsigned>(std::countr_zero(removed)),
                           relation == Condition::Ne || relation == Condition::Lo);
            };
            return masked(left, right, holds) || masked(right, left, swapped(holds));
        }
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

    // A concrete label retains its address. Test the destinations that
    // need PHI copies and give those edges to ordinary branch allocation.
    void expose_indirect_phi_edges() {
        using Id = machine::BlockId;
        using Kind = machine::InstructionKind;
        auto& function = result_.function;
        const auto original = function.blocks.size();
        const auto has_phi = [&](Id id) {
            return std::ranges::any_of(function.blocks[id.value].instructions,
                [](const auto& instruction) { return instruction.opcode == Opcode::Phi; });
        };
        for (std::uint32_t index = 0; index < original; ++index) {
            auto& origin = function.blocks[index];
            if (origin.instructions.empty() || origin.instructions.back().kind != Kind::IndirectBranch ||
                std::ranges::none_of(origin.successors, has_phi)) continue;
            auto jump = std::move(origin.instructions.back());
            origin.instructions.pop_back();
            const auto inputs = std::move(origin.successors);
            const auto target_register = jump.uses.front();
            const Id from{index};
            auto predecessor = from;
            std::vector<Id> leftover;
            std::vector<Id> inserted;
            const auto retarget_phi = [&](Id destination, Id replacement) {
                auto& block = function.blocks[destination.value];
                std::ranges::replace(block.predecessors, from, replacement);
                for (auto& phi : block.instructions) {
                    if (phi.opcode != Opcode::Phi) continue;
                    for (auto& operand : phi.operands) {
                        if (auto* edge = std::get_if<machine::BlockOperand>(&operand);
                            edge && edge->target == from) edge->target = replacement;
                    }
                }
            };
            location_ = jump.location;
            site_ = jump.inline_site;
            for (const auto destination : inputs) {
                if (!has_phi(destination)) {
                    leftover.push_back(destination);
                    continue;
                }
                block_ = &function.blocks[predecessor.value];
                const Id next{static_cast<std::uint32_t>(function.blocks.size())};
                const auto address = new_register(64);
                auto label = target(Opcode::Adr);
                label.defs = {address};
                label.operands = {block_operand(destination.value)};
                emit(std::move(label));
                define(Opcode::Cmp, flags_register(), {target_register, address});
                auto branch = jump;
                branch.kind = Kind::ConditionalBranch;
                branch.operands = {immediate_operand(static_cast<unsigned>(Condition::Eq)),
                                   block_operand(destination.value), block_operand(next.value)};
                branch.uses = {flags_register()};
                emit(std::move(branch));
                block_->successors = {destination, next};
                retarget_phi(destination, predecessor);
                machine::Block fallback;
                fallback.id = next;
                fallback.location = jump.location;
                fallback.reachable = block_->reachable;
                fallback.origins = block_->origins;
                fallback.predecessors = {predecessor};
                function.blocks.push_back(std::move(fallback));
                inserted.push_back(next);
                predecessor = next;
            }
            auto& fallback = function.blocks[predecessor.value];
            jump.operands.resize(1);
            for (const auto destination : leftover) {
                jump.operands.push_back(block_operand(destination.value));
                retarget_phi(destination, predecessor);
            }
            fallback.successors = std::move(leftover);
            fallback.instructions.push_back(std::move(jump));
            const auto at = std::ranges::find(function.layout, from);
            function.layout.insert(at + 1, inserted.begin(), inserted.end());
        }
    }

    void lower_terminator(const mir::ManagedTerminator& terminator) {
        Instruction result;
        switch (terminator.kind) {
        case mir::TerminatorKind::Return:
            result.kind = machine::InstructionKind::Return;
            if (terminator.value && !tail_call_ && value(*terminator.value).kind == mir::ValueKind::RecordPieces) {
                const auto& operands = value(*terminator.value).operands;
                const auto& pieces = layout_->results.front().pieces;
                for (std::size_t i = 0; i < pieces.size(); ++i) {
                    if (!held(operands[i])) return;
                    const auto physical = transport_register(pieces[i].location.reg, terminator.location);
                    if (!physical) return;
                    const auto source = extend_record_piece(reg(operands[i]), pieces[i]);
                    const auto destination = gpr(*physical, source.mode.bits);
                    move(destination, source);
                    result.uses.push_back(destination);
                }
            } else if (terminator.value && !tail_call_ && manual_register(hir_.function(source_->source).result_location) &&
                !layout_->results.empty() && (layout_->results.front().indirect ||
                    layout_->results.front().pieces.front().location.kind == LocationKind::Stack)) {
                const auto& assignment = layout_->results.front();
                memory_value(*terminator.value, assignment.indirect ? Address::at(result_addresses_.front().first)
                    : incoming_endpoint(assignment.pieces.front()), false);
            } else if (terminator.value && !tail_call_ &&
                aggregates_.contains(terminator.value->value)) {
                if (!return_aggregate(terminator, result, aggregates_.at(terminator.value->value))) return;
            } else if (terminator.value && !tail_call_ && vector_parts_.contains(terminator.value->value)) {
                const auto id = *terminator.value;
                if (layout_->results.size() == 1 && vector_register_pieces(id, layout_->results.front())) {
                    for (const auto& piece : layout_->results.front().pieces) {
                        const auto part = vector_parts_.at(id.value)[piece.value_bit_offset / 128];
                        const auto physical = gpr(*physical_register(piece.location.reg), part.mode.bits);
                        move(physical, part);
                        result.uses.push_back(physical);
                    }
                } else if (!return_aggregate(terminator, result, vector_slot(id, true))) return;
            } else if (terminator.value && !tail_call_) {
                if (!held(*terminator.value)) return;
                if (layout_->results.size() != 1 || layout_->results.front().indirect) {
                    unsupported(terminator.location, "results that the ABI returns in memory");
                    return;
                }
                auto parts = chunks(*terminator.value);
                // A floating value that the ABI splits travels as its bits.
                if (layout_->results.front().pieces.size() != 1 &&
                    !is_vector(hir_, value(*terminator.value).type)) {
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
            if (!tail_call_ && !return_cells(terminator, result)) return;
            if (!tail_call_ && popped_bytes_) result.operands.push_back(immediate_operand(popped_bytes_));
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
            // A naked body's musttail jumps to the callee's entry, which reads
            // its arguments where the jump leaves them.
            if (const auto* callee = naked_jump(terminator)) {
                result.operands.emplace_back(
                    machine::SymbolOperand{callee->link_symbol, 0, true, std::nullopt, callee->id});
                if (terminator.naked_must_tail) {
                    naked_tail_inputs(*callee, terminator.location, result);
                } else {
                    for (const auto& parameter : callee->parameters)
                        if (const auto location = manual_register(parameter.physical_location))
                            if (const auto unit = physical_register(*location))
                                result.uses.push_back(gpr(*unit, type_bits(hir_, parameter.type)));
                }
                break;
            }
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

    std::unordered_map<std::uint32_t, Register> hard_slots_;
    const hir::Module& hir_;
    const Subtarget& subtarget_;
    const TargetInfo& target_;
    const CompilerOptions& options_;
    Diagnostics& diagnostics_;
    SelectedFunction result_;
    const mir::ManagedFunction* source_{};
    mir::CarrySelection carry_steps_;
    std::optional<mir::AccessAnalysis> accesses_;
    std::vector<StoreBase> store_bases_;
    std::unordered_map<std::uint32_t, StoreOffset> store_offsets_;
    mir::RecordResultCaptures record_captures_;
    const AbiEntry* abi_{};
    std::unordered_map<std::uint32_t, native::CallPreservation> call_preservations_;
    std::size_t popped_bytes_{};
    std::unordered_map<std::uint32_t, unsigned> incoming_units_;
    bool track_tail_inputs_{};
    ParameterOutputs parameter_outputs_;
    std::optional<SignatureLayout> layout_;
    std::optional<machine::StackSlotId> variadic_save_;
    std::vector<std::optional<Register>> registers_;
    // Gives the selected instructions what the variables hold, for -g.
    native::DebugBindingSelection* debug_selection_{};
    std::vector<std::uint32_t> uses_;
    std::unordered_set<std::uint32_t> phi_addresses_, pair_bases_;
    std::vector<std::uint32_t> value_blocks_;
    std::unordered_set<std::uint32_t> fused_;
    // Conditions that compare a chain of comparisons, by value, and the
    // values that such chains emit.
    std::unordered_map<std::uint32_t, Chain> chains_;
    std::unordered_map<std::uint32_t, Chain> materialized_chains_;
    std::unordered_set<std::uint32_t> chained_;
    // Operations that their user's instruction computes, and the calls
    // before each value in its block.
    std::unordered_set<std::uint32_t> folded_;
    std::unordered_map<std::uint32_t, mir::ValueId> halfword_reversals_;
    std::vector<std::uint32_t> calls_;
    // Narrow loads that define the extension that is their only use, and
    // those extensions.
    std::unordered_map<std::uint32_t, mir::ValueId> extended_loads_;
    std::unordered_set<std::uint32_t> load_extensions_;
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
    // Horizontal reductions by their last operation, tests whether any lane
    // of a vector is nonzero by their test, and the values that those emit.
    std::unordered_map<std::uint32_t, Reduction> reductions_;
    std::unordered_map<std::uint32_t, mir::ValueId> any_lanes_;
    std::unordered_set<std::uint32_t> reduced_;
    // Lane extracts that their store stores as a lane, loads that their
    // splat loads into every lane, and lane insertions of a constant vector
    // that its last insertion loads from the literal pool; and those last
    // insertions.
    std::unordered_set<std::uint32_t> carried_;
    std::unordered_set<std::uint32_t> pooled_;
    // Multi-register vectors and the piece currently passed to the packed
    // instruction selector. Single-register folds inspect whole values only.
    std::unordered_map<std::uint32_t, std::vector<Register>> vector_parts_;
    std::optional<unsigned> vector_part_;
    std::unordered_map<std::uint32_t, Register> padded_inputs_;
    // The low and high halves of each 128-bit integer.
    std::unordered_map<std::uint32_t, std::pair<Register, Register>> wide_;
    // General registers that hold the bits of a floating register, by id.
    std::unordered_map<std::uint32_t, Register> floating_bits_;
    // The frame slot of each record or array value.
    std::unordered_map<std::uint32_t, machine::StackSlotId> aggregates_;
    // The incoming addresses of the function's result in memory.
    std::optional<machine::StackSlotId> quad_transfer_;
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
    std::optional<mir::AccessAnalysis> sibling_access_;
    bool sibling_frame_safe_{};
    native::CallPreservation sibling_preserved_;
    std::optional<mir::ValueId> sibling_candidate_;
    // A tail transfer leaves no work for this block's return.
    bool tail_call_{};
    std::vector<machine::BlockId> forwarded_returns_;
    bool large_copies_{};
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

std::optional<SelectedFunction> select_function(
    const mir::ManagedFunction& function, std::span<const sample::BlockCount> counts,
    const hir::Module& hir_module, const Subtarget& subtarget, const CompilerOptions& options,
    Diagnostics& diagnostics) {
    auto narrowed = options.machine_combine && subtarget.has_feature("simd")
        ? mir::narrow_vector_expressions(function, hir_module, 64) : std::nullopt;
    auto body = Selector(hir_module, subtarget, options, diagnostics).select(narrowed ? *narrowed : function);
    if (!body) return {};
    const auto predictions = mir::predict_branches(function);
    for (auto& block : body->function.blocks) {
        if (block.id.value < counts.size()) block.count = counts[block.id.value];
        if (block.id.value < predictions.size()) block.prediction = predictions[block.id.value];
    }
    return body;
}

std::vector<SelectedFunction> select_module(const mir::ManagedModule& managed,
                                            const hir::Module& hir_module,
                                            const Subtarget& subtarget,
                                            const CompilerOptions& options,
                                            Diagnostics& diagnostics) {
    std::vector<std::optional<SelectedFunction>> selected(managed.functions.size());
    native::run_function_jobs(selected.size(), options.jobs, diagnostics,
        [&](std::size_t index, Diagnostics& local) {
            const auto& function = managed.functions[index];
            const auto counts = mir::sample_block_counts(managed, function, hir_module);
            selected[index] = select_function(function, counts, hir_module, subtarget, options, local);
        });
    std::vector<SelectedFunction> result;
    result.reserve(selected.size());
    for (auto& body : selected)
        if (body) result.push_back(std::move(*body));
    return result;
}

} // namespace cross::aarch64
