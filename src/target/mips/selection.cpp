// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/abi_value.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "model/model.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/lowering_jobs.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/operands.hpp"
#include "target/mips/registers.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

namespace {

bool has_native_float_sign(const Subtarget& subtarget, const CompilerOptions& options) {
    if (subtarget.has_feature(Feature::Abs2008)) return true;
    // Finite-only still admits denormals. Legacy forms must copy them
    // without trapping or flushing, even under masked exceptions.
    const auto& environment = options.floating_environment;
    return options.finite_math_only && subtarget.has_feature(Feature::LegacySignDenormals) &&
           !(environment.traps & floating::exception_set(floating::Exception::DenormalOperand)) &&
           !environment.flush_denormal_results;
}

// A load or store of one scalar.
bool scalar_memory_access(const machine::Instruction& value) {
    if (value.kind != machine::InstructionKind::Target) return false;
    switch (decode_opcode(value.opcode)) {
    case Opcode::LoadSigned:
    case Opcode::LoadUnsigned:
    case Opcode::Fload:
    case Opcode::Store:
    case Opcode::Fstore:
    case Opcode::PointerLoadSigned:
    case Opcode::PointerLoadUnsigned:
    case Opcode::FpointerLoad:
    case Opcode::PointerStore:
    case Opcode::FpointerStore:
    case Opcode::IndexedLoadSigned:
    case Opcode::IndexedLoadUnsigned:
    case Opcode::FindexedLoad:
    case Opcode::GlobalLoadSigned:
    case Opcode::GlobalLoadUnsigned:
    case Opcode::FglobalLoad:
    case Opcode::GlobalStore:
    case Opcode::FglobalStore: return true;
    default: return false;
    }
}

unsigned storage_alignment(const hir::Module& module, hir::TypeId id,
                           const TargetInfo& target) {
    return static_cast<unsigned>(hir::layout_alignment(module, id, target).value_or(1));
}

machine::TargetOpcodeId floating_binary_opcode(
    mir::BinaryOperation operation) {
    using mir::BinaryOperation;
    switch (operation) {
    case BinaryOperation::Add: return Opcode::Fadd;
    case BinaryOperation::Subtract: return Opcode::Fsub;
    case BinaryOperation::Multiply: return Opcode::Fmul;
    case BinaryOperation::SignedDivide: return Opcode::Fdiv;
    case BinaryOperation::Equal: return Opcode::FcmpEq;
    case BinaryOperation::NotEqual: return Opcode::FcmpNe;
    case BinaryOperation::SignedLess: return Opcode::FcmpLt;
    case BinaryOperation::SignedLessEqual: return Opcode::FcmpLe;
    case BinaryOperation::SignedGreater: return Opcode::FcmpGt;
    case BinaryOperation::SignedGreaterEqual: return Opcode::FcmpGe;
    default: return Opcode::Invalid;
    }
}

machine::TargetOpcodeId cast_opcode(mir::CastOperation operation,
                                    bool representation_float) {
    using mir::CastOperation;
    switch (operation) {
    case CastOperation::SignExtend: return Opcode::Sext;
    case CastOperation::ZeroExtend: return Opcode::Zext;
    case CastOperation::Truncate: return Opcode::Trunc;
    case CastOperation::Reinterpret:
        return representation_float ? Opcode::Freinterpret
                                    : Opcode::Reinterpret;
    case CastOperation::FloatExtend: return Opcode::Fextend;
    case CastOperation::FloatTruncate: return Opcode::Ftruncate;
    case CastOperation::SignedIntegerToFloat: return Opcode::Sitofp;
    case CastOperation::UnsignedIntegerToFloat: return Opcode::Uitofp;
    case CastOperation::FloatToSignedInteger: return Opcode::Fptosi;
    case CastOperation::FloatToUnsignedInteger: return Opcode::Fptoui;
    }
    return Opcode::Invalid;
}

machine::TargetOpcodeId atomic_opcode(mir::AtomicOperation operation) {
    using mir::AtomicOperation;
    switch (operation) {
    case AtomicOperation::Load: return Opcode::AtomicLoad;
    case AtomicOperation::Store: return Opcode::AtomicStore;
    case AtomicOperation::Exchange: return Opcode::AtomicExchange;
    case AtomicOperation::CompareExchange: return Opcode::AtomicCompareExchange;
    case AtomicOperation::FetchAdd: return Opcode::AtomicFetchAdd;
    case AtomicOperation::FetchSub: return Opcode::AtomicFetchSub;
    case AtomicOperation::FetchAnd: return Opcode::AtomicFetchAnd;
    case AtomicOperation::FetchXor: return Opcode::AtomicFetchXor;
    case AtomicOperation::FetchOr: return Opcode::AtomicFetchOr;
    case AtomicOperation::FetchUpdate: return Opcode::AtomicFetchUpdate;
    case AtomicOperation::ThreadFence: return Opcode::AtomicThreadFence;
    case AtomicOperation::SignalFence: return Opcode::AtomicSignalFence;
    }
    return Opcode::Invalid;
}

// Keep omitted encoding operands in Machine IR. A default inherited from
// another field refers to that operand, so folding an address or assigning
// a tied register also updates the inherited field.
void select_registry_fields(machine::Instruction& value, const ModelInstruction& entry,
                            const InstructionEntry& form) {
    std::size_t supplied = 0;
    for (unsigned slot = 0; slot < entry.operands.size(); ++slot) {
        const auto& operand = entry.operands[slot];
        if (std::ranges::find(form.repeated_registers, slot,
                              &std::pair<unsigned, unsigned>::first) != form.repeated_registers.end())
            continue;
        if (!operand.name.empty() && supplied < form.operands.size()) {
            ++supplied;
        } else if (operand.default_operand) {
            value.operands.emplace_back(machine::ImmediateOperand{*operand.default_operand, 0, machine::i32});
        } else {
            const auto number = operand.name.empty() ? static_cast<std::int64_t>(operand.literal_number)
                                                     : operand.default_value.value_or(0);
            value.operands.emplace_back(machine::ImmediateOperand{static_cast<std::uint64_t>(number), 0, machine::i64, true});
        }
    }
}

} // namespace

bool MachineLowerer::has_result(const mir::ManagedValue& value) const {
    if (is_void(hir_, value.type) || value.parameter_unused || value.register_record_result() ||
        value.kind == mir::ValueKind::RecordPieces) return false;
    // A call that delivers its record into a slot has no value.
    if ((value.kind == mir::ValueKind::Call || value.kind == mir::ValueKind::Parameter) &&
        value.slot) return false;
    return value.kind != mir::ValueKind::LifetimeStart &&
           value.kind != mir::ValueKind::LifetimeEnd &&
           value.kind != mir::ValueKind::Store &&
           value.kind != mir::ValueKind::PointerStore &&
           value.kind != mir::ValueKind::GlobalStore;
}

machine::Register MachineLowerer::reg(mir::ValueId value) const {
    if (value.value >= value_registers_.size() ||
        !value_registers_[value.value]) {
        diagnostics_.error(
            source_ && value.value < source_->values.size()
                ? source_->values[value.value].location
                : current_.location,
            "MIPS selection encountered a value without a machine result");
        return machine::Register::physical_register({2}, machine::i32);
    }
    const auto id = *value_registers_[value.value];
    return machine::Register::virtual_register(
        id, current_.virtual_registers[id.value]);
}

machine::Instruction MachineLowerer::target_instruction(
    machine::TargetOpcodeId opcode, SourceLocation location) const {
    machine::Instruction result;
    result.kind = machine::InstructionKind::Target;
    result.opcode = opcode;
    result.location = location;
    return result;
}

void MachineLowerer::unsupported(const mir::ManagedValue& value,
                 std::string_view feature) {
    diagnostics_.error(value.location,
                       "MIPS native lowering does not yet support " +
                           std::string(feature));
}

bool MachineLowerer::in_fpr(hir::TypeId type) const {
    if (is_vector(hir_, type)) {
        const auto& shape = hir_.type(type);
        return !shape.scalable && subtarget_.target().select_vector(subtarget_,
            type_bits(hir_, *shape.element), shape.lanes, is_floating(hir_, *shape.element));
    }
    return is_floating(hir_, type) && colorable_floating(subtarget_, type_bits(hir_, type));
}

bool MachineLowerer::memory_value(hir::TypeId type) const {
    return is_aggregate(hir_, type) && !in_fpr(type);
}

// A machine instruction keeps a vector in a general register. The registers
// of the EE also carry it over the edges of the control flow.
bool MachineLowerer::register_vector(const mir::ManagedValue& value) const {
    return value.kind == mir::ValueKind::MachineInstruction ||
           (value.kind == mir::ValueKind::Phi && subtarget_.has_feature(Feature::Mmi) &&
            is_vector(hir_, value.type) && type_bits(hir_, value.type) == 128);
}

void MachineLowerer::create_registers(const mir::ManagedFunction& source) {
    value_registers_.assign(source.values.size(), std::nullopt);
    wide_registers_.clear();
    zero_registers_.clear();
    for (const auto& value : source.values) {
        if (!has_result(value)) continue;
        // MIR keeps wide integers only at boundaries; each has native
        // register-sized pieces.
        if (wide_integer(value.type)) {
            std::vector<machine::Register> words;
            const machine::IntegerMode mode{static_cast<std::uint16_t>(subtarget_.selected_integer_bits())};
            for (unsigned bit = 0; bit < type_bits(hir_, value.type); bit += mode.bits) {
                const machine::VirtualRegisterId id{static_cast<std::uint32_t>(
                    current_.virtual_registers.size())};
                current_.virtual_registers.push_back(mode);
                current_.virtual_register_assignments.push_back(std::nullopt);
                current_.rematerialized_immediates.push_back(std::nullopt);
                current_.virtual_register_classes.push_back(
                    machine::VirtualRegisterClass::Integer);
                words.push_back(machine::Register::virtual_register(id, mode));
            }
            wide_registers_.emplace(value.id.value, std::move(words));
            continue;
        }
        if (is_aggregate(hir_, value.type) &&
            type_bits(hir_, value.type) >
                std::numeric_limits<std::uint16_t>::max()) {
            unsupported(value,
                        "aggregate SSA values larger than 8191 bytes");
        }
        const auto mode = mode_for(hir_, value.type);
        if (!mode.valid()) {
            diagnostics_.error(value.location,
                               "managed value has no fixed MIPS machine mode");
            continue;
        }
        if ((!is_aggregate(hir_, value.type) && mode.bits > 64) ||
            (is_vector(hir_, value.type) && !is_aggregate(hir_, value.type))) {
            unsupported(value, mode.bits > 64
                                   ? "scalar values wider than 64 bits"
                                   : "vector SSA values");
        }
        const machine::VirtualRegisterId id{
            static_cast<std::uint32_t>(current_.virtual_registers.size())};
        current_.virtual_registers.push_back(mode);
        current_.virtual_register_assignments.push_back(std::nullopt);
        current_.rematerialized_immediates.push_back(std::nullopt);
        current_.virtual_register_classes.push_back(
            memory_value(value.type) && !register_vector(value)
                ? machine::VirtualRegisterClass::Memory
            : in_fpr(value.type)
                ? machine::VirtualRegisterClass::Floating
                : machine::VirtualRegisterClass::Integer);
        value_registers_[value.id.value] = id;
    }
}

// Finds the sign operations whose operand is neither a NaN nor a
// denormal, for which the arithmetic NEG.fmt and ABS.fmt of a legacy FPU
// are exact. In an environment that traps invalid operations and
// denormal operands and flushes denormal results, where the function
// assumes that nothing traps, these are the results of arithmetic on a
// CPU that traps for a NaN operand, and what a relational comparison
// has read before.
void MachineLowerer::find_exact_signs(const mir::ManagedFunction& source) {
    exact_signs_.clear();
    const auto& environment = options_.floating_environment;
    const auto traps = [&](floating::Exception exception) {
        return (environment.traps & floating::exception_set(exception)) != 0;
    };
    if (has_native_float_sign(subtarget_, options_) || !environment.flush_denormal_results ||
        !traps(floating::Exception::Invalid) || !traps(floating::Exception::DenormalOperand) ||
        hir_.function(source.source).exception_behavior.value_or(environment.behavior) !=
            floating::ExceptionBehavior::Ignore) return;
    std::vector<std::pair<mir::BlockId, mir::ValueId>> signs;
    for (const auto& block : source.blocks) {
        for (const auto id : block.values) {
            const auto& value = source.values[id.value];
            if ((value.kind == mir::ValueKind::Unary && value.unary == mir::UnaryOperation::Negate) ||
                (value.kind == mir::ValueKind::Intrinsic && value.intrinsic == mir::IntrinsicOperation::Fabs)) {
                if (is_floating(hir_, value.type)) signs.emplace_back(block.id, id);
            }
        }
    }
    if (signs.empty()) return;
    const auto arithmetic = [&](const mir::ManagedValue& value) {
        return value.kind == mir::ValueKind::Binary ||
               (value.kind == mir::ValueKind::Intrinsic && value.intrinsic == mir::IntrinsicOperation::Sqrt) ||
               (value.kind == mir::ValueKind::Cast && value.cast >= mir::CastOperation::FloatExtend &&
                value.cast <= mir::CastOperation::UnsignedIntegerToFloat);
    };
    // A conversion between qualified types of one format.
    const auto copied = [&](const mir::ManagedValue& value) {
        return value.kind == mir::ValueKind::Cast && value.cast == mir::CastOperation::Reinterpret &&
               is_floating(hir_, value.type) &&
               is_floating(hir_, source.values[value.operands.front().value].type);
    };
    const mir::UseLists uses(source);
    const mir::DominatorTree dominators(source);
    for (const auto& [block, id] : signs) {
        auto operand = source.values[id.value].operands.front();
        while (copied(source.values[operand.value])) operand = source.values[operand.value].operands.front();
        bool exact = subtarget_.has_feature(Feature::NanOperandTraps) &&
                     arithmetic(source.values[operand.value]);
        for (std::vector<mir::ValueId> pending{operand}; !exact && !pending.empty();) {
            const auto read = pending.back();
            pending.pop_back();
            for (const auto& use : uses.uses(read)) {
                if (!use.user || use.kind != mir::UseKind::Operand) continue;
                const auto& reader = source.values[use.user->value];
                if (copied(reader)) pending.push_back(reader.id);
                if (reader.kind != mir::ValueKind::Binary ||
                    reader.binary < mir::BinaryOperation::SignedLess) continue;
                const auto& values = source.blocks[block.value].values;
                exact = exact || (use.block == block
                    ? std::ranges::find(values, reader.id) < std::ranges::find(values, id)
                    : dominators.dominates(use.block, block));
            }
        }
        if (exact) exact_signs_.insert(id.value);
    }
}

bool MachineLowerer::native_float_sign(const mir::ManagedValue& value) const {
    return has_native_float_sign(subtarget_, options_) || exact_signs_.contains(value.id.value);
}

// A double's sign word reaches a GPR through the carrier cell where there
// is neither a 64-bit GPR nor MFHC1 and FPXX code cannot name the odd
// half of a register pair: MIPS II and MIPS32 Release 1.
bool MachineLowerer::sign_word_in_memory(const mir::ManagedValue& value) const {
    const bool sign_operation =
        (value.kind == mir::ValueKind::Intrinsic &&
         (value.intrinsic == mir::IntrinsicOperation::Copysign ||
          (value.intrinsic == mir::IntrinsicOperation::Fabs && !native_float_sign(value)))) ||
        (value.kind == mir::ValueKind::Unary &&
         value.unary == mir::UnaryOperation::Negate &&
         is_floating(hir_, value.type) && !native_float_sign(value));
    return sign_operation &&
           type_bits(hir_, value.type) == 64 &&
           subtarget_.has_feature(Feature::Mips2) &&
           !subtarget_.has_feature(Feature::Mips3) &&
           !subtarget_.has_feature(Feature::Mips32r2);
}

// The alignment proven for the record that an aggregate load or store
// accesses in memory or, for a qualifier conversion, in another home.
unsigned MachineLowerer::aggregate_alignment(const mir::ManagedValue& value) const {
    const auto& layout = subtarget_.target();
    const auto type = value.kind == mir::ValueKind::Store ||
                              value.kind == mir::ValueKind::PointerStore ||
                              value.kind == mir::ValueKind::GlobalStore
        ? source_->values[value.operands.back().value].type : value.type;
    const auto natural = [&](hir::TypeId id) {
        return std::max(1U, static_cast<unsigned>(
            hir::natural_alignment(hir_, id, layout).value_or(1)));
    };
    if (value.slot) {
        const auto& slot = source_->slots[value.slot->value];
        return std::max({storage_alignment(hir_, slot.type, layout), natural(slot.type),
                         slot.minimum_alignment});
    }
    if (value.object) {
        const auto& object = hir_.object(*value.object);
        const auto alignment = value.is_volatile_access
            ? storage_alignment(hir_, object.type, layout) : natural(object.type);
        return std::max(alignment, object.minimum_alignment);
    }
    if (value.kind == mir::ValueKind::Cast)
        return storage_size(hir_, type, layout) >= 8 ? 8U : 4U;
    if (value.memory_alignment != 0) return value.memory_alignment;
    return value.is_volatile_access ? storage_alignment(hir_, type, layout) : natural(type);
}

// A scalar pointer access below its natural alignment, which goes
// through bytes unless ordinary accesses take misaligned addresses.
bool MachineLowerer::unaligned_pointer_access(const mir::ManagedValue& value) const {
    if ((value.kind != mir::ValueKind::PointerLoad &&
         value.kind != mir::ValueKind::PointerStore) ||
        value.memory_alignment == 0 ||
        subtarget_.has_feature(Feature::UnalignedAccess))
        return false;
    const auto type =
        value.kind == mir::ValueKind::PointerLoad
            ? value.type
            : source_->values[value.operands.back().value].type;
    return !is_aggregate(hir_, type) &&
           value.memory_alignment <
               hir::natural_size(hir_, type, subtarget_.target()).value_or(0);
}

// The width of a merge pair that can move a floating memory image
// between the integer and floating registers.
unsigned MachineLowerer::floating_merge_width(unsigned bits, bool load) const {
    using I = Instruction;
    if (release6(subtarget_)) return 0;
    if (bits == 64 && subtarget_.has_feature(Feature::Mips3)) {
        if (subtarget_.has_instruction(load ? I::Dmtc1 : I::Dmfc1) &&
            subtarget_.has_instruction(load ? I::Ldl : I::Sdl) &&
            subtarget_.has_instruction(load ? I::Ldr : I::Sdr)) return 8;
        return 0;
    }
    if ((bits != 32 && (bits != 64 || fpr_words_through_memory(subtarget_))) ||
        (bits == 64 && subtarget_.has_feature(Feature::Mips32r2) &&
         !subtarget_.has_instruction(load ? I::Mthc1 : I::Mfhc1)) ||
        !subtarget_.has_instruction(load ? I::Mtc1 : I::Mfc1) ||
        !subtarget_.has_instruction(load ? I::Lwl : I::Swl) ||
        !subtarget_.has_instruction(load ? I::Lwr : I::Swr)) return 0;
    return 4;
}

// Vectors and scalars without a usable merge pair use the frame carrier.
bool MachineLowerer::unaligned_carrier_access(const mir::ManagedValue& value) const {
    if (!unaligned_pointer_access(value)) return false;
    const bool load = value.kind == mir::ValueKind::PointerLoad;
    const auto type = load ? value.type : source_->values[value.operands.back().value].type;
    if (in_fpr(type))
        return floating_merge_width(type_bits(hir_, type), load) == 0;
    return hir_.type(type).kind == hir::Type::Kind::Vector ||
           type_bits(hir_, type) > 64 || release6(subtarget_);
}

// An address of the result object that only returns read needs no
// instruction: such a return leaves the record where it is.
bool MachineLowerer::returned_in_place(const mir::ManagedValue& value) const {
    if (value.kind != mir::ValueKind::SlotAddress || !result_pointer_home_ ||
        !source_->slots[value.slot->value].result)
        return false;
    for (const auto& other : source_->values) {
        if (std::find(other.operands.begin(), other.operands.end(), value.id) !=
            other.operands.end())
            return false;
    }
    return std::all_of(source_->blocks.begin(), source_->blocks.end(),
                       [&](const mir::ManagedBlock& block) {
                           return block.terminator.value != value.id ||
                                  (block.terminator.kind == mir::TerminatorKind::Return &&
                                   block.terminator.in_memory);
                       });
}

// The machine slot of a record that a call delivers into or a return
// returns: the home of the hidden pointer for the result object that
// the caller's memory holds.
machine::StackSlotId MachineLowerer::record_slot(mir::SlotId slot) const {
    return result_pointer_home_ && source_->slots[slot.value].result
        ? *result_pointer_home_ : machine::StackSlotId{slot.value};
}

// Whether the function's ABI returns its record through one hidden
// pointer to all of it, which then addresses the result object.
bool MachineLowerer::whole_indirect_result() const {
    const auto& entity = hir_.function(current_.source);
    if (!is_aggregate(hir_, entity.result_type)) return false;
    const auto layout = own_interface_layout(current_);
    if (!layout || layout->results.size() != 1) return false;
    const auto& result = layout->results.front();
    return result.indirect && result.pieces.size() == 1 &&
           result.pieces.front().value_bit_offset == 0 &&
           result.pieces.front().indirect_value_bits == type_bits(hir_, entity.result_type);
}

void MachineLowerer::create_stack_slots(const mir::ManagedFunction& source) {
    const auto& layout = subtarget_.target();
    result_pointer_home_.reset();
    const bool result_object = std::any_of(
        source.slots.begin(), source.slots.end(),
        [](const mir::ManagedSlot& slot) { return slot.result; });
    const bool whole_result = result_object && whole_indirect_result();
    for (const auto& slot : source.slots) {
        machine::StackSlot target;
        target.id = {
            static_cast<std::uint32_t>(current_.stack_slots.size())};
        target.kind = machine::StackSlotKind::Local;
        target.size = storage_size(hir_, slot.type, layout);
        // A frame slot keeps the natural alignment that a typedef request
        // may lower for the type's other objects.
        target.alignment = std::max({storage_alignment(hir_, slot.type, layout),
            static_cast<unsigned>(hir::natural_alignment(hir_, slot.type, layout).value_or(1)),
            slot.minimum_alignment});
        // An object aligned beyond the stack sits at the slot's address
        // rounded up, within the room the rounding needs.
        if (slot.rounded_alignment) {
            target.alignment = current_.frame.stack_alignment;
            target.size += slot.rounded_alignment - target.alignment;
        }
        target.location = slot.location;
        target.name = slot.name;
        if (slot.result && whole_result) {
            // The result object is the caller's memory, at the address
            // that the hidden pointer's home holds.
            target.size = 1;
            target.alignment = 1;
            target.elided = !slot.declared;
        }
        if (target.size == 0) {
            diagnostics_.error(
                slot.location,
                "managed stack object has no fixed MIPS storage size");
            target.size = 1;
        }
        if (slot.physical_location && *slot.physical_location != "auto") {
            const auto name = *slot.physical_location;
            const auto physical = physical_register_id(name);
            const auto* view = find_register(layout, name);
            const bool read_only = !naked_ && view && view->managed_read_only();
            const auto bits = type_bits(hir_, slot.type);
            if (!physical) {
                diagnostics_.error(slot.location, "MIPS hard register '" + name +
                    "' is not a general or floating register");
            } else if (read_only ? bits > subtarget_.selected_integer_bits() :
                       !naked_ && !scalar_endpoint(subtarget_,
                           abi_value_for(hir_, slot.type, layout, *abi_model(current_.abi)), name)) {
                diagnostics_.error(slot.location, "MIPS hard register '" + name +
                    "' cannot hold this scalar on the selected CPU");
            } else {
                hard_slots_.emplace(slot.id.value, *physical);
                if (!naked_) {
                    hard_units_ |= endpoint_units(subtarget_, name, bits);
                    if (!read_only) {
                        auto& width = hard_widths_[physical->value];
                        width = std::max(width, bits);
                    }
                    target.elided = true;
                    target.hard_register = machine::TargetRegisterViewId{static_cast<std::uint16_t>(physical->value)};
                }
            }
        }
        current_.stack_slots.push_back(std::move(target));
    }
    if (whole_result) {
        // A source variable built in its caller's storage has a stable
        // DWARF location through this pointer in every build mode.
        machine::StackSlot home;
        home.id = {static_cast<std::uint32_t>(current_.stack_slots.size())};
        home.kind = machine::StackSlotKind::IncomingArgument;
        home.size = (hir_.address_bits + 7U) / 8U;
        home.alignment = home.size;
        home.location = source.location;
        home.name = "$aggregate.sret.0";
        home.elided = std::none_of(source.slots.begin(), source.slots.end(),
                                  [](const auto& slot) { return slot.result && slot.declared; });
        if (home.elided) home.kind = machine::StackSlotKind::Local;
        result_pointer_home_ = home.id;
        for (const auto& slot : source.slots) {
            if (slot.result && !home.elided) current_.stack_slots[slot.id.value].address_home = home.id;
        }
        current_.stack_slots.push_back(std::move(home));
    }

    const auto& entity = hir_.function(source.source);
    const auto* abi = abi_model(entity.abi);
    if (abi && variadic_save_area_size(*abi) != 0 &&
        binds_variadic_kind(entity, *abi,
                            AbiVariadicStateKind::RegisterSaveAddress)) {
        machine::StackSlot save;
        save.id = {static_cast<std::uint32_t>(current_.stack_slots.size())};
        save.kind = machine::StackSlotKind::Local;
        save.size = static_cast<std::uint32_t>(variadic_save_area_size(*abi));
        // Each register is stored with its natural alignment.
        save.alignment = abi->variadic_save_alignment;
        for (const auto& name : abi->variadic_save_banks) {
            if (const auto* bank = abi_bank(*abi, name)) {
                save.alignment =
                    std::max(save.alignment, bank->register_bits / 8U);
            }
        }
        save.location = source.location;
        save.name = "$variadic.save";
        variadic_save_slot_ = save.id;
        current_.stack_slots.push_back(std::move(save));
    }

    // A callee that gets the address of a record trusts its type's alignment.
    std::vector<unsigned> alignments(current_.virtual_registers.size());
    for (const auto& value : source.values)
        if (const auto id = value_registers_[value.id.value]; id && memory_value(value.type))
            alignments[id->value] = static_cast<unsigned>(
                hir::natural_alignment(hir_, value.type, layout).value_or(1));
    for (std::size_t index = 0;
         index < current_.virtual_registers.size(); ++index) {
        const auto mode = current_.virtual_registers[index];
        const bool floating =
            current_.virtual_register_classes[index] ==
            machine::VirtualRegisterClass::Floating;
        machine::StackSlot spill;
        spill.id = {
            static_cast<std::uint32_t>(current_.stack_slots.size())};
        spill.kind = machine::StackSlotKind::Spill;
        const bool aggregate = current_.virtual_register_classes[index] ==
                               machine::VirtualRegisterClass::Memory;
        const bool quad = !aggregate && mode.bits == 128;
        spill.size = quad ? 16U : aggregate        ? (mode.bits + 7U) / 8U
                     : floating       ? std::max(4U, (mode.bits + 7U) / 8U)
                     : mode.bits > 32 ? 8U
                                      : 4U;
        spill.alignment = quad ? 16U : spill.size >= 8 ? 8U : 4U;
        if (aggregate) spill.alignment = std::max(spill.alignment, alignments[index]);
        spill.location = source.location;
        spill.name = "$v" + std::to_string(index);
        spill.spill_for = machine::VirtualRegisterId{
            static_cast<std::uint32_t>(index)};
        current_.stack_slots.push_back(std::move(spill));
    }
    // Parallel aggregate PHI copies first snapshot their sources. Each
    // destination owns a separate cell, so cycles never overwrite a source.
    for (const auto& value : source.values) {
        if (value.kind != mir::ValueKind::Phi ||
            !memory_value(value.type) || register_vector(value))
            continue;
        machine::StackSlot temporary;
        temporary.id = {
            static_cast<std::uint32_t>(current_.stack_slots.size())};
        temporary.kind = machine::StackSlotKind::Local;
        temporary.size = static_cast<unsigned>(
            hir::natural_size(hir_, value.type, layout).value_or(0));
        temporary.alignment = static_cast<unsigned>(
            hir::natural_alignment(hir_, value.type, layout).value_or(1));
        temporary.location = value.location;
        temporary.name =
            "$aggregate.phi." + std::to_string(reg(value.id).id);
        current_.stack_slots.push_back(std::move(temporary));
    }
    if (std::find(current_.virtual_register_classes.begin(),
                  current_.virtual_register_classes.end(),
                  machine::VirtualRegisterClass::Memory) !=
            current_.virtual_register_classes.end() ||
        std::any_of(source.values.begin(), source.values.end(),
                    [this](const mir::ManagedValue& value) {
                        return unaligned_carrier_access(value) ||
                               sign_word_in_memory(value);
                    })) {
        machine::StackSlot carrier;
        carrier.id = {
            static_cast<std::uint32_t>(current_.stack_slots.size())};
        carrier.kind = machine::StackSlotKind::Local;
        carrier.size = 8;
        carrier.alignment = 8;
        carrier.location = source.location;
        carrier.name = "$aggregate.carrier";
        current_.stack_slots.push_back(std::move(carrier));
    }
}

// A thread-local object's address takes the thread pointer, which
// `rdhwr` reads into $v1.
void MachineLowerer::thread_pointer_clobber(machine::Instruction& result,
                            std::optional<hir::ObjectId> object) const {
    if (object && hir_.object(*object).is_thread_local) {
        result.clobbers.push_back(
            machine::Register::physical_register({3}, machine::i64));
    }
}

Opcode MachineLowerer::load_opcode(hir::TypeId type, Opcode signed_opcode,
                   Opcode unsigned_opcode, Opcode floating_opcode) const {
    return in_fpr(type)
               ? floating_opcode
               : is_signed_integer(hir_, type) ? signed_opcode
                                               : unsigned_opcode;
}

bool MachineLowerer::wide_integer(hir::TypeId id) const {
    const auto& type = hir_.type(id);
    return type.kind == hir::Type::Kind::Builtin &&
           !in_fpr(id) &&
           type_bits(hir_, id) > subtarget_.selected_integer_bits();
}

MachineLowerer::WidePair MachineLowerer::wide_halves(mir::ValueId id, SourceLocation location) {
    if (const auto found = wide_registers_.find(id.value);
        found != wide_registers_.end()) {
        return {found->second[0], found->second[1]};
    }
    diagnostics_.error(location,
                       "MIPS selection met a wide value without halves");
    const auto stand_in = create_integer_temporary(current_, machine::i64,
                                                   location, "wide");
    return {stand_in, stand_in};
}

// A copy that copy propagation removes.
machine::Instruction MachineLowerer::copy_instruction(machine::Register to,
                                      machine::Register from,
                                      SourceLocation location) const {
    return register_instruction(Opcode::Reinterpret, to, {from}, location);
}

machine::Instruction MachineLowerer::constant_instruction(machine::Register to,
                                          std::uint64_t bits,
                                          SourceLocation location) {
    if (bits == 0) zero_registers_.insert(to.id);
    auto result = target_instruction(Opcode::Constant, location);
    result.operands.push_back(immediate_operand(bits, 0, to.mode));
    result.defs.push_back(to);
    return result;
}

machine::Instruction MachineLowerer::register_instruction(
    machine::TargetOpcodeId opcode, machine::Register to,
    std::initializer_list<machine::Register> from,
    SourceLocation location) const {
    auto result = target_instruction(opcode, location);
    for (const auto source : from) {
        result.operands.push_back(register_operand(source));
        result.uses.push_back(source);
    }
    result.defs.push_back(to);
    return result;
}

// Fixed vectors occupy memory homes at boundaries. Arithmetic on a
// scalar GPR cannot implement independent operations on their lanes.
bool MachineLowerer::unsupported_vector_operation(const mir::ManagedValue& value) const {
    using mir::ValueKind;
    switch (value.kind) {
    case ValueKind::Splat:
    case ValueKind::InsertElement:
    case ValueKind::ExtractElement:
    case ValueKind::Undefined:
        if (subtarget_.has_feature(Feature::Rsp)) return false;
        break;
    case ValueKind::MachineInstruction:
        return false;
    case ValueKind::Parameter:
    case ValueKind::Call:
    case ValueKind::Phi:
    case ValueKind::Load:
    case ValueKind::PointerLoad:
    case ValueKind::GlobalLoad:
    case ValueKind::IndexedLoad:
    case ValueKind::Store:
    case ValueKind::PointerStore:
    case ValueKind::GlobalStore:
        return false;
    case ValueKind::Cast:
        if (value.cast == mir::CastOperation::Reinterpret && !value.operands.empty() &&
            is_aggregate(hir_, value.type) && is_aggregate(hir_, source_->values[value.operands.front().value].type))
            return false;
        break;
    default: break;
    }
    return is_vector(hir_, value.type) || std::any_of(value.operands.begin(), value.operands.end(),
        [&](mir::ValueId id) { return is_vector(hir_, source_->values[id.value].type); });
}

machine::Instruction MachineLowerer::lower_value(const mir::ManagedValue& value) {
    using mir::ValueKind;
    if (subtarget_.has_feature(Feature::Rsp) && is_vector(hir_, value.type) &&
        (value.kind == ValueKind::Splat ||
         (value.kind == ValueKind::Cast && value.cast == mir::CastOperation::Reinterpret))) {
        const auto& source = source_->values[value.operands.front().value];
        if (source.kind == ValueKind::ConstantInteger && (source.integer || source.integer_high)) {
            auto low = source.integer, high = source.integer_high;
            if (value.kind == ValueKind::Splat) low = high = (low & 65535) * 0x0001000100010001ULL;
            const bool big = subtarget_.target().data_layout.byte_order == ByteOrder::Big;
            auto result = target_instruction(Opcode::RspSplat, value.location);
            result.defs = {reg(value.id)};
            result.operands.push_back(immediate_operand(big ? high : low, big ? low : high, machine::i128));
            if (!low_constants(subtarget_, options_))
                result.clobbers = {machine::Register::physical_register({1}, machine::i32)};
            // All ones need no memory while the accumulator is dead.
            if (~low || ~high) result.may_load = true;
            else result.uses = {machine::Register::physical_register({0}, machine::i32)};
            return result;
        }
    }
    if (unsupported_vector_operation(value)) {
        unsupported(value, "vector operations");
        return target_instruction(Opcode::Invalid, value.location);
    }
    if (value.kind != ValueKind::Call &&
        (wide_integer(value.type) ||
         std::any_of(value.operands.begin(), value.operands.end(),
                     [&](mir::ValueId operand) {
                         return wide_integer(
                             source_->values[operand.value].type);
                     }) ||
         std::any_of(value.incoming.begin(), value.incoming.end(),
                     [&](const mir::PhiIncoming& incoming) {
                         return wide_integer(
                             source_->values[incoming.value.value].type);
                     }))) {
        return lower_wide(value);
    }
    const bool aggregate_load = memory_value(value.type) &&
                                (value.kind == ValueKind::Load ||
                                 value.kind == ValueKind::PointerLoad ||
                                 value.kind == ValueKind::GlobalLoad ||
                                 value.kind == ValueKind::IndexedLoad ||
                                 (value.kind == ValueKind::Cast &&
                                  value.cast == mir::CastOperation::Reinterpret));
    const bool store = value.kind == ValueKind::Store ||
                       value.kind == ValueKind::PointerStore ||
                       value.kind == ValueKind::GlobalStore;
    const bool aggregate_store =
        store && !value.operands.empty() &&
        memory_value(source_->values[value.operands.back().value].type);
    if (aggregate_load || aggregate_store) {
        auto result =
            target_instruction(aggregate_store ? Opcode::AggregateStore
                               : value.kind == ValueKind::IndexedLoad
                                   ? Opcode::AggregateIndexedLoad
                                   : Opcode::AggregateLoad,
                               value.location);
        if (value.slot) {
            result.operands.push_back(
                stack_operand({value.slot->value}, machine::i8));
        } else if (value.object) {
            result.operands.push_back(object_symbol(*value.object));
            thread_pointer_clobber(result, value.object);
        }
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
        }
        // The copy units respect the alignment of the memory side.
        result.operands.push_back(immediate_operand(aggregate_alignment(value), 0, machine::i32));
        if (value.kind == ValueKind::IndexedLoad) {
            result.operands.push_back(immediate_operand(
                storage_size(hir_, value.type, subtarget_.target()),
                0, machine::i32));
        }
        if (aggregate_load) result.defs.push_back(reg(value.id));
        // Both directions read and write storage, including the SSA home.
        result.may_load = true;
        result.may_store = true;
        result.has_side_effects =
            aggregate_store || value.is_volatile_access;
        for (const auto id : {1U, staging_gpr(current_, 0).value}) {
            result.clobbers.push_back(
                machine::Register::physical_register({id}, machine::i64));
        }
        if (value.kind == ValueKind::IndexedLoad) {
            for (const auto id : {staging_gpr(current_, 1).value, staging_gpr(current_, 2).value,
                                  staging_gpr(current_, 3).value}) {
                result.clobbers.push_back(
                    machine::Register::physical_register({id},
                                                         machine::i64));
            }
        }
        return result;
    }
    if (unaligned_pointer_access(value)) {
        const bool load = value.kind == ValueKind::PointerLoad;
        const auto type =
            load ? value.type
                 : source_->values[value.operands.back().value].type;
        auto result = target_instruction(
            !load                           ? Opcode::UnalignedStore
            : is_signed_integer(hir_, type) ? Opcode::UnalignedLoadSigned
                                            : Opcode::UnalignedLoadUnsigned,
            value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
        }
        if (load) result.defs.push_back(reg(value.id));
        result.may_load = true;
        result.may_store = true;
        result.has_side_effects = !load || value.is_volatile_access;
        for (const auto id :
             {1U, staging_gpr(current_, 0).value, staging_gpr(current_, 1).value,
              staging_gpr(current_, 2).value, fpr_physical_base, fpr_physical_base + 1U}) {
            result.clobbers.push_back(
                machine::Register::physical_register({id}, machine::i64));
        }
        return result;
    }
    if (value.kind == ValueKind::Parameter) {
        auto result = target_instruction(
            in_fpr(value.type) ? Opcode::Fparameter
                                          : Opcode::Parameter,
            value.location);
        result.operands.push_back(immediate_operand(
            value.parameter_index, 0, machine::i32));
        result.parameter_byte_offset = value.parameter_byte_offset;
        result.parameter_address = value.parameter_address;
        result.parameter_memory = value.parameter_memory;
        result.may_load = value.parameter_memory;
        if (value.slot) {
            result.parameter_slot = machine::StackSlotId{value.slot->value};
            result.operands.push_back(stack_operand(*result.parameter_slot, machine::i8));
            result.has_side_effects = true;
            result.may_store = true;
        } else result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::Undefined)
        return machine::implicit_def(reg(value.id), value.location);
    if (value.kind == ValueKind::ConstantInteger ||
        value.kind == ValueKind::ConstantFloating) {
        auto result = target_instruction(
            value.kind == ValueKind::ConstantFloating && in_fpr(value.type)
                ? Opcode::Fconstant
                : Opcode::Constant,
            value.location);
        result.operands.push_back(immediate_operand(
            value.integer, value.integer_high, reg(value.id).mode,
            is_signed_integer(hir_, value.type)));
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::LabelAddress) {
        const auto* entity = value.label
            ? &hir_.labels.at(value.label->value)
            : nullptr;
        const bool symbolic = entity &&
            (entity->is_global || entity->owner != source_->source);
        auto result = target_instruction(
            symbolic ? Opcode::GlobalAddress : Opcode::LabelAddress,
            value.location);
        if (symbolic) {
            const auto symbol = entity->is_global ? entity->link_symbol
                : hir::local_label_symbol(hir_, *entity);
            result.operands.push_back(machine::SymbolOperand{
                symbol, 0, true, std::nullopt, entity->owner, entity->id});
            result.defs.push_back(reg(value.id));
            return result;
        }
        const auto found = std::find_if(
            source_->labels.begin(), source_->labels.end(),
            [&](const mir::ManagedLabel& label) {
                return value.label && label.label == *value.label;
            });
        if (found == source_->labels.end()) {
            diagnostics_.error(value.location,
                               "MIPS label address has no target block");
        } else {
            result.operands.push_back(
                block_operand({found->block.value}));
        }
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::SlotAddress && result_pointer_home_ &&
        source_->slots[value.slot->value].result) {
        return copy_instruction(reg(value.id), result_pointers_.front(), value.location);
    }
    if (value.kind == ValueKind::SlotAddress) {
        auto result = target_instruction(Opcode::StackAddress,
                                         value.location);
        result.operands.push_back(
            stack_operand({value.slot->value},
                          {static_cast<std::uint16_t>(hir_.address_bits)}));
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::FunctionAddress) {
        auto result =
            target_instruction(Opcode::GlobalAddress, value.location);
        result.operands.push_back(
            machine::SymbolOperand{hir_.function(*value.callee).link_symbol,
                                   0, true, std::nullopt, value.callee});
        result.defs.push_back(reg(value.id));
        return result;
    }
    if ((options_.combine_addresses || naked_) && pic_ == PicModel::None &&
        (value.kind == ValueKind::IndexedAddress || value.kind == ValueKind::Cast)) {
        if (const auto address = mir::object_offset(*source_, hir_, subtarget_, value.id, address_uses_)) {
            auto symbol = object_symbol(address->object);
            if (!object_data_base(hir_, options_, symbol) || std::in_range<std::int16_t>(address->bytes)) {
                symbol.addend = address->bytes;
                auto result = target_instruction(Opcode::GlobalAddress, value.location);
                result.operands = {symbol};
                result.defs = {reg(value.id)};
                return result;
            }
        }
    }
    if (value.kind == ValueKind::GlobalAddress) {
        auto result = target_instruction(Opcode::GlobalAddress,
                                         value.location);
        result.operands.push_back(object_symbol(*value.object));
        thread_pointer_clobber(result, value.object);
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::IndexedAddress) {
        auto result = target_instruction(Opcode::IndexedAddress,
                                         value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
        }
        const auto& pointer = hir_.type(value.type);
        const auto element = pointer.pointee
            ? storage_size(hir_, *pointer.pointee, subtarget_.target())
            : 0U;
        result.operands.push_back(
            immediate_operand(element, 0, machine::i32));
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::VariadicState) {
        const auto* abi = abi_model(current_.abi);
        const auto layout = own_interface_layout(current_);
        if (!abi || !layout || value.variadic_state.value >= abi->variadic_states.size()) {
            diagnostics_.error(value.location, "MIPS variadic state has no ABI model state");
            return target_instruction(Opcode::Invalid, value.location);
        }
        const auto resolved = variadic_state_value(abi->variadic_states[value.variadic_state.value],
            layout->call.named_cursors, layout->call.variadic_stack_offset);
        const auto target = reg(value.id);
        if (resolved.base == VariadicStateBase::None)
            return constant_instruction(target, static_cast<std::uint64_t>(resolved.offset), value.location);
        auto result = target_instruction(Opcode::IncomingAddress, value.location);
        if (resolved.base == VariadicStateBase::IncomingArguments) {
            result.operands = {immediate_operand(static_cast<std::uint64_t>(resolved.offset) + abi->return_address_bytes, 0, target.mode)};
        } else if (variadic_save_slot_) {
            result.opcode = Opcode::StackAddress;
            auto slot = std::get<machine::StackSlotOperand>(frame_record(*variadic_save_slot_).base);
            slot.offset = static_cast<std::int32_t>(slot.offset + resolved.offset);
            result.operands = {slot};
        } else {
            diagnostics_.error(value.location, "MIPS variadic register-save area has no frame slot");
            return target_instruction(Opcode::Invalid, value.location);
        }
        result.defs = {target};
        return result;
    }
    if (value.kind == ValueKind::LifetimeStart ||
        value.kind == ValueKind::LifetimeEnd) {
        auto result = target_instruction(
            value.kind == ValueKind::LifetimeStart
                ? Opcode::LifetimeStart
                : Opcode::LifetimeEnd,
            value.location);
        if (value.slot) {
            result.operands.push_back(
                stack_operand({value.slot->value}, machine::i32));
        }
        return result;
    }
    if (value.kind == ValueKind::ReturnAddress || value.kind == ValueKind::StackAddress) {
        auto result = target_instruction(value.kind == ValueKind::ReturnAddress
            ? Opcode::ReturnAddress : Opcode::ReadStackPointer, value.location);
        result.defs = {reg(value.id)};
        result.uses = {machine::Register::physical_register(
            {value.kind == ValueKind::ReturnAddress ? 31U : 29U}, reg(value.id).mode)};
        result.has_side_effects = true;
        return result;
    }
    if (value.kind == ValueKind::DynamicStackSave ||
        value.kind == ValueKind::DynamicAlloca ||
        value.kind == ValueKind::DynamicStackRestore) {
        const auto opcode = value.kind == ValueKind::DynamicStackSave
            ? Opcode::StackSave
            : value.kind == ValueKind::DynamicAlloca
                  ? Opcode::StackAllocate
                  : Opcode::StackRestore;
        auto result = target_instruction(opcode, value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
        }
        if (has_result(value)) result.defs.push_back(reg(value.id));
        if (value.kind == ValueKind::DynamicAlloca) {
            result.operands.push_back(immediate_operand(value.integer, 0, machine::i64));
            result.operands.push_back(immediate_operand(value.integer_high, 0, machine::i64));
            result.operands.push_back(immediate_operand(value.memory_alignment, 0, machine::i64));
            result.may_store = true;
        }
        result.has_side_effects = true;
        result.clobbers.push_back(machine::Register::physical_register({1U}, machine::i64));
        if (value.kind == ValueKind::DynamicAlloca) for (unsigned slot = 0; slot < 2; ++slot)
            result.clobbers.push_back(machine::Register::physical_register(staging_gpr(current_, slot), machine::i64));
        if (value.kind != ValueKind::DynamicStackSave) {
            result.clobbers.push_back(machine::Register::physical_register(
                {29}, {static_cast<std::uint16_t>(hir_.address_bits)}));
        }
        return result;
    }
    if ((value.kind == ValueKind::Load || value.kind == ValueKind::Store) &&
        value.slot && hard_slots_.contains(value.slot->value)) {
        // A hard-bound object reads and writes its register.
        machine::Instruction copy;
        copy.kind = machine::InstructionKind::Copy;
        copy.location = value.location;
        const bool load = value.kind == ValueKind::Load;
        const auto data = load ? reg(value.id) : reg(value.operands.front());
        const auto physical = machine::Register::physical_register(
            hard_slots_.at(value.slot->value), data.mode);
        copy.defs = {load ? data : physical};
        copy.uses = {load ? physical : data};
        // No call or frame changes a register behind a naked body's back.
        copy.has_side_effects = !load || (value.is_volatile_access && !naked_);
        return copy;
    }
    if (value.kind == ValueKind::Load && cell_loads_.contains(value.id.value)) {
        // The copy-out of a returned cell reads what its call defined.
        machine::Instruction copy;
        copy.kind = machine::InstructionKind::Copy;
        copy.location = value.location;
        const auto found = cell_outputs_.find(cell_loads_.at(value.id.value));
        if (found == cell_outputs_.end()) {
            diagnostics_.error(value.location,
                               "MIPS copy-out precedes the call that returns its cell");
            return copy;
        }
        copy.defs = {reg(value.id)};
        copy.uses = {found->second};
        return copy;
    }
    if (value.kind == ValueKind::PointerLoad && !value.operands.empty() &&
        returned_channels_.contains(value.operands.front().value)) {
        // A returned inout cell's channel value is its initial word.
        machine::Instruction copy;
        copy.kind = machine::InstructionKind::Copy;
        copy.location = value.location;
        copy.defs = {reg(value.id)};
        copy.uses = {reg(value.operands.front())};
        return copy;
    }
    if (value.kind == ValueKind::Load) {
        const auto opcode = load_opcode(
            value.type, Opcode::LoadSigned, Opcode::LoadUnsigned,
            Opcode::Fload);
        auto result = target_instruction(opcode, value.location);
        result.operands.push_back(
            stack_operand({value.slot->value}, reg(value.id).mode));
        result.defs.push_back(reg(value.id));
        result.may_be_unaligned = subtarget_.has_feature(Feature::Rsp) &&
            value.memory_alignment && value.memory_alignment < 16;
        result.may_load = true;
        result.has_side_effects = value.is_volatile_access;
        return result;
    }
    if (value.kind == ValueKind::Store) {
        const auto source = reg(value.operands.front());
        auto result = target_instruction(
            in_fpr(source_->values[value.operands.front().value].type)
                ? Opcode::Fstore
                : Opcode::Store,
            value.location);
        result.operands.push_back(
            stack_operand({value.slot->value}, source.mode));
        result.operands.push_back(register_operand(source));
        result.uses.push_back(source);
        result.may_store = true;
        result.has_side_effects = true;
        return result;
    }
    if (value.kind == ValueKind::PointerLoad) {
        const auto opcode = load_opcode(
            value.type, Opcode::PointerLoadSigned,
            Opcode::PointerLoadUnsigned, Opcode::FpointerLoad);
        auto result = target_instruction(opcode, value.location);
        const auto address = reg(value.operands.front());
        result.operands.push_back(register_operand(address));
        result.uses.push_back(address);
        result.defs.push_back(reg(value.id));
        result.may_be_unaligned = subtarget_.has_feature(Feature::Rsp) &&
            value.memory_alignment && value.memory_alignment < 16;
        result.may_load = true;
        result.has_side_effects = value.is_volatile_access;
        return result;
    }
    if (value.kind == ValueKind::PointerStore) {
        const auto address = reg(value.operands[0]);
        const auto source = reg(value.operands[1]);
        const auto source_type = source_->values[value.operands[1].value].type;
        auto result = target_instruction(
            in_fpr(source_type) ? Opcode::FpointerStore
                                           : Opcode::PointerStore,
            value.location);
        result.operands.push_back(register_operand(address));
        result.operands.push_back(register_operand(source));
        result.may_be_unaligned = subtarget_.has_feature(Feature::Rsp) &&
            value.memory_alignment && value.memory_alignment < 16;
        result.uses = {address, source};
        result.may_store = true;
        result.has_side_effects = true;
        return result;
    }
    if (value.kind == ValueKind::IndexedLoad) {
        const auto opcode = load_opcode(
            value.type, Opcode::IndexedLoadSigned,
            Opcode::IndexedLoadUnsigned, Opcode::FindexedLoad);
        auto result = target_instruction(opcode, value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
        }
        result.operands.push_back(immediate_operand(
            storage_size(hir_, value.type, subtarget_.target()),
            0, machine::i32));
        result.defs.push_back(reg(value.id));
        result.may_be_unaligned = subtarget_.has_feature(Feature::Rsp) &&
            value.memory_alignment && value.memory_alignment < 16;
        result.may_load = true;
        result.has_side_effects = value.is_volatile_access;
        return result;
    }
    if (value.kind == ValueKind::GlobalLoad) {
        const auto opcode = load_opcode(
            value.type, Opcode::GlobalLoadSigned,
            Opcode::GlobalLoadUnsigned, Opcode::FglobalLoad);
        auto result = target_instruction(opcode, value.location);
        result.operands.push_back(object_symbol(*value.object));
        thread_pointer_clobber(result, value.object);
        result.defs.push_back(reg(value.id));
        result.may_be_unaligned = subtarget_.has_feature(Feature::Rsp) &&
            value.memory_alignment && value.memory_alignment < 16;
        result.may_load = true;
        result.has_side_effects = value.is_volatile_access;
        return result;
    }
    if (value.kind == ValueKind::GlobalStore) {
        const auto source = reg(value.operands.front());
        const auto source_type = source_->values[value.operands.front().value].type;
        auto result = target_instruction(
            in_fpr(source_type) ? Opcode::FglobalStore
                                           : Opcode::GlobalStore,
            value.location);
        result.operands.push_back(object_symbol(*value.object));
        thread_pointer_clobber(result, value.object);
        result.operands.push_back(register_operand(source));
        result.uses.push_back(source);
        result.may_store = true;
        result.has_side_effects = true;
        return result;
    }
    if (value.kind == ValueKind::Atomic) {
        auto result = target_instruction(atomic_opcode(value.atomic),
                                         value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
        }
        const auto flags =
            static_cast<std::uint64_t>(value.memory_order) |
            (static_cast<std::uint64_t>(value.failure_order) << 8U) |
            (static_cast<std::uint64_t>(value.binary) << 16U);
        unsigned bits{};
        if (!value.operands.empty()) {
            const auto& pointer = hir_.type(
                source_->values[value.operands.front().value].type);
            if (pointer.kind == hir::Type::Kind::Pointer && pointer.pointee) {
                bits = type_bits(hir_, *pointer.pointee);
            }
        }
        result.operands.push_back(
            immediate_operand(bits, flags, machine::i128));
        if (has_result(value)) result.defs.push_back(reg(value.id));
        if (current_.expansion_registers &&
            value.atomic != mir::AtomicOperation::SignalFence &&
            value.atomic != mir::AtomicOperation::ThreadFence) {
            const unsigned count = value.atomic == mir::AtomicOperation::CompareExchange ? 6 : 4;
            for (unsigned slot = 0; slot < count; ++slot) {
                result.clobbers.push_back(machine::Register::physical_register(
                    staging_gpr(current_, slot), machine::i64));
            }
        }
        result.may_load = value.atomic != mir::AtomicOperation::Store &&
                          value.atomic != mir::AtomicOperation::SignalFence;
        result.may_store = value.atomic != mir::AtomicOperation::Load &&
                           value.atomic != mir::AtomicOperation::SignalFence;
        result.has_side_effects = true;
        return result;
    }
    if (value.kind == ValueKind::Call) {
        machine::Instruction result;
        result.kind = machine::InstructionKind::Call;
        result.location = value.location;
        const auto callee =
            *hir::call_signature(hir_, value.callee, value.call_signature);
        const auto* entity =
            value.callee ? &hir_.function(*value.callee) : nullptr;
        result.direct_callee = value.callee;
        if ((options_.debug_info && options_.debug_info->variables) ||
            std::ranges::any_of(value.call_arguments, &mir::CallArgument::prepared))
            result.debug_call = value.id;
        result.call_signature = value.call_signature;
        result.must_tail = value.must_tail;
        result.noreturn_call = entity && entity->noreturn();
        if (entity && entity->returns_twice()) current_.calls_returns_twice = true;
        if (value.callee) {
            result.operands.push_back(machine::SymbolOperand{
                hir_.function(*value.callee).link_symbol, 0, true,
                std::nullopt});
        } else {
            const auto target = reg(value.operands.front());
            result.operands.push_back(register_operand(target));
            result.uses.push_back(target);
        }
        const auto wide_argument = [&](const mir::CallArgument& argument) {
            return argument.value &&
                   wide_integer(source_->values[argument.value->value].type);
        };
        const bool memory_arguments = std::any_of(
            value.call_arguments.begin(), value.call_arguments.end(),
            [](const mir::CallArgument& argument) { return argument.in_memory; });
        const bool record_pieces = std::any_of(
            value.call_arguments.begin(), value.call_arguments.end(),
            [](const mir::CallArgument& argument) { return argument.native_piece_count != 0; });
        for (const auto& argument : value.call_arguments) {
            result.call_argument_types.push_back(argument.type);
            if (memory_arguments) {
                result.call_memory_alignments.push_back(static_cast<std::uint16_t>(
                    !argument.in_memory ? 0U
                    : argument.memory_alignment != 0 ? argument.memory_alignment
                    : std::max<unsigned>(1, static_cast<unsigned>(hir::natural_alignment(
                          hir_, argument.type, subtarget_.target()).value_or(1)))));
            }
            if (wide_argument(argument) || argument.native_piece_count) {
                // Its pieces follow once the call is classified.
                result.operands.push_back(immediate_operand(0, 0, machine::i64));
            } else if (argument.value && value.callee &&
                       planned_unread(hir_.function(*value.callee),
                                      result.call_argument_types.size() - 1)) {
                // The callee does not read this argument.
                result.operands.push_back(immediate_operand(
                    0, 0, {static_cast<std::uint16_t>(type_bits(hir_, argument.type))}));
            } else if (argument.value) {
                const auto source = reg(*argument.value);
                result.operands.push_back(register_operand(source));
                result.uses.push_back(source);
            } else if (!(entity && entity->naked) &&
                       named_endpoint(callee.parameters[result.call_argument_types.size() - 1].physical_location)) {
                result.operands.push_back(stack_operand({argument.cell->value}, machine::i8));
            } else if ((callee.variadic || hir::manual_interface(callee)) &&
                       result.call_argument_types.size() <= callee.parameters.size() &&
                       callee.parameters[result.call_argument_types.size() - 1].mode == ParameterMode::In) {
                const auto source = cell_temporary(argument.type, value.location);
                auto load = target_instruction(load_opcode(argument.type, Opcode::LoadSigned,
                    Opcode::LoadUnsigned, Opcode::Fload), value.location);
                load.operands = {stack_operand({argument.cell->value}, source.mode)};
                load.defs = {source};
                load.may_load = true;
                prelude_.push_back(std::move(load));
                result.operands.push_back(register_operand(source));
                result.uses.push_back(source);
            } else if (const auto index = result.call_argument_types.size() - 1;
                       (entity && planned_output(*entity, index))) {
                // A returned cell passes no channel: an `out` one
                // nothing, an `inout` one its initial word.
                const auto input = cell_inputs_.find({value.id.value, index});
                if (callee.parameters[index].mode == ParameterMode::InOut &&
                    !vanishing_slots_.contains(argument.cell->value)) {
                    const auto source = cell_temporary(argument.type, value.location);
                    auto load = target_instruction(load_opcode(argument.type, Opcode::LoadSigned,
                        Opcode::LoadUnsigned, Opcode::Fload), value.location);
                    load.operands = {stack_operand({argument.cell->value}, source.mode)};
                    load.defs = {source};
                    load.may_load = true;
                    prelude_.push_back(std::move(load));
                    result.operands.push_back(register_operand(source));
                    result.uses.push_back(source);
                } else if (input == cell_inputs_.end()) {
                    result.operands.push_back(immediate_operand(
                        0, 0, {static_cast<std::uint16_t>(hir_.address_bits)}));
                } else {
                    const auto source = reg(input->second);
                    result.operands.push_back(register_operand(source));
                    result.uses.push_back(source);
                }
            } else {
                result.operands.push_back(stack_operand(
                    {argument.cell->value},
                    {static_cast<std::uint16_t>(hir_.address_bits)}));
            }
        }
        promote_call_arguments(value, result);
        const bool wide_result =
            has_result(value) && wide_integer(value.type);
        if (wide_result || record_pieces ||
            std::any_of(value.call_arguments.begin(),
                        value.call_arguments.end(), wide_argument)) {
            lower_piece_call(value, result);
        } else {
            rematerialize_call_constants(value, result);
            if (has_result(value) && !(value.must_tail && is_aggregate(hir_, value.type)))
                result.defs.push_back(reg(value.id));
        }
        if (value.register_record_result()) {
            const auto site = classify_call_site(hir_, subtarget_, options_, result);
            const auto& pieces = site->second.results.front().pieces;
            const auto found = record_captures_.find(value.id.value);
            const auto captures = found == record_captures_.end()
                ? std::span<const std::pair<unsigned, mir::ValueId>>{} : std::span(found->second);
            auto capture = captures.begin();
            for (std::size_t index = 0; index < pieces.size(); ++index) {
                if (capture != captures.end() && capture->first == index) {
                    result.defs.push_back(reg(capture++->second));
                } else {
                    const auto& piece = pieces[index];
                    const auto bank = fpr_id(piece.location.reg).has_value();
                    result.defs.push_back(abi_temporary(std::bit_ceil(piece.value_bits), bank, value.location));
                }
            }
            result.result_composition = machine::ResultComposition::Pieces;
        }
        // The cells it returns follow the result, in parameter order.
        for (std::size_t index = 0; index < value.call_arguments.size(); ++index) {
            if (!(entity && planned_output(*entity, index))) continue;
            const auto copy = cell_definitions_.find({value.id.value, index});
            const auto type = value.call_arguments[index].type;
            const auto cell = copy != cell_definitions_.end() ? reg(copy->second) :
                cell_temporary(type, value.location);
            const auto slot = *value.call_arguments[index].cell;
            if (!vanishing_slots_.contains(slot.value)) {
                auto write = target_instruction(in_fpr(type) ? Opcode::Fstore : Opcode::Store,
                                                value.location);
                write.operands = {stack_operand({slot.value}, cell.mode), register_operand(cell)};
                write.uses = {cell};
                write.may_store = true;
                postlude_.push_back(std::move(write));
            }
            result.defs.push_back(cell);
            cell_outputs_.emplace(std::pair{value.id.value, index}, cell);
        }
        if (value.slot && !value.must_tail) result.result_slot = record_slot(*value.slot);
        if ((memory_arguments || value.slot) && !value.must_tail) {
            // Records cross the boundary through $at and $t0.
            for (const auto id : {1U, staging_gpr(current_, 0).value}) {
                result.clobbers.push_back(
                    machine::Register::physical_register({id}, machine::i64));
            }
        }
        // A data base's register holds its base across every call,
        // writes to $zero are discarded, and soft-float code has no FPRs,
        // whose place the vector registers of the RSP take.
        const auto append_clobbers =
            [&](const std::vector<std::string>& names) {
                for (const auto& name : names) {
                    const auto physical = physical_register_id(name);
                    if (!physical || physical->value == 0 ||
                        data_base_register(*physical) ||
                        (physical->value >= fpr_physical_base &&
                         !subtarget_.has_feature(Feature::HardFloat) &&
                         !subtarget_.has_feature(Feature::Rsp)) ||
                        std::any_of(
                            result.clobbers.begin(),
                            result.clobbers.end(),
                            [&](const machine::Register& present) {
                                return present.kind ==
                                           machine::RegisterKind::Physical &&
                                       present.id == physical->value;
                            })) {
                        continue;
                    }
                    result.clobbers.push_back(
                        machine::Register::physical_register(
                            *physical, machine::i64));
                }
            };
        const auto append_physical_clobbers =
            [&](const std::vector<machine::PhysicalRegisterId>& ids) {
                for (const auto physical : ids) {
                    if (data_base_register(physical) || std::any_of(
                            result.clobbers.begin(),
                            result.clobbers.end(),
                            [&](const machine::Register& present) {
                                return present.kind ==
                                           machine::RegisterKind::Physical &&
                                       present.id == physical.value;
                            })) {
                        continue;
                    }
                    result.clobbers.push_back(
                        machine::Register::physical_register(
                            physical, machine::i64));
                }
            };
        const auto* abi = entity
            ? managed_abi_model(hir_, *entity, subtarget_, options_)
            : abi_model(callee.abi);
        const auto append_abi_clobbers = [&] {
            if (abi->call_preserved_views.empty()) {
                append_clobbers(abi->call_clobbers);
            } else {
                for (const auto& name : abi->call_clobbers)
                    if (abi_clobbers(*abi, name, false)) append_clobbers({name});
            }
        };
        if (entity && entity->naked) {
            // The naked body describes the first return only. A second
            // return can also destroy every volatile register of its ABI.
            if (abi && entity->returns_twice()) append_abi_clobbers();
            if (const auto layout = abi ? naked_signature_layout(hir_, subtarget_, *abi, callee,
                                                                 result.call_argument_types)
                                        : std::nullopt) {
                for (const auto& argument : layout->call.arguments)
                    for (const auto* pieces : {&argument.pieces, &argument.shadows})
                        for (const auto& piece : *pieces)
                            if (piece.location.kind == LocationKind::Register)
                                append_clobbers({piece.location.reg});
                for (const auto& assignment : layout->results)
                    for (const auto& piece : assignment.pieces)
                        if (piece.location.kind == LocationKind::Register)
                            append_clobbers({piece.location.reg});
            }
        } else if (abi) {
            const auto* exact = entity && !(value.must_tail && managed_fully_custom(hir_, *entity))
                ? earlier_summary(*entity) : nullptr;
            if (exact) {
                append_physical_clobbers(exact->clobbers);
            } else if (entity && entity->dynamic_registers) {
                // A planned callee keeps only the stack and frame
                // pointers.
                std::vector<std::string> everything;
                for (const auto& names : {std::span<const std::string_view>(gpr_names),
                                          std::span<const std::string_view>(fpr_names)}) {
                    for (const auto name : names) {
                        if (name != "zero" && name != "k0" && name != "k1" &&
                            !keeps_whole(*entity, name, hir_.address_bits == 32)) {
                            everything.emplace_back(name);
                        }
                    }
                }
                append_clobbers(everything);
            } else if (!entity || !managed_fully_custom(hir_, *entity)) {
                append_abi_clobbers();
            }
            auto classified = classify_signature_layout(
                hir_, subtarget_, callee, *abi, result.call_argument_types);
            // Placing an argument writes its planned register.
            if (classified && entity) {
                apply_dynamic_plan(hir_, *entity, classified.layout);
            }
            if (classified) {
                for (const auto& piece : classified.layout.manual_outputs) {
                    if (piece && piece->location.kind == LocationKind::Register)
                        append_clobbers({piece->location.reg});
                }
                const auto append_pieces = [&](const auto& pieces) {
                    for (const auto& piece : pieces) {
                        if (piece.location.kind == LocationKind::Register) {
                            append_clobbers({piece.location.reg});
                        }
                    }
                };
                for (const auto& assignment :
                     classified.layout.call.arguments) {
                    append_pieces(assignment.pieces);
                    append_pieces(assignment.shadows);
                }
                for (const auto& hidden :
                     classified.layout.call.implicit_register_values) {
                    append_clobbers({hidden.reg});
                }
                for (const auto& assignment : classified.layout.results) {
                    append_pieces(assignment.pieces);
                }
            }
        }
        if (!entity || !entity->naked) {
            for (const auto& p : callee.parameters)
                if (const auto name = manual_endpoint(p, true)) append_clobbers({std::string(*name)});
        }
        append_clobbers(callee.clobbers);
        const unsigned register_bits =
            subtarget_.has_feature(Feature::Mips3) ? 64U : 32U;
        auto preserved_bits = abi && (!entity || !managed_fully_custom(hir_, *entity))
            ? preserved_integer_bits(*abi, register_bits) : register_bits;
        // A planned callee keeps the GPRs outside its summary only as
        // far as its own callees keep them.
        const auto* kept = entity && entity->dynamic_registers ? earlier_summary(*entity) : nullptr;
        const bool planned_kept = kept && kept->kept_bits < preserved_bits;
        if (planned_kept) preserved_bits = kept->kept_bits;
        if (preserved_bits < register_bits) {
            for (std::uint32_t id = 1; id < fpr_physical_base; ++id) {
                const auto name = gpr_name({id});
                if ((!planned_kept && abi &&
                     std::ranges::find(abi->call_preserved_views, name) !=
                         abi->call_preserved_views.end()) ||
                    (planned_kept && keeps_whole(*entity, name, hir_.address_bits == 32))) {
                    continue;
                }
                if (std::none_of(result.clobbers.begin(), result.clobbers.end(),
                                 [&](const machine::Register& clobber) {
                                     return clobber.id == id;
                                 })) {
                    result.call_preserved_views.push_back(
                        machine::Register::physical_register({id},
                            {static_cast<std::uint16_t>(preserved_bits)}));
                }
            }
        }
        if (value.must_tail && hir::manual_interface(hir_.function(current_.source)))
            copy_manual_outputs(result, value.location, &value);
        result.has_side_effects = true;
        return result;
    }
    if (value.kind == ValueKind::PatchValue) {
        auto result = target_instruction(Opcode::Patch, value.location);
        const auto target = reg(value.id);
        result.operands.push_back(immediate_operand(
            value.integer, value.integer_high, target.mode));
        result.defs.push_back(target);
        result.patch = machine::PatchSite{
            value.rare->patch_id, target.mode.bits, value.rare->patch_sink};
        result.has_side_effects = true;
        return result;
    }
    if (value.kind == ValueKind::MachineInstruction ||
        (value.kind == ValueKind::Intrinsic &&
         value.intrinsic == mir::IntrinsicOperation::MachineNop)) {
        return lower_machine_instruction(value);
    }
    if (value.kind == ValueKind::Intrinsic &&
        value.intrinsic == mir::IntrinsicOperation::Sqrt) {
        // The registry's SQRT.fmt form of the operand's width.
        const auto& target = subtarget_.target();
        const auto bits = type_bits(hir_, value.type);
        const auto entry = std::find_if(
            target.intrinsic_forms.begin(), target.intrinsic_forms.end(),
            [](const IntrinsicFormEntry& candidate) {
                return candidate.intrinsic == "$::sqrt";
            });
        std::optional<InstructionFeatureConflict> conflict;
        for (const auto* form : find_instruction_forms(
                 target, entry->instruction)) {
            if (form->operands.front().value_bits != bits) continue;
            if (const auto rejected = subtarget_.form_conflict(*form)) {
                // A CPU override of an otherwise usable instruction is
                // more specific than another ISA variant's requirements.
                if (!conflict || rejected->unavailable) conflict = rejected;
                continue;
            }
            auto form_value = value;
            form_value.kind = ValueKind::MachineInstruction;
            form_value.instruction_form =
                instruction_form_id(subtarget_.target(), *form);
            return lower_machine_instruction(form_value);
        }
        auto reason = conflict
            ? instruction_conflict_reason(*conflict, subtarget_.cpu())
            : std::string("has no MIPS form for this type");
        if (!conflict || !conflict->unavailable) {
            reason += " on the selected MIPS CPU";
        }
        diagnostics_.error(value.location, "$::sqrt " + reason);
        auto result = target_instruction(Opcode::Invalid, value.location);
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::Intrinsic &&
        mir::floating_intrinsic_operation(value.intrinsic)) {
        auto result = target_instruction(
            value.intrinsic == mir::IntrinsicOperation::Fabs
                ? (native_float_sign(value) ? Opcode::FabsNative : Opcode::Fabs)
            : value.intrinsic == mir::IntrinsicOperation::Copysign
                ? Opcode::Fcopysign
            : value.intrinsic == mir::IntrinsicOperation::Fmin
                ? Opcode::Fmin : Opcode::Fmax,
            value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
        }
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::Intrinsic &&
        (value.intrinsic == mir::IntrinsicOperation::Clz ||
         value.intrinsic == mir::IntrinsicOperation::Popcount ||
         value.intrinsic == mir::IntrinsicOperation::Bswap)) {
        auto operand = value.operands.front();
        auto opcode = value.intrinsic == mir::IntrinsicOperation::Clz
            ? Opcode::Clz : value.intrinsic == mir::IntrinsicOperation::Popcount
                ? Opcode::Popcount : Opcode::Bswap;
        // The leading zeros of a complement are the leading ones. A
        // reinterpretation, such as of a const operand, keeps the bits.
        auto complement_id = operand;
        while (source_->values[complement_id.value].kind == ValueKind::Cast &&
               source_->values[complement_id.value].cast ==
                   mir::CastOperation::Reinterpret) {
            complement_id = source_->values[complement_id.value].operands.front();
        }
        const auto& complement = source_->values[complement_id.value];
        if (opcode == Opcode::Clz &&
            complement.kind == ValueKind::Unary &&
            complement.unary == mir::UnaryOperation::BitNot &&
            counts_leading_ones(subtarget_, type_bits(hir_, complement.type))) {
            operand = complement.operands.front();
            opcode = Opcode::Clo;
        }
        auto result = target_instruction(opcode, value.location);
        const auto source = reg(operand);
        result.operands.push_back(register_operand(source));
        result.uses.push_back(source);
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::Intrinsic) {
        auto result = target_instruction(
            value.intrinsic == mir::IntrinsicOperation::Expect
                ? Opcode::Expect
                : Opcode::IntrinsicNoop,
            value.location);
        if (value.intrinsic == mir::IntrinsicOperation::Expect) {
            const auto source = reg(value.operands.front());
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
            result.defs.push_back(reg(value.id));
        } else {
            result.has_side_effects = true;
        }
        return result;
    }
    if (value.kind == ValueKind::Unary) {
        const auto source = reg(value.operands.front());
        const auto floating = is_floating(
            hir_, source_->values[value.operands.front().value].type);
        const auto opcode = floating
            ? value.unary == mir::UnaryOperation::Negate
                  ? (native_float_sign(value) ? Opcode::Fneg : Opcode::FnegSign)
                  : Opcode::Fiszero
            : value.unary == mir::UnaryOperation::Negate
                  ? Opcode::Neg
                  : value.unary == mir::UnaryOperation::BitNot
                        ? Opcode::Not
                        : Opcode::Iszero;
        auto result = target_instruction(opcode, value.location);
        result.operands.push_back(register_operand(source));
        result.uses.push_back(source);
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::Cast) {
        auto source = reg(value.operands.front());
        const auto source_type = source_->values[value.operands.front().value].type;
        const bool representation_float =
            value.cast == mir::CastOperation::Reinterpret &&
            (in_fpr(source_type) ||
             in_fpr(value.type));
        auto opcode = cast_opcode(value.cast, representation_float);
        // A byte or halfword converts as the word its signedness
        // extends it to, an extension that folds away where the source
        // already holds it, as after LH; zero-extended, it converts
        // signed.
        if ((opcode == Opcode::Sitofp || opcode == Opcode::Uitofp) &&
            source.kind == machine::RegisterKind::Virtual &&
            (source.mode.bits == 8 || source.mode.bits == 16)) {
            const auto word = create_integer_temporary(current_, machine::i32,
                                                       value.location, "convert");
            prelude_.push_back(register_instruction(
                opcode == Opcode::Sitofp ? Opcode::Sext : Opcode::Zext, word, {source},
                value.location));
            source = word;
            opcode = Opcode::Sitofp;
        }
        if (opcode == Opcode::Sitofp && source.mode.bits == 64 && has_long_conversion(subtarget_)) {
            // The long input occupies both halves in FR=0, even when
            // the conversion's result is single precision.
            const auto input = create_floating_temporary(current_, value.location, "convert.long", machine::i64);
            auto transfer = register_instruction(Opcode::Freinterpret, input, {source}, value.location);
            prelude_.push_back(std::move(transfer));
            source = input;
        }
        auto result = target_instruction(opcode, value.location);
        result.operands.push_back(register_operand(source));
        result.uses.push_back(source);
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::Select) {
        auto result = target_instruction(
            in_fpr(value.type) ? Opcode::Fselect
                                          : Opcode::Select,
            value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
        }
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::Phi) {
        auto result = target_instruction(Opcode::Phi, value.location);
        for (const auto& incoming : value.incoming) {
            const auto source = reg(incoming.value);
            result.operands.push_back(
                block_operand({incoming.predecessor.value}));
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
        }
        result.defs.push_back(reg(value.id));
        return result;
    }
    if (value.kind == ValueKind::Splat ||
        value.kind == ValueKind::ExtractElement ||
        value.kind == ValueKind::InsertElement) {
        if (subtarget_.has_feature(Feature::Rsp)) {
            const bool splat = value.kind == ValueKind::Splat;
            const bool extract = value.kind == ValueKind::ExtractElement;
            auto result = target_instruction(splat ? Opcode::RspSplat :
                extract ? Opcode::RspExtract : Opcode::RspInsert, value.location);
            result.defs = {reg(value.id)};
            result.uses = {reg(value.operands.front())};
            const auto& initial = source_->values[value.operands.front().value];
            if (!splat && !extract && initial.kind == ValueKind::Splat &&
                initial.operands.front() == value.operands[2]) {
                result.kind = machine::InstructionKind::Copy;
                result.opcode = {};
                return result;
            }
            if (splat && source_->values[value.operands.front().value].kind == ValueKind::ConstantInteger &&
                !source_->values[value.operands.front().value].integer) {
                result.uses = {machine::Register::physical_register({0}, machine::i32)};
                // A live accumulator makes it a literal.
                if (!low_constants(subtarget_, options_))
                    result.clobbers = {machine::Register::physical_register({1}, machine::i32)};
            }
            if (!splat) {
                const auto& lane = source_->values[value.operands[1].value];
                if (lane.kind != ValueKind::ConstantInteger || lane.integer >= 8)
                    unsupported(value, "RSP element index outside the constant range 0..7");
                result.operands.push_back(immediate_operand(2 * lane.integer, 0, machine::i32));
                if (extract) result.operands.push_back(immediate_operand(
                    is_signed_integer(hir_, value.type), 0, machine::i32));
                else result.uses.push_back(reg(value.operands[2]));
            }
            return result;
        }
        unsupported(value, "vector operations");
        auto result = target_instruction(Opcode::Invalid, value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
        }
        if (has_result(value)) result.defs.push_back(reg(value.id));
        return result;
    }

    // The only remaining result-producing MIR form is a scalar binary.
    const auto source_type = source_->values[value.operands.front().value].type;
    auto result = target_instruction(
        is_floating(hir_, source_type)
            ? floating_binary_opcode(value.binary)
            : integer_binary_opcode(value.binary),
        value.location);
    // A register can hold anything above the bits of a byte or halfword.
    // The operations that would see that take the words it extends to.
    using B = mir::BinaryOperation;
    const bool equality = value.binary == B::Equal || value.binary == B::NotEqual;
    const auto constant = [&](mir::ValueId id) { return source_->values[id.value].kind == ValueKind::ConstantInteger; };
    // Whether the register of OPERAND already is that word: loads extend
    // by the sign of their type.
    const auto extended = [&](mir::ValueId operand, bool sign) {
        const auto& input = source_->values[operand.value];
        switch (input.kind) {
        case ValueKind::Load: case ValueKind::PointerLoad: case ValueKind::IndexedLoad: case ValueKind::GlobalLoad:
            return is_signed_integer(hir_, input.type) == sign && !unaligned_pointer_access(input);
        case ValueKind::ConstantInteger: return (input.integer >> (type_bits(hir_, input.type) - 1U) & 1U) == 0;
        default: return false;
        }
    };
    const auto extension = [&]() -> std::optional<Opcode> {
        const auto& operand = hir_.type(source_type);
        if (operand.kind != hir::Type::Kind::Builtin || is_floating(hir_, source_type) ||
            operand.builtin == BuiltinType::Bool || type_bits(hir_, source_type) >= 32) return std::nullopt;
        switch (value.binary) {
        case B::ShiftRightArithmetic: case B::SignedDivide: case B::SignedRemainder: case B::SignedLess:
        case B::SignedLessEqual: case B::SignedGreater: case B::SignedGreaterEqual: return Opcode::Sext;
        case B::ShiftRightLogical: case B::UnsignedDivide: case B::UnsignedRemainder: case B::UnsignedLess:
        case B::UnsignedLessEqual: case B::UnsignedGreater: case B::UnsignedGreaterEqual: return Opcode::Zext;
        case B::Equal: case B::NotEqual:
            // Either one compares right.
            return std::ranges::all_of(value.operands, [&](mir::ValueId id) { return constant(id) || extended(id, true); })
                ? Opcode::Sext : Opcode::Zext;
        default: return std::nullopt;
        }
    }();
    const bool shift = value.binary == B::ShiftRightArithmetic || value.binary == B::ShiftRightLogical;
    for (const auto operand : value.operands) {
        auto source = reg(operand);
        if (extension && (!shift || result.uses.empty()) &&
            !(equality && extended(operand, *extension == Opcode::Sext))) {
            const auto word = create_integer_temporary(current_, machine::i32, value.location, "extended");
            if (constant(operand)) {
                const auto& input = source_->values[operand.value];
                const auto unused = 32U - type_bits(hir_, input.type);
                const auto top = static_cast<std::uint32_t>(input.integer) << unused;
                prelude_.push_back(constant_instruction(word, *extension == Opcode::Zext ? top >> unused
                    : static_cast<std::uint32_t>(static_cast<std::int32_t>(top) >> unused), value.location));
            } else {
                prelude_.push_back(register_instruction(*extension, word, {source}, value.location));
            }
            source = word;
        }
        result.operands.push_back(register_operand(source));
        result.uses.push_back(source);
    }
    result.defs.push_back(reg(value.id));
    if (extension && reg(value.id).mode != machine::i32 && !mir::is_comparison(value.binary)) {
        const auto word = create_integer_temporary(current_, machine::i32, value.location, "extended.result");
        result.defs.front() = word;
        prelude_.push_back(std::move(result));
        return register_instruction(Opcode::Reinterpret, reg(value.id), {word}, value.location);
    }
    if (result.opcode == Opcode::Invalid) {
        unsupported(value, "the selected scalar operation");
    }
    return result;
}

// A registry form keeps its identity through Machine IR; the emitter
// prints it from the registry.
machine::Instruction MachineLowerer::lower_machine_instruction(
    const mir::ManagedValue& value) {
    const auto& target = subtarget_.target();
    const auto* form =
        value.kind == mir::ValueKind::MachineInstruction
            ? &instruction_form(target, value.instruction_form)
            : find_instruction(target, "$::_nop");
    auto result = target_instruction(Opcode::Machine, value.location);
    result.operands.push_back(immediate_operand(
        instruction_form_id(target, *form).value, 0, machine::i32));
    std::size_t next = 0;
    for (std::size_t index = 0; index < form->operands.size(); ++index) {
        const auto& field = form->operands[index];
        if (field.allow_label && !field.symbolic_label) continue;
        if (value.zero_register_input(index)) {
            const auto zero = machine::Register::physical_register(*physical_register_id(field.zero_register),
                {static_cast<std::uint16_t>(field.value_bits)});
            result.operands.push_back(register_operand(zero));
            result.uses.push_back(zero);
            continue;
        }
        // The result; a register that the form also reads takes its
        // input value as the next operand.
        if (field.allow_register &&
            field.role != InstructionOperandRole::Input) {
            const auto output = reg(value.id);
            result.operands.push_back(register_operand(output));
            result.defs.push_back(output);
            if (field.role == InstructionOperandRole::Output) continue;
            result.ties.push_back({static_cast<std::uint16_t>(result.defs.size() - 1),
                                   static_cast<std::uint16_t>(result.uses.size())});
        }
        if (next >= value.operands.size()) {
            diagnostics_.error(value.location,
                               "MIPS instruction operands disagree with "
                               "the registry form");
            break;
        }
        const auto operand = value.operands[next++];
        const auto& source = source_->values[operand.value];
        if (field.symbolic_label) {
            if (source.callee) {
                const auto& callee = hir_.function(*source.callee);
                result.operands.emplace_back(machine::SymbolOperand{
                    callee.link_symbol, 0, true, std::nullopt, callee.id});
            } else {
                const auto& label = hir_.label(*source.label);
                result.operands.emplace_back(machine::SymbolOperand{
                    label.owner == source_->source ? hir::local_label_symbol(hir_, label) : label.link_symbol,
                    0, true, std::nullopt, label.owner, label.id});
            }
            continue;
        }
        if (field.allow_register || field.allow_memory) {
            // A partial write to an undefined vector needs no incoming
            // register. Tying all such writes to one shared undefined
            // value would force a copy between successive lane loads.
            if (form->feature == "rsp" && field.role == InstructionOperandRole::InOut &&
                source.kind == mir::ValueKind::Undefined && field.register_class == "floating") {
                result.ties.pop_back();
                result.operands.push_back(register_operand(result.defs.back()));
                continue;
            }
            auto input = reg(operand);
            const bool repeated =
                std::ranges::find(result.uses, input) != result.uses.end() &&
                (!form->distinct.empty() || !form->register_constraints.empty());
            if (!naked_ && (repeated || (options_.register_allocation && field.allow_register &&
                                         source.kind != mir::ValueKind::Undefined &&
                                         field.role == InstructionOperandRole::InOut))) {
                const auto stage = create_integer_temporary(current_, input.mode, value.location, "tied");
                current_.virtual_register_classes[stage.id] = field.register_class == "floating"
                    ? machine::VirtualRegisterClass::Floating : machine::VirtualRegisterClass::Integer;
                machine::Instruction copy;
                copy.kind = machine::InstructionKind::Copy;
                copy.location = value.location;
                copy.defs = {stage};
                copy.uses = {input};
                prelude_.push_back(std::move(copy));
                input = stage;
            }
            result.operands.push_back(register_operand(input));
            result.uses.push_back(input);
            if (field.allow_memory) {
                result.operands.push_back(
                    immediate_operand(0, 0, machine::i16, true));
            }
            continue;
        }
        if (source.kind != mir::ValueKind::ConstantInteger) {
            diagnostics_.error(value.location,
                               "MIPS instruction immediate is not a "
                               "constant");
        }
        // The constant keeps its type's width and signedness, which
        // decide how the emitter writes it.
        const auto bits = type_bits(hir_, source.type);
        result.operands.push_back(immediate_operand(
            source.integer, source.integer_high,
            {static_cast<std::uint16_t>(bits ? bits : 32U)},
            is_signed_integer(hir_, source.type)));
    }
    const auto names = [](const std::vector<std::string_view>& resources,
                          std::string_view name) {
        return std::find(resources.begin(), resources.end(), name) !=
               resources.end();
    };
    if (form->feature == "rsp" && (form->assembly_mnemonic == "ltv" || form->assembly_mnemonic == "stv")) {
        for (unsigned i = 24; i < 32; ++i)
            result.clobbers.push_back(machine::Register::physical_register({fpr_physical_base + i}, machine::i128));
    }
    select_registry_fields(result, registry_entry(target, *form), *form);
    if (form->control != InstructionControlEffect::None && form->delay_slot &&
        !encoded_branch_condition(form->branch_condition)) {
        const auto slot = form->name == "$::_rfe" ? Opcode::LateRfe : Opcode::LateNop;
        result.operands.push_back(immediate_operand(static_cast<unsigned>(slot), 0, machine::i32));
    }
    result.may_load = names(form->implicit_reads, "memory");
    result.may_store = names(form->implicit_writes, "memory");
    result.has_side_effects =
        value.kind != mir::ValueKind::MachineInstruction ||
        !mir::pure_instruction_form(*form);
    // General and floating registers that the form writes implicitly
    // hold no value across it.
    for (const auto name : form->implicit_writes) {
        const auto physical = physical_register_id(name);
        if (physical && physical->value != 0) {
            result.clobbers.push_back(machine::Register::physical_register(
                *physical, machine::i64));
        }
    }
    return result;
}

bool MachineLowerer::encoded_branch(const mir::ManagedValue& value) const {
    return value.kind == mir::ValueKind::MachineInstruction &&
        encoded_branch_condition(instruction_form(subtarget_.target(),
                                                 value.instruction_form).branch_condition);
}

void MachineLowerer::copy_manual_outputs(machine::Instruction& result, SourceLocation location,
                         const mir::ManagedValue* tail) {
    const auto layout = own_interface_layout(current_);
    if (!layout) return;
    Instructions copies;
    for (const auto& slot : source_->slots) {
        if (!slot.live_on_return || !slot.source_parameter) continue;
        if (tail && std::ranges::any_of(tail->call_arguments, [&](const auto& argument) {
                return argument.cell == slot.id;
            })) continue;
        const auto index = *slot.source_parameter;
        const auto object = frame_record({slot.id.value});
        if (const auto channel = manual_channels_.find(index); channel != manual_channels_.end()) {
            copy_record({register_operand(channel->second), record_alignment(slot.type)}, 0,
                        object, 0, storage_size(hir_, slot.type, subtarget_.target()), location, prelude_);
        } else if (const auto& piece = layout->manual_outputs[index]) {
            if (piece->indirect_value_bits) {
                copy_record({register_operand(manual_output_pointers_.at(index)), object.alignment}, 0,
                            object, 0, piece->indirect_value_bits / 8U, location, prelude_);
            } else {
                if (tail) {
                    const auto site = classify_call_site(hir_, subtarget_, options_, result);
                    const auto physical = piece->location.kind == LocationKind::Register
                        ? physical_register_id(piece->location.reg) : std::nullopt;
                    const bool clashes = !site || (physical
                        ? layout_uses_register(site->second, piece->location.reg) ||
                          std::ranges::any_of(result.clobbers, [&](const auto& reg) { return reg.id == physical->value; })
                        : piece->location.stack_offset < site->second.call.used_stack_size);
                    if (clashes) {
                        diagnostics_.error(location,
                            "MIPS cannot satisfy musttail: the callee would overwrite an already delivered output");
                        continue;
                    }
                }
                const auto endpoint = transfer_record(object, *piece, true, true, nullptr,
                                                      location, prelude_, copies);
                if (const auto* reg = std::get_if<machine::RegisterOperand>(&endpoint))
                    result.uses.push_back(reg->value);
            }
        }
    }
    for (auto& copy : copies) prelude_.push_back(std::move(copy));
}

machine::Instruction MachineLowerer::lower_terminator(
    const mir::ManagedTerminator& terminator, bool tail) {
    machine::Instruction result;
    result.location = terminator.location;
    switch (terminator.kind) {
    case mir::TerminatorKind::Return:
        result.kind = machine::InstructionKind::Return;
        if (terminator.value && source_->values[terminator.value->value].must_tail) {
            const auto layout = own_interface_layout(current_);
            if (memory_value(source_->result_type) ||
                (layout && !layout->results.empty() &&
                 (layout->results.front().indirect || uses_stack_result(layout->results.front())))) break;
        }
        if (terminator.value &&
            source_->values[terminator.value->value].kind == mir::ValueKind::RecordPieces) {
            const auto layout = own_interface_layout(current_);
            const auto& pieces = layout->results.front().pieces;
            const auto& operands = source_->values[terminator.value->value].operands;
            Instructions copies;
            for (std::size_t i = 0; i < pieces.size(); ++i) {
                auto source = reg(operands[i]);
                source = argument_piece(register_operand(source), pieces[i], source.mode.bits,
                                        false, terminator.location, prelude_);
                const auto endpoint = send_piece(source, pieces[i], true, terminator.location,
                                                 prelude_, copies);
                result.uses.push_back(std::get<machine::RegisterOperand>(endpoint).value);
                result.operands.push_back(endpoint);
            }
            std::move(copies.begin(), copies.end(), std::back_inserter(prelude_));
            break;
        }
        if (terminator.value && terminator.in_memory) {
            // The result object needs no copy of its own.
            const auto& address = source_->values[terminator.value->value];
            if (address.kind == mir::ValueKind::SlotAddress &&
                source_->slots[address.slot->value].result) {
                result.result_slot = record_slot(*address.slot);
            } else {
                const auto source = reg(*terminator.value);
                result.operands.push_back(register_operand(source));
                result.uses.push_back(source);
                result.returned_memory_alignment = terminator.memory_alignment != 0
                    ? terminator.memory_alignment
                    : std::max<unsigned>(1, static_cast<unsigned>(hir::natural_alignment(
                          hir_, source_->result_type, subtarget_.target()).value_or(1)));
            }
            break;
        }
        if (terminator.value &&
            wide_integer(source_->values[terminator.value->value].type)) {
            // One value per ABI piece, from the halves.
            const auto layout = own_interface_layout(current_);
            if (!layout || layout->results.size() != 1) break;
            const auto& assignment = layout->results.front();
            if (assignment.indirect && named_endpoint(hir_.function(current_.source).result_location)) {
                const RecordObject object{register_operand(result_pointers_.front()),
                                          record_alignment(source_->result_type)};
                const auto bits = type_bits(hir_, source_->result_type);
                for (const auto& word : object_words(bits)) {
                    const auto part = wide_piece(*terminator.value, word, terminator.location, prelude_);
                    access_record(object, static_cast<unsigned>(word.location.stack_offset), part, false, false,
                                  terminator.location, prelude_);
                }
                break;
            }
            if (!direct_wide_pieces(assignment.pieces, assignment.indirect, terminator.location)) break;
            if (source_->values[terminator.value->value].must_tail) {
                for (const auto& piece : layout->results.front().pieces) {
                    if (piece.location.kind != LocationKind::Register) continue;
                    const auto reg = physical_register_id(piece.location.reg);
                    if (!reg) {
                        diagnostics_.error(terminator.location,
                            "MIPS wide result requires register or stack pieces");
                        break;
                    }
                    const auto fixed = machine::Register::physical_register(*reg, {piece.value_bits});
                    result.uses.push_back(fixed);
                    result.operands.push_back(register_operand(fixed));
                }
                break;
            }
            std::vector<machine::Instruction> code;
            std::vector<machine::Register> pieces;
            for (const auto& piece : layout->results.front().pieces) {
                auto part = wide_piece(*terminator.value, piece, terminator.location, code);
                if (piece.location.kind == LocationKind::Register && fpr_id(piece.location.reg))
                    part = argument_piece(register_operand(part), piece, part.mode.bits,
                                          false, terminator.location, code);
                pieces.push_back(part);
            }
            if (!place_result_pieces(pieces, layout->results.front().pieces,
                                     result, code)) {
                diagnostics_.error(terminator.location,
                                   "MIPS piecewise return does not match its ABI "
                                   "result pieces");
            }
            for (auto& instruction : code) prelude_.push_back(std::move(instruction));
            break;
        }
        if (terminator.value) {
            auto source_id = *terminator.value;
            const auto& returned = source_->values[source_id.value];
            const auto layout = own_interface_layout(current_);
            const ValuePiece* piece =
                layout && layout->results.size() == 1 &&
                        !layout->results.front().indirect &&
                        layout->results.front().pieces.size() == 1 &&
                        layout->results.front().pieces.front().location.kind ==
                            LocationKind::Register
                    ? &layout->results.front().pieces.front()
                    : nullptr;
            // Select each piece of a widened result from the source
            // and its extension.
            if (!piece && returned.kind == mir::ValueKind::Cast &&
                returned.operands.size() == 1 &&
                (returned.cast == mir::CastOperation::ZeroExtend ||
                 returned.cast == mir::CastOperation::SignExtend) &&
                type_bits(hir_, source_->values[
                                     returned.operands.front().value]
                                     .type) <
                    type_bits(hir_, returned.type)) {
                source_id = returned.operands.front();
                result.result_extension =
                    returned.cast == mir::CastOperation::ZeroExtend
                        ? machine::ExtensionKind::Zero
                        : machine::ExtensionKind::Sign;
            }
            auto source = piece ? promote(source_id, *piece, terminator.location)
                                : reg(source_id);
            // One register of the value's own bank carries the result: a
            // copy places it there, except a call's result, which keeps
            // its form so that the call may leave as a tail call.
            const auto bank = source.kind == machine::RegisterKind::Virtual &&
                    source.id < current_.virtual_register_classes.size()
                ? std::optional{current_.virtual_register_classes[source.id]}
                : std::nullopt;
            const auto physical = !piece || !bank ? std::nullopt
                : *bank == machine::VirtualRegisterClass::Integer
                    ? gpr_id(piece->location.reg)
                // MIPS I moves a doubleword between FPRs as two words.
                : *bank == machine::VirtualRegisterClass::Floating &&
                        (source.mode.bits <= 32 ||
                         subtarget_.has_feature(Feature::Mips2))
                    ? fpr_id(piece->location.reg)
                    : std::nullopt;
            // Nothing reads an undefined result. A return that names
            // the register would keep it live from the entry.
            const bool unread = physical && returned.kind == mir::ValueKind::Undefined;
            if (physical && !unread && (returned.kind != mir::ValueKind::Call ||
                                        returns_cells(hir_.function(current_.source)))) {
                const auto destination =
                    machine::Register::physical_register(*physical, source.mode);
                machine::Instruction copy;
                copy.kind = machine::InstructionKind::Copy;
                copy.location = terminator.location;
                copy.defs = {destination};
                copy.uses = {source};
                prelude_.push_back(std::move(copy));
                source = destination;
            }
            if (!unread) {
                result.operands.push_back(register_operand(source));
                result.uses.push_back(source);
            }
        }
        // A planned function returns its cells beside its result: the
        // block's copy-out, or an inout cell's initial word; an `out`
        // cell that the block leaves unassigned takes no register.
        if (const auto& entity = hir_.function(current_.source); returns_cells(entity)) {
            for (std::uint32_t index = 0; index < entity.parameters.size(); ++index) {
                const auto name = planned_output(entity, index);
                if (!name) continue;
                std::optional<machine::Register> cell;
                if (const auto found = block_cells_.find(index); found != block_cells_.end()) {
                    cell = reg(found->second);
                } else if (entity.parameters[index].mode == ParameterMode::InOut) {
                    for (const auto& [channel, parameter] : returned_channels_) {
                        if (parameter == index) cell = reg(mir::ValueId{channel});
                    }
                }
                const auto physical = gpr_id(*name);
                if (!cell || !physical) continue;
                const auto destination =
                    machine::Register::physical_register(*physical, cell->mode);
                machine::Instruction copy;
                copy.kind = machine::InstructionKind::Copy;
                copy.location = terminator.location;
                copy.defs = {destination};
                copy.uses = {*cell};
                prelude_.push_back(std::move(copy));
                result.uses.push_back(destination);
            }
        }
        break;
    case mir::TerminatorKind::Branch:
        result.kind = machine::InstructionKind::Branch;
        result.operands.push_back(
            block_operand({terminator.successors.front().value}));
        break;
    case mir::TerminatorKind::ConditionalBranch: {
        result.kind = machine::InstructionKind::ConditionalBranch;
        const auto& predicate = source_->values[terminator.value->value];
        if (encoded_branch(predicate)) {
            result = lower_machine_instruction(predicate);
            result.kind = machine::InstructionKind::ConditionalBranch;
            result.opcode = {};
            result.condition_predicate = Opcode::Machine;
            auto at = result.operands.begin() + 1;
            for (const auto successor : terminator.successors)
                at = std::next(result.operands.insert(at, block_operand({successor.value})));
        } else {
            const auto condition = reg(*terminator.value);
            result.operands.push_back(register_operand(condition));
            result.uses.push_back(condition);
            for (const auto successor : terminator.successors)
                result.operands.push_back(block_operand({successor.value}));
        }
        break;
    }
    case mir::TerminatorKind::IndirectBranch: {
        result.kind = machine::InstructionKind::IndirectBranch;
        const auto& address = source_->values[terminator.value->value];
        if (naked_ && terminator.successors.empty() && address.label) {
            const auto& label = hir_.labels.at(address.label->value);
            result.operands.emplace_back(machine::SymbolOperand{
                label.link_symbol, 0, true, std::nullopt, label.owner, label.id});
            break;
        }
        if (naked_ && terminator.successors.empty() &&
            address.kind == mir::ValueKind::FunctionAddress && address.callee) {
            const auto& callee = hir_.function(*address.callee);
            result.operands.emplace_back(machine::SymbolOperand{
                callee.link_symbol, 0, true, std::nullopt, callee.id});
            // The callee reads its arguments where the jump leaves them.
            if (const auto layout = entry_layout(hir_, subtarget_, options_, callee))
                for (const auto& argument : layout->call.arguments)
                    for (const auto& piece : argument.pieces)
                        if (const auto id = piece.location.kind == LocationKind::Register
                                                ? physical_register_id(piece.location.reg) : std::nullopt)
                            result.uses.push_back(machine::Register::physical_register(*id, {piece.value_bits}));
            break;
        }
        const auto destination = reg(*terminator.value);
        result.operands.push_back(register_operand(destination));
        result.uses.push_back(destination);
        for (const auto successor : terminator.successors) {
            result.operands.push_back(
                block_operand({successor.value}));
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
        result.kind = machine::InstructionKind::Unreachable;
        diagnostics_.error(terminator.location,
                           "managed MIR block has no terminator during MIPS selection");
        break;
    }
    if (terminator.kind == mir::TerminatorKind::Return && !tail && !naked_ &&
        hir::manual_interface(hir_.function(current_.source)))
        copy_manual_outputs(result, terminator.location);
    return result;
}

std::unordered_map<std::uint32_t, MachineLowerer::FloatingForm> MachineLowerer::select_floating_forms(
    const mir::ManagedFunction& source) {
    using enum mir::BinaryOperation;
    using mir::IntrinsicOperation;
    using mir::ValueKind;
    std::unordered_map<std::uint32_t, FloatingForm> replacements;
    const bool ee = subtarget_.has_feature(Feature::EeFpu) && subtarget_.has_feature(Feature::NonIeeeFloat);
    const bool contract = release6(subtarget_) && options_.register_allocation && floating_contraction(options_);
    const bool minmax = ee || (options_.finite_math_only && !options_.signed_zeros);
    if (naked_ || (!release6(subtarget_) && !ee) || !options_.machine_combine ||
        (!contract && !minmax) || options_.floating_environment.traps != 0 ||
        options_.floating_environment.behavior != floating::ExceptionBehavior::Ignore)
        return replacements;

    std::vector<unsigned> uses(source.values.size());
    for (const auto& value : source.values) {
        for (const auto operand : value.operands) ++uses[operand.value];
        for (const auto& incoming : value.incoming) ++uses[incoming.value.value];
        for (const auto& argument : value.call_arguments)
            if (argument.value) ++uses[argument.value->value];
    }
    for (const auto& block : source.blocks)
        if (block.terminator.value) ++uses[block.terminator.value->value];

    const auto& target = subtarget_.target();
    for (const auto& block : source.blocks) {
        std::unordered_set<std::uint32_t> available;
        for (const auto id : block.values) {
            const auto& value = source.values[id.value];
            if (value.kind == ValueKind::Call || value.kind == ValueKind::MachineInstruction ||
                value.effect_output) available.clear();
            if (!is_floating(hir_, value.type)) continue;
            const auto bits = type_bits(hir_, value.type);
            if (bits != 32 && bits != 64) continue;
            const auto form = [&](std::string_view operation) -> const InstructionEntry* {
                const auto name = "$::_" + std::string(operation) +
                    (operation == "abs" ? "" : bits == 32 ? "_s" : "_d");
                for (const auto* entry : find_instruction_forms(target, name))
                    if (entry->operands.front().value_bits == bits &&
                        !subtarget_.form_conflict(*entry)) return entry;
                return nullptr;
            };
            const auto replace = [&](const InstructionEntry& entry,
                                     std::vector<mir::ValueId> operands, bool absolute = false) {
                auto selected = value;
                selected.kind = ValueKind::MachineInstruction;
                selected.instruction_form = instruction_form_id(target, entry);
                selected.operands = std::move(operands);
                replacements.emplace(id.value, FloatingForm{std::move(selected), absolute});
            };
            const auto consumable = [&](mir::ValueId operand) {
                return uses[operand.value] == 1 && available.contains(operand.value);
            };
            if (contract && value.kind == ValueKind::Binary &&
                (value.binary == Add || value.binary == Subtract)) {
                const auto* entry = form(value.binary == Add ? "maddf" : "msubf");
                if (!entry) continue;
                for (const auto side : {1U, 0U}) {
                    if (side == 0 && value.binary == Subtract) break;
                    const auto input = value.operands[side];
                    const auto& multiply = source.values[input.value];
                    if (!consumable(input) || multiply.kind != ValueKind::Binary ||
                        multiply.binary != Multiply || multiply.type != value.type)
                        continue;
                    replace(*entry, {value.operands[1 - side], multiply.operands[0], multiply.operands[1]});
                    vanishing_values_.insert(input.value);
                    break;
                }
            } else if (minmax && value.kind == ValueKind::Intrinsic &&
                       (value.intrinsic == IntrinsicOperation::Fmin ||
                        value.intrinsic == IntrinsicOperation::Fmax)) {
                const bool min = value.intrinsic == IntrinsicOperation::Fmin;
                const auto fabs = [&](mir::ValueId operand) {
                    const auto& input = source.values[operand.value];
                    return consumable(operand) && input.kind == ValueKind::Intrinsic &&
                        input.intrinsic == IntrinsicOperation::Fabs;
                };
                if (std::ranges::all_of(value.operands, fabs)) {
                    if (const auto* entry = form(min ? "mina" : "maxa"); entry && form("abs")) {
                        const auto left = value.operands[0], right = value.operands[1];
                        replace(*entry, {source.values[left.value].operands.front(),
                                         source.values[right.value].operands.front()}, true);
                        vanishing_values_.insert(left.value);
                        vanishing_values_.insert(right.value);
                        continue;
                    }
                }
                if (const auto* entry = form(min ? "min" : "max")) replace(*entry, value.operands);
            } else {
                available.insert(id.value);
            }
        }
    }
    return replacements;
}

void MachineLowerer::lower_blocks(const mir::ManagedFunction& source) {
    const auto frame_addresses = mir::calls_with_live_frame_addresses(source, hir_);
    const auto hard_live = hard_liveness(source);
    const auto floating_forms = select_floating_forms(source);
    const mir::AccessAnalysis accesses(
        source, hir_, subtarget_.target(),
        inputs_ ? inputs_->effects : (group_->effects ? &*group_->effects : nullptr),
        machine::frame_slot_alias_roots(current_, source.slots.size()));
    const bool combine_frame = options_.combine_addresses && !naked_;
    const auto indexed = combine_frame && options_.delayed_branch
        ? accesses.indexed_frame_slots() : std::vector<bool>{};
    const auto counts = inputs_ ? inputs_->counts : mir::sample_block_counts(managed_, source, hir_);
    const auto predictions = mir::predict_branches(source, hir_);
    for (const auto& block : source.blocks) {
        block_cells_.clear();
        machine::Block target;
        target.id = {block.id.value};
        target.location = block.location;
        target.label = "mir.bb." + std::to_string(block.id.value);
        target.reachable = true;
        target.probes = block.probes;
        if (block.id.value < counts.size()) target.count = counts[block.id.value];
        target.prediction = predictions[block.id.value];
        for (const auto predecessor : block.predecessors) {
            target.predecessors.push_back({predecessor.value});
        }
        for (const auto successor : block.terminator.successors) {
            target.successors.push_back({successor.value});
        }
        if (debug_selection_) debug_selection_->begin_block(block, target);
        // The instructions selected for a value, which the next value
        // or the terminator follows.
        std::size_t first = 0;
        std::optional<mir::ValueId> previous;
        const auto selected = [&] {
            if (!debug_selection_) return;
            debug_selection_->mark(target.instructions, first, previous);
            if (previous) debug_selection_->after_value(*previous);
            first = target.instructions.size();
        };
        for (const auto value : block.values) {
            selected();
            previous = value;
            const auto& managed_value = source.values[value.value];
            if (managed_value.parameter_unused || managed_value.kind == mir::ValueKind::VoidValue ||
                managed_value.kind == mir::ValueKind::RecordPieces ||
                managed_value.kind == mir::ValueKind::RecordResultPiece ||
                returned_in_place(managed_value) || encoded_branch(managed_value))
                continue;
            // A returned cell's channel and copy-in vanish, and its
            // copy-out names the cell that the return delivers.
            if (vanishing_values_.contains(value.value) ||
                ((managed_value.kind == mir::ValueKind::LifetimeStart ||
                  managed_value.kind == mir::ValueKind::LifetimeEnd) &&
                 managed_value.slot && (vanishing_slots_.contains(managed_value.slot->value) ||
                   (!naked_ && hard_slots_.contains(managed_value.slot->value))))) {
                continue;
            }
            if (managed_value.kind == mir::ValueKind::PointerStore &&
                managed_value.operands.size() == 2) {
                if (const auto found =
                        returned_channels_.find(managed_value.operands.front().value);
                    found != returned_channels_.end()) {
                    block_cells_[found->second] = managed_value.operands[1];
                    continue;
                }
            }
            if (!target.instructions.empty() &&
                target.instructions.back().kind ==
                    machine::InstructionKind::Call &&
                target.instructions.back().must_tail &&
                managed_value.kind == mir::ValueKind::LifetimeEnd) {
                continue;
            }
            const auto selected_float = floating_forms.find(value.value);
            auto instruction = selected_float == floating_forms.end()
                ? lower_value(managed_value)
                : lower_machine_instruction(selected_float->second.instruction);
            if (selected_float != floating_forms.end() && selected_float->second.absolute) {
                const auto result = instruction.defs.front();
                const auto temp = create_integer_temporary(current_, result.mode, instruction.location, "minmax.abs");
                current_.virtual_register_classes[temp.id] = machine::VirtualRegisterClass::Floating;
                instruction.defs.front() = temp;
                instruction.operands[1] = register_operand(temp);
                prelude_.push_back(std::move(instruction));
                instruction = target_instruction(Opcode::FabsNative, managed_value.location);
                instruction.defs = {result};
                instruction.uses = {temp};
                instruction.operands = {register_operand(temp)};
            }
            if (instruction.kind == machine::InstructionKind::Call)
                instruction.may_access_frame = frame_addresses[value.value];
            if (!hard_live.empty()) protect_hard_registers(instruction, hard_live[value.value]);
            for (auto& before : prelude_) {
                before.inline_site = managed_value.inline_site;
                target.instructions.push_back(std::move(before));
            }
            prelude_.clear();
            // A one-instruction scalar access keeps what MIR knows of
            // the bytes it touches.
            if ((instruction.may_load || instruction.may_store) &&
                scalar_memory_access(instruction)) {
                instruction.memory = accesses.access(managed_value);
                if (instruction.may_load && options_.delayed_branch &&
                    options_.optimize_for == OptimizationGoal::Speed &&
                    instruction.memory && instruction.memory->address.index &&
                    instruction.memory->address.base == mir::MemoryAddress::Base::Object &&
                    instruction.defs.size() == 1) {
                    auto& memory = *instruction.memory;
                    const auto& object = hir_.object(hir::ObjectId{memory.address.id});
                    const auto width = (instruction.defs.front().mode.bits + 7U) / 8U;
                    memory.indexed_faultless = width && memory.size == width &&
                        !object.is_thread_local &&
                        mir::faultless_indexed_load(source, hir_, subtarget_.target(),
                                                    memory, width);
                }
                if (combine_frame) {
                    // A variable-index access keeps the base register.
                    // Let constant stores use it to fill delay slots.
                    if (const auto frame = accesses.frame_slot_access(managed_value);
                        frame && !(instruction.may_store && !indexed.empty() &&
                                   indexed[frame->slot.value])) {
                        const auto mode = instruction.may_store
                            ? instruction.uses.back().mode : instruction.defs.front().mode;
                        select_frame_access(instruction, {{frame->slot.value}, frame->offset, mode});
                    }
                }
            }
            if (const auto form = accesses.form_memory(managed_value); form && form->access)
                instruction.memory = *form->access;
            // A floating operation that may raise a trapped exception
            // runs only where the source runs it, and under `strict`
            // stays there even when unused.
            instruction.may_trap = mir::traps_where_speculated(
                managed_value, source, hir_, options_.floating_environment);
            if (mir::traps_in_place(managed_value, source, hir_,
                                    options_.floating_environment)) {
                instruction.has_side_effects = true;
            }
            instruction.inline_site = managed_value.inline_site;
            instruction.call_probe = managed_value.call_probe;
            instruction.probe_callee = managed_value.callee;
            target.instructions.push_back(std::move(instruction));
            for (auto& after : postlude_) {
                after.inline_site = managed_value.inline_site;
                target.instructions.push_back(std::move(after));
            }
            postlude_.clear();
        }
        selected();
        auto terminator = lower_terminator(block.terminator,
            !target.instructions.empty() && target.instructions.back().must_tail);
        for (auto& before : prelude_) {
            before.inline_site = block.terminator.inline_site;
            target.instructions.push_back(std::move(before));
        }
        prelude_.clear();
        target.instructions.push_back(std::move(terminator));
        if (debug_selection_) debug_selection_->mark(target.instructions, first);
        target.instructions.back().inline_site = block.terminator.inline_site;
        current_.blocks.push_back(std::move(target));
        current_.layout.push_back({block.id.value});
    }
}

} // namespace detail

} // namespace cross::mips
