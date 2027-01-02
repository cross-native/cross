// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_carry.hpp"
#include "middle/mir_lane_width.hpp"
#include "middle/mir_permutation.hpp"
#include "middle/mir_profile.hpp"
#include "middle/mir_transform.hpp"
#include "target/abi_lowering.hpp"
#include "target/assembly_format.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/floating_forms.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/lane_width.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/simd_selection.hpp"
#include "target/x86_64/target.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

namespace {

machine::Operand block_operand(machine::BlockId block) {
    return machine::BlockOperand{block};
}

machine::TargetOpcodeId binary_opcode(mir::BinaryOperation operation) {
    using mir::BinaryOperation;
    switch (operation) {
    case BinaryOperation::Add: return Opcode::Add;
    case BinaryOperation::Subtract: return Opcode::Sub;
    case BinaryOperation::Multiply: return Opcode::Mul;
    case BinaryOperation::SignedDivide: return Opcode::Sdiv;
    case BinaryOperation::UnsignedDivide: return Opcode::Udiv;
    case BinaryOperation::SignedRemainder: return Opcode::Srem;
    case BinaryOperation::UnsignedRemainder: return Opcode::Urem;
    case BinaryOperation::BitAnd: return Opcode::And;
    case BinaryOperation::BitOr: return Opcode::Or;
    case BinaryOperation::BitXor: return Opcode::Xor;
    case BinaryOperation::ShiftLeft: return Opcode::Shl;
    case BinaryOperation::ShiftRightArithmetic: return Opcode::ShrS;
    case BinaryOperation::ShiftRightLogical: return Opcode::ShrU;
    case BinaryOperation::RotateLeft: return Opcode::Rotl;
    case BinaryOperation::RotateRight: return Opcode::Rotr;
    case BinaryOperation::UnsignedMultiplyHigh: return Opcode::Mulhu;
    case BinaryOperation::SignedMultiplyHigh: return Opcode::Mulhs;
    case BinaryOperation::Equal: return Opcode::CmpEq;
    case BinaryOperation::NotEqual: return Opcode::CmpNe;
    case BinaryOperation::SignedLess: return Opcode::CmpSlt;
    case BinaryOperation::SignedLessEqual: return Opcode::CmpSle;
    case BinaryOperation::SignedGreater: return Opcode::CmpSgt;
    case BinaryOperation::SignedGreaterEqual: return Opcode::CmpSge;
    case BinaryOperation::UnsignedLess: return Opcode::CmpUlt;
    case BinaryOperation::UnsignedLessEqual: return Opcode::CmpUle;
    case BinaryOperation::UnsignedGreater: return Opcode::CmpUgt;
    case BinaryOperation::UnsignedGreaterEqual: return Opcode::CmpUge;
    }
    return Opcode::Invalid;
}

machine::TargetOpcodeId unary_opcode(mir::UnaryOperation operation) {
    switch (operation) {
    case mir::UnaryOperation::Negate: return Opcode::Neg;
    case mir::UnaryOperation::BitNot: return Opcode::Not;
    case mir::UnaryOperation::IsZero: return Opcode::Iszero;
    }
    return Opcode::Invalid;
}

machine::TargetOpcodeId cast_opcode(mir::CastOperation operation) {
    switch (operation) {
    case mir::CastOperation::SignExtend: return Opcode::Sext;
    case mir::CastOperation::ZeroExtend: return Opcode::Zext;
    case mir::CastOperation::Truncate: return Opcode::Trunc;
    case mir::CastOperation::Reinterpret: return Opcode::Reinterpret;
    case mir::CastOperation::FloatExtend: return Opcode::Fextend;
    case mir::CastOperation::FloatTruncate: return Opcode::Ftruncate;
    case mir::CastOperation::SignedIntegerToFloat: return Opcode::Sitofp;
    case mir::CastOperation::UnsignedIntegerToFloat: return Opcode::Uitofp;
    case mir::CastOperation::FloatToSignedInteger: return Opcode::Fptosi;
    case mir::CastOperation::FloatToUnsignedInteger: return Opcode::Fptoui;
    }
    return Opcode::Invalid;
}

machine::TargetOpcodeId atomic_opcode(mir::AtomicOperation operation) {
    switch (operation) {
    case mir::AtomicOperation::Load: return Opcode::AtomicLoad;
    case mir::AtomicOperation::Store: return Opcode::AtomicStore;
    case mir::AtomicOperation::Exchange: return Opcode::AtomicExchange;
    case mir::AtomicOperation::CompareExchange:
        return Opcode::AtomicCompareExchange;
    case mir::AtomicOperation::FetchAdd: return Opcode::AtomicFetchAdd;
    case mir::AtomicOperation::FetchSub: return Opcode::AtomicFetchSub;
    case mir::AtomicOperation::FetchAnd: return Opcode::AtomicFetchAnd;
    case mir::AtomicOperation::FetchXor: return Opcode::AtomicFetchXor;
    case mir::AtomicOperation::FetchOr: return Opcode::AtomicFetchOr;
    case mir::AtomicOperation::FetchUpdate:
        return Opcode::AtomicFetchUpdate;
    case mir::AtomicOperation::ThreadFence: return Opcode::AtomicThreadFence;
    case mir::AtomicOperation::SignalFence: return Opcode::AtomicSignalFence;
    }
    return Opcode::AtomicInvalid;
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

machine::TargetOpcodeId vector_binary_opcode(
    mir::BinaryOperation operation) {
    using mir::BinaryOperation;
    switch (operation) {
    case BinaryOperation::Add: return Opcode::Vadd;
    case BinaryOperation::Subtract: return Opcode::Vsub;
    case BinaryOperation::Multiply: return Opcode::Vmul;
    case BinaryOperation::SignedDivide: return Opcode::Vsdiv;
    case BinaryOperation::UnsignedDivide: return Opcode::Vudiv;
    case BinaryOperation::SignedRemainder: return Opcode::Vsrem;
    case BinaryOperation::UnsignedRemainder: return Opcode::Vurem;
    case BinaryOperation::BitAnd: return Opcode::Vand;
    case BinaryOperation::BitOr: return Opcode::Vor;
    case BinaryOperation::BitXor: return Opcode::Vxor;
    case BinaryOperation::ShiftLeft: return Opcode::Vshl;
    case BinaryOperation::ShiftRightArithmetic: return Opcode::VshrS;
    case BinaryOperation::ShiftRightLogical: return Opcode::VshrU;
    case BinaryOperation::RotateLeft:
    case BinaryOperation::RotateRight:
    case BinaryOperation::UnsignedMultiplyHigh:
    case BinaryOperation::SignedMultiplyHigh: return Opcode::Invalid;
    case BinaryOperation::Equal: return Opcode::VcmpEq;
    case BinaryOperation::NotEqual: return Opcode::VcmpNe;
    case BinaryOperation::SignedLess: return Opcode::VcmpSlt;
    case BinaryOperation::SignedLessEqual: return Opcode::VcmpSle;
    case BinaryOperation::SignedGreater: return Opcode::VcmpSgt;
    case BinaryOperation::SignedGreaterEqual: return Opcode::VcmpSge;
    case BinaryOperation::UnsignedLess: return Opcode::VcmpUlt;
    case BinaryOperation::UnsignedLessEqual: return Opcode::VcmpUle;
    case BinaryOperation::UnsignedGreater: return Opcode::VcmpUgt;
    case BinaryOperation::UnsignedGreaterEqual: return Opcode::VcmpUge;
    }
    return Opcode::Invalid;
}

} // namespace

bool MachineLowerer::floating_value(mir::ValueId value) const {
    return source_ && is_floating(hir_, source_->values[value.value].type);
}

machine::Operand MachineLowerer::vector_metadata(hir::TypeId type, std::optional<bool> sign) const {
    const auto& vector = hir_.type(type);
    const auto element = vector.element.value_or(type);
    const auto lane = hir_.type(element).builtin;
    const bool wide_integer = lane == BuiltinType::U128 || lane == BuiltinType::I128;
    const auto lanes = wide_integer ? 2U * vector.lanes : vector.lanes;
    const auto flags = static_cast<std::uint64_t>(lanes) |
                       (vector_is_floating(hir_, type) ? (1ULL << 32U)
                                                       : 0ULL);
    return immediate_operand(
        wide_integer ? 64U : type_bits(hir_, element), flags, machine::i128,
        !wide_integer && sign.value_or(is_signed_integer(hir_, element)));
}

// The lanes of a vector each lane of which is a constant: a splat or a
// lane insertion of constants, or lane-wise integer arithmetic of such
// vectors, as vectorized loops form their lane offsets.
std::optional<std::vector<machine::ImmediateOperand>>
MachineLowerer::constant_vector_lanes(mir::ValueId id, unsigned depth) const {
    if (const auto known = constant_lanes_.find(id.value); known != constant_lanes_.end()) return known->second;
    auto lanes = find_constant_lanes(id, depth);
    constant_lanes_.emplace(id.value, lanes);
    return lanes;
}

std::optional<std::vector<machine::ImmediateOperand>>
MachineLowerer::find_constant_lanes(mir::ValueId id, unsigned depth) const {
    using mir::ValueKind;
    if (depth > 256 || id.value >= source_->values.size()) {
        return std::nullopt;
    }
    const auto& value = source_->values[id.value];
    const auto& type = hir_.type(value.type);
    if (type.kind != hir::Type::Kind::Vector || type.scalable ||
        !type.element || type.lanes == 0) {
        return std::nullopt;
    }
    const auto bits = type_bits(hir_, *type.element);
    if (bits != 8 && bits != 16 && bits != 32 && bits != 64) {
        return std::nullopt;
    }
    const auto mask = bits == 64 ? ~std::uint64_t{0}
                                 : (std::uint64_t{1} << bits) - 1U;
    const auto mode =
        machine::IntegerMode{static_cast<std::uint16_t>(bits)};
    const auto lane = [&](mir::ValueId operand)
        -> std::optional<machine::ImmediateOperand> {
        const auto& scalar = source_->values[operand.value];
        if (scalar.kind != ValueKind::ConstantInteger &&
            scalar.kind != ValueKind::ConstantFloating) {
            return std::nullopt;
        }
        return machine::ImmediateOperand{scalar.integer & mask, 0, mode};
    };
    if (value.kind == ValueKind::Splat && value.operands.size() == 1) {
        const auto element = lane(value.operands.front());
        if (!element) return std::nullopt;
        return std::vector(type.lanes, *element);
    }
    if (value.kind == ValueKind::InsertElement &&
        value.operands.size() == 3) {
        auto lanes = constant_vector_lanes(value.operands[0], depth + 1U);
        const auto& index = source_->values[value.operands[1].value];
        const auto element = lane(value.operands[2]);
        if (!lanes || !element ||
            index.kind != ValueKind::ConstantInteger ||
            index.integer_high != 0 || index.integer >= lanes->size()) {
            return std::nullopt;
        }
        (*lanes)[index.integer] = *element;
        return lanes;
    }
    if (value.kind == ValueKind::Cast && value.operands.size() == 1 &&
        !vector_is_floating(hir_, value.type) &&
        !vector_is_floating(
            hir_, source_->values[value.operands.front().value].type) &&
        (value.cast == mir::CastOperation::ZeroExtend ||
         value.cast == mir::CastOperation::SignExtend ||
         value.cast == mir::CastOperation::Truncate ||
         value.cast == mir::CastOperation::Reinterpret)) {
        auto lanes = constant_vector_lanes(value.operands.front(),
                                           depth + 1U);
        if (!lanes || lanes->size() != type.lanes) return std::nullopt;
        for (auto& element : *lanes) {
            const auto from = element.mode.bits;
            if (value.cast == mir::CastOperation::SignExtend && from < 64 &&
                ((element.value >> (from - 1U)) & 1U) != 0) {
                element.value |= ~std::uint64_t{0} << from;
            }
            element.value &= mask;
            element.mode = mode;
        }
        return lanes;
    }
    if (value.kind != ValueKind::Binary || value.operands.size() != 2 ||
        vector_is_floating(hir_, value.type)) {
        return std::nullopt;
    }
    using mir::BinaryOperation;
    const auto operation = value.binary;
    if (operation != BinaryOperation::Add &&
        operation != BinaryOperation::Subtract &&
        operation != BinaryOperation::Multiply &&
        operation != BinaryOperation::BitAnd &&
        operation != BinaryOperation::BitOr &&
        operation != BinaryOperation::BitXor) {
        return std::nullopt;
    }
    auto left = constant_vector_lanes(value.operands[0], depth + 1U);
    const auto right =
        constant_vector_lanes(value.operands[1], depth + 1U);
    if (!left || !right || left->size() != right->size()) {
        return std::nullopt;
    }
    for (std::size_t index = 0; index < left->size(); ++index) {
        auto& result = (*left)[index].value;
        const auto other = (*right)[index].value;
        switch (operation) {
        case BinaryOperation::Add: result += other; break;
        case BinaryOperation::Subtract: result -= other; break;
        case BinaryOperation::Multiply: result *= other; break;
        case BinaryOperation::BitAnd: result &= other; break;
        case BinaryOperation::BitOr: result |= other; break;
        default: result ^= other; break;
        }
        result &= mask;
    }
    return left;
}

bool MachineLowerer::has_result(const mir::ManagedValue& value) const {
    if (is_void(hir_, value.type) || value.parameter_unused || value.register_record_result() ||
        value.kind == mir::ValueKind::RecordPieces) return false;
    // A call that delivers its record into a slot has no value.
    if ((value.kind == mir::ValueKind::Call || value.kind == mir::ValueKind::Parameter) &&
        value.slot) return false;
    return value.kind != mir::ValueKind::LifetimeStart &&
           value.kind != mir::ValueKind::LifetimeEnd &&
           value.kind != mir::ValueKind::Store &&
           value.kind != mir::ValueKind::GlobalStore;
}

machine::Register MachineLowerer::reg(mir::ValueId value) const {
    if (value.value >= value_registers_.size() ||
        !value_registers_[value.value]) {
        const auto location = source_ && value.value < source_->values.size()
            ? source_->values[value.value].location
            : current_.location;
        diagnostics_.error(
            location,
            "x86-64 lowering encountered a managed value without a "
            "machine result");
        const auto* recovery = find_register_view("rax");
        const auto mode = source_ && value.value < source_->values.size()
            ? mode_for(hir_, source_->values[value.value].type)
            : machine::i64;
        return machine::Register::physical_register(
            {recovery ? recovery->storage_id : 0U},
            mode.valid() ? mode : machine::i64);
    }
    return machine::Register::virtual_register(
        *value_registers_.at(value.value),
        current_.virtual_registers.at(value_registers_[value.value]->value));
}

machine::Instruction MachineLowerer::target_instruction(machine::TargetOpcodeId opcode,
                                        SourceLocation location) {
    machine::Instruction result;
    result.kind = machine::InstructionKind::Target;
    result.opcode = opcode;
    result.location = location;
    return result;
}

machine::Register MachineLowerer::scalar_temporary(machine::IntegerMode mode, SourceLocation location,
                                   machine::VirtualRegisterClass bank) {
    const machine::VirtualRegisterId id{
        static_cast<std::uint32_t>(current_.virtual_registers.size())};
    current_.virtual_registers.push_back(mode);
    current_.virtual_register_assignments.push_back(std::nullopt);
    current_.rematerialized_immediates.push_back(std::nullopt);
    current_.virtual_register_classes.push_back(bank);
    machine::StackSlot spill;
    spill.id = {static_cast<std::uint32_t>(current_.stack_slots.size())};
    spill.kind = machine::StackSlotKind::Spill;
    spill.size = mode_bytes(mode);
    spill.alignment = mode_alignment(mode);
    spill.location = location;
    spill.name = "$v" + std::to_string(id.value);
    spill.spill_for = id;
    current_.stack_slots.push_back(std::move(spill));
    return machine::Register::virtual_register(id, mode);
}

machine::Register MachineLowerer::integer_temporary(machine::IntegerMode mode, SourceLocation location) {
    return scalar_temporary(mode, location, machine::VirtualRegisterClass::Integer);
}

machine::Instruction MachineLowerer::lower_value(const mir::ManagedValue& value,
                                 std::optional<mir::FrameSlotAccess> frame,
                                 std::vector<machine::Instruction>& before) {
    using mir::ValueKind;
    if (value.kind == ValueKind::Undefined)
        return machine::implicit_def(reg(value.id), value.location);
    const bool address_result = value.kind == ValueKind::IndexedAddress || value.kind == ValueKind::Cast;
    const bool indirect = value.kind == ValueKind::PointerLoad || value.kind == ValueKind::PointerStore;
    if (options_.combine_addresses && (address_result || indirect || value.kind == ValueKind::IndexedLoad)) {
        const auto id = indirect ? value.operands.front() : value.id;
        const auto data = value.kind == ValueKind::PointerStore ? value.operands.back() : value.id;
        const auto type = source_->values[data.value].type;
        if (!is_aggregate(hir_, type) && !is_vector(hir_, type) && type_bits(hir_, type) <= 64) {
            if (const auto path = mir::object_offset(*source_, hir_, subtarget_, id, address_uses_)) {
                auto folded = value;
                folded.object = path->object;
                folded.operands.clear();
                if (address_result) folded.kind = ValueKind::GlobalAddress;
                else if (value.kind == ValueKind::PointerStore) {
                    folded.kind = ValueKind::GlobalStore;
                    folded.operands.push_back(data);
                } else folded.kind = ValueKind::GlobalLoad;
                auto result = lower_value(folded, {}, before);
                std::get<machine::SymbolOperand>(result.operands.front()).addend = path->bytes;
                return result;
            }
        }
    }
    if (software_float_returns_.contains(value.id.value)) {
        if (const auto words = select_composed_words(value, reg(value.id))) return *words;
    }
    if (value.kind == ValueKind::RecordFloatPair || value.kind == ValueKind::RecordFloatLane) {
        const bool pack = value.kind == ValueKind::RecordFloatPair;
        auto instruction = target_instruction(pack ? Opcode::FrecordPack : Opcode::FrecordLane,
                                              value.location);
        instruction.defs = {reg(value.id)};
        for (const auto input : value.operands) {
            instruction.uses.push_back(reg(input));
            instruction.operands.push_back(register_operand(reg(input)));
        }
        if (!pack) instruction.operands.push_back(immediate_operand(value.integer, 0, machine::i8));
        return instruction;
    }
    if (value.kind == ValueKind::Parameter) {
        auto instruction =
            target_instruction(is_aggregate(hir_, value.type)
                                   ? Opcode::AggregateParameter
                               : is_vector(hir_, value.type)
                                   ? Opcode::Vparameter
                               : is_floating(hir_, value.type)
                                   ? Opcode::Fparameter : Opcode::Parameter,
                               value.location);
        instruction.operands.push_back(
            immediate_operand(value.parameter_index, 0, machine::i32));
        instruction.parameter_byte_offset = value.parameter_byte_offset;
        instruction.parameter_address = value.parameter_address;
        instruction.parameter_memory = value.parameter_memory;
        instruction.may_load = value.parameter_memory;
        if (value.slot) {
            instruction.parameter_slot = machine::StackSlotId{value.slot->value};
            instruction.operands.push_back(stack_operand(*instruction.parameter_slot, machine::i8));
            instruction.may_store = true;
        } else instruction.defs.push_back(reg(value.id));
        // A manual out value has an observable incoming pointer even when
        // unread: the late return boundary copies its cell through it.
        instruction.has_side_effects = value.slot.has_value() ||
            (manual_plans_.find(current_.source) &&
            hir_.function(current_.source)
                    .parameters[value.parameter_index]
                    .mode != ParameterMode::In);
        return instruction;
    }
    if (value.kind == ValueKind::ConstantInteger) {
        auto instruction = target_instruction(Opcode::Constant, value.location);
        instruction.operands.push_back(immediate_operand(
            value.integer, value.integer_high, reg(value.id).mode));
        instruction.defs.push_back(reg(value.id));
        // Scalar constants emit directly into their allocated color; one
        // in a home may stage through RAX, which the allocator's scratch
        // audit keeps clear of live values. Only the two-register i128
        // path has an unconditional RAX scratch and must advertise it.
        if (reg(value.id).mode.bits > 64 || value.integer_high != 0) {
            if (const auto* scratch = find_register_view("rax")) {
                instruction.clobbers.push_back(
                    machine::Register::physical_register(
                        {scratch->storage_id}, machine::i64));
            }
        }
        return instruction;
    }
    if (value.kind == ValueKind::ConstantFloating) {
        auto instruction = target_instruction(Opcode::Fconstant, value.location);
        instruction.operands.push_back(immediate_operand(
            value.integer, value.integer_high, reg(value.id).mode));
        instruction.defs.push_back(reg(value.id));
        if (value.integer != 0 || value.integer_high != 0) {
            if (const auto* scratch = find_register_view("rax")) {
                instruction.clobbers.push_back(
                    machine::Register::physical_register(
                        {scratch->storage_id}, machine::i64));
            }
        }
        return instruction;
    }
    if (value.kind == ValueKind::VariadicState)
        return select_variadic_state(value);
    if (value.kind == ValueKind::LabelAddress) {
        const auto* label = value.label
            ? &hir_.labels.at(value.label->value)
            : nullptr;
        const bool symbolic = label &&
            (label->is_global || label->owner != source_->source);
        auto instruction = target_instruction(
            symbolic ? Opcode::GlobalAddress : Opcode::LabelAddress,
            value.location);
        if (symbolic) {
            const auto symbol = label->is_global ? label->link_symbol
                : hir::local_label_symbol(hir_, *label, assembly_local_prefix(subtarget_.object_format()));
            instruction.operands.push_back(machine::SymbolOperand{
                symbol, 0, true, std::nullopt, label->owner, label->id});
            instruction.defs.push_back(reg(value.id));
            declare_symbol_address_scratch(
                instruction, std::get<machine::SymbolOperand>(
                                 instruction.operands.front()));
            return instruction;
        }
        const auto found = std::find_if(
            source_->labels.begin(), source_->labels.end(),
            [&](const mir::ManagedLabel& binding) {
                return value.label && binding.label == *value.label;
            });
        if (found == source_->labels.end()) {
            diagnostics_.error(value.location,
                               "managed label address has no target block");
            return instruction;
        }
        instruction.operands.push_back(
            block_operand({found->block.value}));
        instruction.defs.push_back(reg(value.id));
        return instruction;
    }
    if (value.kind == ValueKind::SlotAddress && result_pointer_home_ &&
        source_->slots[value.slot->value].result) {
        // The caller's result storage is addressed through the hidden channel.
        const auto bits = own_result()->pieces.front().value_bits;
        if (bits != 64)
            return boundary_access(target_instruction(Opcode::AbiLoad, value.location),
                frame_address(*result_pointer_home_), reg(value.id), bits, true);
        auto instruction = target_instruction(Opcode::Load, value.location);
        instruction.operands.push_back(stack_operand(*result_pointer_home_, machine::i64));
        instruction.defs.push_back(reg(value.id));
        instruction.may_load = true;
        declare_home_staging(instruction);
        return instruction;
    }
    if (value.kind == ValueKind::SlotAddress) {
        auto instruction =
            target_instruction(Opcode::StackAddress, value.location);
        instruction.operands.push_back(
            stack_operand({value.slot->value}, machine::i64));
        instruction.defs.push_back(reg(value.id));
        return instruction;
    }
    if (value.kind == ValueKind::FunctionAddress) {
        auto instruction =
            target_instruction(Opcode::GlobalAddress, value.location);
        instruction.operands.push_back(
            machine::SymbolOperand{hir_.function(*value.callee).link_symbol,
                                   0, true, std::nullopt, value.callee});
        instruction.defs.push_back(reg(value.id));
        declare_symbol_address_scratch(
            instruction,
            std::get<machine::SymbolOperand>(instruction.operands.front()));
        return instruction;
    }
    if (value.kind == ValueKind::GlobalAddress) {
        auto instruction =
            target_instruction(Opcode::GlobalAddress, value.location);
        instruction.operands.push_back(machine::SymbolOperand{
            hir_.object(*value.object).link_symbol, 0, false,
            value.object});
        instruction.defs.push_back(reg(value.id));
        declare_symbol_address_scratch(
            instruction,
            std::get<machine::SymbolOperand>(instruction.operands.front()));
        return instruction;
    }
    if (value.kind == ValueKind::IndexedAddress) {
        auto instruction =
            target_instruction(Opcode::IndexedAddress, value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
        }
        const auto& pointer = hir_.type(value.type);
        const auto scale = pointer.pointee
                               ? std::max(1U, storage_size(
                                                 hir_, *pointer.pointee))
                               : 1U;
        instruction.operands.push_back(
            immediate_operand(scale, 0, machine::i64));
        instruction.defs.push_back(reg(value.id));
        // An index whose scale LEA cannot encode is scaled in RCX, with
        // a scale wider than 32 bits in RDX; home-resident operands and
        // results are staged through RAX and RCX.
        if (scale != 1 && scale != 2 && scale != 4 && scale != 8) {
            append_fixed_clobber(instruction, "rcx", machine::i64);
        }
        if (scale > static_cast<std::uint64_t>(
                        std::numeric_limits<std::int32_t>::max())) {
            append_fixed_clobber(instruction, "rdx", machine::i64);
        }
        declare_home_staging(instruction, {"rax", "rcx"});
        return instruction;
    }
    if (value.kind == ValueKind::ReturnAddress || value.kind == ValueKind::StackAddress) {
        auto instruction = target_instruction(value.kind == ValueKind::ReturnAddress
            ? Opcode::ReturnAddress : Opcode::ReadStackPointer, value.location);
        instruction.defs = {reg(value.id)};
        if (value.kind == ValueKind::StackAddress)
            instruction.uses = {manual_register(*find_register_view("rsp"), 64)};
        instruction.has_side_effects = true;
        append_fixed_clobber(instruction, "rax", machine::i64);
        return instruction;
    }
    if (value.kind == ValueKind::DynamicStackSave) {
        auto instruction =
            target_instruction(Opcode::StackSave, value.location);
        instruction.defs.push_back(reg(value.id));
        instruction.has_side_effects = true;
        return instruction;
    }
    if (value.kind == ValueKind::DynamicAlloca) {
        auto instruction =
            target_instruction(Opcode::StackAllocate, value.location);
        const auto bytes = reg(value.operands.front());
        instruction.operands.push_back(register_operand(bytes));
        instruction.operands.push_back(immediate_operand(
            value.integer, 0, machine::i64));
        instruction.operands.push_back(immediate_operand(
            value.integer_high, 0, machine::i64));
        instruction.operands.push_back(immediate_operand(
            value.memory_alignment, 0, machine::i64));
        instruction.uses.push_back(bytes);
        instruction.defs.push_back(reg(value.id));
        instruction.has_side_effects = true;
        append_fixed_clobber(instruction, "rax", machine::i64);
        // The probe loop alone needs more registers.
        if (!value.integer || value.integer > 4096) {
            append_fixed_clobber(instruction, "rcx", machine::i64);
            append_fixed_clobber(instruction, "rdx", machine::i64);
        }
        return instruction;
    }
    if (value.kind == ValueKind::DynamicStackRestore) {
        auto instruction =
            target_instruction(Opcode::StackRestore, value.location);
        const auto mark = reg(value.operands.front());
        instruction.operands.push_back(register_operand(mark));
        instruction.uses.push_back(mark);
        instruction.has_side_effects = true;
        return instruction;
    }
    if (value.kind == ValueKind::Phi) {
        auto instruction = target_instruction(register_vector(value.type)
                                                   ? Opcode::Vphi
                                               : is_floating(hir_, value.type) || scalar_vector_load(value)
                                                   ? Opcode::Fphi : Opcode::Phi,
                                               value.location);
        for (const auto& incoming : value.incoming) {
            instruction.operands.push_back(
                block_operand({incoming.predecessor.value}));
            instruction.operands.push_back(register_operand(reg(incoming.value)));
            instruction.uses.push_back(reg(incoming.value));
        }
        instruction.defs.push_back(reg(value.id));
        return instruction;
    }
    if (value.kind == ValueKind::LifetimeStart ||
        value.kind == ValueKind::LifetimeEnd) {
        auto instruction = target_instruction(
            value.kind == ValueKind::LifetimeStart
                ? Opcode::LifetimeStart : Opcode::LifetimeEnd,
            value.location);
        instruction.operands.push_back(stack_operand(
            {value.slot->value}, machine::i8));
        instruction.has_side_effects = true;
        return instruction;
    }
    if (frame) {
        const bool store = value.kind == ValueKind::PointerStore;
        const auto data = store ? value.operands.back() : value.id;
        const auto reg = this->reg(data);
        const auto type = source_->values[data.value].type;
        if (reg.mode.bits <= 64 && !is_aggregate(hir_, type) && !is_vector(hir_, type)) {
            const machine::StackSlotOperand address{{frame->slot.value}, frame->offset, reg.mode};
            if (store) {
                if (auto immediate = variadic_immediate_store(value, source_->values[data.value], address))
                    return std::move(*immediate);
            }
            auto instruction = target_instruction(store ? Opcode::FrameStore : Opcode::FrameLoad,
                                                  value.location);
            instruction.operands.push_back(address);
            instruction.may_load = !store;
            instruction.may_store = store;
            instruction.has_side_effects = store || value.is_volatile_access;
            if (store) {
                instruction.uses.push_back(reg);
                instruction.operands.push_back(register_operand(reg));
            } else {
                instruction.defs.push_back(reg);
            }
            if (is_floating(hir_, type)) append_fixed_clobber(instruction, "xmm0", machine::i128);
            else declare_home_staging(instruction);
            return instruction;
        }
    }
    if (value.kind == ValueKind::Load || (frame && value.kind != ValueKind::PointerStore)) {
        const auto& slot = source_->slots[(frame ? frame->slot : *value.slot).value];
        auto instruction = target_instruction(
            slot.physical_location
                ? Opcode::FixedLoad
                : scalar_vector_load(value) ? Opcode::Fload
                : is_aggregate(hir_, value.type)
                      ? Opcode::AggregateLoad
                : register_vector(value.type)
                      ? Opcode::Vload
                : is_floating(hir_, value.type)
                      ? Opcode::Fload : Opcode::Load,
            value.location);
        instruction.operands.push_back(machine::StackSlotOperand{
            {slot.id.value}, frame ? frame->offset : 0, reg(value.id).mode});
        instruction.defs.push_back(reg(value.id));
        instruction.may_load = !slot.physical_location;
        instruction.has_side_effects = value.is_volatile_access;
        if (instruction.opcode == Opcode::AggregateLoad)
            declare_record_copy_loop(instruction, value_size(hir_, value.type));
        if (instruction.opcode == Opcode::Load) declare_slot_staging(instruction, reg(value.id));
        return instruction;
    }
    if (value.kind == ValueKind::Store || (frame && value.kind == ValueKind::PointerStore)) {
        const auto& slot = source_->slots[(frame ? frame->slot : *value.slot).value];
        const auto data = value.operands.back();
        auto instruction = target_instruction(
            slot.physical_location
                ? Opcode::FixedStore
                : is_aggregate(hir_, source_->values[data.value].type)
                      ? Opcode::AggregateStore
                : scalar_vector_load(source_->values[data.value]) ? Opcode::Fstore
                : register_vector(source_->values[data.value].type)
                      ? Opcode::Vstore
                : floating_value(data) ? Opcode::Fstore : Opcode::Store,
            value.location);
        const auto source = reg(data);
        const machine::StackSlotOperand address{{slot.id.value}, frame ? frame->offset : 0, source.mode};
        if (instruction.opcode == Opcode::Store) {
            if (auto immediate = variadic_immediate_store(value, source_->values[data.value], address))
                return std::move(*immediate);
        }
        instruction.operands.push_back(address);
        instruction.operands.push_back(register_operand(source));
        instruction.uses.push_back(source);
        instruction.may_store = !slot.physical_location;
        instruction.has_side_effects = true;
        if (instruction.opcode == Opcode::AggregateStore)
            declare_record_copy_loop(instruction, value_size(hir_, source_->values[data.value].type));
        if (instruction.opcode == Opcode::Store) declare_slot_staging(instruction, source);
        return instruction;
    }
    if (value.kind == ValueKind::PointerLoad) {
        auto instruction = target_instruction(
            scalar_vector_load(value) ? Opcode::FpointerLoad :
            is_aggregate(hir_, value.type) ? Opcode::AggregatePointerLoad :
            register_vector(value.type) ? Opcode::VpointerLoad :
            is_floating(hir_, value.type) ? Opcode::FpointerLoad : Opcode::PointerLoad,
            value.location);
        const auto address = reg(value.operands.front());
        instruction.operands.push_back(register_operand(address));
        instruction.uses.push_back(address);
        instruction.defs.push_back(reg(value.id));
        instruction.may_load = true;
        instruction.has_side_effects = value.is_volatile_access;
        // Pointer-access expansion stages its address and some results
        // through fixed physical scratch. A live call result may occupy
        // any model-selected register, including those scratch locations.
        // A scalar access stages only a home-resident address or result.
        if (instruction.opcode == Opcode::VpointerLoad) {
            // A cast from a scalar stream does not increase its
            // alignment. Require an aligned vector object at the base.
            auto id = value.operands.front();
            while (source_->values[id.value].kind == ValueKind::Cast)
                id = source_->values[id.value].operands.front();
            const auto& base = source_->values[id.value];
            const auto element = hir_.type(base.type).pointee;
            instruction.may_be_unaligned = !element || !is_vector(hir_, *element) ||
                storage_alignment(hir_, *element) < 16 || storage_alignment(hir_, value.type) < 16 ||
                (value.memory_alignment && value.memory_alignment < 16) ||
                (base.kind != ValueKind::Parameter && base.kind != ValueKind::Load);
        }
        if (instruction.opcode == Opcode::AggregatePointerLoad) {
            append_fixed_clobber(instruction, "r10", machine::i64);
            const auto bytes = value_size(hir_, value.type);
            declare_record_copy_loop(instruction, bytes);
            if (bytes % 16U != 0) append_fixed_clobber(instruction, "rax", machine::i64);
            if (bytes >= 16U) append_fixed_clobber(instruction, "xmm0", machine::i128);
        } else {
            if (instruction.opcode == Opcode::VpointerLoad ||
                (instruction.opcode == Opcode::PointerLoad && reg(value.id).mode.bits > 64)) {
                append_fixed_clobber(instruction, "rax", machine::i64);
            } else {
                declare_home_staging(instruction);
            }
            if (instruction.opcode == Opcode::PointerLoad && reg(value.id).mode.bits > 64) {
                append_fixed_clobber(instruction, "rdx", machine::i64);
                append_fixed_clobber(instruction, "rcx", machine::i64);
            } else if (instruction.opcode == Opcode::VpointerLoad ||
                       (instruction.opcode == Opcode::FpointerLoad && reg(value.id).mode.bits != 80)) {
                append_fixed_clobber(instruction, "xmm0", machine::i128);
            }
        }
        return instruction;
    }
    if (value.kind == ValueKind::PointerStore) {
        const auto address = reg(value.operands[0]);
        const auto source = reg(value.operands[1]);
        auto instruction = target_instruction(
            is_aggregate(hir_, source_->values[value.operands[1].value].type)
                ? Opcode::AggregatePointerStore
            : scalar_vector_load(source_->values[value.operands[1].value]) ? Opcode::FpointerStore
            : register_vector(source_->values[value.operands[1].value].type)
                ? Opcode::VpointerStore
            : floating_value(value.operands[1]) ? Opcode::FpointerStore
                                               : Opcode::PointerStore,
            value.location);
        instruction.operands.push_back(register_operand(address));
        instruction.operands.push_back(register_operand(source));
        instruction.uses = {address, source};
        instruction.may_store = true;
        instruction.has_side_effects = true;
        // A scalar store stages a home-resident address through RAX and
        // a home-resident value through RCX.
        if (instruction.opcode == Opcode::AggregatePointerStore)
            declare_record_copy_loop(instruction, value_size(hir_, source_->values[value.operands[1].value].type));
        if (instruction.opcode == Opcode::PointerStore)
            declare_home_staging(instruction, {"rax", "rcx"});
        if (instruction.opcode == Opcode::FpointerStore)
            declare_home_staging(instruction);
        return instruction;
    }
    if (value.kind == ValueKind::IndexedLoad) {
        auto instruction =
            target_instruction(scalar_vector_load(value) ? Opcode::FindexedLoad : register_vector(value.type)
                                   ? Opcode::VindexedLoad
                               : is_floating(hir_, value.type)
                                   ? Opcode::FindexedLoad : Opcode::IndexedLoad,
                               value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
        }
        const auto& pointer = hir_.type(
            source_->values[value.operands.front().value].type);
        const auto scale = pointer.pointee
            ? std::max(1U, storage_size(hir_, *pointer.pointee))
            : 1U;
        instruction.operands.push_back(
            immediate_operand(scale, 0, machine::i64));
        instruction.defs.push_back(reg(value.id));
        instruction.may_load = true;
        instruction.has_side_effects = value.is_volatile_access;
        // A scale the addressing mode cannot encode is applied in RCX.
        if (scale != 1 && scale != 2 && scale != 4 && scale != 8) {
            append_fixed_clobber(instruction, "rcx", machine::i64);
        }
        declare_home_staging(instruction, {"rax", "rcx"});
        return instruction;
    }
    if (value.kind == ValueKind::GlobalLoad) {
        auto instruction =
            target_instruction(scalar_vector_load(value) ? Opcode::FglobalLoad
                               : is_aggregate(hir_, value.type)
                                   ? Opcode::AggregateGlobalLoad
                               : register_vector(value.type)
                                   ? Opcode::VglobalLoad
                               : is_floating(hir_, value.type)
                                   ? Opcode::FglobalLoad : Opcode::GlobalLoad,
                               value.location);
        instruction.operands.push_back(machine::SymbolOperand{
            hir_.object(*value.object).link_symbol, 0, false,
            value.object});
        instruction.defs.push_back(reg(value.id));
        instruction.may_load = true;
        instruction.has_side_effects = value.is_volatile_access;
        declare_symbol_access_scratch(
            instruction,
            std::get<machine::SymbolOperand>(instruction.operands.front()));
        // A scalar value in a register is loaded there directly; the
        // emitter stages a home-resident or 128-bit one through fixed
        // scratch.
        if (instruction.opcode == Opcode::AggregateGlobalLoad)
            declare_record_copy_loop(instruction, value_size(hir_, value.type));
        if (instruction.opcode == Opcode::GlobalLoad) {
            if (reg(value.id).mode.bits > 64) {
                append_fixed_clobber(instruction, "rax", machine::i64);
                append_fixed_clobber(instruction, "rdx", machine::i64);
            } else {
                declare_home_staging(instruction);
            }
        } else if (instruction.opcode == Opcode::FglobalLoad && reg(value.id).mode.bits != 80) {
            append_fixed_clobber(instruction, "xmm0", machine::i128);
        }
        return instruction;
    }
    if (value.kind == ValueKind::GlobalStore) {
        auto instruction =
            target_instruction(is_aggregate(
                                   hir_, source_->values[
                                             value.operands.front().value].type)
                                   ? Opcode::AggregateGlobalStore
                               : scalar_vector_load(source_->values[value.operands.front().value])
                                   ? Opcode::FglobalStore
                               : register_vector(source_->values[value.operands.front().value].type)
                                   ? Opcode::VglobalStore
                               : floating_value(value.operands.front())
                                   ? Opcode::FglobalStore : Opcode::GlobalStore,
                               value.location);
        const auto source = reg(value.operands.front());
        instruction.operands.push_back(machine::SymbolOperand{
            hir_.object(*value.object).link_symbol, 0, false,
            value.object});
        instruction.operands.push_back(register_operand(source));
        instruction.uses.push_back(source);
        instruction.may_store = true;
        instruction.has_side_effects = true;
        declare_symbol_access_scratch(
            instruction,
            std::get<machine::SymbolOperand>(instruction.operands.front()));
        if (instruction.opcode == Opcode::AggregateGlobalStore)
            declare_record_copy_loop(instruction, value_size(hir_, source_->values[value.operands.front().value].type));
        if (instruction.opcode == Opcode::GlobalStore) {
            if (source.mode.bits > 64) {
                append_fixed_clobber(instruction, "rax", machine::i64);
                append_fixed_clobber(instruction, "rdx", machine::i64);
            } else {
                declare_home_staging(instruction);
            }
        } else if (instruction.opcode == Opcode::FglobalStore && source.mode.bits != 80) {
            append_fixed_clobber(instruction, "xmm0", machine::i128);
        }
        return instruction;
    }
    if (value.kind == ValueKind::Atomic) {
        auto instruction =
            target_instruction(atomic_opcode(value.atomic),
                               value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
        }
        unsigned bits{};
        bool floating{};
        bool signed_integer{};
        if (!value.operands.empty()) {
            const auto& pointer = hir_.type(
                source_->values[value.operands.front().value].type);
            if (pointer.kind == hir::Type::Kind::Pointer &&
                pointer.pointee) {
                bits = type_bits(hir_, *pointer.pointee);
                floating = is_floating(hir_, *pointer.pointee);
                signed_integer =
                    is_signed_integer(hir_, *pointer.pointee);
            }
        }
        // TSO needs only the indivisible move for these orders. Use
        // ordinary address selection, retaining an ordered access even
        // if its result is unused or the source type is not volatile.
        const bool load = value.atomic == mir::AtomicOperation::Load;
        const bool store = value.atomic == mir::AtomicOperation::Store &&
            value.memory_order != mir::MemoryOrder::SeqCst;
        if ((load || store) && (bits == 8 || bits == 16 || bits == 32 || bits == 64)) {
            auto access = value;
            access.kind = load ? ValueKind::PointerLoad : ValueKind::PointerStore;
            access.is_volatile_access = true;
            auto move = lower_value(access, {}, before);
            move.is_volatile_access = true;
            return move;
        }
        if (bits == 128) {
            for (const auto name : {"rax", "rdx", "rbx", "rcx", "r10", "r11"})
                append_fixed_clobber(instruction, name, machine::i64);
        }
        const auto flags =
            static_cast<std::uint64_t>(value.memory_order) |
            (static_cast<std::uint64_t>(value.failure_order) << 8U) |
            (floating ? (1ULL << 16U) : 0ULL) |
            (static_cast<std::uint64_t>(value.binary) << 24U);
        instruction.operands.push_back(
            // This is target metadata, encoded in the same low/high pair
            // used by vector-selection metadata.  Keep the carrier wide
            // enough for both halves so the generic immediate verifier
            // does not interpret the flags as bits outside an i64 value.
            immediate_operand(bits, flags, machine::i128,
                              signed_integer));
        if (has_result(value)) instruction.defs.push_back(reg(value.id));
        instruction.may_load =
            value.atomic != mir::AtomicOperation::Store &&
            value.atomic != mir::AtomicOperation::SignalFence;
        instruction.may_store =
            value.atomic != mir::AtomicOperation::Load &&
            value.atomic != mir::AtomicOperation::SignalFence;
        instruction.has_side_effects = true;
        return instruction;
    }
    if (value.kind == ValueKind::Call) {
        machine::Instruction instruction;
        instruction.kind = machine::InstructionKind::Call;
        instruction.location = value.location;
        const auto callee =
            *hir::call_signature(hir_, value.callee, value.call_signature);
        instruction.direct_callee = value.callee;
        if (options_.debug_info && options_.debug_info->variables) instruction.debug_call = value.id;
        instruction.call_signature = value.call_signature;
        instruction.must_tail = value.must_tail;
        instruction.noreturn_call = value.callee && hir_.function(*value.callee).noreturn();
        if (value.callee && hir_.function(*value.callee).returns_twice())
            current_.calls_returns_twice = true;
        if (value.callee) {
            instruction.operands.push_back(machine::SymbolOperand{
                hir_.function(*value.callee).link_symbol, 0, true,
                std::nullopt});
        } else {
            const auto target = reg(value.operands.front());
            instruction.operands.push_back(register_operand(target));
            instruction.uses.push_back(target);
        }
        const bool memory_arguments = std::any_of(
            value.call_arguments.begin(), value.call_arguments.end(),
            [](const mir::CallArgument& argument) { return argument.in_memory; });
        for (const auto& argument : value.call_arguments) {
            instruction.call_argument_types.push_back(argument.type);
            if (memory_arguments) {
                instruction.call_memory_alignments.push_back(static_cast<std::uint16_t>(
                    !argument.in_memory ? 0U
                    : argument.memory_alignment != 0 ? argument.memory_alignment
                    : std::max<unsigned>(1, static_cast<unsigned>(hir::natural_alignment(
                          hir_, argument.type, x86_64_target()).value_or(1)))));
            }
            if (argument.value) {
                const auto source = reg(*argument.value);
                instruction.operands.push_back(register_operand(source));
                instruction.uses.push_back(source);
            } else {
                instruction.operands.push_back(
                    stack_operand({argument.cell->value}, machine::i64));
            }
        }
        if (has_result(value)) instruction.defs.push_back(reg(value.id));
        if (value.slot) instruction.result_slot = record_slot(*value.slot);
        std::unordered_set<std::uint16_t> seen_clobbers;
        const auto append_clobbers =
            [&](const std::vector<std::string>& names) {
                for (const auto& name : names) {
                    const auto* view = find_register_view(name);
                    if (!view ||
                        !seen_clobbers.insert(view->storage_id).second) {
                        continue;
                    }
                    instruction.clobbers.push_back(
                        machine::Register::physical_register(
                            {view->storage_id},
                            {static_cast<std::uint16_t>(
                                view->register_class == RegisterClass::simd
                                    ? (subtarget_.has_feature(Feature::Avx) ? 512U : 128U)
                                    : view->zero_extends_storage_on_write ? 64U
                                    : unsigned(view->bits) + view->bit_offset)}));
                }
            };
        if (const auto* dynamic = value.callee
                                      ? dynamic_plans_.find(*value.callee)
                                      : nullptr) {
            append_clobbers(dynamic->clobbers);
        } else if (const auto* abi = abi_model(callee.abi)) {
            append_clobbers(abi->call_clobbers);
        }
        append_clobbers(callee.clobbers);
        if (const auto* manual =
                manual_plans_.find(value.callee, value.call_signature)) {
            append_clobbers(manual_call_registers(*manual));
        }
        const auto preserved = call_preserved_ranges(hir_, dynamic_plans_, instruction);
        for (const auto* view : canonical_register_views()) {
            const auto range = preserved[view->storage_id];
            const auto bits = view->register_class == RegisterClass::simd ? 512U : 64U;
            if (range.begin == 0 && range.end != 0 && range.end < bits) {
                instruction.call_preserved_views.push_back(
                    machine::Register::physical_register({view->storage_id},
                        {static_cast<std::uint16_t>(range.end)}));
            } else if ((range.begin != 0 || range.end == 0) &&
                       !seen_clobbers.contains(view->storage_id)) {
                instruction.clobbers.push_back(machine::Register::physical_register(
                    {view->storage_id}, {static_cast<std::uint16_t>(range.begin ? range.begin : bits)}));
            }
        }
        instruction.has_side_effects = true;
        return instruction;
    }
    if (value.kind == ValueKind::PatchValue) {
        auto instruction = target_instruction(Opcode::Patch, value.location);
        const auto target = reg(value.id);
        if (value.rare->patch_initial_address) {
            const auto& address = *value.rare->patch_initial_address;
            machine::SymbolOperand symbol;
            symbol.addend = address.addend;
            if (address.kind == data::AddressKind::Object) {
                const auto& object = hir_.object(*address.object);
                symbol.name = object.link_symbol;
                symbol.object = object.id;
            } else if (address.kind == data::AddressKind::Function) {
                const auto& function = hir_.function(*address.function);
                symbol.name = function.link_symbol;
                symbol.is_function = true;
                symbol.function = function.id;
            } else {
                const auto& label = hir_.labels.at(address.label->value);
                symbol.name = label.link_symbol;
                symbol.is_function = true;
                symbol.function = label.owner;
            }
            instruction.operands.push_back(std::move(symbol));
        } else {
            instruction.operands.push_back(immediate_operand(
                value.integer, value.integer_high, target.mode));
        }
        instruction.defs.push_back(target);
        instruction.patch =
            machine::PatchSite{value.rare->patch_id, target.mode.bits,
                               value.rare->patch_sink};
        // Both the immediate materializer and a shared-cell read publish
        // through RAX before storing their virtual result. Loop-carried
        // values and custom ABI results may otherwise remain live there.
        if (!hir_.function(current_.source).naked) append_fixed_clobber(instruction, "rax", machine::i64);
        instruction.has_side_effects = true;
        return instruction;
    }
    if (value.kind == ValueKind::MachineInstruction) {
        const auto& form = instruction_form(subtarget_.target(), value.instruction_form);
        if (hir_.function(current_.source).naked) {
            auto op = target_instruction(Opcode::Builtin, value.location);
            op.has_side_effects = true;
            op.is_volatile_access = value.is_volatile_access;
            const auto& fields = value.rare->fixed_operands;
            const auto& views = subtarget_.target().registers;
            op.fixed_form = machine::Instruction::FixedForm{&form, fields};
            const auto physical = [](const RegisterEntry& view) {
                const auto* reg = find_register_view(view.name);
                return machine::Register::physical_register({reg->storage_id}, {reg->bits});
            };
            std::size_t input{};
            for (std::size_t i = 0; i < fields.size(); ++i) {
                const auto& field = fields[i];
                const auto& spec = form.operands[i];
                const bool read = spec.role != InstructionOperandRole::Output;
                const bool write = spec.role != InstructionOperandRole::Input;
                if (field.memory) {
                    op.may_load |= read;
                    op.may_store |= write;
                    op.uses.push_back(physical(views[*field.reg]));
                    if (field.index) op.uses.push_back(physical(views[*field.index]));
                } else if (field.reg) {
                    if (form.assembly_mask_operand == i && views[*field.reg].storage == "k0")
                        diagnostics_.error(value.location, "explicit EVEX writemask must use k1-k7; k0 means no mask");
                    if (read) op.uses.push_back(physical(views[*field.reg]));
                    if (write) op.defs.push_back(physical(views[*field.reg]));
                } else if (spec.allow_immediate) {
                    const auto& source = source_->values[value.operands[input++].value];
                    if (source.kind == ValueKind::PatchValue) {
                        auto patch = lower_value(source, {}, before);
                        patch.defs = op.defs;
                        return patch;
                    } else if (source.kind != ValueKind::ConstantInteger) {
                        diagnostics_.error(source.location, "instruction requires a constant immediate");
                    }
                    op.operands.push_back(immediate_operand(source.integer, source.integer_high,
                        {static_cast<std::uint16_t>(spec.immediate_bits)}, spec.immediate_signed));
                }
            }
            const auto implicit = [&](std::string_view name, auto& list) {
                if (name == "flags")
                    list.push_back(machine::Register::physical_register(flags_storage, machine::i64));
                else if (const auto* reg = find_register(subtarget_.target(), name))
                    list.push_back(physical(*reg));
            };
            for (const auto name : form.implicit_reads) implicit(name, op.uses);
            for (const auto name : form.implicit_writes) implicit(name, op.defs);
            return op;
        }
        if (form.name == "$::_crc32" && form.operands.size() == 2 &&
            form.operands[0].register_bits == 32 && form.operands[1].register_bits == 8 &&
            !subtarget_.form_conflict(form)) {
            auto instruction = target_instruction(Opcode::CrcByte, value.location);
            instruction.defs = {reg(value.id)};
            instruction.uses = {reg(value.operands[0]), reg(value.operands[1])};
            for (const auto use : instruction.uses) instruction.operands.push_back(register_operand(use));
            append_fixed_clobber(instruction, "rax", machine::i64);
            append_fixed_clobber(instruction, "r11", machine::i64);
            return instruction;
        }
        diagnostics_.error(
            value.location,
            "target instruction '" +
                std::string(instruction_form(subtarget_.target(),
                                             value.instruction_form)
                                .name) +
                "' is only available in a naked function on x86-64");
        auto instruction =
            target_instruction(Opcode::IntrinsicNoop, value.location);
        instruction.has_side_effects = true;
        return instruction;
    }
    if (mir::is_permutation(value)) return lower_permutation(value, before);
    if (value.kind == ValueKind::Intrinsic && value.intrinsic == mir::IntrinsicOperation::PackMask) {
        auto instruction = target_instruction(Opcode::VpackMask, value.location);
        const auto id = value.operands.front();
        instruction.uses.push_back(reg(id));
        instruction.operands.push_back(register_operand(reg(id)));
        instruction.operands.push_back(vector_metadata(source_->values[id.value].type));
        instruction.defs.push_back(reg(value.id));
        append_fixed_clobber(instruction, "xmm0", machine::i128);
        append_fixed_clobber(instruction, "rax", machine::i64);
        return instruction;
    }
    if (value.kind == ValueKind::Intrinsic && mir::lane_width_intrinsic(value.intrinsic)) {
        const auto& type = hir_.type(value.type);
        const auto bits = type_bits(hir_, *type.element);
        const auto width = type_bits(hir_, value.type);
        const auto& rhs = source_->values[value.operands.back().value];
        std::optional<std::uint64_t> factor;
        if (rhs.kind == ValueKind::Splat) {
            const auto& lane = source_->values[rhs.operands.front().value];
            if (lane.kind == ValueKind::ConstantInteger) factor = lane.integer;
        }
        const auto plan = lane_width_steps(subtarget_, {mir::lane_cost(value.intrinsic), bits, width,
                                                      false, false, false, factor, false, {},
                                                      static_cast<unsigned>(value.integer)},
                                           local_packs_.contains(value.id.value));
        return lower_lane_steps(value, before, plan);
    }
    if (value.kind == ValueKind::Intrinsic && value.intrinsic == mir::IntrinsicOperation::MaskedStore) {
        auto instruction = target_instruction(Opcode::VmaskedStore, value.location);
        for (auto id : value.operands) {
            const auto input = reg(id);
            instruction.uses.push_back(input);
            instruction.operands.push_back(register_operand(input));
        }
        instruction.operands.push_back(vector_metadata(source_->values[value.operands[1].value].type));
        instruction.may_store = true;
        instruction.has_side_effects = true;
        return instruction;
    }
    if (value.kind == ValueKind::Intrinsic && mir::packed_integer_intrinsic(value.intrinsic)) {
        using I = mir::IntrinsicOperation;
        const auto op = value.intrinsic == I::ByteSum ? Opcode::VsumBytes :
                        value.intrinsic == I::ByteDistanceSum ? Opcode::Vsad :
                        value.intrinsic == I::EqualByteCount ? Opcode::VcountBytes :
                        value.intrinsic == I::SignedPairProducts ? Opcode::VdotPairs :
                        value.intrinsic == I::SignedFractionalMultiply ? Opcode::Vfraction :
                        value.intrinsic == I::UnsignedRoundedAverage ? Opcode::Vaverage :
                        value.intrinsic == I::UnsignedSaturatingAdd ? Opcode::VsaturatingAdd : Opcode::VabsDiff;
        auto instruction = target_instruction(op, value.location);
        if (op == Opcode::VsumBytes || op == Opcode::VcountBytes)
            append_fixed_clobber(instruction, "xmm1", machine::i128);
        if (op == Opcode::VabsDiff || op == Opcode::Vfraction || op == Opcode::VcountBytes)
            append_fixed_clobber(instruction, "xmm2", machine::i128);
        for (auto id : value.operands) {
            const auto input = reg(id);
            instruction.uses.push_back(input);
            instruction.operands.push_back(register_operand(input));
        }
        instruction.operands.push_back(vector_metadata(value.type));
        instruction.defs.push_back(reg(value.id));
        return instruction;
    }
    if (value.kind == ValueKind::Intrinsic &&
        mir::floating_intrinsic_operation(value.intrinsic)) {
        using mir::IntrinsicOperation;
        const auto operation = value.intrinsic;
        auto instruction = target_instruction(
            operation == IntrinsicOperation::Sqrt ? Opcode::Fsqrt
            : operation == IntrinsicOperation::Fabs ? Opcode::Fabs
            : operation == IntrinsicOperation::Copysign ? Opcode::Fcopysign
            : operation == IntrinsicOperation::Fmin ? Opcode::Fmin
                                                    : Opcode::Fmax,
            value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
        }
        const auto target = reg(value.id);
        instruction.defs.push_back(target);
        // Scalar forms build masks in RAX and compute in XMM0-XMM2.
        if (target.mode.bits <= 64) {
            append_fixed_clobber(instruction, "rax", machine::i64);
            for (const auto name : {"xmm0", "xmm1", "xmm2"})
                append_fixed_clobber(instruction, name, machine::i128);
        }
        return instruction;
    }
    if (value.kind == ValueKind::Intrinsic &&
        mir::bit_intrinsic_operation(value.intrinsic)) {
        using mir::IntrinsicOperation;
        auto instruction = target_instruction(
            value.intrinsic == IntrinsicOperation::Clz ? Opcode::Clz
            : value.intrinsic == IntrinsicOperation::Ctz ? Opcode::Ctz
            : value.intrinsic == IntrinsicOperation::Popcount
                ? Opcode::Popcount : Opcode::Bswap,
            value.location);
        const auto source = reg(value.operands.front());
        instruction.operands.push_back(register_operand(source));
        instruction.uses.push_back(source);
        instruction.defs.push_back(reg(value.id));
        return instruction;
    }
    if (value.kind == ValueKind::Intrinsic &&
        (value.intrinsic == mir::IntrinsicOperation::Memcpy ||
         value.intrinsic == mir::IntrinsicOperation::Memset)) {
        const bool copy = value.intrinsic == mir::IntrinsicOperation::Memcpy;
        auto instruction = target_instruction(
            copy ? Opcode::MemoryCopy : Opcode::MemoryFill, value.location);
        for (const auto operand : value.operands) {
            const auto input = reg(operand);
            instruction.uses.push_back(input);
            instruction.operands.push_back(register_operand(input));
        }
        instruction.may_load = copy;
        instruction.may_store = instruction.has_side_effects = true;
        return instruction;
    }
    if (value.kind == ValueKind::Intrinsic) {
        auto instruction = target_instruction(
            value.intrinsic == mir::IntrinsicOperation::Expect
                ? Opcode::Expect
            : value.intrinsic == mir::IntrinsicOperation::MachineNop
                ? Opcode::Nop
                : Opcode::IntrinsicNoop,
            value.location);
        if (value.intrinsic == mir::IntrinsicOperation::Expect) {
            const auto source = reg(value.operands.front());
            instruction.operands.push_back(register_operand(source));
            instruction.operands.push_back(immediate_operand(
                value.integer, value.integer_high, source.mode));
            instruction.uses.push_back(source);
            instruction.defs.push_back(reg(value.id));
        } else {
            instruction.has_side_effects = true;
        }
        return instruction;
    }
    if (value.kind == ValueKind::Unary) {
        const auto source_type =
            source_->values[value.operands.front().value].type;
        auto instruction = target_instruction(
            is_vector(hir_, source_type)
                ? (value.unary == mir::UnaryOperation::Negate
                       ? Opcode::Vneg
                   : value.unary == mir::UnaryOperation::BitNot
                       ? Opcode::Vnot : Opcode::Viszero)
            : floating_value(value.operands.front())
                ? (value.unary == mir::UnaryOperation::Negate ? Opcode::Fneg
                                                                : Opcode::Fiszero)
                : unary_opcode(value.unary), value.location);
        const auto source = reg(value.operands.front());
        instruction.operands.push_back(register_operand(source));
        if (is_vector(hir_, source_type)) {
            instruction.operands.push_back(
                vector_metadata(source_type));
        }
        instruction.uses.push_back(source);
        instruction.defs.push_back(reg(value.id));
        if (instruction.opcode == Opcode::Vnot ||
            (instruction.opcode == Opcode::Vneg && !vector_is_floating(hir_, source_type)))
            append_fixed_clobber(instruction, "xmm2", machine::i128);
        if (instruction.opcode == Opcode::Fneg && source.mode.bits <= 64) {
            // The scalar sign mask is materialized in RAX and moved into
            // XMM1 before the exclusive or.
            append_fixed_clobber(instruction, "rax", machine::i64);
            append_fixed_clobber(instruction, "xmm1", machine::i128);
        } else if (instruction.opcode == Opcode::Fiszero) {
            // Every floating zero test combines its condition byte with
            // a parity term staged in %dl.  The scalar form additionally
            // zeroes XMM1 as the comparison operand.
            append_fixed_clobber(instruction, "rdx", machine::i64);
            if (source.mode.bits <= 64) {
                append_fixed_clobber(instruction, "xmm1", machine::i128);
            }
        }
        return instruction;
    }
    // A vector of constant lanes loads from a literal pool, which the
    // medium and large data models cannot reach RIP-relatively.
    if ((value.kind == ValueKind::InsertElement ||
         ((value.kind == ValueKind::Binary ||
           value.kind == ValueKind::Cast) &&
          is_vector(hir_, value.type))) &&
        options_.code_model != CodeModel::Medium &&
        options_.code_model != CodeModel::Large) {
        if (auto lanes = constant_vector_lanes(value.id)) {
            const bool zero = std::ranges::all_of(*lanes, [](const auto& lane) {
                return lane.value == 0;
            });
            auto instruction = target_instruction(
                zero ? Opcode::VsplatConstant : Opcode::Vconstant, value.location);
            if (zero) {
                instruction.operands.push_back(lanes->front());
            } else {
                instruction.operands.insert(instruction.operands.end(), lanes->begin(), lanes->end());
            }
            instruction.operands.push_back(vector_metadata(value.type));
            instruction.defs.push_back(reg(value.id));
            return instruction;
        }
    }
    if (value.kind == ValueKind::Cast) {
        if (auto packed = select_four_singles(value)) return *packed;
        const auto input_type = source_->values[value.operands.front().value].type;
        if (is_vector(hir_, value.type) && is_vector(hir_, input_type) &&
            type_bits(hir_, *hir_.type(value.type).element) == 32 &&
            type_bits(hir_, *hir_.type(input_type).element) == 32 &&
            hir_.type(value.type).lanes == hir_.type(input_type).lanes &&
            (value.cast == mir::CastOperation::SignedIntegerToFloat ||
             narrow_conversions_.contains(value.id.value)) &&
            !options_.floating_environment.traps &&
            mir::exception_behavior(*source_, hir_, options_.floating_environment) ==
                floating::ExceptionBehavior::Ignore) {
            using O = CostedVectorOperation;
            const auto kind = value.cast == mir::CastOperation::SignedIntegerToFloat
                ? O::SignedLanesToFloat : O::BoundedFloatToSigned;
            const auto width = std::max(128U, type_bits(hir_, value.type));
            const auto code = subtarget_.vector_operation({kind, 32, width, true});
            if (code && code->size() == 1)
                return lower_lane_steps(value, before, PermutationRecipe{{{code->front(), 0}}, 1});
        }
        if (const auto slice = word_half(value)) {
            auto instruction = target_instruction(Opcode::VwordHalf, value.location);
            const auto source = reg(slice->first);
            instruction.uses = {source};
            instruction.defs = {reg(value.id)};
            instruction.operands = {register_operand(source), immediate_operand(slice->second, 0, machine::i32)};
            append_fixed_clobber(instruction, "xmm0", machine::i128);
            return instruction;
        }
        if (const auto words = select_float_words(value)) return *words;
        const auto source_type =
            source_->values[value.operands.front().value].type;
        if (value.cast == mir::CastOperation::Reinterpret &&
            is_aggregate(hir_, source_type) && is_aggregate(hir_, value.type)) {
            auto instruction = target_instruction(Opcode::AggregateLoad, value.location);
            declare_record_copy_loop(instruction, value_size(hir_, value.type));
            const auto source = reg(value.operands.front());
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
            instruction.defs.push_back(reg(value.id));
            instruction.may_load = true;
            instruction.may_store = true;
            append_fixed_clobber(instruction, "rax", machine::i64);
            append_fixed_clobber(instruction, "xmm0", machine::i128);
            return instruction;
        }
        const auto representation_only_floating_cast =
            value.cast == mir::CastOperation::Reinterpret &&
            is_floating(hir_, value.type) &&
            is_floating(hir_, source_type);
        auto instruction = target_instruction(
            (is_vector(hir_, value.type) ||
             is_vector(hir_, source_type))
                ? Opcode::Vcast
            : representation_only_floating_cast
                ? Opcode::Freinterpret
            : cast_opcode(value.cast),
            value.location);
        const auto source = reg(value.operands.front());
        instruction.operands.push_back(register_operand(source));
        if (is_vector(hir_, source_type)) {
            // An equal-size representation change copies the bits,
            // even when the source and result have different lanes.
            // Give Vcast one shape for both sides of that transfer.
            const bool raw = value.cast == mir::CastOperation::Reinterpret &&
                is_vector(hir_, value.type) && source.mode == reg(value.id).mode;
            // A lane may be a bit view. The extension itself carries
            // the signedness, independently of the input register.
            std::optional<bool> sign;
            if (value.cast == mir::CastOperation::SignExtend) sign = true;
            if (value.cast == mir::CastOperation::ZeroExtend) sign = false;
            instruction.operands.push_back(vector_metadata(raw ? value.type : source_type, sign));
        }
        if (is_vector(hir_, value.type)) {
            instruction.operands.push_back(vector_metadata(value.type));
        }
        instruction.uses.push_back(source);
        instruction.defs.push_back(reg(value.id));
        if (options_.machine_combine && instruction.opcode == Opcode::Sext &&
            mir::known_leading_zeros(*source_, hir_,
                                     value.operands.front()) != 0) {
            instruction.opcode = Opcode::Zext;
        }
        const auto append_clobber = [&](std::string_view name,
                                        machine::IntegerMode mode) {
            append_fixed_clobber(instruction, name, mode);
        };
        if (packed_word_extension(instruction, current_, subtarget_, options_)) {
            append_clobber("xmm0", machine::i128);
            if (std::get<machine::ImmediateOperand>(instruction.operands[1]).value == 32 &&
                instruction.defs.front().mode.bits == 128) append_clobber("xmm1", machine::i128);
        }
        const auto source_bits = reg(value.operands.front()).mode.bits;
        const auto target_bits = reg(value.id).mode.bits;
        const bool converts_floating =
            instruction.opcode != Opcode::Vcast &&
            (value.cast == mir::CastOperation::SignedIntegerToFloat ||
             value.cast == mir::CastOperation::UnsignedIntegerToFloat ||
             value.cast == mir::CastOperation::FloatToSignedInteger ||
             value.cast == mir::CastOperation::FloatToUnsignedInteger);
        if (converts_floating &&
            (source_bits > 64 || target_bits > 64)) {
            // Extended and wide-integer conversions use fixed scratches
            // and publish their scalar result from RAX.
            for (const auto name : {"rax", "rcx", "rdx", "r8", "r9",
                                    "r10", "r11"}) {
                append_clobber(name, machine::i64);
            }
            append_clobber("xmm0", machine::i128);
        } else if (
            (value.cast == mir::CastOperation::SignedIntegerToFloat ||
             value.cast == mir::CastOperation::UnsignedIntegerToFloat) &&
            source_bits <= 64 && target_bits <= 64) {
            // Scalar CVTSI lowering stages its integer through RAX and
            // publishes through XMM0.  These fixed scratches must be
            // visible to allocation even when the conversion result is
            // later coalesced toward a return endpoint.
            append_clobber("rax", machine::i64);
            append_clobber("xmm0", machine::i128);
            if (value.cast ==
                    mir::CastOperation::UnsignedIntegerToFloat &&
                source_bits == 64) {
                append_clobber("r10", machine::i64);
            }
        } else if (
            (value.cast == mir::CastOperation::FloatToSignedInteger ||
             value.cast == mir::CastOperation::FloatToUnsignedInteger) &&
            source_bits <= 64 && target_bits <= 64) {
            // Scalar CVTT lowering consumes XMM0 and writes RAX.  The
            // unsigned 64-bit expansion additionally uses XMM1/R10 for
            // its 2^63 split.
            append_clobber("rax", machine::i64);
            append_clobber("xmm0", machine::i128);
            if (value.cast ==
                    mir::CastOperation::FloatToUnsignedInteger &&
                target_bits == 64) {
                append_clobber("r10", machine::i64);
                append_clobber("xmm1", machine::i128);
            }
        }
        return instruction;
    }
    if (value.kind == ValueKind::Select && is_floating(hir_, value.type)) {
        // The mask forms in XMM0 and frame-resident operands stage
        // through XMM1/XMM2; a boolean becomes the mask through RAX.
        auto instruction = target_instruction(Opcode::Fselect,
                                              value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
        }
        instruction.defs.push_back(reg(value.id));
        append_fixed_clobber(instruction, "rax", machine::i64);
        for (const auto name : {"xmm0", "xmm1", "xmm2"}) {
            append_fixed_clobber(instruction, name, machine::i128);
        }
        return instruction;
    }
    if (value.kind == ValueKind::Select) {
        const bool vector = is_vector(hir_, value.type);
        auto instruction = target_instruction(
            vector ? Opcode::Vselect : Opcode::Select, value.location);
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            instruction.operands.push_back(
                register_operand(source));
            instruction.uses.push_back(source);
        }
        if (vector) {
            instruction.operands.push_back(vector_metadata(value.type));
            if (!vector_select_blend(subtarget_, vector_shape(instruction).element_bits)) {
                for (const auto name : {"xmm3", "xmm4"}) {
                    if (const auto* scratch = find_register_view(name)) {
                        instruction.clobbers.push_back(
                            machine::Register::physical_register(
                                {scratch->storage_id}, machine::i128));
                    }
                }
            }
        }
        instruction.defs.push_back(reg(value.id));
        return instruction;
    }
    if (value.kind == ValueKind::Splat) {
        const auto& scalar = source_->values[value.operands.front().value];
        const bool literal =
            scalar.kind == ValueKind::ConstantInteger ||
            scalar.kind == ValueKind::ConstantFloating;
        const bool immediate = literal;
        auto instruction = target_instruction(
            immediate ? Opcode::VsplatConstant : Opcode::Vsplat,
            value.location);
        if (immediate) {
            instruction.operands.push_back(immediate_operand(
                scalar.integer, scalar.integer_high,
                reg(value.operands.front()).mode));
        } else {
            const auto source = reg(value.operands.front());
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
        }
        instruction.operands.push_back(vector_metadata(value.type));
        instruction.defs.push_back(reg(value.id));
        return instruction;
    }
    if (value.kind == ValueKind::ExtractElement) {
        auto instruction = target_instruction(Opcode::Vextract, value.location);
        const auto type = source_->values[value.operands[0].value].type;
        if (!subtarget_.has_feature(Feature::Sse41) && !vector_is_floating(hir_, type) &&
            type_bits(hir_, *hir_.type(type).element) != 16)
            append_fixed_clobber(instruction, "xmm2", machine::i128);
        const auto vector = reg(value.operands[0]);
        instruction.operands.push_back(register_operand(vector));
        instruction.uses.push_back(vector);
        const auto& index =
            source_->values[value.operands[1].value];
        if (index.kind == ValueKind::ConstantInteger &&
            index.integer_high == 0) {
            instruction.operands.push_back(immediate_operand(
                index.integer, 0, machine::i64));
        } else {
            const auto index_register = reg(value.operands[1]);
            instruction.operands.push_back(
                register_operand(index_register));
            instruction.uses.push_back(index_register);
        }
        instruction.operands.push_back(vector_metadata(
            source_->values[value.operands.front().value].type));
        instruction.defs.push_back(reg(value.id));
        return instruction;
    }
    if (value.kind == ValueKind::InsertElement) {
        if (options_.vector_combine && options_.machine_dce && type_bits(hir_, value.type) == 128 &&
            !vector_is_floating(hir_, value.type)) {
            if (const auto splice = mir::match_previous_lane(*source_, hir_, value)) {
                auto result = target_instruction(Opcode::Vsplice, value.location);
                result.uses = {reg(splice->first), reg(splice->second)};
                result.defs = {reg(value.id)};
                for (auto use : result.uses) result.operands.push_back(register_operand(use));
                result.operands.push_back(vector_metadata(value.type));
                for (auto name : {"xmm0", "xmm1"}) append_fixed_clobber(result, name, machine::i128);
                return result;
            }
        }
        if (auto packed = select_four_singles(value)) return *packed;
        // Over an undefined vector lane 0 is the scalar register itself:
        // a splat whose other lanes, by its second operand, no one reads.
        if (const auto& lane = source_->values[value.operands[1].value];
            source_->values[value.operands[0].value].kind == ValueKind::Undefined &&
            type_bits(hir_, value.type) == 128 && lane.kind == ValueKind::ConstantInteger &&
            !lane.integer && !lane.integer_high) {
            auto low = target_instruction(Opcode::Vsplat, value.location);
            const auto scalar = reg(value.operands[2]);
            low.uses = {scalar};
            low.defs = {reg(value.id)};
            low.operands = {register_operand(scalar), immediate_operand(1, 0, machine::i64),
                            vector_metadata(value.type)};
            return low;
        }
        auto instruction = target_instruction(Opcode::Vinsert, value.location);
        if (!subtarget_.has_feature(Feature::Sse41) && type_bits(hir_, *hir_.type(value.type).element) == 8) {
            append_fixed_clobber(instruction, "rax", machine::i64);
            append_fixed_clobber(instruction, "rcx", machine::i64);
            instruction.clobbers.push_back(machine::Register::physical_register(flags_storage, machine::i64));
        }
        if (type_bits(hir_, value.type) > 128 || vector_is_floating(hir_, value.type))
            append_fixed_clobber(instruction, "xmm2", machine::i128);
        if (!vector_is_floating(hir_, value.type) && !subtarget_.has_feature(Feature::Sse41) &&
            type_bits(hir_, *hir_.type(value.type).element) >= 32)
            append_fixed_clobber(instruction, "xmm1", machine::i128);
        const auto vector = reg(value.operands[0]);
        instruction.operands.push_back(register_operand(vector));
        instruction.uses.push_back(vector);
        const auto& index = source_->values[value.operands[1].value];
        if (index.kind == ValueKind::ConstantInteger &&
            index.integer_high == 0) {
            instruction.operands.push_back(immediate_operand(
                index.integer, 0, machine::i64));
        } else {
            const auto index_register = reg(value.operands[1]);
            instruction.operands.push_back(
                register_operand(index_register));
            instruction.uses.push_back(index_register);
        }
        const auto element = reg(value.operands[2]);
        instruction.operands.push_back(register_operand(element));
        instruction.uses.push_back(element);
        instruction.operands.push_back(vector_metadata(value.type));
        instruction.defs.push_back(reg(value.id));
        return instruction;
    }
    if (!value.operands.empty() &&
        is_vector(hir_, source_->values[value.operands.front().value].type)) {
        const auto source_type =
            source_->values[value.operands.front().value].type;
        if (auto product = select_widening_word_product(value, before)) return *product;
        auto instruction = target_instruction(
            value.binary == mir::BinaryOperation::Multiply ? dword_product(value)
                                                           : vector_binary_opcode(value.binary),
            value.location);
        // byte_multiply splits even and odd products even when all
        // operands are resident in an AVX2 leaf.
        if (instruction.opcode == Opcode::Vmul && type_bits(hir_, *hir_.type(source_type).element) == 8) {
            for (const auto name : {"xmm0", "xmm1", "xmm2"})
                append_fixed_clobber(instruction, name, machine::i128);
        }
        if ((instruction.opcode == Opcode::Vshl || instruction.opcode == Opcode::VshrU) &&
            type_bits(hir_, source_type) <= 128 &&
            type_bits(hir_, *hir_.type(source_type).element) == 8) {
            for (const auto name : {"xmm0", "xmm1", "xmm2", "xmm3"})
                append_fixed_clobber(instruction, name, machine::i128);
        }
        for (const auto operand : value.operands) {
            const auto source = reg(operand);
            instruction.operands.push_back(register_operand(source));
            instruction.uses.push_back(source);
        }
        instruction.operands.push_back(vector_metadata(source_type));
        instruction.defs.push_back(reg(value.id));
        return instruction;
    }
    const bool floating = floating_value(value.operands.front());
    if (!floating && options_.machine_combine && options_.optimize_for == OptimizationGoal::Speed &&
        value.binary == mir::BinaryOperation::BitAnd &&
        reg(value.id).mode.bits <= 64) {
        for (unsigned i = 0; i < 2; ++i) {
            const auto& mask = source_->values[value.operands[i].value];
            if (mask.kind != ValueKind::ConstantInteger) continue;
            const auto other = value.operands[1 - i];
            const auto ones = static_cast<unsigned>(std::countr_one(mask.integer));
            if (ones + mir::known_leading_zeros(*source_, hir_, other) < reg(value.id).mode.bits)
                continue;
            // Keep the two-address operation through scheduling and allocation.
            // An early copy can extend a live range across a call or force
            // other destructive instructions to copy their inputs.
            const auto result = reg(value.id);
            const auto input = reg(other);
            implied_masks_.emplace(result.id, ImpliedMask{input, mask.integer});
            break;
        }
    }
    if (!floating && value.binary == mir::BinaryOperation::Multiply &&
        reg(value.id).mode.bits == 128) {
        const auto& left = source_->values[value.operands[0].value];
        const auto& right = source_->values[value.operands[1].value];
        if (left.kind == ValueKind::Cast && right.kind == ValueKind::Cast &&
            left.cast == right.cast &&
            (left.cast == mir::CastOperation::ZeroExtend ||
             left.cast == mir::CastOperation::SignExtend)) {
            const auto lhs = reg(left.operands.front());
            const auto rhs = reg(right.operands.front());
            if (lhs.mode == machine::i64 && rhs.mode == machine::i64) {
                auto instruction = target_instruction(
                    left.cast == mir::CastOperation::SignExtend
                        ? Opcode::WideningMultiplySigned : Opcode::WideningMultiply,
                    value.location);
                instruction.uses = {lhs, rhs};
                instruction.defs = {reg(value.id)};
                instruction.operands = {register_operand(lhs), register_operand(rhs)};
                return instruction;
            }
        }
    }
    auto instruction = target_instruction(
        floating ? floating_binary_opcode(value.binary)
                 : binary_opcode(value.binary),
        value.location);
    for (const auto operand : value.operands) {
        const auto source = reg(operand);
        instruction.operands.push_back(register_operand(source));
        instruction.uses.push_back(source);
    }
    instruction.defs.push_back(reg(value.id));
    if (floating && !instruction.uses.empty() &&
        has_property(instruction.opcode, OpcodeProperty::Comparison)) {
        const bool wide = instruction.uses.front().mode.bits > 64;
        if (wide || instruction.opcode == Opcode::FcmpEq ||
            instruction.opcode == Opcode::FcmpNe) {
            // An equality folds a parity term staged in %dl into its
            // condition byte, and so does every x87 comparison.
            append_fixed_clobber(instruction, "rdx", machine::i64);
        }
        if (wide) {
            // x87 comparisons form their condition byte in %al over
            // the fixed integer scratches.
            for (const auto name : {"rax", "rcx", "r8", "r10", "r11"}) {
                append_fixed_clobber(instruction, name, machine::i64);
            }
        }
    }
    return instruction;
}

machine::Instruction MachineLowerer::lower_terminator(
    const mir::ManagedTerminator& terminator) {
    machine::Instruction result;
    result.location = terminator.location;
    switch (terminator.kind) {
    case mir::TerminatorKind::Return:
        result.kind = machine::InstructionKind::Return;
        if (terminator.value && terminator.in_memory) {
            // The result object needs no copy of its own.
            const auto& address = source_->values[terminator.value->value];
            if (address.kind == mir::ValueKind::SlotAddress &&
                source_->slots[address.slot->value].result) {
                result.result_slot = record_slot(*address.slot);
                break;
            }
            result.returned_memory_alignment = terminator.memory_alignment != 0
                ? terminator.memory_alignment
                : std::max<unsigned>(1, static_cast<unsigned>(hir::natural_alignment(
                      hir_, source_->result_type, x86_64_target()).value_or(1)));
        }
        if (terminator.value) {
            const auto source = reg(*terminator.value);
            result.operands.push_back(register_operand(source));
            result.uses.push_back(source);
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
        if (predicate.kind == mir::ValueKind::MachineInstruction && hir_.function(current_.source).naked) {
            const auto& form = instruction_form(subtarget_.target(), predicate.instruction_form);
            result.fixed_form = machine::Instruction::FixedForm{&form, predicate.rare->fixed_operands};
            const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
            result.uses.push_back(flags);
            result.operands.push_back(register_operand(flags));
            for (const auto successor : terminator.successors)
                result.operands.push_back(block_operand({successor.value}));
            break;
        }
        const auto condition = reg(*terminator.value);
        result.operands.push_back(register_operand(condition));
        result.uses.push_back(condition);
        for (const auto successor : terminator.successors) {
            result.operands.push_back(
                block_operand({successor.value}));
        }
        break;
    }
    case mir::TerminatorKind::IndirectBranch: {
        result.kind = machine::InstructionKind::IndirectBranch;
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
                           "managed MIR block has no terminator during "
                           "machine selection");
        break;
    }
    return result;
}

bool MachineLowerer::carry_preserving_value(const mir::ManagedFunction& function, const hir::Module& hir,
                                   const mir::ManagedValue& value) {
    using K = mir::ValueKind;
    const auto scalar = [&](hir::TypeId type) {
        const auto bits = type_bits(hir, type);
        return (bits == 8 || bits == 16 || bits == 32 || bits == 64) &&
               !is_floating(hir, type) && !is_aggregate(hir, type) && !is_vector(hir, type);
    };
    switch (value.kind) {
    case K::Binary:
        return value.binary == mir::BinaryOperation::Add && scalar(value.type) &&
               type_bits(hir, value.type) >= 32;
    case K::ConstantInteger:
        return value.integer != 0 && scalar(value.type);
    case K::Cast:
        return scalar(value.type) && scalar(function.values[value.operands[0].value].type);
    case K::Store: case K::PointerStore:
        return scalar(function.values[value.operands.back().value].type);
    case K::Load: case K::PointerLoad: case K::IndexedLoad:
        return scalar(value.type);
    case K::IndexedAddress: {
        const auto& pointer = hir.type(value.type);
        return pointer.pointee && scalar(*pointer.pointee);
    }
    case K::SlotAddress: case K::LifetimeStart: case K::LifetimeEnd:
        return true;
    default:
        return false;
    }
}

machine::Instruction MachineLowerer::lower_carry_step(const mir::ManagedValue& result,
                                       const mir::CarryStep& step) {
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    auto operation = target_instruction(step.subtract ? Opcode::SubWithBorrow : Opcode::AddWithCarry,
                                        result.location);
    operation.inline_site = result.inline_site;
    operation.uses = {reg(step.left), reg(step.right), step.input_in_flags ? flags : reg(step.input)};
    operation.defs = {reg(result.id), step.output_in_flags ? flags : reg(step.output)};
    if (!step.output_in_flags) operation.clobbers = {flags};
    for (const auto reg : operation.uses) operation.operands.push_back(register_operand(reg));
    append_fixed_clobber(operation, "rax", machine::i64);
    append_fixed_clobber(operation, "r11", machine::i64);
    return operation;
}

void MachineLowerer::lower_blocks(const mir::ManagedFunction& source) {
    const auto frame_addresses = mir::calls_with_live_frame_addresses(source, hir_);
    const auto record_captures = mir::record_result_captures(source);
    std::optional<mir::UseLists> atomic_uses;
    std::optional<mir::AccessAnalysis> accesses;
    const auto& entity = hir_.function(source.source);
    if ((options_.combine_addresses || !entity.variadic_bindings.empty()) && !entity.naked &&
        std::ranges::any_of(source.values, [](const auto& value) {
            return value.kind == mir::ValueKind::SlotAddress;
        })) {
        accesses.emplace(source, hir_, subtarget_.target(), nullptr,
                         machine::frame_slot_alias_roots(current_, source.slots.size()));
    }
    const auto carry = !entity.naked && options_.machine_combine &&
        options_.optimize_for == OptimizationGoal::Speed
        ? mir::recognize_carry_steps(source, hir_, subtarget_,
            [](const Subtarget& subtarget, unsigned bits, bool subtract) {
                if (bits != 8 && bits != 16 && bits != 32 && bits != 64) return false;
                const char width = bits == 64 ? 'q' : bits == 32 ? 'l' : bits == 16 ? 'w' : 'b';
                const auto name = std::string(subtract ? "sbb" : "adc") + width;
                const auto cost = find_instruction_cost(subtarget.target(), name);
                return cost && subtarget.has_instruction(*cost) && subtarget.latency(*cost) + 3 < 8;
            }, carry_preserving_value)
        : mir::CarrySelection{};
    std::unordered_set<std::uint32_t> encoded;
    if (entity.naked) {
        for (const auto& value : source.values) {
            if (value.kind != mir::ValueKind::MachineInstruction) continue;
            for (const auto input : value.operands)
                if (address_uses_[input.value] == 1) encoded.insert(input.value);
        }
        for (const auto& block : source.blocks) {
            const auto& term = block.terminator;
            if (!term.value) continue;
            const auto kind = source.values[term.value->value].kind;
            if ((term.kind == mir::TerminatorKind::ConditionalBranch && kind == mir::ValueKind::MachineInstruction) ||
                (term.kind == mir::TerminatorKind::IndirectBranch && term.successors.size() <= 1 &&
                 (kind == mir::ValueKind::FunctionAddress || kind == mir::ValueKind::LabelAddress)))
                encoded.insert(term.value->value);
        }
    }
    const auto counts = mir::sample_block_counts(managed_, source, hir_);
    const auto predictions = mir::predict_branches(source, hir_);
    current_.blocks.reserve(source.blocks.size());
    for (const auto& block : source.blocks) {
        word_products_.reset();
        machine::Block target;
        target.id = {block.id.value};
        target.location = block.location;
        target.label = "mir.bb." + std::to_string(block.id.value);
        target.reachable = true;
        if (block.id.value < counts.size()) target.count = counts[block.id.value];
        target.prediction = predictions[block.id.value];
        target.instructions.reserve(block.values.size() + 1);
        target.predecessors.reserve(block.predecessors.size());
        target.successors.reserve(block.terminator.successors.size());
        for (const auto predecessor : block.predecessors) {
            target.predecessors.push_back({predecessor.value});
        }
        for (const auto successor : block.terminator.successors) {
            target.successors.push_back({successor.value});
        }
        shuffle_literals_.clear();
        if (debug_selection_) debug_selection_->begin_block(block, target);
        // The instructions selected for a value, which the next value
        // or the terminator follows.
        std::size_t first = 0;
        std::optional<mir::ValueId> previous;
        bool rejected_tail = false;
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
            if (carry.suppressed.contains(value.value) || encoded.contains(value.value)) continue;
            if (const auto step = carry.steps.find(value.value); step != carry.steps.end()) {
                target.instructions.push_back(lower_carry_step(managed_value, step->second));
                continue;
            }
            if (entity.naked && (managed_value.kind == mir::ValueKind::LifetimeStart ||
                                 managed_value.kind == mir::ValueKind::LifetimeEnd)) continue;
            if (managed_value.parameter_unused || managed_value.kind == mir::ValueKind::VoidValue ||
                managed_value.kind == mir::ValueKind::RecordPieces ||
                managed_value.kind == mir::ValueKind::RecordResultPiece ||
                returned_in_place(managed_value))
                continue;
            if (!target.instructions.empty() &&
                target.instructions.back().kind ==
                    machine::InstructionKind::Call &&
                target.instructions.back().must_tail &&
                managed_value.kind == mir::ValueKind::LifetimeEnd) {
                continue;
            }
            const bool variadic_init = managed_value.kind == mir::ValueKind::PointerStore &&
                source.values[managed_value.operands.back().value].kind == mir::ValueKind::VariadicState;
            auto frame = accesses && (options_.combine_addresses || variadic_init)
                ? accesses->frame_slot_access(managed_value)
                                  : std::nullopt;
            if (frame) {
                // Packed consumers can use the existing pointer and indexed
                // memory forms directly.
                const auto type = managed_value.kind == mir::ValueKind::PointerStore
                    ? source.values[managed_value.operands.back().value].type : managed_value.type;
                if (is_vector(hir_, type)) frame.reset();
            }
            auto instruction = lower_value(managed_value, frame, target.instructions);
            instruction.is_volatile_access |= managed_value.is_volatile_access;
            if (options_.machine_combine && managed_value.kind == mir::ValueKind::Atomic &&
                instruction.uses.size() == 2 && instruction.uses[1].mode.bits <= 64 &&
                SimdSelection::locked_update(instruction.opcode, instruction.uses[1].mode.bits) != Opcode::Invalid) {
                if (!atomic_uses) atomic_uses.emplace(source);
                if (atomic_uses->uses(value).empty()) instruction.defs.clear();
            }
            if (instruction.opcode == Opcode::Add && carry.between_steps.contains(value.value)) {
                instruction.opcode = Opcode::CarryPreservingAdd;
                append_fixed_clobber(instruction, "rax", machine::i64);
                append_fixed_clobber(instruction, "r11", machine::i64);
            }
            const auto environment = x87_environment_changes(instruction, subtarget_, options_);
            if (environment.precision || environment.flush) {
                instruction.clobbers.push_back(
                    machine::Register::physical_register(flags_storage, machine::i64));
            }
            if (frame) instruction.memory = accesses->access(managed_value);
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
            std::optional<SignatureLayout> call_layout;
            if (instruction.kind == machine::InstructionKind::Call) {
                instruction.may_access_frame = frame_addresses[value.value] ||
                    std::ranges::any_of(managed_value.call_arguments, &mir::CallArgument::prepared);
                (void)call_outgoing_area(instruction, &call_layout, false);
                promote_call_arguments(managed_value, instruction,
                                       call_layout, target.instructions);
            }
            if (call_layout && instruction.kind == machine::InstructionKind::Call &&
                extended_automatic_tail(instruction, *call_layout)) {
                rejected_tail = !select_automatic_tail(managed_value, instruction, call_layout,
                                                       target.instructions);
                if (!rejected_tail) target.instructions.push_back(std::move(instruction));
                continue;
            }
            auto narrow = receive_promoted(managed_value, instruction, call_layout);
            if (!narrow) narrow = select_short_vectors(managed_value, instruction, target.instructions);
            std::optional<machine::Instruction> capture;
            if (managed_value.kind == mir::ValueKind::Parameter) {
                select_parameter(managed_value, instruction);
                if (!instruction.source_parameter &&
                    select_storage_parameter(managed_value, instruction, target.instructions)) {
                    if (narrow) target.instructions.push_back(std::move(*narrow));
                    continue;
                }
            } else if (instruction.kind == machine::InstructionKind::Call) {
                capture = select_call_result(managed_value, instruction, call_layout);
                select_call_arguments(managed_value, instruction, call_layout, target.instructions);
                if (!instruction.fixed_arguments &&
                    std::ranges::any_of(managed_value.call_arguments, [](const auto& argument) {
                        return argument.native_piece_count != 0;
                    }))
                    diagnostics_.error(instruction.location, "cannot place x86-64 record argument pieces");
                if (!instruction.fixed_arguments && call_layout &&
                    manual_plans_.find(instruction.direct_callee, instruction.call_signature)) {
                    diagnostics_.error(instruction.location,
                        "cannot lower this x86-64 manual variadic call interface");
                }
                if (hard_register_boundaries_ && !instruction.fixed_arguments && capture) {
                    instruction.defs = capture->defs;
                    capture.reset();
                }
            }
            const bool restore_hard = instruction.fixed_arguments && hard_register_boundaries_;
            const auto boundary_location = instruction.location;
            const auto boundary_inline_site = instruction.inline_site;
            const bool storage_result = instruction.fixed_arguments &&
                (instruction.result_slot ||
                 (!instruction.must_tail && !instruction.defs.empty() &&
                  instruction.defs.front().kind == machine::RegisterKind::Virtual));
            if (managed_value.register_record_result()) {
                std::vector<machine::Instruction> captures;
                const auto found = record_captures.find(value.value);
                const auto pieces = found == record_captures.end()
                    ? std::span<const std::pair<unsigned, mir::ValueId>>{} : std::span(found->second);
                auto next = pieces.begin();
                const auto& assignment = call_layout->results.front().pieces;
                for (std::size_t index = 0; index < assignment.size(); ++index) {
                    const auto& piece = assignment[index];
                    const auto endpoint = piece_endpoint(piece, piece_mode(piece));
                    instruction.defs.push_back(endpoint);
                    if (next != pieces.end() && next->first == index)
                        captures.push_back(boundary_copy(reg(next++->second), endpoint, instruction));
                }
                target.instructions.push_back(std::move(instruction));
                std::move(captures.begin(), captures.end(),
                          std::back_inserter(target.instructions));
            } else if (storage_result) {
                std::vector<machine::Instruction> captures;
                select_storage_call_result(instruction, call_layout->results.front(), captures);
                target.instructions.push_back(std::move(instruction));
                std::move(captures.begin(), captures.end(),
                          std::back_inserter(target.instructions));
            } else {
                target.instructions.push_back(std::move(instruction));
            }
            if (capture) target.instructions.push_back(std::move(*capture));
            if (narrow) target.instructions.push_back(std::move(*narrow));
            if (restore_hard) {
                auto boundary = target_instruction(Opcode::AbiLoad, boundary_location);
                boundary.inline_site = boundary_inline_site;
                select_hard_register_transfers(boundary, target.instructions, true);
            }
        }
        selected();
        const auto& end = block.terminator;
        const auto* returned = end.value ? &source.values[end.value->value] : nullptr;
        machine::Instruction terminator;
        const auto selected_tail = !target.instructions.empty() &&
            (target.instructions.back().tail_transfer || (target.instructions.back().must_tail &&
             manual_plans_.find(target.instructions.back().direct_callee, target.instructions.back().call_signature)));
        if (rejected_tail || selected_tail) {
            terminator.kind = machine::InstructionKind::Return;
            terminator.location = end.location;
            terminator.inline_site = end.inline_site;
        } else if (returned && returned->kind == mir::ValueKind::RecordPieces) {
            terminator.kind = machine::InstructionKind::Return;
            terminator.location = end.location;
            terminator.inline_site = end.inline_site;
            const auto assignment = own_result();
            for (std::size_t i = 0; i < assignment->pieces.size(); ++i) {
                const auto& piece = assignment->pieces[i];
                const auto carrier = record_piece_extension(reg(returned->operands[i]), piece,
                                                           terminator, target.instructions);
                const auto endpoint = piece_endpoint(piece, carrier.mode);
                target.instructions.push_back(boundary_copy(endpoint, carrier, terminator));
                terminator.uses.push_back(endpoint);
                terminator.operands.push_back(register_operand(endpoint));
            }
        } else {
            const bool direct_jump = entity.naked && end.kind == mir::TerminatorKind::IndirectBranch &&
                                     end.value && encoded.contains(end.value->value);
            if (direct_jump && !end.successors.empty()) {
                terminator.kind = machine::InstructionKind::Branch;
                terminator.location = end.location;
                terminator.opcode = Opcode::EntryJump;
                terminator.operands.push_back(block_operand({end.successors.front().value}));
            } else if (direct_jump) {
                const auto& address = source.values[end.value->value];
                auto jump = target_instruction(Opcode::EntryJump, end.location);
                if (end.naked_must_tail) jump.direct_callee = address.callee;
                machine::SymbolOperand symbol;
                symbol.is_function = true;
                if (address.kind == mir::ValueKind::FunctionAddress) {
                    symbol.function = address.callee;
                    symbol.name = hir_.function(*address.callee).link_symbol;
                } else {
                    symbol.function = hir_.labels[address.label->value].owner;
                    symbol.label = address.label;
                    symbol.name = hir_.labels[address.label->value].link_symbol;
                }
                jump.operands.push_back(std::move(symbol));
                jump.has_side_effects = true;
                target.instructions.push_back(std::move(jump));
                terminator.kind = machine::InstructionKind::Unreachable;
                terminator.location = end.location;
            } else {
                terminator = lower_terminator(end);
            }
            terminator.inline_site = end.inline_site;
            promote_result(end, terminator, target.instructions);
            place_result(end, terminator, target.instructions);
            if (terminator.kind == machine::InstructionKind::Return)
                place_storage_result(terminator, end.value && !end.in_memory && undefined(*end.value),
                                     target.instructions);
        }
        target.instructions.push_back(std::move(terminator));
        if (debug_selection_) debug_selection_->mark(target.instructions, first);
        current_.blocks.push_back(std::move(target));
        current_.layout.push_back({block.id.value});
    }
    if (!transferred_words_.empty()) {
        (void)native::eliminate_dead_definitions(current_, [&](machine::Register definition) {
            return definition.kind != machine::RegisterKind::Virtual ||
                   !transferred_words_.contains(definition.id);
        });
        transferred_words_.clear();
    }
}

} // namespace cross::x86_64
