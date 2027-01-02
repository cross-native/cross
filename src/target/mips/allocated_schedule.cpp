// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/access_order.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/dynamic_abi_plan.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/literals.hpp"
#include "target/mips/lowering_jobs.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/operands.hpp"
#include "target/mips/registers.hpp"
#include "target/mips/scratch_registers.hpp"
#include "target/mips/select_operations.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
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

namespace {

std::optional<StackAccess> allocated_stack_access(const machine::Function& function,
                                                  const machine::Instruction& value) {
    if (!value.may_load && !value.may_store) return std::nullopt;
    if (value.frame_effect && value.frame_effect->transfers.size() == 1) {
        const auto& transfer = value.frame_effect->transfers.front();
        if (transfer.slot) {
            return StackAccess{StackAccess::Area::Slot, *transfer.slot, 0,
                               (transfer.reg.mode.bits + 7U) / 8U};
        }
    }
    const auto opcode = decode_opcode(value.opcode);
    switch (opcode) {
    case Opcode::LoadSigned:
    case Opcode::LoadUnsigned:
    case Opcode::Fload:
    case Opcode::Store:
    case Opcode::Fstore:
        if (const auto* slot = std::get_if<machine::StackSlotOperand>(&value.operands.front())) {
            if (function.stack_slots[slot->slot.value].address_home) return std::nullopt;
            return StackAccess{StackAccess::Area::Slot, slot->slot, slot->offset,
                               (slot->mode.bits + 7U) / 8U};
        }
        return std::nullopt;
    case Opcode::IncomingLoad:
    case Opcode::OutgoingLoad:
    case Opcode::OutgoingStore: {
        const auto& offset = std::get<machine::ImmediateOperand>(
            value.operands[opcode == Opcode::OutgoingStore ? 1 : 0]);
        const bool floating_load = value.may_load && function.virtual_register_classes[
            value.defs.front().id] == machine::VirtualRegisterClass::Floating;
        const auto bits = floating_load ? value.defs.front().mode.bits : offset.mode.bits;
        return StackAccess{opcode == Opcode::IncomingLoad ? StackAccess::Area::Incoming
                                                          : StackAccess::Area::Outgoing,
                           {}, static_cast<std::int64_t>(offset.value), (bits + 7U) / 8U};
    }
    default: return std::nullopt;
    }
}

} // namespace

// A colored scalar boundary transfer can move under the same register
// dependencies as its users. Calls, hard bindings, frame state and
// opaque forms and unresolved operands delimit regions.
bool MachineLowerer::allocated_barrier(const machine::Function& function,
                       const machine::Instruction& instruction,
                       bool ordered_stores, bool boundary_motion) const {
    const auto opcode = decode_opcode(instruction.opcode);
    const bool rsp_compute = opcode == Opcode::Machine && subtarget_.has_feature(Feature::Rsp) &&
        !instruction.may_load && !instruction.may_store && [&] {
            const auto& form = subtarget_.target().instructions.at(
                std::get<machine::ImmediateOperand>(instruction.operands.front()).value);
            return form.feature == "rsp" && form.assembly_mnemonic != "mtc0" &&
                form.assembly_mnemonic != "mfc0" && form.assembly_mnemonic != "vnop" &&
                form.assembly_mnemonic != "vnull";
        }();
    if (!rsp_compute && !(ordered_stores && (register_store(instruction) ||
                             (boundary_motion && opcode == Opcode::OutgoingStore))) &&
        ((instruction.kind != machine::InstructionKind::Target &&
          instruction.kind != machine::InstructionKind::Copy) ||
         instruction.may_store || instruction.patch ||
         (instruction.has_side_effects && !trap_only(instruction)))) {
        return true;
    }
    if ((fixed_operation(opcode) && !(boundary_motion && opcode == Opcode::IncomingLoad)) ||
        instruction.frame_effect || (opcode == Opcode::Machine && !rsp_compute) ||
        opcode == Opcode::ReturnAddress ||
        opcode == Opcode::ReadStackPointer) {
        return true;
    }
    // The emitter expands a select with branches together with the
    // selects of its condition that follow it.
    if (opcode == Opcode::Select && !instruction.defs.empty() &&
        !mips::selects_integer_without_branch(
            subtarget_, instruction.defs.front().mode.bits)) {
        return true;
    }
    const auto direct = boundary_motion
        ? register_home_access(function, instruction) : std::nullopt;
    if (direct && stored_value(instruction) == 1U && instruction.uses.front() == *direct)
        return true;
    const auto fixed = [&](machine::Register value) {
        if (value.kind == machine::RegisterKind::Physical) {
            if (value.id == 0) return false;
            return !boundary_motion || instruction.kind != machine::InstructionKind::Copy ||
                value.id == 1 || (value.id >= 28 && value.id <= 31) ||
                data_base_register({value.id}) || function.frame.cfa_anchor_register ==
                    machine::PhysicalRegisterId{value.id};
        }
        if (value.id >= function.virtual_register_assignments.size()) {
            return true;
        }
        if (function.virtual_register_classes[value.id] ==
            machine::VirtualRegisterClass::Memory) {
            return value.mode != machine::i1;
        }
        if (value == direct || (boundary_motion && bank_transfer(opcode))) return false;
        return !function.virtual_register_assignments[value.id];
    };
    return std::any_of(instruction.defs.begin(), instruction.defs.end(),
                       fixed) ||
        std::any_of(instruction.uses.begin(), instruction.uses.end(),
                    fixed);
}

// The keys that an allocated instruction reads, those of its uses,
// writes, those of its definitions, and clobbers, together with its
// known stack byte range. A value marked in `own` has its own key.
std::optional<StackAccess> MachineLowerer::allocated_effects(const machine::Function& function,
                       const machine::Instruction& instruction,
                       std::vector<std::uint32_t>& reads,
                       std::vector<std::uint32_t>& writes,
                       std::vector<std::uint32_t>& clobbers,
                       const std::vector<bool>* own,
                       bool include_homes) const {
    reads.clear();
    writes.clear();
    clobbers.clear();
    const auto add = [&](std::vector<std::uint32_t>& keys,
                         machine::Register value) {
        if (value.kind == machine::RegisterKind::Virtual) {
            if (value.id >= function.virtual_register_assignments.size()) {
                return;
            }
            if (function.virtual_register_classes[value.id] ==
                machine::VirtualRegisterClass::Memory) {
                keys.push_back(token_units + value.id);
                return;
            }
            if (own && value.id < own->size() && (*own)[value.id]) {
                keys.push_back(token_units +
                    static_cast<std::uint32_t>(
                        function.virtual_registers.size()) +
                    value.id);
                return;
            }
        }
        allocated_register_units(subtarget_, function, value, include_homes,
                                 [&](auto unit) { keys.push_back(unit); });
    };
    for (const auto value : instruction.uses) add(reads, value);
    for (const auto value : instruction.defs) add(writes, value);
    for (const auto value : instruction.clobbers) add(clobbers, value);
    const auto opcode = decode_opcode(instruction.opcode);
    if (opcode == Opcode::Machine) {
        const auto& form = subtarget_.target().instructions.at(
            std::get<machine::ImmediateOperand>(instruction.operands.front()).value);
        const auto resources = [&](const auto& names, auto& units) {
            for (const auto name : names) {
                if (name == "hi") units.push_back(hi_unit);
                if (name == "lo") units.push_back(lo_unit);
                if (form.feature != "rsp") continue;
                if (auto i = rsp_resource(form, instruction, name)) units.push_back(lo_unit + 1 + *i);
            }
        };
        resources(form.implicit_reads, reads);
        resources(form.implicit_writes, writes);
    } else if (split_hilo_read(opcode) || opcode == Opcode::WordAccumulatorResult) {
        reads.push_back(opcode == Opcode::MoveFromHi ? hi_unit : lo_unit);
    } else if (opcode == Opcode::WordAccumulatorInit ||
               opcode == Opcode::UnsignedProductAccumulate ||
               opcode == Opcode::WordProductAccumulate || opcode == Opcode::WordProductSubtract) {
        writes.push_back(hi_unit);
        writes.push_back(lo_unit);
        if (opcode != Opcode::WordAccumulatorInit) {
            reads.push_back(hi_unit);
            reads.push_back(lo_unit);
        }
    } else if (split_hilo_start(opcode) ||
               (!release6(subtarget_) && atomic_hilo_operation(instruction))) {
        writes.push_back(hi_unit);
        writes.push_back(lo_unit);
    }
    return allocated_stack_access(function, instruction);
}

// The MFLO and MFHI that end the expansion of a multiply or divide on
// HI and LO, which take an instruction each.
unsigned MachineLowerer::hilo_reads(const machine::Instruction& instruction) const {
    const auto opcode = decode_opcode(instruction.opcode);
    if (release6(subtarget_) || !atomic_hilo_operation(instruction) ||
        opcode == Opcode::Machine || opcode == Opcode::MulAcc ||
        (opcode == Opcode::Mul && !instruction.defs.empty() &&
         (instruction.defs.front().mode.bits <= 32
              ? selects_three_operand_multiply(subtarget_) || selects_gpr_mult(subtarget_)
              : selects_octeon_dmul(subtarget_)))) {
        return 0;
    }
    return opcode == Opcode::Sdivrem || opcode == Opcode::Udivrem ? 2U
                                                                  : 1U;
}

// Whether the result of `instruction` is usable one instruction late,
// which the -march CPU does not interlock: that of a load on MIPS I,
// and that of an operation that ends in a transfer between a GPR and
// the FPU on CPUs without transfer interlocks.
bool MachineLowerer::delayed_result(const machine::Instruction& instruction) const {
    if (instruction.defs.empty()) return false;
    if (instruction.may_load) {
        return !subtarget_.has_feature(Feature::LoadInterlocks);
    }
    if (subtarget_.has_feature(Feature::FpuTransferInterlocks)) {
        return false;
    }
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::Fconstant:
    case Opcode::Freinterpret:
    case Opcode::Mfc1:
    case Opcode::Dmfc1:
    case Opcode::Mtc1:
    case Opcode::Dmtc1:
    case Opcode::Fabs:
    case Opcode::Fcopysign:
    case Opcode::FnegSign:
    case Opcode::Fptosi:
    case Opcode::Fptoui: return true;
    default: return false;
    }
}

// An integer operation that the emitter moves to a delay slot as one
// instruction when its registers have colors: a register copy or a
// simple arithmetic, logical, shift, or address operation.
bool MachineLowerer::slot_operation(const machine::Instruction& instruction) {
    if (instruction.kind == machine::InstructionKind::Copy) return true;
    if (instruction.kind != machine::InstructionKind::Target ||
        instruction.defs.size() != 1) {
        return false;
    }
    const auto* immediate = instruction.operands.empty()
        ? nullptr
        : std::get_if<machine::ImmediateOperand>(
              &instruction.operands.front());
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::MoveGpr:
    case Opcode::MovS:
    case Opcode::MovD: return true;
    case Opcode::Constant:
        return immediate &&
            single_instruction_constant(immediate->value, immediate->high,
                                        instruction.defs.front().mode.bits);
    case Opcode::GlobalHigh:
    case Opcode::StackAddress:
    case Opcode::PointerOffset:
    case Opcode::ScaledAdd:
    case Opcode::AddUpper:
    case Opcode::AlignBytes:
    case Opcode::ReverseByteBits:
    case Opcode::Reinterpret:
    case Opcode::Neg:
    case Opcode::Not:
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::And:
    case Opcode::Or:
    case Opcode::Xor:
    case Opcode::Shl:
    case Opcode::ShrS:
    case Opcode::ShrU: return true;
    default: return false;
    }
}

// What else the emitter's delay-slot scan takes as one instruction
// (single_delay_slot_instruction, slot_store): a floating negation,
// addition, subtraction, or division, or a multiplication that
// -mfix4300 does not separate; on a CPU that interlocks loads, a load
// of one register; and with `stores`, a store of one register through
// a pointer; a global access through a data base's register counts as
// through a pointer.
bool MachineLowerer::slot_candidate(const machine::Instruction& instruction,
                    bool stores) const {
    if (instruction.kind == machine::InstructionKind::Copy &&
        !instruction.uses.empty() && instruction.uses.front().kind == machine::RegisterKind::Physical &&
        instruction.uses.front().id != 0) return false;
    if (slot_operation(instruction)) return true;
    if (instruction.kind != machine::InstructionKind::Target ||
        instruction.patch) {
        return false;
    }
    const auto single = [&](machine::Register value, bool floating,
                            bool load) {
        if (value.mode.bits <= 32) return true;
        return floating
            ? subtarget_.has_feature(Feature::Mips2) &&
                  (subtarget_.has_instruction(load ? Instruction::Ldc1
                                                   : Instruction::Sdc1) ||
                   !subtarget_.has_feature(Feature::Fp32))
            : subtarget_.has_feature(Feature::Mips3);
    };
    auto opcode = decode_opcode(instruction.opcode);
    const auto* symbol = instruction.operands.empty()
        ? nullptr
        : std::get_if<machine::SymbolOperand>(
              &instruction.operands.front());
    auto uses = instruction.uses.size();
    if (symbol && object_data_base(hir_, options_, *symbol)) {
        switch (opcode) {
        case Opcode::GlobalLoadSigned: opcode = Opcode::LoadSigned; break;
        case Opcode::GlobalLoadUnsigned:
            opcode = Opcode::LoadUnsigned;
            break;
        case Opcode::FglobalLoad: opcode = Opcode::Fload; break;
        case Opcode::GlobalStore:
            opcode = Opcode::PointerStore;
            ++uses;
            break;
        case Opcode::FglobalStore:
            opcode = Opcode::FpointerStore;
            ++uses;
            break;
        default: break;
        }
    }
    switch (opcode) {
    case Opcode::Fneg:
    case Opcode::Fadd:
    case Opcode::Fsub:
    case Opcode::Fdiv: return instruction.defs.size() == 1;
    case Opcode::Fmul:
        return instruction.defs.size() == 1 &&
            !subtarget_.has_feature(Feature::Fix4300);
    case Opcode::PointerLoadSigned:
    case Opcode::PointerLoadUnsigned:
    case Opcode::LoadSigned:
    case Opcode::LoadUnsigned:
    case Opcode::FpointerLoad:
    case Opcode::Fload:
        return subtarget_.has_feature(Feature::LoadInterlocks) &&
            instruction.defs.size() == 1 &&
            single(instruction.defs.front(),
                   opcode == Opcode::FpointerLoad ||
                       opcode == Opcode::Fload,
                   true);
    case Opcode::PointerStore:
    case Opcode::FpointerStore:
        return stores && instruction.defs.empty() && uses == 2 &&
            single(instruction.uses.back(),
                   opcode == Opcode::FpointerStore, false);
    default: return false;
    }
}

// A conditional branch that compares two floating values itself.
bool MachineLowerer::fused_floating_branch(const machine::Instruction& branch) {
    if (branch.kind != machine::InstructionKind::ConditionalBranch ||
        branch.condition_predicate.empty() || branch.uses.size() != 2) {
        return false;
    }
    const auto predicate = decode_opcode(branch.condition_predicate);
    return predicate >= Opcode::FcmpEq && predicate <= Opcode::FcmpGe;
}

// After allocation, each block's instructions between those that keep
// their places are reordered where that lowers the estimated cost of
// their results reaching their readers (plan_allocated_region), after
// values move to other free registers where that lets the order cost
// less (rename_allocated_region, -frename-registers).
bool MachineLowerer::schedule_allocated_instructions(machine::Function& function,
                                     const BoundSchedule* bound) const {
    if (!options_.schedule_insns2 || !options_.register_allocation ||
        naked_) {
        return false;
    }
    const auto placed = placed_store_blocks(function);
    std::optional<RenameState> renaming;
    if (!bound && options_.rename_registers) renaming.emplace(rename_state(function));
    native::hold_states(function);
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        if (renaming) {
            renaming->block.reset();
            renaming->last_reads.reset();
        }
        const bool ordered_stores = !placed[block.id.value];
        const auto barrier = [&](std::size_t at) {
            return (bound && bound->pinned[block.id.value][at]) ||
                allocated_barrier(function, code[at], ordered_stores, bound != nullptr);
        };
        std::size_t begin = 0;
        while (begin < code.size()) {
            if (barrier(begin)) {
                ++begin;
                continue;
            }
            auto end = begin + 1;
            while (end < code.size() && !barrier(end)) ++end;
            // After slot planning, only revisit regions that gained a
            // movable ABI transfer. Existing colors and frame stay fixed.
            if (bound && std::none_of(code.begin() + static_cast<std::ptrdiff_t>(begin),
                                      code.begin() + static_cast<std::ptrdiff_t>(end),
                    [&](const auto& instruction) {
                        // Edge materialization adds bank transfers after the
                        // first body schedule. An assigned result still needs
                        // to wait for its producer.
                        return bank_transfer(decode_opcode(instruction.opcode)) ||
                            allocated_barrier(function, instruction, ordered_stores);
                    })) {
                begin = end;
                continue;
            }
            auto plan = plan_allocated_region(function, code, begin, end,
                                              ordered_stores, nullptr, nullptr,
                                              bound != nullptr);
            if (!bound && plan && ordered_stores &&
                schedule_pointer_updates(function, block, begin, end, *plan)) {
                changed = true;
                if (renaming) {
                    renaming->block.reset();
                    renaming->last_reads.reset();
                }
            }
            if (plan && renaming) {
                changed = rename_allocated_region(function, block, begin,
                                                  end, ordered_stores,
                                                  *renaming, *plan) ||
                    changed;
            }
            if (plan && !std::is_sorted(plan->order.begin(), plan->order.end()) &&
                (bound ? bound->cost(block, begin, plan->order) < bound->cost(block, begin, {})
                       : plan->cost < plan->kept)) {
                // Instructions keep their source positions. Crossing
                // a physical write can expose the previous iteration
                // at a stop that should see the updated value.
                if (!function.debug_states.empty()) {
                    std::vector<std::span<machine::Instruction>> run;
                    run.reserve(plan->order.size());
                    for (std::size_t at = begin; at < end; ++at) run.emplace_back(&code[at], 1);
                    const std::vector<unsigned> order(plan->order.begin(), plan->order.end());
                    native::restrict_locations(function, run, order);
                }
                std::vector<machine::Instruction> scheduled;
                scheduled.reserve(plan->order.size());
                for (const auto node : plan->order) {
                    scheduled.push_back(std::move(code[begin + node]));
                }
                std::move(scheduled.begin(), scheduled.end(),
                          code.begin() +
                              static_cast<std::ptrdiff_t>(begin));
                changed = true;
            }
            begin = end;
        }
    }
    return changed;
}

// Body scheduling and renaming run while recording private clobber
// summaries. Once frame layout is fixed, keep that body order and
// schedule its private register transfers against it.
bool MachineLowerer::schedule_frame_regions(machine::Function& function) const {
    if (!options_.schedule_insns2 || !function.frame.program) return false;
    bool changed = schedule_prologue_saves(function);
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        // Component wrapping places saves and restores at the exit.
        // Keep independent frame transfers ahead of the condition:
        // they can cover its inputs' load delay there.
        if (code.size() >= 3 && code.back().kind == machine::InstructionKind::ConditionalBranch) {
            const auto exit = code.end() - 1;
            auto frame = exit;
            while (frame != code.begin() &&
                   ((frame - 1)->opcode == Opcode::FrameSave || (frame - 1)->opcode == Opcode::FrameRestore))
                --frame;
            if (frame != exit && frame != code.begin()) {
                const auto test = frame - 1;
                if (order_test(*test) && test->defs.front() == exit->uses.front()) {
                    const auto independent = [&](const machine::Instruction& op) {
                        for (const auto def : op.defs) for (const auto input : test->uses)
                            if (assigned_gpr(function, def) == assigned_gpr(function, input)) return false;
                        return std::ranges::none_of(op.uses, [&](auto use) {
                            return assigned_gpr(function, use) == assigned_gpr(function, test->defs.front());
                        });
                    };
                    if (std::all_of(frame, exit, independent)) {
                        std::rotate(test, frame, exit);
                        changed = true;
                    }
                }
            }
        }
        const auto reload = std::find_if(code.begin(), code.end(), [](const auto& value) {
            return in_frame_region(value, machine::FrameRegion::SchedulableRestore);
        });
        if (reload == code.end()) continue;
        reload->frame_effect->region = machine::FrameRegion::Epilogue;
        if (reload == code.begin()) continue;
        auto body = reload;
        do {
            --body;
        } while (body != code.begin() && frame_schedule_silent(function, *body));
        if (frame_schedule_silent(function, *body)) continue;
        // A forwarded result is already available, and the later frame
        // restore covers the link load latency without moving its copy.
        if (body->kind == machine::InstructionKind::Copy && body->defs.size() == 1 &&
            body->uses.size() == 1 && body->uses.front().kind == machine::RegisterKind::Virtual &&
            forwarded_results_.contains(body->uses.front().id) &&
            std::ranges::find(code.back().uses, body->defs.front()) != code.back().uses.end() &&
            std::any_of(reload + 1, code.end(), [](const auto& insn) {
                return insn.opcode == Opcode::FrameRestore;
            })) continue;
        machine::Instruction jump;
        jump.kind = machine::InstructionKind::Return;
        jump.uses = reload->defs;
        const auto begin = static_cast<std::size_t>(body - code.begin());
        const auto end = static_cast<std::size_t>(reload + 1 - code.begin());
        const auto plan = plan_allocated_region(function, code, begin, end,
                                                true, nullptr, &jump);
        if (!plan || plan->cost >= plan->kept ||
            std::is_sorted(plan->order.begin(), plan->order.end())) continue;
        reload->frame_effect->region = machine::FrameRegion::BodyRestore;
        reload->location = body->location;
        reload->inline_site = body->inline_site;
        std::rotate(body, reload, reload + 1);
        changed = true;
    }
    return changed;
}

bool MachineLowerer::schedule_prologue_saves(machine::Function& function) const {
    const auto head = function.frame.prologue_block.value_or(function.entry);
    auto& code = function.blocks[head.value].instructions;
    const auto first = std::find_if(code.begin(), code.end(), movable_frame_save);
    if (first == code.end()) return false;
    const auto body = std::find_if_not(first, code.end(), movable_frame_save);
    const auto boundary = std::find_if(body, code.end(), [](const auto& value) {
        const auto opcode = decode_opcode(value.opcode);
        return (value.kind != machine::InstructionKind::Target &&
                value.kind != machine::InstructionKind::Copy) ||
            value.frame_effect || value.patch || opcode == Opcode::Machine ||
            opcode == Opcode::Select || opcode == Opcode::Fselect ||
            (value.has_side_effects && !trap_only(value) && !value.may_store);
    });
    // Only the last access can be a store that leaves for a slot. If
    // it does, a save still needs to cover the load's original wait.
    const machine::Instruction* delayed_store = nullptr;
    if (boundary != code.end()) {
        const auto kind = boundary->kind;
        if (kind == machine::InstructionKind::Branch ||
            kind == machine::InstructionKind::ConditionalBranch ||
            kind == machine::InstructionKind::Call) {
            const auto end = std::make_reverse_iterator(body);
            const auto access = std::find_if(std::make_reverse_iterator(boundary),
                end, [](const auto& value) {
                    return value.may_load || value.may_store || trap_only(value);
                });
            if (access != end && access->may_store && slot_candidate(*access, true))
                delayed_store = &*access;
        }
    }
    std::vector<machine::Instruction> saves;
    std::move(first, body, std::back_inserter(saves));
    std::vector<machine::Instruction> schedule;
    schedule.reserve(static_cast<std::size_t>(code.end() - first));
    const auto emit_save = [&](auto save, const auto& before, bool fills_wait) {
        if (fills_wait) save->frame_effect->region = machine::FrameRegion::PrologueLoadGap;
        save->location = before.location;
        save->inline_site = before.inline_site;
        schedule.push_back(std::move(*save));
        return saves.erase(save);
    };
    std::vector<std::uint32_t> reads, writes, clobbers;
    std::vector<std::uint32_t> save_reads, ignored_writes, ignored_clobbers;
    std::vector<std::uint32_t> loaded;
    const auto has = [](const auto& units, std::uint32_t unit) {
        return std::find(units.begin(), units.end(), unit) != units.end();
    };
    bool changed = false;
    auto item = body;
    for (; item != boundary && !saves.empty(); ++item) {
        allocated_effects(function, *item, reads, writes, clobbers, nullptr, true);
        bool separated = false;
        const bool waits = std::ranges::any_of(loaded, [&](auto unit) {
            return has(reads, unit);
        });
        for (auto save = saves.begin(); save != saves.end();) {
            allocated_effects(function, *save, save_reads, ignored_writes,
                              ignored_clobbers, nullptr, true);
            if (std::ranges::any_of(save_reads, [&](auto unit) {
                    return has(writes, unit) || has(clobbers, unit);
                })) {
                save = emit_save(save, *item, waits && !separated);
                separated = true;
            } else {
                ++save;
            }
        }
        if (!separated && waits && !saves.empty()) {
            emit_save(saves.begin(), *item, true);
            separated = true;
        }
        if (!frame_schedule_silent(function, *item) && &*item != delayed_store) {
            loaded.clear();
            if (item->may_load && item->defs.size() == 1) loaded = writes;
        } else if (separated) {
            loaded.clear();
        }
        changed = changed || !saves.empty();
        schedule.push_back(std::move(*item));
    }
    if (item != code.end()) {
        while (!saves.empty()) emit_save(saves.begin(), *item, false);
    }
    std::move(saves.begin(), saves.end(), std::back_inserter(schedule));
    std::move(item, code.end(), std::back_inserter(schedule));
    std::move(schedule.begin(), schedule.end(), first);
    return changed;
}

// Compare the ordinary schedule with one that lets an in-place pointer
// update pass stores through the old base. Their effective addresses
// and memory order stay the same with displacements from the new base.
bool MachineLowerer::schedule_pointer_updates(const machine::Function& function,
                              machine::Block& block,
                              std::size_t begin, std::size_t end,
                              AllocatedSchedule& plan) const {
    auto& code = block.instructions;
    bool changed = false;
    for (auto pos = begin + 1; pos < end; ++pos) {
        const auto& update = code[pos];
        if (update.opcode != Opcode::PointerOffset || update.uses.size() != 1 ||
            update.defs.size() != 1 || update.operands.size() != 2 ||
            !update.clobbers.empty()) continue;
        const auto base = update.uses.front();
        const auto next = update.defs.front();
        if (base.kind != machine::RegisterKind::Virtual ||
            next.kind != machine::RegisterKind::Virtual) continue;
        const auto color = machine::storage_register(function, next.id);
        if (!color || machine::storage_register(function, base.id) != color) continue;
        const auto* step = std::get_if<machine::ImmediateOperand>(&update.operands[1]);
        if (!step) continue;
        std::vector<std::pair<std::size_t, std::uint64_t>> offsets;
        std::vector<std::uint32_t> reads, writes, clobbers;
        for (auto at = pos; at-- > begin;) {
            const auto& insn = code[at];
            allocated_effects(function, insn, reads, writes, clobbers);
            const auto touches = [&](const auto& keys) {
                return std::find(keys.begin(), keys.end(), color->value) != keys.end();
            };
            if (touches(writes) || touches(clobbers)) break;
            if (touches(reads)) {
                if (!insn.may_store || !displacement_access(insn, subtarget_) ||
                    insn.uses.front() != base || std::count(reads.begin(), reads.end(), color->value) != 1)
                    break;
                const auto* offset = std::get_if<machine::ImmediateOperand>(&insn.operands.back());
                if (insn.operands.size() != (offset ? 3U : 2U)) break;
                const auto disp = (offset ? offset->value : 0) - step->value;
                if (static_cast<std::int64_t>(disp) < -32768 ||
                    static_cast<std::int64_t>(disp) > 32767) break;
                offsets.emplace_back(at, disp);
            }
            if (!insn.may_load || offsets.empty() || !load_gap(subtarget_, insn, &function)) continue;
            auto trial = code;
            for (const auto& [index, disp] : offsets) {
                auto& store = trial[index];
                store.uses.front() = next;
                store.operands.front() = register_operand(next);
                store.operands.resize(2);
                store.operands.push_back(immediate_operand(disp, 0, next.mode, true));
            }
            std::rotate(trial.data() + at + 1, trial.data() + pos, trial.data() + pos + 1);
            auto order = plan_allocated_region(function, trial, begin, end, true);
            if (order && std::min(order->cost, order->kept) < std::min(plan.cost, plan.kept)) {
                code.swap(trial);
                plan = std::move(*order);
                changed = true;
                break;
            }
        }
    }
    return changed;
}

MachineLowerer::RenameState MachineLowerer::rename_state(const machine::Function& function) const {
    RenameState state;
    state.file = register_file(function);
    const auto& entity = hir_.function(function.source);
    auto own = native::call_preservation(
        state.file, subtarget_.target(), *abi_model(function.abi),
        pic_ != PicModel::None, physical_register_id);
    unpreserve_planned(entity, state.file, function, own,
                       hir_.address_bits == 32);
    // Custom saves have already been selected. Even caller-saved
    // registers need a save unless the contract permits writing them.
    if (managed_fully_custom(hir_, entity)) {
        const auto writable = manual_writes(subtarget_, hir_, entity);
        for (const auto& unit : state.file.units) {
            const auto id = unit.id.value;
            if (id < writable.size() && !writable.test(id)) own.preserved_bits[id] = unit.bits;
        }
    }
    const auto units = state.file.units.size();
    native::DenseSet assigned(units);
    native::DenseSet saved(units);
    for (const auto color : function.virtual_register_assignments) {
        if (color && color->value < units) assigned.insert(color->value);
    }
    for (const auto unit : function.callee_saved_registers) {
        if (unit.value < units) saved.insert(unit.value);
    }
    // Where the group calls a function whose callers keep what its body
    // leaves unchanged (-fipa-ra), it takes only registers that it
    // changes anyway, as -fspill-to-registers does.
    const bool exact =
        private_clobbers(entity) && (inputs_ ? inputs_->called : group_ && group_->called.contains(entity.id.value));
    const auto changed = exact ? clobbered_registers(function, true, true, machine::return_paths(function))
                               : std::unordered_set<std::uint32_t>{};
    state.preserved = native::DenseSet(units);
    state.colors.resize(state.file.classes.size());
    const auto integer = state.file.class_for(
        machine::VirtualRegisterClass::Integer, 1);
    for (std::size_t index = 0; index < state.file.classes.size();
         ++index) {
        auto order = state.file.classes[index].order;
        // A scratch register that holds a value is free where no
        // expansion may write it (occupy).
        if (integer && index == *integer) {
            assigned.each([&](std::size_t unit) {
                if (unit < fpr_physical_base &&
                    std::none_of(order.begin(), order.end(),
                                 [&](native::RegisterCandidate color) {
                                     return color.first == unit;
                                 })) {
                    order.push_back(
                        {static_cast<std::uint16_t>(unit), 1});
                }
            });
        }
        for (const auto candidate : order) {
            bool preserves = false;
            bool allowed = true;
            for (unsigned i = 0; i < candidate.count; ++i) {
                const auto unit = static_cast<std::uint32_t>(candidate.first + i);
                if (!own.preserved_bits[unit]) continue;
                preserves = true;
                if (!saved.contains(save_register_identity({unit}).value)) allowed = false;
            }
            // The changed set names a pair by its even register.
            if (!allowed || (exact && !preserves && !changed.contains(candidate.first))) continue;
            if (preserves) {
                state.file.insert_units(state.preserved, candidate);
            }
            state.colors[index].push_back(candidate);
        }
    }
    std::vector<std::uint32_t> definitions(
        function.virtual_registers.size());
    state.kept.assign(definitions.size(), false);
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto value : instruction.defs) {
                if (value.kind == machine::RegisterKind::Virtual &&
                    value.id < definitions.size()) {
                    ++definitions[value.id];
                }
            }
            for (const auto value : instruction.live_across_call) {
                if (value.kind == machine::RegisterKind::Virtual &&
                    value.id < definitions.size()) {
                    state.kept[value.id] = true;
                }
            }
        }
    }
    for (std::size_t id = 0; id < definitions.size(); ++id) {
        if (definitions[id] != 1) state.kept[id] = true;
    }
    for (const auto& slot : function.stack_slots) {
        if (slot.spill_for && !slot.elided &&
            slot.spill_for->value < state.kept.size()) {
            state.kept[slot.spill_for->value] = true;
        }
    }
    state.values = native::virtual_liveness(function, phi_instruction);
    state.units = native::unit_liveness(function, units,
                                        phi_instruction, false);
    state.registers = native::unit_liveness(function, units,
                                            phi_instruction, true);
    return state;
}

// The registers that `block` holds live after each instruction, by value
// and by register (`held`, live until any value redefines it), and those
// each instruction reads, writes, or clobbers: a value's color or home
// register, with the odd register of an FR=0 pair, and physical
// registers, an FPR as a pair.
void MachineLowerer::occupy(const machine::Function& function, const machine::Block& block,
            RenameState& state) const {
    const auto units = state.file.units.size();
    const auto count = block.instructions.size();
    state.block = block.id;
    state.live.assign(count, native::DenseSet(units));
    state.held.assign(count, native::DenseSet(units));
    state.touched.assign(count, native::DenseSet(units));
    state.used = native::DenseSet(units);
    const auto add = [&](native::DenseSet& set, machine::Register value) {
        std::optional<std::uint32_t> unit;
        if (value.kind == machine::RegisterKind::Physical) {
            if (value.id != 0) unit = value.id;
        } else if (const auto storage =
                       machine::storage_register(function, value.id)) {
            unit = storage->value;
            value.mode = function.virtual_registers[value.id];
        }
        if (!unit || *unit >= units) return;
        set.insert(*unit);
        if (*unit >= fpr_physical_base && *unit + 1 < units &&
            (value.kind == machine::RegisterKind::Physical
                 ? paired_fprs(subtarget_)
                 : occupies_fpr_pair(subtarget_, value.mode.bits))) {
            set.insert(*unit + 1);
        }
    };
    auto values = state.values.blocks[state.values.index(block.id)].out;
    auto physical = state.units.blocks[state.units.index(block.id)].out;
    for (std::size_t index = count; index-- > 0;) {
        const auto& instruction = block.instructions[index];
        auto& live = state.live[index];
        values.each([&](std::size_t id) {
            add(live, machine::Register::virtual_register(
                          {static_cast<std::uint32_t>(id)}, machine::i64));
        });
        physical.each([&](std::size_t id) {
            add(live, machine::Register::physical_register(
                          {static_cast<std::uint32_t>(id)}, machine::i64));
        });
        for (const auto* list : {&instruction.uses, &instruction.defs,
                                 &instruction.clobbers}) {
            for (const auto value : *list) add(state.touched[index], value);
        }
        // An expansion names the staging registers that it may write only
        // where allocation colored them. A short range can hold one
        // nevertheless, which lets renaming choose it.
        for (unsigned slot = 0; slot < scratch_register_names.size(); ++slot)
            if (slot < 2 ? !keeps_low_scratches(function, instruction) : uses_scratch_colors(instruction))
                state.touched[index].insert(staging_gpr(function, slot).value);
        state.used.unite(live);
        state.used.unite(state.touched[index]);
        for (const auto* list : {&instruction.defs, &instruction.clobbers}) {
            for (const auto value : *list) {
                if (value.kind == machine::RegisterKind::Virtual) {
                    values.erase(value.id);
                } else {
                    physical.erase(value.id);
                }
            }
        }
        if (phi_instruction(instruction)) continue;
        for (const auto value : instruction.uses) {
            if (value.kind == machine::RegisterKind::Virtual) {
                values.insert(value.id);
            } else {
                physical.insert(value.id);
            }
        }
    }
    const native::LivenessIdentity storage =
        [&](machine::Register value) -> std::optional<std::size_t> {
        if (value.kind == machine::RegisterKind::Physical) return value.id;
        if (const auto color = machine::storage_register(function, value.id)) {
            return color->value;
        }
        return std::nullopt;
    };
    native::walk_liveness(
        block, state.registers.blocks[state.registers.index(block.id)],
        storage, phi_instruction,
        [&](std::size_t index, const native::LiveSet&,
            const native::LiveSet& after) {
            after.each([&](std::size_t unit) {
                if (unit < units) state.held[index].insert(unit);
            });
        });
}

// Whether an instruction's code depends on which of its registers are
// one: a reinterpretation or an expectation that copies, a select that
// keeps an operand in its result, and an insert into its result.
bool MachineLowerer::ties_registers(const machine::Instruction& instruction) {
    switch (decode_opcode(instruction.opcode)) {
    case Opcode::Reinterpret:
    case Opcode::Expect:
    case Opcode::Select:
    case Opcode::Fselect:
    case Opcode::Insert:
    case Opcode::Machine: return true;
    default: return false;
    }
}

// Moves values that [begin, end) of `block` defines and that only
// instructions up to the region's end read, whose results take longer
// to reach them than their definitions take to issue, and which an
// instruction of the region before them that reads or writes their
// registers keeps behind, to other registers of their classes that
// nothing reads, writes, or holds over their ranges, that need no
// further save, and that stay free furthest above them: those that the
// order with all such values on registers of their own lifts above such
// an instruction, when the order with the new registers costs less;
// `plan` becomes that order. As GCC's regrename and LLVM's
// anti-dependence breakers do after allocation.
bool MachineLowerer::rename_allocated_region(machine::Function& function,
                             const machine::Block& block, std::size_t begin,
                             std::size_t end, bool ordered_stores,
                             RenameState& state,
                             AllocatedSchedule& plan) const {
    const auto& code = block.instructions;
    const auto achieved = [](const AllocatedSchedule& value) {
        return std::min(value.cost, value.kept);
    };
    const auto& live_out =
        state.values.blocks[state.values.index(block.id)].out;
    const auto stop = std::min(end + 1, code.size());
    const auto read_key = [](machine::Register value) {
        return (std::uint64_t{value.mode.bits} << 32) | value.id;
    };
    struct Candidate {
        std::size_t definition{};
        std::size_t last{};
        std::uint32_t value{};
        machine::PhysicalRegisterId color;
        native::DenseSet units;
        std::uint16_t colors{};
    };
    std::vector<Candidate> candidates;
    for (std::size_t index = begin; index < end; ++index) {
        const auto& definition = code[index];
        if (definition.kind != machine::InstructionKind::Target ||
            definition.defs.size() != 1 || ties_registers(definition)) {
            continue;
        }
        const auto value = definition.defs.front();
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= state.kept.size() || state.kept[value.id] ||
            !function.virtual_register_assignments[value.id] ||
            live_out.contains(value.id)) {
            continue;
        }
        const auto issue =
            estimated_issue(definition) + hilo_reads(definition);
        if (std::max(estimated_latency(definition),
                     delayed_result(definition) ? issue + 1 : 1U) <=
            issue) {
            continue;
        }
        auto read_stop = stop;
        if (stop < code.size() || stop - index > 32) {
            if (!state.last_reads) {
                state.last_reads.emplace();
                for (auto at = index + 1; at < code.size(); ++at) {
                    for (const auto use : code[at].uses) {
                        if (use.kind == machine::RegisterKind::Virtual) {
                            (*state.last_reads)[read_key(use)] = at;
                        }
                    }
                }
            }
            // Regions advance in order. Their scheduled prefixes cannot
            // change any later reads, and a pointer update in the
            // current region invalidates the index before renaming.
            const auto last_read = state.last_reads->find(read_key(value));
            if (last_read == state.last_reads->end() ||
                last_read->second <= index || last_read->second >= stop) continue;
            read_stop = last_read->second + 1;
        }
        std::optional<std::size_t> last;
        bool readable = true;
        for (std::size_t at = index + 1; at < read_stop && readable;
             ++at) {
            const auto& reader = code[at];
            if (std::find(reader.uses.begin(), reader.uses.end(), value) ==
                reader.uses.end()) {
                continue;
            }
            readable = at < end
                ? reader.kind == machine::InstructionKind::Target &&
                      !ties_registers(reader)
                : at == end &&
                      (reader.kind ==
                           machine::InstructionKind::ConditionalBranch ||
                       (reader.kind == machine::InstructionKind::Target &&
                        !ties_registers(reader) &&
                        !fixed_operation(decode_opcode(reader.opcode))));
            last = at;
        }
        const auto colors = state.file.class_for(
            function.virtual_register_classes[value.id], value.mode.bits);
        if (!readable || !last || !colors) continue;
        if (state.block != block.id) occupy(function, block, state);
        const auto color = *function.virtual_register_assignments[value.id];
        native::DenseSet units(state.file.units.size());
        const auto pair = color.value >= fpr_physical_base &&
            occupies_fpr_pair(subtarget_, value.mode.bits);
        state.file.insert_units(
            units, {static_cast<std::uint16_t>(color.value),
                    static_cast<std::uint16_t>(pair ? 2 : 1)});
        bool ordered = false;
        for (std::size_t at = begin; at < index && !ordered; ++at) {
            ordered = state.touched[at].intersects(units);
        }
        // The value must be the only name of what its register holds: no
        // other operand reads that register in its range, and the
        // register is dead after its last read unless that read writes
        // it. A copy into its source's register leaves a second name
        // once the copy is gone.
        const auto in_register = [&](machine::Register other) {
            if (other == value) return false;
            const auto storage = other.kind == machine::RegisterKind::Physical
                ? std::optional{machine::PhysicalRegisterId{other.id}}
                : machine::storage_register(function, other.id);
            if (!storage) return false;
            const auto bits = other.kind == machine::RegisterKind::Physical
                ? other.mode.bits
                : function.virtual_registers[other.id].bits;
            const auto wide = storage->value >= fpr_physical_base &&
                occupies_fpr_pair(subtarget_, bits);
            return storage->value + (wide ? 1U : 0U) >= color.value &&
                storage->value < color.value + (pair ? 2U : 1U);
        };
        bool alone = !state.held[*last].intersects(units) ||
            std::any_of(code[*last].defs.begin(), code[*last].defs.end(),
                        in_register);
        for (std::size_t at = index + 1; at <= *last && alone; ++at) {
            alone = std::none_of(code[at].uses.begin(),
                                 code[at].uses.end(), in_register);
        }
        if (ordered && alone) {
            candidates.push_back(
                {index, *last, value.id, color, std::move(units), *colors});
        }
    }
    if (candidates.empty()) return false;
    std::vector<bool> own(function.virtual_registers.size());
    for (const auto& candidate : candidates) own[candidate.value] = true;
    const auto optimistic = plan_allocated_region(
        function, code, begin, end, ordered_stores, &own);
    if (!optimistic || !(achieved(*optimistic) < achieved(plan))) {
        return false;
    }
    std::vector<std::size_t> rank(end - begin);
    for (std::size_t position = 0; position < optimistic->order.size();
         ++position) {
        rank[optimistic->order[position]] = position;
    }
    const std::vector<native::DenseSet> live(
        state.live.begin() + static_cast<std::ptrdiff_t>(begin),
        state.live.begin() + static_cast<std::ptrdiff_t>(stop));
    const std::vector<native::DenseSet> touched(
        state.touched.begin() + static_cast<std::ptrdiff_t>(begin),
        state.touched.begin() + static_cast<std::ptrdiff_t>(stop));
    std::vector<std::pair<const Candidate*, native::RegisterCandidate>>
        renamed;
    for (const auto& candidate : candidates) {
        const auto index = candidate.definition;
        bool lifted = false;
        for (std::size_t at = begin; at < index && !lifted; ++at) {
            lifted = state.touched[at].intersects(candidate.units) &&
                rank[index - begin] < rank[at - begin];
        }
        if (!lifted) continue;
        std::optional<native::RegisterCandidate> best;
        auto highest = index;
        for (const auto color : state.colors[candidate.colors]) {
            const auto units = state.file.candidate_units(color);
            if (units.intersects(candidate.units) ||
                (units.intersects(state.preserved) &&
                 !units.intersects(state.used))) {
                continue;
            }
            bool free = true;
            for (std::size_t at = index; at <= candidate.last && free;
                 ++at) {
                free = !state.touched[at].intersects(units) &&
                    (at == candidate.last ||
                     !state.live[at].intersects(units));
            }
            if (!free) continue;
            auto top = index;
            while (top > begin &&
                   !state.touched[top - 1].intersects(units) &&
                   !state.live[top - 1].intersects(units)) {
                --top;
            }
            if (top < highest) {
                best = color;
                highest = top;
            }
        }
        if (!best) continue;
        function.virtual_register_assignments[candidate.value] =
            machine::PhysicalRegisterId{best->first};
        const auto units = state.file.candidate_units(*best);
        for (std::size_t at = index; at <= candidate.last; ++at) {
            state.touched[at].unite(units);
            if (at < candidate.last) state.live[at].unite(units);
        }
        renamed.push_back({&candidate, *best});
    }
    if (renamed.empty()) return false;
    auto trial = plan_allocated_region(function, code, begin, end,
                                       ordered_stores);
    if (!trial || !(achieved(*trial) < achieved(plan))) {
        for (const auto& [candidate, color] : renamed) {
            function.virtual_register_assignments[candidate->value] =
                candidate->color;
        }
        std::copy(live.begin(), live.end(),
                  state.live.begin() + static_cast<std::ptrdiff_t>(begin));
        std::copy(touched.begin(), touched.end(),
                  state.touched.begin() +
                      static_cast<std::ptrdiff_t>(begin));
        return false;
    }
    plan = std::move(*trial);
    return true;
}

// Orders the instructions [begin, end) of a block's code, which only
// their registers, memory accesses and traps (AccessOrder), and HI and
// LO order, by an in-order estimate: the cycles from the -mtune
// latencies and issue costs, and the NOPs that the emitter pads for
// what the -march CPU does not interlock, a HI/LO write right after
// MFHI or MFLO, and -mfix4300 multiplies in a row; a speed goal counts
// a NOP as two cycles, a size goal NOPs first. A copy into its own
// register emits nothing. A branch that ends the block reads before the
// instructions that the emitter moves to its slots. The schedule places
// the last instruction first: the cheapest whose readers are placed,
// then the one that loses least by standing there, then the latest.
std::optional<MachineLowerer::AllocatedSchedule> MachineLowerer::plan_allocated_region(
    const machine::Function& function,
    const std::vector<machine::Instruction>& code, std::size_t begin,
    std::size_t end, bool ordered_stores,
    const std::vector<bool>* own,
    const machine::Instruction* frame_exit, bool boundary_motion) const {
    const auto count = end - begin;
    if (count < 2) return std::nullopt;
    const auto at = [&](std::size_t node) -> const machine::Instruction& {
        return code[begin + node];
    };
    std::vector<bool> silent(count);
    for (std::size_t node = 0; node < count; ++node) {
        silent[node] = frame_exit ? frame_schedule_silent(function, at(node))
                                  : emits_nothing(function, at(node));
    }
    // Node `count` is the instruction after the region, which only reads,
    // except a call, whose callee reads later. `earlier` orders the
    // nodes; `producers` and `readers` relate the results that take time
    // to reach their readers.
    const auto* next = frame_exit ? frame_exit :
        end < code.size() ? &code[end] : nullptr;
    // The jump reads an indirect target at issue; the callee reads
    // its fixed arguments after the transfer and its delay slot.
    machine::Instruction jump;
    const machine::Instruction* indirect_call = nullptr;
    if (next && next->kind == machine::InstructionKind::Call) {
        const auto* target = next->operands.empty() ? nullptr :
            std::get_if<machine::RegisterOperand>(&next->operands.front());
        if (target && boundary_motion) {
            indirect_call = next;
            jump.uses.push_back(target->value);
        }
        next = indirect_call ? &jump : nullptr;
    }
    const bool indirect_transfer = boundary_motion && (indirect_call ||
        (next && next->kind == machine::InstructionKind::IndirectBranch));
    const bool follower = next != nullptr;
    std::vector<std::vector<std::size_t>> earlier(count);
    std::vector<std::vector<std::size_t>> producers(count + 1);
    std::vector<std::vector<std::size_t>> readers(count);
    std::vector<std::size_t> later(count);
    {
        // Per key, the last instruction that defined it, those that
        // read that value, and those that clobbered it since. A clobber
        // follows the value's reads, or the definition of one that
        // nothing reads, and precedes the next definition; clobbers
        // need no order among themselves.
        std::unordered_map<std::uint32_t, std::size_t> writer;
        std::unordered_map<std::uint32_t, std::vector<std::size_t>> reading;
        std::unordered_map<std::uint32_t, std::vector<std::size_t>>
            clobbering;
        std::vector<std::optional<StackAccess>> stack(count);
        AccessOrder accesses{
            std::span<const machine::Instruction>(code.data() + begin,
                                                  count),
            [this](const machine::Instruction& value) {
                return faultless_load(value);
            }, boundary_motion ? &function : nullptr, stack};
        std::vector<std::uint32_t> reads;
        std::vector<std::uint32_t> writes;
        std::vector<std::uint32_t> clobbers;
        // A fixed ABI value, or one that renaming moved there, must stay
        // clear of the scratch registers used by instruction encodings
        // that still expand in emission.
        const auto scratch_slot = [&](unsigned id) {
            for (unsigned slot = 0; slot < 4; ++slot) {
                if (staging_gpr(function, slot).value == id) return slot;
            }
            return 4U;
        };
        std::vector<std::uint32_t> fixed_scratch;
        for (std::size_t node = 0; node < count; ++node) {
            const bool copy = at(node).kind == machine::InstructionKind::Copy;
            for (const auto* operands : {&at(node).uses, &at(node).defs}) {
                for (const auto reg : *operands) {
                    const bool fixed = reg.kind == machine::RegisterKind::Physical;
                    if (fixed && !copy) continue;
                    const auto unit = fixed ? std::optional{machine::PhysicalRegisterId{reg.id}}
                                            : machine::storage_register(function, reg.id);
                    if (!unit || (scratch_slot(unit->value) == 4 &&
                                  (!fixed || unit->value < fpr_physical_base ||
                                   unit->value >= fpr_physical_base + 6))) continue;
                    if (std::ranges::find(fixed_scratch, unit->value) == fixed_scratch.end())
                        fixed_scratch.push_back(unit->value);
                }
            }
        }
        std::optional<std::size_t> previous_body, previous_hilo;
        for (std::size_t node = 0; node < count + (follower ? 1 : 0);
             ++node) {
            const auto memory = allocated_effects(function, node < count ? at(node) : *next,
                                                   reads, writes, clobbers, own, frame_exit != nullptr || boundary_motion);
            if (node < count) stack[node] = memory;
            if (node < count && at(node).kind != machine::InstructionKind::Copy) {
                for (const auto unit : fixed_scratch) {
                    const auto slot = scratch_slot(unit);
                    if (slot < 2 && keeps_low_scratches(function, at(node))) continue;
                    if (slot >= 2 && slot < 4 && !uses_scratch_colors(at(node))) continue;
                    clobbers.push_back(unit);
                }
            }
            for (const auto key : reads) {
                const auto found = writer.find(key);
                if (found == writer.end()) continue;
                const auto source = found->second;
                if (node < count) earlier[node].push_back(source);
                // The split's tokens already carry the HI/LO latency,
                // including the order of two reads of one division.
                if (key == hi_unit || key == lo_unit) continue;
                if (!silent[source]) {
                    producers[node].push_back(source);
                } else {
                    producers[node].insert(producers[node].end(),
                                           producers[source].begin(),
                                           producers[source].end());
                }
            }
            if (node == count) break;
            // Preserve the issue order of multiply/divide groups even
            // on models where they do not write architectural HI/LO.
            const auto opcode = decode_opcode(at(node).opcode);
            if (atomic_hilo_operation(at(node)) || split_hilo_start(opcode) || split_hilo_read(opcode)) {
                if (previous_hilo) earlier[node].push_back(*previous_hilo);
                previous_hilo = node;
            }
            const auto follow = [&](const std::vector<std::size_t>& list) {
                for (const auto before : list) {
                    if (before != node) earlier[node].push_back(before);
                }
            };
            for (const auto key : reads) {
                follow(clobbering[key]);
                reading[key].push_back(node);
            }
            for (const auto key : writes) {
                if (const auto found = writer.find(key);
                    found != writer.end()) {
                    earlier[node].push_back(found->second);
                }
                follow(reading[key]);
                follow(clobbering[key]);
                reading[key].clear();
                clobbering[key].clear();
                writer[key] = node;
            }
            for (const auto key : clobbers) {
                if (std::find(writes.begin(), writes.end(), key) !=
                    writes.end()) {
                    continue;
                }
                follow(reading[key]);
                if (const auto found = writer.find(key); found != writer.end() && reading[key].empty())
                    earlier[node].push_back(found->second);
                clobbering[key].push_back(node);
            }
            // The return-address load accesses its private slot.
            // All body operations keep their order in this window.
            if (frame_exit) {
                if (!at(node).frame_effect) {
                    if (previous_body) earlier[node].push_back(*previous_body);
                    previous_body = node;
                }
            } else {
                accesses.add(node, [&](std::size_t before) {
                    earlier[node].push_back(before);
                });
            }
            auto& list = earlier[node];
            std::sort(list.begin(), list.end());
            list.erase(std::unique(list.begin(), list.end()), list.end());
            for (const auto before : list) ++later[before];
        }
    }
    for (std::size_t node = 0; node <= count; ++node) {
        auto& list = producers[node];
        std::sort(list.begin(), list.end());
        list.erase(std::unique(list.begin(), list.end()), list.end());
        if (node < count && silent[node]) continue;
        for (const auto producer : list) readers[producer].push_back(node);
    }
    std::vector<unsigned> issue(count);
    std::vector<unsigned> need(count);
    std::vector<bool> late(count);
    // The cycles after a store in which the data cache keeps another
    // access waiting, and the nodes that begin with one.
    const auto held = std::max(1U, subtarget_.instruction_cost(Instruction::Sw).issue) - 1;
    std::vector<bool> accesses(count);
    for (std::size_t node = 0; node < count; ++node) {
        if (silent[node]) continue;
        accesses[node] = held && (at(node).may_load || at(node).may_store) && slot_candidate(at(node), true);
        issue[node] = estimated_issue(at(node)) + hilo_reads(at(node));
        late[node] = delayed_result(at(node));
        const auto latency = at(node).opcode == Opcode::IncomingLoad
            ? load_latency(subtarget_, at(node), &function) : estimated_latency(at(node));
        need[node] = std::max(latency, late[node] ? issue[node] + 1 : 1U);
    }
    unsigned slots = 0;
    bool compare_slot = false;
    // A region ending at the fixed condition register's producer can
    // still supply the following branch's slot. Its input dependencies
    // belong to the compare, which is the region's observed reader.
    const bool staged = end + 2 == code.size() && order_test(code[end]) &&
        code.back().kind == machine::InstructionKind::ConditionalBranch &&
        code[end].defs.front() == code.back().uses.front();
    if (!boundary_motion && !frame_exit && follower && (end + 1 == code.size() || staged)) {
        const auto kind = code.back().kind;
        slots = kind == machine::InstructionKind::Branch ||
                kind == machine::InstructionKind::ConditionalBranch ||
                kind == machine::InstructionKind::IndirectBranch ||
                kind == machine::InstructionKind::Return
            ? 1U : 0U;
        compare_slot = fused_floating_branch(code[end]) &&
            condition_latency(subtarget_, code[end]) > 1;
        if (compare_slot) ++slots;
    }
    // What the emitter's scan may move after the branch: an operation
    // of one instruction (slot_candidate) that nothing in the region
    // follows and the branch does not read (a return reads its result
    // in place, after its slot), from after the last store or operation
    // that may trap, which it does not pass but may move, and after a
    // store none that follows a load, which a store does not pass;
    // nothing that may trap, and no load or store, where the branch's
    // compare may trap.
    const bool returns =
        slots != 0 && code[end].kind == machine::InstructionKind::Return;
    const bool trapping_branch = slots != 0 && traps_in_place_ &&
        !code[end].condition_predicate.empty() &&
        (decode_opcode(code[end].condition_predicate) == Opcode::Fiszero ||
         fused_floating_branch(code[end]));
    std::vector<bool> movable(count);
    std::vector<bool> blocks(count);
    for (std::size_t node = 0; node < count && slots != 0; ++node) {
        const auto& value = at(node);
        const bool traps = trap_only(value);
        movable[node] = !silent[node] && later[node] == 0 &&
            slot_candidate(value, ordered_stores && !trapping_branch) &&
            !(trapping_branch && (traps || value.may_load)) &&
            (returns || readers[node].empty() ||
             readers[node].back() != count);
        blocks[node] = value.may_store || traps;
    }
    // At a speed goal, the instructions that a load whose result the
    // conditional branch reads needs before it stay out of the delay
    // slot (branch_load_gap): `needs[node]` counts them for a load.
    std::vector<unsigned> needs(count);
    if (slots != 0 && !compare_slot &&
        options_.optimize_for == OptimizationGoal::Speed &&
        (staged || code[end].kind == machine::InstructionKind::ConditionalBranch) &&
        std::all_of(code[end].uses.begin(), code[end].uses.end(),
                    [&](machine::Register use) {
                        return use.kind ==
                                machine::RegisterKind::Physical ||
                            (use.id < function
                                          .virtual_register_assignments
                                          .size() &&
                             function.virtual_register_assignments
                                 [use.id]);
                    })) {
        for (const auto node : producers[count]) {
            if (at(node).may_load) needs[node] = load_gap(subtarget_, at(node), &function);
        }
    }
    if (indirect_transfer) {
        for (const auto node : producers[count]) {
            if (at(node).may_load)
                need[node] = std::max(need[node], load_gap(subtarget_, at(node)) + 1);
        }
    }
    const bool hilo_window =
        !subtarget_.has_feature(Feature::HiloInterlocks) &&
        !release6(subtarget_);
    const bool separate_multiplies =
        subtarget_.has_feature(Feature::Fix4300);
    const bool size = options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize;
    // The NOPs that the emitter pads before `next` when it follows `node`
    // after `gap` other instructions, apart from a result's delay.
    const auto pads = [&](std::size_t node, std::size_t successor,
                          std::size_t gap) {
        const auto first = decode_opcode(at(node).opcode);
        const auto second = decode_opcode(at(successor).opcode);
        unsigned nops = 0;
        if (hilo_window && gap < 2 &&
            (split_hilo_read(first) || atomic_hilo_operation(at(node))) &&
            (split_hilo_start(second) || atomic_hilo_operation(at(successor)))) {
            nops = static_cast<unsigned>(2 - gap);
        }
        if (separate_multiplies && gap == 0 && first == Opcode::Fmul &&
            second == Opcode::Fmul) {
            nops = std::max(nops, 1U);
        }
        return nops;
    };
    // Two pipes count by their own clock.
    std::vector<ValueIssue> issue_ops;
    if (subtarget_.has_feature(Feature::Rsp) && pair_schedule(subtarget_))
        issue_ops = allocated_issue(function, std::span(code).subspan(begin, count), silent);
    // The cycles and NOPs of `order`. The instructions that leave for
    // the branch's slots run after it reads; the compare slot takes a
    // cycle, and a NOP when it stays empty, and an instruction in the
    // delay slot takes its cycle there, since a branch often fills that
    // slot from elsewhere.
    const auto simulate = [&](const std::vector<std::size_t>& order) {
        if (!issue_ops.empty()) {
            ValueClock clock(subtarget_, issue_ops);
            for (const auto node : order) clock.issue(node);
            return std::pair<double, double>{clock.cycle(), 0};
        }
        std::vector<bool> leaves(count);
        unsigned left = slots;
        bool loaded = false;
        // The position after the last load that the branch's gap
        // concerns, and the instructions after it that are spare.
        auto kept_from = count;
        int spare = 0;
        for (auto index = count; index-- > 0;) {
            if (needs[order[index]] == 0) continue;
            kept_from = index + 1;
            for (auto after = kept_from; after < count; ++after) {
                if (!silent[order[after]]) ++spare;
            }
            spare -= static_cast<int>(needs[order[index]]);
            break;
        }
        for (auto index = count; index-- > 0 && left != 0;) {
            const auto node = order[index];
            const bool kept = index >= kept_from && spare < 1;
            if (movable[node] && !kept &&
                !(loaded && at(node).may_store)) {
                leaves[node] = true;
                --left;
                if (index >= kept_from) --spare;
            } else {
                loaded = loaded || at(node).may_load;
            }
            if (blocks[node]) break;
        }
        const unsigned empty = compare_slot && left == slots ? 1U : 0U;
        // The compare slot's cycle and those of the delay slot's
        // instruction, the first to leave in a compare slot's absence.
        unsigned slot_cycles = compare_slot ? 1U : 0U;
        bool compare_taken = !compare_slot;
        for (auto index = count; index-- > 0;) {
            if (!leaves[order[index]]) continue;
            if (compare_taken) slot_cycles += issue[order[index]];
            compare_taken = true;
        }
        std::vector<unsigned> start(count);
        std::vector<std::size_t> emitted;
        unsigned time = 0;
        unsigned cache = 0;
        unsigned finish = 0;
        unsigned nops = empty;
        const auto wait = [&](const std::vector<std::size_t>& from) {
            unsigned ready = time;
            for (const auto producer : from) {
                ready = std::max(ready, start[producer] + need[producer]);
                if (!emitted.empty() && emitted.back() == producer &&
                    late[producer]) {
                    ++nops;
                }
            }
            return ready;
        };
        for (const auto node : order) {
            if (leaves[node] || silent[node]) continue;
            unsigned pad = 0;
            for (std::size_t gap = 0; gap < 2 && gap < emitted.size();
                 ++gap) {
                pad = std::max(pad, pads(emitted[emitted.size() - 1 - gap],
                                         node, gap));
            }
            nops += pad;
            time += pad;
            start[node] = wait(producers[node]);
            if (accesses[node]) start[node] = std::max(start[node], cache);
            time = start[node] + issue[node];
            if (at(node).may_store) cache = time + held;
            finish = std::max(finish, start[node] + need[node]);
            emitted.push_back(node);
        }
        const auto next_issue = follower ? wait(producers[count]) : time;
        // Results other than the jump target need not be ready when an
        // indirect transfer issues. Its target wait is part of the
        // region's elapsed time, regardless of the argument schedule.
        const auto cycles = (frame_exit || indirect_transfer ? next_issue
                                                             : std::max(finish, next_issue)) +
            slot_cycles;
        return size ? std::pair<double, double>{nops, cycles}
                    : std::pair<double, double>{cycles + 2 * nops, nops};
    };
    // Placing the last instructions first: what `node` costs a reader
    // that `between` instructions taking `cycles` separate from it.
    const auto reach = [&](std::size_t node, std::size_t between,
                           unsigned cycles) {
        const auto ready = issue[node] + cycles;
        const unsigned stall = need[node] > ready ? need[node] - ready : 0U;
        const unsigned nop = late[node] && between == 0 ? 1U : 0U;
        return size ? stall + nop * 64U : stall + 2 * nop;
    };
    // The nodes placed, the last first; the instructions and cycles
    // that the placed nodes before each take; and those that emit.
    std::vector<std::size_t> placed;
    std::vector<std::size_t> rank(count, count);
    std::vector<unsigned> placed_instructions{0};
    std::vector<unsigned> placed_cycles{0};
    std::vector<std::size_t> emitted;
    // The instructions placed so far that leave for the branch's slots,
    // their cycles, whether more may leave and a load stays after them,
    // and those that could but are not placed.
    unsigned moved = 0;
    unsigned moved_cycles = 0;
    bool moving = slots != 0;
    bool loaded = false;
    const auto leaves = [&](std::size_t node) {
        return movable[node] && moving && !(loaded && at(node).may_store);
    };
    auto unplaced_movable = static_cast<unsigned>(
        std::count(movable.begin(), movable.end(), true));
    // What `node` costs placed before the instructions placed so far and
    // `extra` more that take a cycle each.
    const auto cost = [&](std::size_t node, unsigned extra) {
        double total = 0;
        if (silent[node]) return total;
        for (const auto reader : readers[node]) {
            total += reader == count
                ? reach(node, placed_instructions.back() + extra - moved,
                        placed_cycles.back() + extra - moved_cycles)
                : reach(node,
                        placed_instructions.back() + extra -
                            placed_instructions[rank[reader] + 1],
                        placed_cycles.back() + extra -
                            placed_cycles[rank[reader] + 1]);
        }
        for (std::size_t gap = extra;
             gap < 2 && gap - extra < emitted.size(); ++gap) {
            total += (size ? 64U : 2U) *
                pads(node, emitted[emitted.size() - 1 - (gap - extra)],
                     gap);
        }
        // An instruction that the emitter's scan does not pass closes an
        // empty compare slot that one still to place could fill.
        if (compare_slot && moved == 0 && moving && extra == 0 &&
            blocks[node] && !leaves(node) && unplaced_movable != 0) {
            total += size ? 64U : 3U;
        }
        return total;
    };
    auto pending = later;
    std::vector<std::size_t> ready;
    for (std::size_t node = 0; node < count; ++node)
        if (!pending[node]) ready.push_back(node);
    while (placed.size() < count) {
        std::optional<std::size_t> best;
        std::tuple<double, double, bool, bool> best_cost;
        for (const auto node : ready) {
            const auto here = cost(node, 0);
            const auto sooner = cost(node, 1);
            // Keep an independent boundary move available to separate
            // a load from a ready consumer when both cost the same.
            const bool argument_move = boundary_motion &&
                at(node).kind == machine::InstructionKind::Copy &&
                !at(node).defs.empty() && at(node).defs.front().kind ==
                    machine::RegisterKind::Physical;
            // Only other work covers a store's wait, so it decides last.
            const bool waits = at(node).may_store && !silent[node] && !emitted.empty() &&
                accesses[emitted.back()];
            const std::tuple candidate{here, here - std::min(here, sooner), argument_move, waits};
            if (!best || candidate < best_cost || (candidate == best_cost && node > *best)) {
                best = node;
                best_cost = candidate;
            }
        }
        if (!best) return std::nullopt;
        rank[*best] = placed.size();
        placed.push_back(*best);
        placed_instructions.push_back(placed_instructions.back() +
                                      (silent[*best] ? 0U : 1U));
        placed_cycles.push_back(placed_cycles.back() + issue[*best]);
        if (!silent[*best]) emitted.push_back(*best);
        if (leaves(*best)) {
            ++moved;
            moved_cycles += issue[*best];
        } else {
            loaded = loaded || at(*best).may_load;
        }
        if (movable[*best]) --unplaced_movable;
        moving = moving && !blocks[*best] && moved < slots;
        std::erase(ready, *best);
        for (const auto before : earlier[*best])
            if (--pending[before] == 0) ready.push_back(before);
    }
    AllocatedSchedule result;
    result.order.assign(placed.rbegin(), placed.rend());
    std::vector<std::size_t> original(count);
    for (std::size_t node = 0; node < count; ++node) original[node] = node;
    result.cost = simulate(result.order);
    result.kept = simulate(original);
    if (!frame_exit && !boundary_motion && options_.optimize_for == OptimizationGoal::Speed) {
        // Earlier independent work can trade places with a load to
        // separate two load/use pairs at once. Price both changes
        // together, including any alternate delay-slot donor.
        if (result.kept <= result.cost) {
            result.cost = result.kept;
            result.order = original;
        }
        auto trial = result.order;
        for (std::size_t pos = 1; pos + 1 < count; ++pos) {
            const auto load = result.order[pos];
            if (!at(load).may_load || !load_gap(subtarget_, at(load), &function)) continue;
            const auto consumer = std::find_if(
                result.order.begin() + static_cast<std::ptrdiff_t>(pos + 1),
                result.order.end(), [&](auto node) { return !silent[node]; });
            if (consumer == result.order.end() ||
                std::ranges::find(producers[*consumer], load) ==
                    producers[*consumer].end()) continue;
            auto best = pos;
            const auto first = pos - std::min<std::size_t>(pos, 6);
            for (auto before = pos; before > first;) {
                const auto work = result.order[--before];
                if (std::ranges::find(earlier[load], work) != earlier[load].end()) break;
                if (silent[work] || at(work).may_load || at(work).may_store) continue;
                const auto depends_on_work = [&](std::size_t node) {
                    return std::ranges::find(earlier[node], work) != earlier[node].end();
                };
                if (std::any_of(result.order.begin() + static_cast<std::ptrdiff_t>(before + 1),
                                result.order.begin() + static_cast<std::ptrdiff_t>(pos),
                                depends_on_work)) continue;
                std::swap(trial[before], trial[pos]);
                const auto cycles = simulate(trial);
                std::swap(trial[before], trial[pos]);
                if (cycles < result.cost) {
                    best = before;
                    result.cost = cycles;
                }
            }
            std::swap(result.order[best], result.order[pos]);
            std::swap(trial[best], trial[pos]);
        }
    }
    return result;
}

// What the clock of two pipes needs to know of allocated code, of which
// `silent` instructions emit nothing. A loop of one block also reads what
// its last pass left.
std::vector<ValueIssue> MachineLowerer::allocated_issue(const machine::Function& function,
    std::span<const machine::Instruction> code, const std::vector<bool>& silent) const {
    const auto storage = [&](machine::Register reg) {
        return reg.kind == machine::RegisterKind::Physical ? std::optional{machine::PhysicalRegisterId{reg.id}}
                                                           : machine::storage_register(function, reg.id);
    };
    std::vector<ValueIssue> ops;
    std::unordered_map<std::uint32_t, std::size_t> last;
    std::vector<std::pair<std::size_t, std::uint32_t>> early;
    for (std::size_t node = 0; node < code.size(); ++node) {
        const auto& word = code[node];
        auto& op = ops.emplace_back(issue_facts(word));
        op.copy = silent[node];
        if (!op.copy && word.kind == machine::InstructionKind::Copy && !op.load && !op.store)
            op.kind = word.defs.front().mode.bits == 128 ? IssueClass::Cop2 : IssueClass::Alu;
        for (std::size_t i = 0; i < word.uses.size(); ++i) {
            if (std::ranges::any_of(word.ties, [&](auto tie) { return tie.use == i; })) continue;
            const auto reg = storage(word.uses[i]);
            if (!reg) continue;
            if (const auto it = last.find(reg->value); it != last.end()) op.inputs.push_back(it->second);
            else early.emplace_back(node, reg->value);
        }
        for (const auto def : word.defs) if (const auto reg = storage(def)) last[reg->value] = node;
    }
    for (const auto [node, reg] : early)
        if (const auto it = last.find(reg); it != last.end()) ops[node].carried.push_back(it->second);
    return ops;
}

// The clocks that an allocated function takes on two pipes, each block
// weighted by how often it runs, apart from its frame accesses.
std::uint64_t MachineLowerer::pair_clocks(const machine::Function& function) const {
    const auto weights = block_weights(function);
    const auto entry = units_on_entry(function);
    std::uint64_t total = 0;
    for (const auto& block : function.blocks) {
        if (!block.reachable) continue;
        const auto& code = block.instructions;
        std::vector<bool> silent(code.size());
        for (std::size_t i = 0; i < code.size(); ++i)
            silent[i] = phi_instruction(code[i]) || code[i].kind == machine::InstructionKind::Branch ||
                code[i].kind == machine::InstructionKind::ConditionalBranch ||
                code[i].kind == machine::InstructionKind::Return || emits_nothing(function, code[i]);
        auto ops = allocated_issue(function, code, silent);
        auto live = units_needed(entry, block, code.size());
        for (std::size_t i = code.size(); i-- > 0;) {
            const bool zero = zero_vector(code[i]);
            if ((live & rsp_low) && !silent[i] && (zero || (code[i].kind == machine::InstructionKind::Copy &&
                                                             code[i].defs.front().mode.bits == 128))) {
                ops[i].kind = IssueClass::Move2;
                ops[i].repeats = lane_transfers(code[i]);
            }
            live = (live & ~ops[i].writes) | ops[i].reads;
        }
        ValueClock clock(subtarget_, ops);
        const auto pass = [&] { for (std::size_t i = 0; i < ops.size(); ++i) clock.issue(i); };
        pass();
        auto clocks = clock.cycle();
        if (std::ranges::find(block.successors, block.id) != block.successors.end()) {
            clock.repeat();
            pass();
            clocks = clock.cycle() - clocks;
        }
        total += weights[block.id.value] * clocks;
    }
    return total;
}

} // namespace detail

} // namespace cross::mips
