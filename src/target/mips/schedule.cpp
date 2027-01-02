// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/access_order.hpp"
#include "target/mips/allocation.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/issue.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <ranges>
#include <span>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// A copy into the register that holds its source, or the definition of a
// value that its reads form again, which emit nothing.
bool emits_nothing(const machine::Function& function,
                   const machine::Instruction& instruction) {
    if (instruction.defs.size() == 1 &&
        formed_value(function, instruction.defs.front())) {
        return true;
    }
    const auto opcode = decode_opcode(instruction.opcode);
    if ((instruction.kind != machine::InstructionKind::Copy &&
         (instruction.kind != machine::InstructionKind::Target ||
          (opcode != Opcode::Reinterpret && opcode != Opcode::Expect))) ||
        instruction.defs.size() != 1 || instruction.uses.size() != 1) {
        return false;
    }
    const auto color = [&](machine::Register value)
        -> std::optional<machine::PhysicalRegisterId> {
        if (value.kind == machine::RegisterKind::Physical)
            return machine::PhysicalRegisterId{static_cast<std::uint16_t>(value.id)};
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= function.virtual_register_assignments.size()) {
            return std::nullopt;
        }
        return function.virtual_register_assignments[value.id];
    };
    const auto target = color(instruction.defs.front());
    return target && target == color(instruction.uses.front());
}

bool in_frame_region(const machine::Instruction& value, machine::FrameRegion region) {
    return value.frame_effect && value.frame_effect->region == region;
}

bool movable_frame_save(const machine::Instruction& value) {
    return value.opcode == Opcode::FrameSave &&
        in_frame_region(value, machine::FrameRegion::Prologue);
}

bool prologue_save(const machine::Instruction& value) {
    return movable_frame_save(value) ||
        in_frame_region(value, machine::FrameRegion::PrologueLoadGap);
}

std::span<const machine::Instruction> block_epilogue(const machine::Block& block) {
    if (block.instructions.empty() ||
        block.instructions.back().kind != machine::InstructionKind::Return) return {};
    const auto last = block.instructions.end() - 1;
    auto first = last;
    while (first != block.instructions.begin() &&
           in_frame_region(first[-1], machine::FrameRegion::Epilogue)) --first;
    return {first, last};
}

std::size_t after_call(const machine::Block& block, std::size_t call) {
    const auto next = call + 1;
    if (next < block.instructions.size() &&
        in_frame_region(block.instructions[next], machine::FrameRegion::Epilogue)) {
        return block.instructions.size() - 1;
    }
    return next;
}

bool is_frame_entry(const machine::Instruction& value) {
    return in_frame_region(value, machine::FrameRegion::Entry) ||
        in_frame_region(value, machine::FrameRegion::PinnedPrologue);
}

bool frame_schedule_silent(const machine::Function& function,
                           const machine::Instruction& value) {
    const auto opcode = decode_opcode(value.opcode);
    return opcode == Opcode::LifetimeStart || opcode == Opcode::LifetimeEnd ||
        opcode == Opcode::IntrinsicNoop || emits_nothing(function, value);
}

// The -mtune latency of a load's result, or zero for an instruction that
// does not load one register.
unsigned load_latency(const Subtarget& subtarget, const machine::Instruction& load,
                      const machine::Function* function) {
    using I = Instruction;
    const auto bits = load.defs.empty() ? 32U : load.defs.front().mode.bits;
    const bool wide = bits == 64 && subtarget.has_feature(Feature::Mips3);
    switch (decode_opcode(load.opcode)) {
    case Opcode::IncomingLoad:
    case Opcode::OutgoingLoad: {
        if (!function) return 0;
        const auto dst = load.defs.front();
        if (function->virtual_register_classes[dst.id] == machine::VirtualRegisterClass::Floating)
            return subtarget.latency(dst.mode.bits > 32 ? I::Ldc1 : I::Lwc1);
        const auto& piece = std::get<machine::ImmediateOperand>(load.operands.front());
        return subtarget.latency(piece.mode.bits > 32 ? I::Ld : piece.mode.bits > 16 ? I::Lw :
            piece.mode.bits > 8 ? (piece.is_signed ? I::Lh : I::Lhu) : (piece.is_signed ? I::Lb : I::Lbu));
    }
    case Opcode::FrameRestore:
        return subtarget.latency(load.defs.front().id >= fpr_physical_base
            ? wide ? I::Ldc1 : I::Lwc1
            : wide ? I::Ld : I::Lw);
    case Opcode::LoadSigned:
    case Opcode::PointerLoadSigned:
    case Opcode::IndexedLoadSigned:
    case Opcode::GlobalLoadSigned:
        return subtarget.latency(bits <= 8 ? I::Lb : bits <= 16 ? I::Lh
                                 : wide ? I::Ld : I::Lw);
    case Opcode::LoadUnsigned:
    case Opcode::PointerLoadUnsigned:
    case Opcode::IndexedLoadUnsigned:
    case Opcode::GlobalLoadUnsigned:
        return subtarget.latency(bits <= 8 ? I::Lbu : bits <= 16 ? I::Lhu
                                 : wide ? I::Ld : I::Lw);
    case Opcode::Fload:
    case Opcode::FpointerLoad:
    case Opcode::FindexedLoad:
    case Opcode::FglobalLoad:
        return subtarget.latency(bits <= 32 ||
                                         !subtarget.has_feature(Feature::Mips2)
                                     ? I::Lwc1 : I::Ldc1);
    case Opcode::UnalignedLoadSigned:
    case Opcode::UnalignedLoadUnsigned:
        return subtarget.latency(wide ? I::Ldl : I::Lwl);
    case Opcode::MemoryLwr: return subtarget.latency(I::Lwr);
    case Opcode::MemoryLdr: return subtarget.latency(I::Ldr);
    default: return 0;
    }
}

// The instructions that a load's latency needs between it and a reader of
// its result: one less than its -mtune latency, and at least one on a CPU
// that does not interlock loads, where the emitter pads a NOP instead.
unsigned load_gap(const Subtarget& subtarget, const machine::Instruction& load,
                  const machine::Function* function) {
    const auto latency = load_latency(subtarget, load, function);
    if (latency == 0 || load.may_store || load.defs.size() != 1) return 0;
    return std::max(latency, subtarget.has_feature(Feature::LoadInterlocks)
                                 ? 1U : 2U) - 1U;
}

Instruction multiply_start_word(const Subtarget& subtarget, const machine::Instruction& value) {
    const bool wide = value.uses.front().mode.bits == 64 &&
        subtarget.has_feature(Feature::Mips3);
    if (value.opcode == Opcode::MultuStart) return wide ? Instruction::Dmultu : Instruction::Multu;
    return wide ? Instruction::Dmult : Instruction::Mult;
}

PhysicalSet register_units(const Subtarget& subtarget, const machine::Function& function,
                           machine::Register value) {
    PhysicalSet units;
    allocated_register_units(subtarget, function, value, true,
                             [&](auto unit) { units.set(unit); });
    return units;
}

PhysicalSet register_units(const Subtarget& subtarget, const machine::Function& function,
                           const std::vector<machine::Register>& values) {
    PhysicalSet units;
    for (const auto reg : values) units |= register_units(subtarget, function, reg);
    return units;
}

// PHIs read the selected predecessor's locations before the block's own
// instructions. Until a parallel copy has been serialized, any of its
// non-coalesced inputs can supply its first move or cycle save.
PhysicalSet edge_entry_reads(const Subtarget& subtarget, const machine::Function& function,
                             machine::BlockId from, const machine::Block& target,
                             std::optional<std::size_t> moved,
                             const std::function<bool(std::size_t)>& omitted,
                             std::size_t first, std::size_t* consumer) {
    if (function.frame.begins_at(target.id)) return {};
    PhysicalSet inputs;
    bool copies = false;
    for (std::size_t i = first; i < target.instructions.size(); ++i) {
        if (omitted && omitted(i)) continue;
        const auto& value = target.instructions[i];
        if (phi_instruction(value)) {
            for (std::size_t j = 0; j + 1 < value.operands.size(); j += 2) {
                const auto pred = std::get<machine::BlockOperand>(value.operands[j]).target;
                if (pred != from) continue;
                const auto src = std::get<machine::RegisterOperand>(value.operands[j + 1]).value;
                const auto source = register_units(subtarget, function, src);
                const auto dest = register_units(subtarget, function, value.defs.front());
                if (src != value.defs.front() && (source.none() || source != dest)) {
                    copies = true;
                    inputs |= source;
                }
                break;
            }
        } else if (i != moved && !is_frame_entry(value) && !frame_schedule_silent(function, value)) {
            if (copies) break;
            if (consumer) *consumer = i;
            // JR reads $ra. Fixed results are already in place.
            if (value.kind == machine::InstructionKind::Return &&
                std::ranges::all_of(value.uses, [](auto reg) {
                    return reg.kind == machine::RegisterKind::Physical;
                })) return {};
            if (value.kind == machine::InstructionKind::Call) {
                if (const auto* target_reg = std::get_if<machine::RegisterOperand>(&value.operands.front()))
                    return register_units(subtarget, function, target_reg->value);
                return {};
            }
            return register_units(subtarget, function, value.uses);
        }
    }
    return inputs;
}

// A store of one register to memory.
bool MachineLowerer::register_store(const machine::Instruction& instruction) {
    if (instruction.kind != machine::InstructionKind::Target ||
        instruction.patch || !instruction.defs.empty()) {
        return false;
    }
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::Store:
    case Opcode::Fstore:
    case Opcode::PointerStore:
    case Opcode::FpointerStore:
    case Opcode::GlobalStore:
    case Opcode::FglobalStore: return true;
    default: return false;
    }
}

// A store of one register to memory, which the scheduler keeps in order
// with the region's loads, stores, and operations that may trap.
bool MachineLowerer::ordered_store(const machine::Instruction& instruction) {
    return register_store(instruction) && instruction.clobbers.empty() &&
        std::none_of(instruction.uses.begin(), instruction.uses.end(),
                     [](machine::Register value) {
                         return value.kind ==
                                    machine::RegisterKind::Physical &&
                                value.id != 0;
                     });
}

bool MachineLowerer::scheduling_barrier(const machine::Instruction& instruction) const {
    // An operation that may trap, and a store outside functions with
    // registry instruction forms, keeps its order with loads and other
    // such operations through dependencies instead.
    if (ordered_stores_ && ordered_store(instruction)) return false;
    if (instruction.kind == machine::InstructionKind::ImplicitDef && latency_schedules_ && !naked_ &&
        subtarget_.has_feature(Feature::Rsp) && instruction.defs.front().kind == machine::RegisterKind::Virtual) return false;
    if (instruction.opcode == Opcode::RspSplat && instruction.operands.empty() &&
        latency_schedules_ && !naked_ && pair_schedule(subtarget_) &&
        instruction.uses.front().kind == machine::RegisterKind::Physical && !instruction.uses.front().id &&
        instruction.defs.front().kind == machine::RegisterKind::Virtual) return false;
    if (latency_schedules_ && !naked_ && subtarget_.has_feature(Feature::Rsp) &&
        pair_schedule(subtarget_) && instruction.opcode == Opcode::Machine &&
        !instruction.patch && !instruction.is_volatile_access && instruction.clobbers.empty()) {
        const auto& form = subtarget_.target().instructions.at(
            std::get<machine::ImmediateOperand>(instruction.operands.front()).value);
        const auto fixed = [](auto reg) { return reg.kind == machine::RegisterKind::Physical && reg.id; };
        return form.feature != "rsp" || form.volatile_effect || form.control != InstructionControlEffect::None ||
            std::ranges::any_of(instruction.uses, fixed) || std::ranges::any_of(instruction.defs, fixed);
    }
    if ((instruction.kind != machine::InstructionKind::Target &&
         instruction.kind != machine::InstructionKind::Copy) ||
        instruction.may_store ||
        (instruction.has_side_effects && !trap_only(instruction)) ||
        instruction.patch) {
        return true;
    }
    if (std::any_of(instruction.defs.begin(), instruction.defs.end(),
                    [](machine::Register value) {
                        return value.kind ==
                               machine::RegisterKind::Physical;
                    }) ||
        std::any_of(instruction.uses.begin(), instruction.uses.end(),
                    [](machine::Register value) {
                        return value.kind ==
                                   machine::RegisterKind::Physical &&
                               value.id != 0;
                    })) {
        return true;
    }
    return fixed_operation(decode_opcode(instruction.opcode));
}

// Operations that keep their places in their blocks: scheduling moves
// nothing past them.
bool MachineLowerer::fixed_operation(Opcode opcode) {
    switch (opcode) {
    case Opcode::UnalignedLoadSigned:
    case Opcode::UnalignedLoadUnsigned:
    case Opcode::UnalignedStore:
    case Opcode::AggregateLoad:
    case Opcode::AggregateStore:
    case Opcode::AggregateIndexedLoad:
    case Opcode::IncomingLoad:
    case Opcode::OutgoingLoad:
    case Opcode::Parameter:
    case Opcode::Fparameter:
    case Opcode::Phi:
    case Opcode::Patch:
    case Opcode::IntrinsicNoop:
    case Opcode::LifetimeStart:
    case Opcode::LifetimeEnd:
    case Opcode::AtomicLoad:
    case Opcode::AtomicStore:
    case Opcode::AtomicExchange:
    case Opcode::AtomicCompareExchange:
    case Opcode::AtomicAddDiscard:
    case Opcode::AtomicFetchAdd:
    case Opcode::AtomicFetchSub:
    case Opcode::AtomicFetchAnd:
    case Opcode::AtomicFetchXor:
    case Opcode::AtomicFetchOr:
    case Opcode::AtomicFetchUpdate:
    case Opcode::AtomicThreadFence:
    case Opcode::AtomicSignalFence:
    case Opcode::IncomingAddress:
    case Opcode::StackSave:
    case Opcode::StackAllocate:
    case Opcode::StackRestore:
    case Opcode::Invalid: return true;
    default: return false;
    }
}

// The -mtune latency of an operation: that of the instructions on its
// result path. A conversion counts its CVT or TRUNC alone; operations
// without one principal instruction count one cycle.
unsigned MachineLowerer::estimated_latency(const machine::Instruction& instruction,
                           bool split_writer_only) const {
    using I = Instruction;
    const auto bits = instruction.defs.empty()
        ? 32U : instruction.defs.front().mode.bits;
    const bool wide = bits == 64 && subtarget_.has_feature(Feature::Mips3);
    const bool single = bits <= 32;
    const bool wide_address = hir_.address_bits > 32;
    const auto sum = [&](std::initializer_list<I> path) {
        unsigned result{};
        for (const auto item : path) result += subtarget_.latency(item);
        return result;
    };
    const auto opcode = decode_opcode(instruction.opcode);
    if (subtarget_.has_feature(Feature::Rsp)) {
        if (bits == 128 && instruction.may_load && opcode != Opcode::Machine)
            return subtarget_.latency(*find_instruction_cost(subtarget_.target(), "lqv"));
        if (opcode == Opcode::RspExtract || opcode == Opcode::RspInsert || opcode == Opcode::RspSplat) {
            const bool zero = opcode == Opcode::RspSplat &&
                instruction.uses.front().kind == machine::RegisterKind::Physical && !instruction.uses.front().id;
            const auto op = zero ? "vxor" : opcode == Opcode::RspExtract ? "mfc2" : "mtc2";
            return subtarget_.latency(*find_instruction_cost(subtarget_.target(), op));
        }
    }
    if (const auto latency = load_latency(subtarget_, instruction)) {
        return latency;
    }
    switch (opcode) {
    case Opcode::Sdiv:
    case Opcode::Srem:
    case Opcode::Udiv:
    case Opcode::Urem:
        if (release6(subtarget_)) {
            const bool is_signed = opcode == Opcode::Sdiv || opcode == Opcode::Srem;
            if (opcode == Opcode::Sdiv || opcode == Opcode::Udiv) {
                return sum({wide ? (is_signed ? I::Ddiv : I::Ddivu)
                                 : (is_signed ? I::Div : I::Divu)});
            }
            return sum({wide ? (is_signed ? I::Dmod : I::Dmodu)
                             : (is_signed ? I::Mod : I::Modu)});
        }
        [[fallthrough]];
    case Opcode::Sdivrem:
    case Opcode::Udivrem:
        if (opcode == Opcode::Udiv || opcode == Opcode::Urem ||
            opcode == Opcode::Udivrem) {
            return sum({wide ? I::Ddivu : I::Divu, I::Mflo});
        }
        return sum({wide ? I::Ddiv : I::Div, I::Mflo});
    // A split writer makes HI/LO available to a separate read.
    case Opcode::MulStart:
    case Opcode::MultuStart:
        return sum({multiply_start_word(subtarget_, instruction)}) +
            (split_writer_only ? 0U : sum({opcode == Opcode::MulStart ? I::Mflo : I::Mfhi}));
    case Opcode::DivStart:
        return sum({operands_wide(instruction) ? I::Ddiv : I::Div}) +
            (split_writer_only ? 0U : sum({I::Mflo}));
    case Opcode::DivuStart:
        return sum({operands_wide(instruction) ? I::Ddivu : I::Divu}) +
            (split_writer_only ? 0U : sum({I::Mflo}));
    case Opcode::AtomicAddDiscard: {
        const auto& meta = std::get<machine::ImmediateOperand>(instruction.operands.back());
        return sum({I::Sync, meta.value == 64 ? I::Saad : I::Saa, I::Sync});
    }
    case Opcode::Mul:
        if (!wide && selects_three_operand_multiply(subtarget_)) {
            return sum({I::Mul});
        }
        if (!wide && selects_gpr_mult(subtarget_)) return sum({I::Mult});
        if (release6(subtarget_) || (wide && selects_octeon_dmul(subtarget_))) return sum({I::Dmul});
        return sum({wide ? I::Dmult : I::Mult, I::Mflo});
    case Opcode::Mulhs:
        if (release6(subtarget_)) return sum({wide ? I::Dmuh : I::Muh});
        return sum({wide ? I::Dmult : I::Mult, I::Mfhi});
    case Opcode::Mulhu:
        if (release6(subtarget_)) return sum({wide ? I::Dmuhu : I::Muhu});
        return sum({wide ? I::Dmultu : I::Multu, I::Mfhi});
    case Opcode::Fadd: return sum({single ? I::AddS : I::AddD});
    case Opcode::Fsub: return sum({single ? I::SubS : I::SubD});
    case Opcode::Fmul: return sum({single ? I::MulS : I::MulD});
    case Opcode::Fdiv: return sum({single ? I::DivS : I::DivD});
    case Opcode::Fextend: return sum({I::CvtDS});
    case Opcode::Ftruncate: return sum({I::CvtSD});
    case Opcode::Sitofp:
    case Opcode::Uitofp:
        return sum({!instruction.uses.empty() && instruction.uses.front().mode.bits > 32
                        ? (single ? I::CvtSL : I::CvtDL)
                        : (single ? I::CvtSW : I::CvtDW)});
    // MIPS I-III use a transferred register one instruction late.
    case Opcode::Freinterpret:
    case Opcode::Fconstant:
        return sum({I::Mtc1}) +
               (subtarget_.has_feature(Feature::FpuTransferInterlocks)
                    ? 0U : 1U);
    case Opcode::Fptosi:
    case Opcode::Fptoui:
    case Opcode::FtruncateInt:
        return sum({float_to_integer_word(instruction)});
    case Opcode::StackAddress:
    case Opcode::PointerOffset:
        return sum({wide_address ? I::Daddiu : I::Addiu});
    case Opcode::GlobalAddress:
    case Opcode::LabelAddress: {
        const auto* symbol = std::get_if<machine::SymbolOperand>(
            &instruction.operands.front());
        if (symbol && object_data_base(hir_, options_, *symbol)) {
            return sum({wide_address ? I::Daddiu : I::Addiu});
        }
        return sum({I::Lui, wide_address ? I::Daddiu : I::Addiu});
    }
    case Opcode::IndexedAddress: {
        // As form_indexed_address emits it: the add alone for a scale
        // of one, after a shift for a power of two, else a multiply.
        const auto scale = std::get<machine::ImmediateOperand>(
            instruction.operands.back()).value;
        const auto add = wide_address ? I::Daddu : I::Addu;
        if (scale <= 1) return sum({add});
        if (std::has_single_bit(scale)) {
            return sum({wide_address ? I::Dsll : I::Sll, add});
        }
        if (release6(subtarget_)) {
            return sum({wide_address ? I::Dmulu : I::Mulu, add});
        }
        return sum({wide_address ? I::Dmultu : I::Multu, I::Mflo, add});
    }
    case Opcode::Machine:
        return subtarget_.latency(
            subtarget_.target().form_instructions.at(
                std::get<machine::ImmediateOperand>(
                    instruction.operands.front())
                    .value));
    case Opcode::Clo:
        return sum({instruction.uses.front().mode.bits > 32 ? I::Dclo : I::Clo});
    case Opcode::Extract: return sum({wide ? I::Dext : I::Ext});
    case Opcode::Insert: return sum({wide ? I::Dins : I::Ins});
    case Opcode::ClearInsert:
        return sum({std::get<machine::ImmediateOperand>(instruction.operands[1]).value >= 32
                    ? I::Cins32 : I::Cins});
    case Opcode::SignedExtract:
        return sum({std::get<machine::ImmediateOperand>(instruction.operands[1]).value >= 32
                    ? I::Exts32 : I::Exts});
    case Opcode::ByteAdd: return sum({I::Baddu});
    case Opcode::MulAcc: return sum({I::Mtlo, wide ? I::Dmacc : I::Macc});
    case Opcode::Clz:
    case Opcode::Popcount:
    case Opcode::Bswap: {
        unsigned result{};
        for (const auto item : bit_operation_instructions(
                 subtarget_,
                 opcode == Opcode::Clz ? CostedBitOperation::CountLeadingZeros
                 : opcode == Opcode::Popcount ? CostedBitOperation::PopulationCount
                                              : CostedBitOperation::ByteSwap,
                 instruction.uses.front().mode.bits)) {
            result += subtarget_.latency(item);
        }
        return std::max(result, 1U);
    }
    default:
        return instruction.may_load ? sum({I::Lw}) : 1U;
    }
}

// The cycles an operation holds the single-issue pipeline: the -mtune
// issue cost of its principal instruction, which on CPUs without a
// pipelined FPU or multiplier is its latency.
unsigned MachineLowerer::estimated_issue(const machine::Instruction& instruction) const {
    using I = Instruction;
    const auto bits = instruction.defs.empty()
        ? 32U : instruction.defs.front().mode.bits;
    const bool wide = bits == 64 && subtarget_.has_feature(Feature::Mips3);
    const bool single = bits <= 32;
    const auto issue = [&](I item) {
        return std::max(1U, subtarget_.instruction_cost(item).issue);
    };
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::Sdiv:
    case Opcode::Srem:
    case Opcode::Sdivrem: return issue(wide ? I::Ddiv : I::Div);
    case Opcode::Udiv:
    case Opcode::Urem:
    case Opcode::Udivrem: return issue(wide ? I::Ddivu : I::Divu);
    case Opcode::Mul:
        if (!wide && selects_three_operand_multiply(subtarget_)) {
            return issue(I::Mul);
        }
        if (wide && selects_octeon_dmul(subtarget_)) return issue(I::Dmul);
        return issue(wide ? I::Dmult : I::Mult);
    case Opcode::MulStart:
    case Opcode::MultuStart:
        return issue(multiply_start_word(subtarget_, instruction));
    case Opcode::DivStart:
        return issue(operands_wide(instruction) ? I::Ddiv : I::Div);
    case Opcode::DivuStart:
        return issue(operands_wide(instruction) ? I::Ddivu : I::Divu);
    case Opcode::Mulhs: return issue(wide ? I::Dmult : I::Mult);
    case Opcode::Mulhu: return issue(wide ? I::Dmultu : I::Multu);
    case Opcode::Fadd: return issue(single ? I::AddS : I::AddD);
    case Opcode::Fsub: return issue(single ? I::SubS : I::SubD);
    case Opcode::Fmul: return issue(single ? I::MulS : I::MulD);
    case Opcode::Fdiv: return issue(single ? I::DivS : I::DivD);
    case Opcode::Fextend: return issue(I::CvtDS);
    case Opcode::Ftruncate: return issue(I::CvtSD);
    case Opcode::Sitofp:
    case Opcode::Uitofp:
        return issue(!instruction.uses.empty() && instruction.uses.front().mode.bits > 32
                         ? (single ? I::CvtSL : I::CvtDL)
                         : (single ? I::CvtSW : I::CvtDW));
    case Opcode::Fptosi:
    case Opcode::Fptoui:
    case Opcode::FtruncateInt:
        return issue(float_to_integer_word(instruction));
    case Opcode::Machine: {
        const auto index = std::get<machine::ImmediateOperand>(instruction.operands.front()).value;
        const auto feature = subtarget_.target().instructions.at(index).feature;
        if (feature != "mmi" && feature != "vu0" && feature != "rsp") return 1U;
        const auto opcode = subtarget_.target().form_instructions.at(index);
        return std::max(1U, subtarget_.instruction_cost(opcode).issue);
    }
    default: return 1U;
    }
}

Instruction MachineLowerer::float_to_integer_word(const machine::Instruction& instruction) const {
    using I = Instruction;
    const bool single = instruction.uses.empty() || instruction.uses.front().mode.bits <= 32;
    if (!instruction.defs.empty() && instruction.defs.front().mode.bits > 32)
        return single ? I::TruncLS : I::TruncLD;
    if (!subtarget_.has_feature(Feature::Mips2)) return single ? I::CvtWS : I::CvtWD;
    return single ? I::TruncWS : I::TruncWD;
}

// Whether a split HI/LO start computes on doublewords.
bool MachineLowerer::operands_wide(const machine::Instruction& instruction) const {
    return !instruction.uses.empty() &&
        instruction.uses.front().mode.bits == 64 &&
        subtarget_.has_feature(Feature::Mips3);
}

// How often a block runs relative to the function's entry: eight times
// per loop that contains it.
std::vector<std::uint64_t> MachineLowerer::block_weights(
    const machine::Function& function) {
    std::vector<std::uint64_t> weights;
    for (const auto depth : native::loop_depths(function)) {
        weights.push_back(std::uint64_t{1} << (3U * std::min(depth, 6U)));
    }
    return weights;
}

// The block weights that allocations are compared by: estimated
// frequencies, the entry's allocation_unit(), with loops running eight
// times as often as the blocks that enter them; one everywhere under a
// size goal, where a frame access or a move costs its bytes wherever it
// runs.
std::vector<std::uint64_t> MachineLowerer::allocation_weights(
    const machine::Function& function) const {
    if (options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize) {
        return std::vector<std::uint64_t>(function.blocks.size(), 1U);
    }
    return native::estimated_block_frequencies(function, allocation_unit());
}

// The weight of a function's entry in allocation_weights(): what a run
// of the function, as its saves of preserved registers, counts.
std::uint64_t MachineLowerer::allocation_unit() const {
    return options_.optimize_for == OptimizationGoal::Size ||
            options_.optimize_for == OptimizationGoal::MinimumSize ? 1U : 64U;
}

// Whether a load cannot fault wherever it runs: a naturally aligned
// load of constant bytes inside a slot of the function, or inside a
// defined, ordinary static object (as nonfaulting_load requires of a
// load that a delay slot runs on another path).
bool MachineLowerer::faultless_load(const machine::Instruction& value) const {
    if (!value.memory) return false;
    const auto& address = value.memory->address;
    if (address.index || address.offset < 0) return false;
    hir::TypeId type;
    std::uint64_t alignment{};
    if (address.base == mir::MemoryAddress::Base::Slot) {
        const auto& slot = source_->slots[address.id];
        type = slot.type;
        alignment = slot.minimum_alignment;
    } else if (address.base == mir::MemoryAddress::Base::Object) {
        const auto& object = hir_.object(hir::ObjectId{address.id});
        if (!object.definition || object.weak || object.is_thread_local) {
            return false;
        }
        type = object.type;
        alignment = object.minimum_alignment;
    } else {
        return false;
    }
    const auto size = hir::natural_size(hir_, type, subtarget_.target());
    alignment = std::max<std::uint64_t>(
        alignment,
        hir::layout_alignment(hir_, type, subtarget_.target()).value_or(1));
    const auto offset = static_cast<std::uint64_t>(address.offset);
    const auto access = value.memory->size;
    return size && offset % access == 0 && alignment % access == 0 &&
        offset + access <= *size;
}

namespace {

// The accumulator and the flags hold one value at a time. Where a value is
// read, no other writer may stand between its writer and its last reader;
// a result that nothing reads goes wherever no such value lives. Most sums
// clear the carry, each as the one before: those share one value.
class ImplicitValues {
public:
    // `after` holds what the code behind the region reads.
    ImplicitValues(std::span<const ValueIssue> ops, unsigned after) : ops_(ops), held_(ops.size()), made_(ops.size()) {
        std::vector<std::pair<std::size_t, std::size_t>> copies;
        for (unsigned unit = 0; unit < rsp_resources.size(); ++unit) {
            const auto bit = 1U << unit;
            auto current = add(unit, {});
            bool clear = false;
            for (std::size_t i = 0; i < ops.size(); ++i) {
                const bool clears = ops[i].clears & bit;
                if ((ops[i].reads & bit) || (clear && clears)) {
                    values_[current].readers.push_back(i);
                    held_[i].push_back(current);
                }
                if (ops[i].spoils & bit) copies.emplace_back(i, current);
                if (!(ops[i].writes & bit) || (clear && clears)) continue;
                clear = clears;
                current = add(unit, i);
                made_[i].push_back(current);
            }
            values_[current].outlives = after & bit;
        }
        // A copy between two readers of a value keeps it at its own cost.
        for (const auto [i, current] : copies) {
            const auto& value = values_[current];
            if (!value.outlives && std::ranges::none_of(value.readers, [i](auto reader) { return reader > i; }))
                made_[i].push_back(add(value.unit, i));
            else kept_.push_back(i);
        }
    }

    // The copies that must keep what a unit holds.
    const std::vector<std::size_t>& kept() const { return kept_; }

    // Adds the order that these values impose whatever the schedule.
    template <typename Edge>
    void order(std::vector<std::vector<std::size_t>>& successors, Edge edge) const {
        for (const auto& value : values_) for (const auto reader : value.readers) {
            if (value.writer) edge(*value.writer, reader);
            // Of the readers the one that writes the next value comes last.
            if (std::ranges::any_of(made_[reader], [&](auto v) { return values_[v].unit == value.unit; }))
                for (const auto other : value.readers) if (other != reader) edge(other, reader);
        }
        // Another writer in front of a value whose reader needs its result,
        // or behind one that it needs, must not wait for the other's end.
        for (bool changed = true; changed;) {
            changed = false;
            const auto reach = closure(successors);
            const auto precede = [&](std::size_t a, std::size_t b) {
                if (a == b || reach[a][b]) return;
                edge(a, b);
                changed = true;
            };
            for (const auto& value : values_) {
                if (!value.writer || (value.readers.empty() && !value.outlives)) continue;
                for (const auto& other : values_) {
                    if (other.unit != value.unit || !other.writer || other.writer == value.writer) continue;
                    const auto x = *other.writer, w = *value.writer;
                    if (x < w) {
                        if (value.outlives || std::ranges::any_of(value.readers, [&](auto r) { return reach[x][r]; }))
                            precede(x, w);
                    } else if (reach[w][x] || std::ranges::any_of(value.readers, [&](auto r) { return reach[r][x]; })) {
                        for (const auto r : value.readers) precede(r, x);
                    }
                }
            }
        }
    }

    // The sums that pass through the accumulator: what each operation of one
    // adds to the clock of the first. None starts before all that it reads
    // has started, so that it does not wait with the accumulator in use.
    struct Sum { std::size_t first{}; std::vector<std::pair<std::size_t, unsigned>> steps; };
    std::vector<Sum> sums() const {
        std::vector<std::size_t> first(ops_.size());
        std::iota(first.begin(), first.end(), 0U);
        for (std::size_t i = 0; i < ops_.size(); ++i) for (const auto v : held_[i])
            if (values_[v].unit < 3 && values_[v].writer) first[i] = std::min(first[i], first[*values_[v].writer]);
        std::map<std::size_t, Sum> result;
        std::vector<unsigned> at(ops_.size());
        for (std::size_t i = 0; i < ops_.size(); ++i) {
            if (first[i] == i) continue;
            for (const auto v : held_[i])
                if (values_[v].unit < 3 && values_[v].writer) at[i] = std::max(at[i], at[*values_[v].writer] + 1);
            for (const auto input : ops_[i].inputs)
                if (first[input] == first[i]) at[i] = std::max(at[i], at[input] + ops_[input].latency);
            auto& sum = result[first[i]];
            sum.first = first[i];
            sum.steps.emplace_back(i, at[i]);
        }
        std::vector<Sum> sums;
        for (auto& [start, sum] : result) sums.push_back(std::move(sum));
        return sums;
    }

    static std::vector<std::vector<bool>> closure(const std::vector<std::vector<std::size_t>>& successors) {
        std::vector<std::vector<bool>> reach(successors.size(), std::vector<bool>(successors.size()));
        for (std::size_t i = successors.size(); i-- > 0;) for (const auto next : successors[i]) {
            reach[i][next] = true;
            for (std::size_t n = 0; n < reach.size(); ++n) if (reach[next][n]) reach[i][n] = true;
        }
        return reach;
    }

    // What each unit holds while a schedule is built, and its reads to come.
    struct State { std::array<std::size_t, rsp_resources.size()> value{}; std::array<std::size_t, rsp_resources.size()> left{}; };
    State start() const {
        State state;
        for (std::size_t v = values_.size(); v-- > 0;) if (!values_[v].writer) hold(state, v);
        return state;
    }
    bool blocked(const State& state, std::size_t i) const {
        return std::ranges::any_of(made_[i], [&](auto v) {
            const auto unit = values_[v].unit;
            const bool last = std::ranges::find(held_[i], state.value[unit]) != held_[i].end();
            return state.left[unit] > (last ? 1U : 0U);
        });
    }
    void issue(State& state, std::size_t i) const {
        for (const auto v : held_[i]) --state.left[values_[v].unit];
        for (const auto v : made_[i]) hold(state, v);
    }

private:
    struct Value { unsigned unit{}; std::optional<std::size_t> writer; std::vector<std::size_t> readers; bool outlives{}; };

    std::size_t add(unsigned unit, std::optional<std::size_t> writer) {
        values_.push_back({unit, writer, {}, false});
        return values_.size() - 1;
    }
    void hold(State& state, std::size_t v) const {
        state.value[values_[v].unit] = v;
        state.left[values_[v].unit] = values_[v].readers.size();
    }

    std::span<const ValueIssue> ops_;
    std::vector<Value> values_;
    std::vector<std::vector<std::size_t>> held_, made_;
    std::vector<std::size_t> kept_;
};

} // namespace

// The accumulator parts and flags that an operation reads and writes.
std::pair<unsigned, unsigned> MachineLowerer::implicit_units(const machine::Instruction& word) const {
    if (word.opcode != Opcode::Machine) return {};
    const auto& form = subtarget_.target().instructions.at(
        std::get<machine::ImmediateOperand>(word.operands.front()).value);
    const auto mask = [&](const auto& names) {
        unsigned bits = 0;
        for (const auto name : names) if (auto unit = rsp_resource(form, word, name)) bits |= 1U << *unit;
        return bits;
    };
    return {mask(form.implicit_reads), mask(form.implicit_writes)};
}

// What the clock of two pipes needs to know of an operation, but its inputs.
ValueIssue MachineLowerer::issue_facts(const machine::Instruction& word) const {
    ValueIssue op;
    op.latency = estimated_latency(word);
    op.interval = estimated_issue(word);
    op.copy = word.kind == machine::InstructionKind::Copy || word.kind == machine::InstructionKind::ImplicitDef ||
        word.opcode == Opcode::Reinterpret;
    op.load = word.may_load;
    op.store = word.may_store;
    if (op.load || op.store) op.kind = IssueClass::Memory;
    if (word.opcode == Opcode::Machine) {
        const auto& form = subtarget_.target().instructions.at(
            std::get<machine::ImmediateOperand>(word.operands.front()).value);
        if (!op.load && !op.store)
            op.kind = form.assembly_mnemonic.starts_with('v') ? IssueClass::Cop2 : IssueClass::Move2;
    } else if (zero_vector(word)) {
        op.kind = IssueClass::Cop2;
        op.spoils = rsp_low;
    } else if (word.opcode == Opcode::RspSplat && !op.load) {
        op.kind = IssueClass::Move2;
        op.repeats = 8;
    } else if (word.opcode == Opcode::RspInsert || word.opcode == Opcode::RspExtract) {
        op.kind = IssueClass::Move2;
    }
    std::tie(op.reads, op.writes) = implicit_units(word);
    if (word.opcode == Opcode::Machine && clears_carry(subtarget_.target().instructions.at(
            std::get<machine::ImmediateOperand>(word.operands.front()).value))) op.clears = 1U << 3;
    if (op.kind == IssueClass::Move2 && PairIssue(subtarget_).cost(IssueClass::MoveAccess))
        op.load = op.store = true;
    return op;
}

bool MachineLowerer::schedule_region(std::vector<machine::Instruction>& instructions,
                     std::size_t begin, std::size_t end,
                     machine::BlockId owner,
                     const RegionContext& context) {
    const auto count = end - begin;
    if (count < 2) return false;

    // Phi updates on a loop backedge are distinct SSA names. The
    // relationship keeps scheduling from placing a destructive/coalesced
    // update ahead of a use of the current iteration's phi value that
    // does not depend on it, wherever selection placed the two, also
    // when the update reaches its PHI through a later block (a latch).
    const auto& backedge_phi_sources = context.phi_updates;

    std::unordered_map<std::uint32_t, std::size_t> definition;
    for (std::size_t index = 0; index < count; ++index) {
        for (const auto& value : instructions[begin + index].defs) {
            if (value.kind == machine::RegisterKind::Virtual) {
                definition.emplace(value.id, index);
            }
        }
    }
    const bool pairs = latency_schedules_ && !naked_ && subtarget_.has_feature(Feature::Rsp) &&
        pair_schedule(subtarget_);
    std::vector<ValueIssue> issue_ops;
    if (pairs) issue_ops.resize(count);
    // The region's virtual registers by dense number, so that what the
    // schedules track per value costs the region's size rather than the
    // function's, with each instruction's reads and writes of them (as
    // often as it names them), their banks, and whether the region
    // defines them.
    std::unordered_map<std::uint32_t, std::uint32_t> number;
    std::vector<std::uint32_t> ids;
    std::vector<std::vector<std::uint32_t>> reads(count);
    std::vector<std::vector<std::uint32_t>> writes(count);
    const auto add_numbered = [&](const std::vector<machine::Register>& values,
                                  std::vector<std::uint32_t>& numbered) {
        for (const auto& value : values) {
            if (value.kind != machine::RegisterKind::Virtual ||
                value.id >= current_.virtual_registers.size()) {
                continue;
            }
            const auto [found, added] = number.try_emplace(
                value.id, static_cast<std::uint32_t>(ids.size()));
            if (added) ids.push_back(value.id);
            numbered.push_back(found->second);
        }
    };
    for (std::size_t index = 0; index < count; ++index) {
        add_numbered(instructions[begin + index].uses, reads[index]);
        add_numbered(instructions[begin + index].defs, writes[index]);
    }
    std::vector<std::size_t> banks(ids.size());
    std::vector<bool> defined(ids.size());
    for (std::size_t value = 0; value < ids.size(); ++value) {
        banks[value] = static_cast<std::size_t>(
            current_.virtual_register_classes[ids[value]]);
        defined[value] = definition.contains(ids[value]);
    }
    std::vector<std::vector<std::size_t>> successors(count);
    std::vector<std::size_t> indegree(count);
    std::vector<std::size_t> remaining_uses(ids.size());
    std::vector<bool> region_use(ids.size());
    std::vector<std::vector<std::size_t>> readers(ids.size());
    if (pairs) for (std::size_t index = 0; index < count; ++index)
        for (const auto value : reads[index]) readers[value].push_back(index);
    AccessOrder accesses{
        std::span<const machine::Instruction>(instructions.data() + begin,
                                              count),
        [this](const machine::Instruction& value) {
            return faultless_load(value);
        }};
    for (std::size_t index = 0; index < count; ++index) {
        std::unordered_set<std::size_t> dependencies;
        for (const auto value : reads[index]) {
            ++remaining_uses[value];
            region_use[value] = true;
        }
        for (const auto& value : instructions[begin + index].uses) {
            if (value.kind != machine::RegisterKind::Virtual) continue;
            const auto found = definition.find(value.id);
            if (found != definition.end() && found->second != index) {
                dependencies.insert(found->second);
            }
        }
        accesses.add(index, [&](std::size_t earlier) {
            dependencies.insert(earlier);
        });
        if (pairs) {
            const auto& word = instructions[begin + index];
            auto& op = issue_ops[index] = issue_facts(word);
            // A vector whose source lives on needs the copy. Otherwise it
            // stays in its register, if all that read it come first.
            if (word.kind == machine::InstructionKind::Copy && word.defs.front().mode.bits == 128 && !reads[index].empty()) {
                const auto source = reads[index].front();
                if (readers[source].back() > index ||
                    std::ranges::find(context.read_after, ids[source]) != context.read_after.end()) {
                    op.copy = false;
                    op.kind = IssueClass::Cop2;
                    op.latency = subtarget_.latency(*find_instruction_cost(subtarget_.target(), "vor"));
                    op.spoils = rsp_low;
                } else {
                    for (const auto reader : readers[source]) if (reader < index) dependencies.insert(reader);
                }
            }
            for (std::size_t i = 0; i < word.uses.size(); ++i) {
                const auto use = word.uses[i];
                if (use.kind != machine::RegisterKind::Virtual || (word.opcode == Opcode::RspInsert && !i) ||
                    std::ranges::any_of(word.ties, [&](auto tie) { return tie.use == i; })) continue;
                if (const auto it = definition.find(use.id); it != definition.end())
                    op.inputs.push_back(it->second);
                else if (const auto phi = context.carried.find(use.id); phi != context.carried.end())
                    if (const auto update = definition.find(phi->second); update != definition.end())
                        op.carried.push_back(update->second);
            }
        }
        indegree[index] = dependencies.size();
        for (const auto dependency : dependencies) {
            successors[dependency].push_back(index);
        }
    }
    std::optional<ImplicitValues> implicit;
    std::vector<bool> continues(count);
    const auto add_edge = [](auto& to, auto& before, std::size_t from, std::size_t node) {
        if (std::ranges::find(to[from], node) != to[from].end()) return;
        to[from].push_back(node);
        ++before[node];
    };
    if (pairs) {
        implicit.emplace(issue_ops, context.units_after);
        for (const auto i : implicit->kept()) {
            issue_ops[i].kind = IssueClass::Move2;
            issue_ops[i].repeats = lane_transfers(instructions[begin + i]);
        }
        implicit->order(successors, [&](std::size_t from, std::size_t to) { add_edge(successors, indegree, from, to); });
    }
    // A value that code after this region reads remains live when the
    // local schedule ends. Account for one sentinel use so pressure
    // scoring does not incorrectly treat it as a dead temporary.
    for (const auto id : context.read_after) {
        if (const auto found = number.find(id); found != number.end()) {
            ++remaining_uses[found->second];
        }
    }
    const auto initial_remaining_uses = remaining_uses;
    // Whether `to` depends on `from`, through the edges so far.
    const auto reaches = [&](std::size_t from, std::size_t to) {
        std::vector<bool> seen(count);
        std::vector<std::size_t> pending{from};
        seen[from] = true;
        while (!pending.empty()) {
            const auto node = pending.back();
            pending.pop_back();
            if (node == to) return true;
            for (const auto successor : successors[node]) {
                if (!seen[successor]) {
                    seen[successor] = true;
                    pending.push_back(successor);
                }
            }
        }
        return false;
    };
    // The region's updates in order, each with its PHIs by number, so
    // that where reads and updates form a cycle the first updates keep
    // their order.
    std::vector<std::pair<std::size_t, std::uint32_t>> updates;
    for (const auto& [update_value, phi_value] : backedge_phi_sources) {
        const auto update = definition.find(update_value);
        if (update != definition.end()) {
            updates.emplace_back(update->second, phi_value);
        }
    }
    std::sort(updates.begin(), updates.end());
    // On a latency tie prefer ending the old pointer's live range
    // before its update. Allocation can then coalesce the loop PHI.
    bool sinks_pointer_update = false;
    for (const auto& [update, phi_value] : updates) {
        for (std::size_t index = 0; index < count; ++index) {
            const bool uses_phi = index != update &&
                std::any_of(
                    instructions[begin + index].uses.begin(),
                    instructions[begin + index].uses.end(),
                    [&](machine::Register use) {
                        return use.kind == machine::RegisterKind::Virtual &&
                               use.id == phi_value;
                    });
            if (!uses_phi ||
                std::find(successors[index].begin(),
                          successors[index].end(), update) !=
                    successors[index].end() ||
                reaches(update, index)) {
                continue;
            }
            successors[index].push_back(update);
            ++indegree[update];
            const auto& step = instructions[begin + update];
            const auto& use = instructions[begin + index];
            if (index > update && step.opcode == Opcode::PointerOffset &&
                use.may_store && use.uses.front() == step.uses.front() &&
                step.uses.front().id == phi_value)
                sinks_pointer_update = true;
        }
    }

    // Price each loaded input before considering a different HI/LO
    // schedule. Only a region with such an input to a split writer
    // needs the alternative timing for its result read.
    std::vector<std::vector<std::size_t>> operand_loads(count);
    std::vector<unsigned> gaps(count);
    bool loaded_hilo_operand = false;
    if (latency_schedules_) {
        for (std::size_t index = 0; index < count; ++index) {
            gaps[index] = load_gap(subtarget_, instructions[begin + index]);
        }
        for (std::size_t index = 0; index < count; ++index) {
            const auto& reader = instructions[begin + index];
            for (const auto use : reader.uses) {
                if (use.kind != machine::RegisterKind::Virtual) continue;
                const auto producer = definition.find(use.id);
                if (producer != definition.end() && producer->second != index &&
                    gaps[producer->second] != 0) {
                    operand_loads[index].push_back(producer->second);
                }
            }
            loaded_hilo_operand = loaded_hilo_operand ||
                (!operand_loads[index].empty() &&
                 split_hilo_start(decode_opcode(reader.opcode)));
        }
    }
    const auto latency_of = [&](std::size_t index) {
        return estimated_latency(instructions[begin + index],
                                 loaded_hilo_operand);
    };
    // Heights from the last nodes of the dependence order back, as a
    // use may now precede an update that selection placed before it.
    std::vector<std::size_t> dependence_order;
    dependence_order.reserve(count);
    {
        auto waiting = indegree;
        for (std::size_t index = 0; index < count; ++index) {
            if (waiting[index] == 0) dependence_order.push_back(index);
        }
        for (std::size_t at = 0; at < dependence_order.size(); ++at) {
            for (const auto successor : successors[dependence_order[at]]) {
                if (--waiting[successor] == 0) {
                    dependence_order.push_back(successor);
                }
            }
        }
    }
    std::vector<unsigned> critical_height(count);
    for (auto node = dependence_order.rbegin();
         node != dependence_order.rend(); ++node) {
        unsigned successor_height{};
        for (const auto successor : successors[*node]) {
            successor_height = std::max(
                successor_height, critical_height[successor]);
        }
        critical_height[*node] =
            latency_of(*node) +
            successor_height;
    }

    std::vector<bool> prefer_early(count);
    for (std::size_t index = 0; index < count; ++index) {
        prefer_early[index] = std::any_of(
            instructions[begin + index].defs.begin(),
            instructions[begin + index].defs.end(),
            [&](machine::Register value) {
                return value.kind == machine::RegisterKind::Virtual &&
                       backedge_phi_sources.contains(value.id);
            });
    }

    const bool compact =
        options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize;
    const bool speed =
        options_.optimize_for == OptimizationGoal::Speed;
    // Size modes score by pressure first; a latency-scored schedule is
    // also tried there and kept only if it does not raise the peak.
    const auto pressure_weight = [&](std::uint32_t id, bool latency) {
        if (id < current_.virtual_register_classes.size()) {
            const auto register_class =
                current_.virtual_register_classes[id];
            // Memory-class virtuals include effect and architectural-
            // resource tokens. They impose ordering through dependencies
            // but consume no allocatable register.
            if (register_class ==
                    machine::VirtualRegisterClass::Memory) {
                return 0;
            }
            if (!latency) return compact ? 40 : 24;
            if (register_class ==
                    machine::VirtualRegisterClass::Floating) {
                // A latency-bearing floating operation commonly has
                // several independent unrolled lanes available. Keeping
                // every lane in one short-lived temporary serializes those
                // chains.
                return 4;
            }
            if (register_class ==
                    machine::VirtualRegisterClass::Integer) {
                // Integer address and HI/LO chains have shorter latency,
                // so retain more pressure bias than floating point while
                // still allowing independent loads/shifts to start early.
                return 8;
            }
        }
        // Hard per-bank budgets and the post-schedule profitability check
        // below remain authoritative; this weight only chooses among
        // otherwise-ready nodes.
        return compact ? 40 : 24;
    };
    // Leave two colors for loop-PHI interference and short spill ranges that
    // are not visible in a single straight-line scheduling region.
    constexpr unsigned schedulable_gpr_peak = 17U;
    constexpr unsigned schedulable_fpr_peak = 11U;
    const auto opcode_at = [&](std::size_t index) {
        return decode_opcode(instructions[begin + index].opcode);
    };
    const auto starts_hilo_operation = [&](std::size_t index) {
        return split_hilo_start(opcode_at(index)) ||
            atomic_hilo_operation(instructions[begin + index]);
    };
    const auto reads_split_hilo = [&](std::size_t index) {
        return split_hilo_read(opcode_at(index));
    };
    const auto completes_atomic_hilo = [&](std::size_t index) {
        return !split_hilo_start(opcode_at(index)) &&
            atomic_hilo_operation(instructions[begin + index]);
    };
    const auto result_wait = [&](std::size_t index) {
        const auto& writer = instructions[begin + index];
        const auto latency = latency_of(index);
        if (!loaded_hilo_operand) return latency;
        return latency - std::min(latency, estimated_issue(writer));
    };
    // Score repeated uses together. The multiplicity belongs to the
    // instruction and stays the same throughout every schedule.
    std::vector<std::vector<std::pair<std::uint32_t, unsigned>>> consumed(count);
    for (std::size_t index = 0; index < count; ++index) {
        auto& uses = consumed[index];
        for (const auto value : reads[index]) {
            const auto match = std::find_if(uses.begin(), uses.end(),
                [&](const auto& use) { return use.first == value; });
            if (match == uses.end()) uses.emplace_back(value, 1);
            else ++match->second;
        }
    }
    // A long region can have thousands of ready instructions. Those
    // with the same inputs, hazards and live result banks get the
    // same adjustments for pressure and waits at every step. In SSA
    // no use of a result can issue before its definition.
    std::vector<std::size_t> group;
    std::size_t groups{};
    if (count >= 64 && !pairs) {
        struct Key {
            Opcode opcode;
            bool hilo;
            std::array<unsigned, 4> results{};
            std::vector<std::uint32_t> inputs;
            auto operator<=>(const Key&) const = default;
        };
        std::map<Key, std::size_t> names;
        for (std::size_t index = 0; index < count; ++index) {
            Key key{opcode_at(index), starts_hilo_operation(index), {}, reads[index]};
            for (const auto value : writes[index]) {
                if (remaining_uses[value]) ++key.results[banks[value]];
            }
            group.push_back(names.try_emplace(std::move(key), names.size()).first->second);
        }
        groups = names.size();
    }
    const auto ready_indegree = indegree;
    // A sum through the accumulator may also wait until all that it reads
    // is on its way, and start as late as that arrives. `awaited` holds
    // what the later operations of a first one read, and when.
    auto gathered = successors;
    auto gathered_indegree = indegree;
    std::vector<std::vector<std::pair<std::size_t, unsigned>>> awaited(pairs ? count : 0);
    if (pairs) {
        const auto reach = ImplicitValues::closure(successors);
        for (const auto& [first, steps] : implicit->sums()) for (const auto& [step, at] : steps) {
            continues[step] = true;
            for (std::size_t from = 0; from < count; ++from)
                if (from != first && !reach[first][from] && std::ranges::find(successors[from], step) != successors[from].end())
                    add_edge(gathered, gathered_indegree, from, first);
            for (const auto input : issue_ops[step].inputs)
                if (input != first && !reach[first][input]) awaited[first].emplace_back(input, at);
        }
    }
    const auto ready_uses = remaining_uses;
    // How long before the end each operation starts at the latest when two
    // pipes are filled from there in the reverse order of a plan. Unlike the
    // longest path this counts the work that waits for the same pipe.
    const auto late_starts = [&](const std::vector<std::size_t>& plan) {
        std::vector<unsigned> height(count);
        std::array<std::vector<bool>, 2> busy;
        for (auto it = plan.rbegin(); it != plan.rend(); ++it) {
            const auto& op = issue_ops[*it];
            unsigned at = 0;
            for (const auto next : successors[*it]) {
                const bool reads = std::ranges::find(issue_ops[next].inputs, *it) != issue_ops[next].inputs.end();
                at = std::max(at, height[next] + (op.copy ? 0U : reads ? op.latency : 1U));
            }
            if (!op.copy) {
                auto& pipe = busy[op.kind == IssueClass::Cop2];
                while (at < pipe.size() && pipe[at]) ++at;
                if (pipe.size() <= at) pipe.resize(at + 1);
                pipe[at] = true;
            }
            height[*it] = at;
        }
        return height;
    };
    auto height = critical_height;
    // `peaks`, when given, replaces the schedulable peaks per bank. A `trial`
    // shakes the priorities a little; its odd ones gather sums.
    const auto greedy = [&](bool latency, bool avoid_waits,
                            const std::array<unsigned, 4>* peaks = nullptr, unsigned trial = 0, unsigned reserved = 0)
        -> std::optional<std::vector<std::size_t>> {
        const bool gathers = pairs && trial % 2;
        const auto& followers = gathers ? gathered : successors;
        auto pending = gathers ? gathered_indegree : ready_indegree;
        auto uses_left = ready_uses;
        std::vector<bool> emitted(count);
        // Ties are broken by the original index, independently of
        // the order in which instructions become ready.
        std::vector<std::size_t> ready;
        const bool by_pressure = compact && !latency;
        const auto priority = [&](std::size_t index) {
            return static_cast<int>(height[index]) * (by_pressure ? 1 : 2) +
                (prefer_early[index] ? (by_pressure ? 1 : 4) : 0);
        };
        const auto lower = [&](std::size_t a, std::size_t b) {
            return priority(a) != priority(b) ? priority(a) < priority(b) : a > b;
        };
        // Only a group's highest priority member competes for issue.
        std::vector<std::vector<std::size_t>> queues(groups);
        const auto admit = [&](std::size_t index) {
            if (group.empty()) {
                ready.push_back(index);
                return;
            }
            auto& queue = queues[group[index]];
            if (queue.empty()) ready.push_back(index);
            else if (lower(queue.front(), index))
                std::replace(ready.begin(), ready.end(), queue.front(), index);
            queue.push_back(index);
            std::push_heap(queue.begin(), queue.end(), lower);
        };
        for (std::size_t index = 0; index < count; ++index)
            if (!pending[index]) admit(index);
        std::vector<std::size_t> order;
        order.reserve(count);
        std::vector<bool> scheduled_live(ids.size());
        std::array<unsigned, 4> scheduled_live_counts{};
        for (std::size_t value = 0; value < ids.size(); ++value) {
            scheduled_live[value] = region_use[value] && !defined[value];
            if (scheduled_live[value]) ++scheduled_live_counts[banks[value]];
        }
        const auto projected_pressure = [&](std::size_t index) {
            auto projected = scheduled_live_counts;
            for (const auto& [value, uses] : consumed[index]) {
                if (scheduled_live[value] &&
                    uses_left[value] <= uses &&
                    projected[banks[value]] != 0) {
                    --projected[banks[value]];
                }
            }
            for (const auto value : writes[index]) {
                if (uses_left[value] != 0 && !scheduled_live[value]) {
                    ++projected[banks[value]];
                }
            }
            return projected;
        };
        unsigned hilo_write_gap{};
        unsigned hilo_result_gap{};
        // Under -mfix4300 the emitter separates consecutive floating
        // multiplies with a NOP: after one, prefer ready work that is
        // not another.
        const bool separate_multiplies =
            subtarget_.has_feature(Feature::Fix4300);
        bool after_multiply = false;
        // Without FPU transfer interlocks, the register a transfer writes is
        // usable one instruction late: prefer ready work that does not read
        // it, so the emitter need not separate the two with a NOP.
        std::optional<std::uint32_t> delayed_result;
        const auto reads_delayed_result = [&](std::size_t index) {
            const auto& uses = instructions[begin + index].uses;
            return delayed_result &&
                std::any_of(uses.begin(), uses.end(),
                            [&](machine::Register use) {
                                return use.kind ==
                                           machine::RegisterKind::Virtual &&
                                       use.id == *delayed_result;
                            });
        };
        // A latency-scored schedule tracks when each loaded value is
        // ready and prefers ready work that does not wait for one.
        std::vector<unsigned> ready_at(count);
        std::optional<ValueClock> clock;
        ImplicitValues::State held;
        if (pairs) {
            clock.emplace(subtarget_, issue_ops);
            held = implicit->start();
        }
        std::vector<std::size_t> open;
        unsigned cycle{};
        const auto wait = [&](std::size_t index) {
            unsigned start = cycle;
            for (const auto use : instructions[begin + index].uses) {
                if (use.kind != machine::RegisterKind::Virtual) continue;
                const auto producer = definition.find(use.id);
                if (producer != definition.end() &&
                    producer->second != index &&
                    emitted[producer->second] &&
                    instructions[begin + producer->second].may_load) {
                    start = std::max(start, ready_at[producer->second]);
                }
            }
            return start - cycle;
        };
        while (order.size() != count) {
            if (pairs) {
                open.clear();
                std::ranges::copy_if(ready, std::back_inserter(open), [&](auto i) { return !implicit->blocked(held, i); });
            }
            const auto& candidates = pairs ? open : ready;
            std::optional<std::size_t> best;
            int best_score = std::numeric_limits<int>::min();
            unsigned earliest{};
            const bool ready_without_wait = avoid_waits &&
                std::ranges::any_of(candidates, [&](auto index) { return wait(index) == 0; });
            const bool ready_independent_of_transfer = delayed_result &&
                !std::ranges::all_of(candidates, reads_delayed_result);
            const bool ready_non_hilo_writer = hilo_write_gap &&
                !std::ranges::all_of(candidates, starts_hilo_operation);
            const bool ready_non_hilo_read = hilo_result_gap &&
                !std::ranges::all_of(candidates, reads_split_hilo);
            const bool ready_non_multiply = separate_multiplies && after_multiply &&
                std::ranges::any_of(candidates, [&](auto index) { return opcode_at(index) != Opcode::Fmul; });
            const auto floating_bank = static_cast<std::size_t>(
                machine::VirtualRegisterClass::Floating);
            const auto integer_bank = static_cast<std::size_t>(
                machine::VirtualRegisterClass::Integer);
            const auto integer_limit = std::max(
                peaks ? (*peaks)[integer_bank] : schedulable_gpr_peak,
                scheduled_live_counts[integer_bank]);
            const auto floating_limit = std::max(
                peaks ? (*peaks)[floating_bank] : schedulable_fpr_peak,
                scheduled_live_counts[floating_bank]);
            const bool ready_within_pressure_budget = std::ranges::any_of(candidates, [&](auto index) {
                const auto projected = projected_pressure(index);
                return projected[integer_bank] <= integer_limit &&
                       projected[floating_bank] <= floating_limit;
            });
            for (const auto index : candidates) {
                const auto& candidate = instructions[begin + index];
                int pressure_delta{};
                for (const auto value : writes[index]) {
                    if (uses_left[value] != 0) {
                        pressure_delta -=
                            pressure_weight(ids[value], latency);
                    }
                }
                for (const auto& [value, uses] : consumed[index]) {
                    if (uses_left[value] <= uses) {
                        pressure_delta +=
                            pressure_weight(ids[value], latency);
                    }
                }
                // VR4300 has a small allocatable bank and spilling costs more
                // instructions than a modest latency win can repay.  Prefer a
                // ready node that closes live ranges; use critical height to
                // choose among schedules with comparable pressure.
                int score = priority(index) + pressure_delta;
                // MFHI/MFLO on pre-interlocked MIPS forbids a following
                // HI/LO writer for two architectural instructions. Prefer
                // ready scalar work during that window so the emitter does
                // not have to repair the schedule with NOPs.
                if (hilo_write_gap != 0 && ready_non_hilo_writer &&
                    starts_hilo_operation(index)) {
                    score -= 10000;
                }
                // A split MFLO is data-ready only after the multiply latency.
                // Prefer independent ready work during that interval.  The
                // dependency token still forces the read after its writer and
                // serializes every other use of the architectural HI/LO pair.
                if (hilo_result_gap != 0 && ready_non_hilo_read &&
                    reads_split_hilo(index)) {
                    score -= 10000;
                }
                if (ready_independent_of_transfer &&
                    reads_delayed_result(index)) {
                    score -= 10000;
                }
                if (ready_non_multiply &&
                    opcode_at(index) == Opcode::Fmul) {
                    score -= 10000;
                }
                unsigned at = 0;
                if (clock) {
                    const auto time = clock->start(index);
                    at = time.at;
                    if (gathers) for (const auto [input, later] : awaited[index])
                        at = std::max(at, clock->ready(input) - std::min(clock->ready(input), later));
                    // A partner that is not ready holds up the word before it.
                    at = 2 * at + (time.paired && at >= clock->cycle());
                    score = priority(index) + (latency ? 0 : pressure_delta);
                    // Some steps of pointers and counters wait for such a place.
                    if ((reserved >> index % 16 & 1) && issue_ops[index].kind == IssueClass::Alu &&
                        !issue_ops[index].copy && successors[index].empty()) {
                        at = std::max(at, 2 * clock->cycle());
                        score -= 10000;
                    }
                    if (trial > 1)
                        score += static_cast<int>((static_cast<unsigned>(index) * 2654435761U ^ trial / 2 * 2246822519U) * 3266489917U >> 28);
                    if (continues[index]) score += 10000;
                } else if (ready_without_wait) {
                    score -= 1000 * static_cast<int>(wait(index));
                }
                const auto projected = projected_pressure(index);
                const bool exceeds = projected[integer_bank] > integer_limit || projected[floating_bank] > floating_limit;
                if (ready_within_pressure_budget && exceeds) {
                    if (clock) continue;
                    score -= 10000;
                } else if (clock && exceeds) {
                    // Nothing fits: end values first.
                    score += 1000 * pressure_delta;
                    at = 0;
                }
                const auto opcode = decode_opcode(candidate.opcode);
                if (opcode == Opcode::Constant ||
                    opcode == Opcode::Fconstant ||
                    opcode == Opcode::StackAddress ||
                    opcode == Opcode::GlobalAddress ||
                    opcode == Opcode::GlobalHigh ||
                    opcode == Opcode::LabelAddress) {
                    score -= 2;
                }
                if (!best || at < earliest ||
                    (at == earliest && (score > best_score || (score == best_score && index < *best)))) {
                    best = index;
                    earliest = at;
                    best_score = score;
                }
            }
            // A missing ready node means a malformed dependence graph; keep
            // the original order and let the verifier diagnose the function.
            if (!best) return std::nullopt;
            if (clock) {
                clock->issue(*best);
                implicit->issue(held, *best);
            }
            const auto start = cycle + wait(*best);
            ready_at[*best] =
                start + latency_of(*best);
            cycle = start + 1;
            emitted[*best] = true;
            order.push_back(*best);
            after_multiply = opcode_at(*best) == Opcode::Fmul;
            delayed_result.reset();
            if (!subtarget_.has_feature(Feature::FpuTransferInterlocks) &&
                (opcode_at(*best) == Opcode::Freinterpret ||
                 opcode_at(*best) == Opcode::Fconstant) &&
                instructions[begin + *best].defs.size() == 1 &&
                instructions[begin + *best].defs.front().kind ==
                    machine::RegisterKind::Virtual) {
                delayed_result = instructions[begin + *best].defs.front().id;
            }
            if (split_hilo_start(opcode_at(*best))) {
                // A remaining post-MFLO exclusion is paid as hardware/emitter
                // stalls when no independent node can fill it.  It no longer
                // applies after this writer has issued.
                hilo_write_gap = 0;
                hilo_result_gap = result_wait(*best);
            } else if (reads_split_hilo(*best)) {
                hilo_result_gap = 0;
                hilo_write_gap =
                    subtarget_.has_feature(Feature::HiloInterlocks) ? 0U : 2U;
            } else {
                if (hilo_result_gap != 0) --hilo_result_gap;
                if (completes_atomic_hilo(*best)) {
                    hilo_write_gap =
                        subtarget_.has_feature(Feature::HiloInterlocks)
                        ? 0U : 2U;
                } else if (hilo_write_gap != 0) {
                    --hilo_write_gap;
                }
            }
            for (const auto value : reads[*best]) {
                if (uses_left[value] == 0) continue;
                --uses_left[value];
                if (uses_left[value] == 0 && scheduled_live[value]) {
                    scheduled_live[value] = false;
                    if (scheduled_live_counts[banks[value]] != 0) {
                        --scheduled_live_counts[banks[value]];
                    }
                }
            }
            for (const auto value : writes[*best]) {
                if (uses_left[value] == 0 || scheduled_live[value]) {
                    continue;
                }
                scheduled_live[value] = true;
                ++scheduled_live_counts[banks[value]];
            }
            std::erase(ready, *best);
            if (!group.empty()) {
                auto& queue = queues[group[*best]];
                std::pop_heap(queue.begin(), queue.end(), lower);
                queue.pop_back();
                if (!queue.empty()) ready.push_back(queue.front());
            }
            for (const auto successor : followers[*best])
                if (--pending[successor] == 0) admit(successor);
        }
        return order;
    };
    const auto greedy_order = greedy(!compact && speed, false);
    if (!greedy_order) return false;
    auto order = *greedy_order;

    struct Pressure {
        std::array<unsigned, 4> peak{};
        std::array<std::uint64_t, 4> area{};
    };
    const auto measure_pressure = [&](const std::vector<std::size_t>& plan) {
        Pressure pressure;
        auto uses = initial_remaining_uses;
        std::vector<bool> live(ids.size());
        std::array<unsigned, 4> counts{};
        for (std::size_t value = 0; value < live.size(); ++value) {
            live[value] = region_use[value] && !defined[value];
            if (live[value]) ++counts[banks[value]];
        }
        const auto record = [&] {
            for (std::size_t bank = 0; bank < counts.size(); ++bank) {
                pressure.peak[bank] = std::max(pressure.peak[bank],
                                               counts[bank]);
                pressure.area[bank] += counts[bank];
            }
        };
        record();
        for (const auto relative : plan) {
            for (const auto value : reads[relative]) {
                if (uses[value] == 0) continue;
                --uses[value];
                if (uses[value] == 0 && live[value]) {
                    live[value] = false;
                    --counts[banks[value]];
                }
            }
            for (const auto value : writes[relative]) {
                if (uses[value] != 0 && !live[value]) {
                    live[value] = true;
                    ++counts[banks[value]];
                }
            }
            record();
        }
        return pressure;
    };
    std::vector<std::size_t> original(count);
    for (std::size_t index = 0; index < count; ++index) {
        original[index] = index;
    }
    const auto original_pressure = measure_pressure(original);
    // An operation holds the pipeline for its issue cost (or one cycle
    // when not `blocking`), and under -mfix4300 the emitter separates
    // consecutive floating multiplies with a NOP.
    const auto estimated_cycles = [&](const std::vector<std::size_t>& plan,
                                      bool blocking = true) {
        if (pairs) {
            ValueClock clock(subtarget_, issue_ops);
            for (auto i : plan) clock.issue(i);
            if (context.carried.empty()) return clock.cycle();
            const auto pass = clock.cycle();
            clock.repeat();
            for (auto i : plan) clock.issue(i);
            return clock.cycle() - pass;
        }
        std::vector<unsigned> ready(count);
        unsigned next_issue{};
        unsigned completion{};
        bool after_multiply = false;
        for (const auto index : plan) {
            unsigned issue = next_issue;
            const bool multiply = opcode_at(index) == Opcode::Fmul;
            if (multiply && after_multiply &&
                subtarget_.has_feature(Feature::Fix4300)) {
                ++issue;
            }
            after_multiply = multiply;
            for (const auto use : instructions[begin + index].uses) {
                if (use.kind != machine::RegisterKind::Virtual) continue;
                const auto producer = definition.find(use.id);
                if (producer != definition.end() &&
                    producer->second != index) {
                    issue = std::max(issue, ready[producer->second]);
                }
            }
            ready[index] = issue + latency_of(index);
            next_issue = issue +
                (blocking ? estimated_issue(instructions[begin + index])
                          : 1U);
            completion = std::max(completion, ready[index]);
        }
        return completion;
    };
    const auto hilo_stalls = [&](const std::vector<std::size_t>& plan) {
        unsigned write_gap{};
        unsigned result_gap{};
        unsigned stalls{};
        for (const auto index : plan) {
            if (starts_hilo_operation(index)) {
                stalls += write_gap;
                write_gap = 0;
                if (split_hilo_start(opcode_at(index))) {
                    result_gap = result_wait(index);
                } else if (completes_atomic_hilo(index)) {
                    write_gap = subtarget_.has_feature(
                        Feature::HiloInterlocks) ? 0U : 2U;
                }
            } else if (reads_split_hilo(index)) {
                stalls += result_gap;
                result_gap = 0;
                write_gap = subtarget_.has_feature(
                    Feature::HiloInterlocks) ? 0U : 2U;
            } else {
                if (result_gap != 0) --result_gap;
                if (completes_atomic_hilo(index)) {
                    write_gap = subtarget_.has_feature(
                        Feature::HiloInterlocks) ? 0U : 2U;
                } else if (write_gap != 0) {
                    --write_gap;
                }
            }
        }
        return stalls;
    };
    // Without an interlock, a transferred register read by the next
    // operation costs the emitter a NOP, and under -mfix4300 so does a
    // floating multiply after another.
    const auto transfer_nops = [&](const std::vector<std::size_t>& plan) {
        unsigned nops{};
        if (subtarget_.has_feature(Feature::Fix4300)) {
            for (std::size_t at = 1; at < plan.size(); ++at) {
                nops += opcode_at(plan[at - 1]) == Opcode::Fmul &&
                        opcode_at(plan[at]) == Opcode::Fmul;
            }
        }
        if (subtarget_.has_feature(Feature::FpuTransferInterlocks)) {
            return nops;
        }
        for (std::size_t at = 1; at < plan.size(); ++at) {
            const auto& previous = instructions[begin + plan[at - 1]];
            const auto opcode = decode_opcode(previous.opcode);
            if ((opcode != Opcode::Freinterpret &&
                 opcode != Opcode::Fconstant) ||
                previous.defs.size() != 1) {
                continue;
            }
            const auto& uses = instructions[begin + plan[at]].uses;
            nops += std::find(uses.begin(), uses.end(),
                              previous.defs.front()) != uses.end();
        }
        return nops;
    };
    // A size goal's pressure-first schedule ignores latency; a
    // latency-scored one that also keeps loaded values from being used
    // before they are ready replaces it when it raises no bank's peak
    // above the original order's, needs no more separating NOPs, and
    // finishes sooner.
    if (compact) {
        if (const auto alternative = greedy(true, true)) {
            const auto peak = measure_pressure(*alternative).peak;
            bool fits = true;
            for (std::size_t bank = 0; bank < peak.size(); ++bank) {
                fits = fits && peak[bank] <= original_pressure.peak[bank];
            }
            if (fits &&
                transfer_nops(*alternative) <= transfer_nops(order) &&
                hilo_stalls(*alternative) <= hilo_stalls(order) &&
                estimated_cycles(*alternative) < estimated_cycles(order)) {
                order = *alternative;
            }
        }
    }
    // A latency-scored schedule that also keeps loaded values from being
    // used before they are ready replaces the region's order when it
    // finishes sooner, needs no more separating NOPs, and needs no
    // further preserved register: with the values live through the
    // region, no bank's peak passes both the region's and the bank's
    // volatile colors, less the colors taken by loop PHIs and short
    // spill ranges. An order that loads before
    // a store, which only MIR's access facts allow, may take one
    // register more where the saved cycles repay its save and restore.
    // Separating a load from a HI/LO writer can earn the same credit.
    // Allocation checks the resulting saves, moves and frame accesses.
    if (latency_schedules_) {
        // Candidates that avoid waits, weighting pressure lightly and as
        // the plain schedule does; the one that finishes soonest wins.
        std::optional<std::vector<std::size_t>> best;
        const auto original_cycles = estimated_cycles(original);
        unsigned best_cycles = original_cycles;
        bool best_repaid = false;
        // Whether an order loads before a store that precedes the load
        // in the region: what MIR's access facts allow and the first
        // pass, whose regions end at stores, cannot reach.
        const auto loads_before_store =
            [&](const std::vector<std::size_t>& plan) {
                std::size_t last_load = 0;
                for (const auto index : plan) {
                    const auto& value = instructions[begin + index];
                    if (value.may_store) {
                        if (last_load > index) return true;
                    } else if (value.may_load) {
                        last_load = std::max(last_load, index);
                    }
                }
                return false;
            };
        // Record each reader's own uncovered load latency. One
        // shortened wait cannot buy a new one at another reader.
        const auto load_waits = [&](const std::vector<std::size_t>& plan) {
            std::vector<unsigned> ready(count);
            std::vector<unsigned> waits(count);
            unsigned cycle = 0;
            for (const auto reader : plan) {
                for (const auto load : operand_loads[reader]) {
                    if (ready[load] > cycle) {
                        waits[reader] = std::max(waits[reader], ready[load] - cycle);
                    }
                }
                const auto issue = estimated_issue(instructions[begin + reader]);
                ready[reader] = cycle + std::max(issue, gaps[reader] + 1);
                cycle += issue;
            }
            return waits;
        };
        const auto kept_waits = loaded_hilo_operand
            ? load_waits(original) : std::vector<unsigned>{};
        // The peak of each bank that needs no further preserved
        // register.
        std::array<unsigned, 4> fitting{};
        for (std::size_t bank = 0; bank < fitting.size(); ++bank) {
            const auto through = context.through[bank];
            const auto headroom =
                bank == static_cast<std::size_t>(
                            machine::VirtualRegisterClass::Floating)
                ? 2U : 3U;
            const auto colors = context.volatile_colors[bank];
            const auto room = pairs ? colors : colors > headroom ? colors - headroom : 0U;
            const auto available = room > through ? room - through : 0U;
            fitting[bank] = pairs && bank < 2 ? available : std::max(original_pressure.peak[bank], available);
        }
        // The last candidate keeps to those peaks where it can. For two
        // pipes, tighter limits on the way and shaken priorities count too.
        struct Candidate { bool light; const std::array<unsigned, 4>* peaks; unsigned trial; };
        std::vector<Candidate> candidates{{true, nullptr, 0}, {false, nullptr, 0}, {false, &fitting, 0}};
        std::array<std::array<unsigned, 4>, 5> limits{};
        if (pairs) {
            candidates.clear();
            const auto trials = std::clamp<std::size_t>((region_weight_ > 1 ? 400'000U : 50'000U) / (count * count), 2, 16);
            for (unsigned tighter = 0; tighter < limits.size(); ++tighter) {
                limits[tighter] = fitting;
                for (auto& limit : limits[tighter]) limit -= std::min(limit, 2 * tighter);
                for (unsigned trial = 0; trial < trials; ++trial)
                    for (const bool light : {true, false}) candidates.push_back({light, &limits[tighter], trial});
            }
        }
        for (unsigned round = 0; round < (pairs ? 6U : 1U); ++round) {
            if (round) height = late_starts(best ? *best : original);
            for (const auto& [light, peaks, trial] : candidates) {
                const auto alternative = greedy(light, true, peaks, trial);
                if (!alternative || *alternative == original) continue;
                const auto peak = measure_pressure(*alternative).peak;
                bool fits = true;
                unsigned added{};
                for (std::size_t bank = 0; bank < peak.size(); ++bank) {
                    if (peak[bank] > original_pressure.peak[bank]) {
                        added += peak[bank] - original_pressure.peak[bank];
                    }
                    fits = fits && peak[bank] <= fitting[bank];
                }
                const auto cycles = estimated_cycles(*alternative);
                bool shortens_operand_wait = false;
                if (loaded_hilo_operand) {
                    const auto waits = load_waits(*alternative);
                    bool adds_wait = false;
                    for (std::size_t index = 0; index < count; ++index) {
                        adds_wait = adds_wait || waits[index] > kept_waits[index];
                        shortens_operand_wait = shortens_operand_wait ||
                            (waits[index] < kept_waits[index] &&
                             split_hilo_start(opcode_at(index)));
                    }
                    if (adds_wait) continue;
                }
                const bool repaid = !pairs && added <= 1 && cycles < original_cycles &&
                    region_weight_ * (original_cycles - cycles) >
                        preserved_register_cycles &&
                    (loads_before_store(*alternative) || shortens_operand_wait);
                if ((fits || repaid) &&
                    transfer_nops(*alternative) <= transfer_nops(original) &&
                    hilo_stalls(*alternative) <= hilo_stalls(original) &&
                    (cycles < best_cycles || (!best && sinks_pointer_update && cycles == best_cycles))) {
                    best = alternative;
                    best_cycles = cycles;
                    best_repaid = !fits;
                }
            }
        }
        // Two pipes leave many orders that a list does not find. Move one
        // priority at a time and keep what is no slower.
        if (pairs && count > 3) {
            auto current = late_starts(best ? *best : original);
            auto reached = std::numeric_limits<unsigned>::max();
            std::uint32_t random = 1;
            const auto draw = [&](unsigned range) {
                random ^= random << 13;
                random ^= random >> 17;
                random ^= random << 5;
                return random % range;
            };
            const auto steps = std::clamp<std::size_t>(15'000'000U / (count * count), 20, 1000);
            for (std::size_t step = 0; step < steps + steps / 2; ++step) {
                height = current;
                if (step) {
                    auto& moved = height[draw(static_cast<unsigned>(count))];
                    const auto by = draw(17);
                    moved = by < 8 ? moved - std::min(moved, 8U - by) : moved + by - 7U;
                }
                const auto& peaks = limits[draw(3)];
                const auto gathers = draw(2);
                const auto reserved = step < steps ? 0U : draw(1U << 16);
                const auto plan = greedy(true, true, &peaks, gathers, reserved);
                if (!plan) continue;
                const auto cycles = estimated_cycles(*plan);
                if (cycles > reached) continue;
                const auto peak = measure_pressure(*plan).peak;
                if (peak[0] > fitting[0] || peak[1] > fitting[1]) continue;
                reached = cycles;
                current = height;
                if (cycles < best_cycles) {
                    best = plan;
                    best_cycles = cycles;
                }
            }
        }
        if (!best) return false;
        if (best_repaid) {
            latency_gain_ +=
                region_weight_ * (original_cycles - best_cycles);
        }
        if (owner.value < latency_changed_.size()) {
            latency_changed_[owner.value] = true;
        }
        std::vector<machine::Instruction> scheduled;
        scheduled.reserve(count);
        for (const auto index : *best) {
            scheduled.push_back(std::move(instructions[begin + index]));
        }
        std::move(scheduled.begin(), scheduled.end(),
                  instructions.begin() + static_cast<std::ptrdiff_t>(begin));
        return true;
    }
    if (order == original) return false;
    const auto scheduled_pressure = measure_pressure(order);
    const auto original_cycles = estimated_cycles(original, false);
    const auto scheduled_cycles = estimated_cycles(order, false);
    const bool removes_hilo_stalls =
        speed &&
        hilo_stalls(order) < hilo_stalls(original);
    for (std::size_t bank = 0;
         bank < original_pressure.peak.size(); ++bank) {
        unsigned latency_allowance{};
        if (speed &&
            bank == static_cast<std::size_t>(
                        machine::VirtualRegisterClass::Integer) &&
            scheduled_cycles < original_cycles) {
            const auto available =
                original_pressure.peak[bank] < schedulable_gpr_peak
                ? schedulable_gpr_peak - original_pressure.peak[bank]
                : 0U;
            auto repaid = original_cycles - scheduled_cycles;
            if (removes_hilo_stalls) repaid = std::max(1U, repaid);
            latency_allowance = std::min(available, repaid);
        }
        if (speed &&
            bank == static_cast<std::size_t>(
                        machine::VirtualRegisterClass::Floating) &&
            scheduled_cycles < original_cycles) {
            const auto available =
                original_pressure.peak[bank] < schedulable_fpr_peak
                ? schedulable_fpr_peak -
                      original_pressure.peak[bank]
                : 0U;
            const auto repaid =
                (original_cycles - scheduled_cycles) / 2U;
            latency_allowance = std::min(available, repaid);
        }
        if (scheduled_pressure.peak[bank] >
            original_pressure.peak[bank] + latency_allowance) {
            return false;
        }
    }
    std::vector<machine::Instruction> scheduled;
    scheduled.reserve(count);
    for (const auto index : order) {
        scheduled.push_back(std::move(instructions[begin + index]));
    }
    std::move(scheduled.begin(), scheduled.end(),
              instructions.begin() +
                  static_cast<std::ptrdiff_t>(begin));
    return true;
}

// Without FPU transfer interlocks, a word moved into an FPR is usable one
// instruction late. A conversion from a GPR therefore transfers its word
// as an operation of its own, which scheduling can separate from the
// conversion; a narrow source is first extended by its signedness, so
// that the word converts as a signed one.
bool MachineLowerer::split_fpu_transfers(machine::Function& function) {
    if (subtarget_.has_feature(Feature::FpuTransferInterlocks) && !fp64a(subtarget_)) {
        return false;
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        std::vector<machine::Instruction> expanded;
        expanded.reserve(block.instructions.size());
        for (auto& instruction : block.instructions) {
            const auto opcode = decode_opcode(instruction.opcode);
            auto source = instruction.uses.empty()
                ? machine::Register{} : instruction.uses.front();
            const bool convert =
                instruction.kind == machine::InstructionKind::Target &&
                (opcode == Opcode::Sitofp ||
                 (opcode == Opcode::Uitofp && source.mode.bits < 32)) &&
                instruction.uses.size() == 1 &&
                instruction.defs.size() == 1 &&
                source.kind == machine::RegisterKind::Virtual &&
                source.id < function.virtual_register_classes.size() &&
                function.virtual_register_classes[source.id] ==
                    machine::VirtualRegisterClass::Integer &&
                source.mode.bits <= 32;
            if (!convert) {
                expanded.push_back(std::move(instruction));
                continue;
            }
            const auto location = instruction.location;
            if (source.mode.bits < 32) {
                auto extend = target_instruction(
                    opcode == Opcode::Sitofp ? Opcode::Sext : Opcode::Zext,
                    location);
                extend.inline_site = instruction.inline_site;
                extend.take_debug_place(instruction);
                extend.uses = {source};
                source = create_integer_temporary(function, machine::i32,
                                                  location, "convert");
                extend.defs = {source};
                expanded.push_back(std::move(extend));
            }
            auto transfer = target_instruction(Opcode::Freinterpret,
                                               location);
            transfer.inline_site = instruction.inline_site;
            transfer.take_debug_place(instruction);
            transfer.uses = {source};
            const auto word =
                create_floating_temporary(function, location, "convert");
            transfer.defs = {word};
            expanded.push_back(std::move(transfer));
            instruction.opcode = Opcode::Sitofp;
            instruction.uses = {word};
            expanded.push_back(std::move(instruction));
            changed = true;
        }
        block.instructions = std::move(expanded);
    }
    return changed;
}

// The virtual registers live out of each block; a PHI's uses are live
// out of the predecessor they arrive from.
std::vector<std::unordered_set<std::uint32_t>>
MachineLowerer::virtual_live_out(const machine::Function& function) {
    const auto live = native::virtual_liveness(function, phi_instruction);
    std::vector<std::unordered_set<std::uint32_t>> result(function.blocks.size());
    for (const auto& block : function.blocks) {
        live.blocks[live.index(block.id)].out.each([&](std::size_t id) {
            result[block.id.value].insert(static_cast<std::uint32_t>(id));
        });
    }
    return result;
}

Opcode MachineLowerer::negated_comparison(Opcode predicate) {
    switch (predicate) {
    case Opcode::CmpEq: return Opcode::CmpNe;
    case Opcode::CmpNe: return Opcode::CmpEq;
    case Opcode::CmpSlt: return Opcode::CmpSge;
    case Opcode::CmpSge: return Opcode::CmpSlt;
    case Opcode::CmpSle: return Opcode::CmpSgt;
    case Opcode::CmpSgt: return Opcode::CmpSle;
    case Opcode::CmpUlt: return Opcode::CmpUge;
    case Opcode::CmpUge: return Opcode::CmpUlt;
    case Opcode::CmpUle: return Opcode::CmpUgt;
    case Opcode::CmpUgt: return Opcode::CmpUle;
    default: return predicate;
    }
}

// Give an order test an allocatable result when its instruction can
// overlap a pending HI/LO operation. Adjacent tests may still use AT.
std::vector<std::size_t> MachineLowerer::release_condition_registers(machine::Function& function) {
    std::vector<std::size_t> released;
    const auto fixed = machine::Register::physical_register({1}, machine::i32);
    for (std::size_t index = 0; index < function.blocks.size(); ++index) {
        auto& code = function.blocks[index].instructions;
        if (latency_skips(index) || code.size() < 2) continue;
        auto& test = code[code.size() - 2];
        auto& branch = code.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            !order_test(test) || test.defs.front() != fixed ||
            branch.uses.front() != fixed) continue;
        bool waits = false;
        for (auto i = code.size() - 2; i-- > 0;) {
            if (scheduling_barrier(code[i])) break;
            waits = waits || split_hilo_start(decode_opcode(code[i].opcode));
        }
        if (!waits) continue;
        const auto condition = create_integer_temporary(function, machine::i32,
                                                       branch.location, "test");
        test.defs.front() = condition;
        branch.uses.front() = condition;
        branch.operands.front() = register_operand(condition);
        if (latency_schedules_) latency_changed_[index] = true;
        released.push_back(index);
    }
    return released;
}

void MachineLowerer::bind_adjacent_conditions(machine::Function& function,
                                     const std::vector<std::size_t>& released) {
    for (const auto index : released) {
        auto& code = function.blocks[index].instructions;
        auto& test = code[code.size() - 2];
        auto& branch = code.back();
        if (!order_test(test) || test.defs.front() != branch.uses.front()) continue;
        const auto fixed = machine::Register::physical_register({1}, machine::i32);
        test.defs.front() = fixed;
        branch.uses.front() = fixed;
        branch.operands.front() = register_operand(fixed);
    }
}

// At a speed goal, a second pass over the scheduled function lets each
// region take a load-latency schedule, where stores order with memory
// operations instead of ending regions, so that other operations move
// past them. The allocator may still not fit the live values of those
// schedules in the colors the first pass needs, so register allocation
// colors the function both ways and keeps the latency schedules unless
// they save more preserved registers, need more frame accesses, or need
// more moves, in which case it keeps them in the blocks that cost
// nothing more (allocate_schedule).
bool MachineLowerer::schedule_instructions(machine::Function& function) {
    bool placed = false;
    if (subtarget_.has_feature(Feature::Rsp) && !naked_) {
        placed = place_loop_steps(function);
        placed = place_vector_copies(function) || placed;
    }
    if (!options_.schedule_insns) return placed;
    bool changed = placed;
    if (options_.cprop_registers && options_.optimize_for == OptimizationGoal::Speed) {
        changed |= native::share_phi_views(function, phi_instruction, [&](const auto& op) {
            return allocation_constraints(function, op).same_bits &&
                op.uses.front().mode.bits < op.defs.front().mode.bits;
        });
    }
    changed = split_hilo_operations(function) || changed;
    changed = split_fpu_transfers(function) || changed;
    native::hold_states(function);
    schedule_fallback_.reset();
    ordered_stores_ = false;
    latency_schedules_ = false;
    // The first pass knows one pipe. The order of the source is a better
    // start for two, and the one to beat.
    if (naked_ || !subtarget_.has_feature(Feature::Rsp) || !pair_schedule(subtarget_)) {
        const auto unfused = release_condition_registers(function);
        changed = schedule_regions(function) || changed;
        bind_adjacent_conditions(function, unfused);
    }
    if (!options_.register_allocation) return changed;
    auto fallback = function;
    // Lone scaled indices split into a shift and an add, which delay
    // slots and the latency schedules may place apart; allocation
    // weighs the split's pressure.
    const bool split = !naked_ && options_.combine_addresses &&
        share_index_scales(function, 1);
    if (options_.optimize_for != OptimizationGoal::Speed) {
        if (split) {
            (void)schedule_regions(function);
            schedule_fallback_ = std::move(fallback);
        }
        return changed || split;
    }
    const bool latency = latency_pass(function);
    if (latency || split) schedule_fallback_ = std::move(fallback);
    return changed || latency || split;
}

} // namespace detail

} // namespace cross::mips
