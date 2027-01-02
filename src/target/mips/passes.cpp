// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_pass.hpp"
#include "backend/native/machine_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/allocation.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/literals.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

namespace {

enum class LoweringPass : std::uint16_t {
    HoistParameterCaptures,
    PropagateCopies,
    SelectIntegerImmediates,
    ExpandSelects,
    SplitBoundaryPieces,
    SplitFloatingWords,
    NarrowWordLoads,
    NarrowBitRanges,
    FoldBooleanExtensions,
    FoldNarrowExtensions,
    FoldPointerOffsets,
    SplitGlobalAddresses,
    EliminateRedundantExpressions,
    EliminateRedundantLoads,
    FuseDivisionResults,
    FuseCompareSelects,
    FoldSelectZeroTests,
    FuseCompareBranches,
    EliminateDeadValues,
    FoldFrameAccesses,
    RematerializePhiConstants,
    HoistLoopConstants,
    ScheduleBlockLayout,
    FormHiloReductions,
    ScheduleInstructions,
    SplitEntryParameters,
    AllocateRegisters,
    DuplicateBranchBlocks,
    ElideUnusedSpillSlots,
    SelectBitFields,
    SelectValueBanks,
    CarryLoopOperations,
    CopyRotatingPhis,
    SplitSignExtensions,
    FoldUndemandedBits,
    ReuseHeldConstants,
    EliminateIdentityCopies,
    FoldExtendedShifts,
    FormJumpTables,
    SinkPastCalls,
    MergeBranchTails,
    ScheduleAllocatedBody,
    MaterializeFrameInstructions,
    ScheduleAllocatedInstructions,
    SplitAllocatedMaterializations,
    MaterializeSlotOperands,
    ForwardSpillLoads,
    CrossjumpAllocatedTails,
    SelectIntegerBranches,
    BundleFixedDelaySlots,
    MaterializePhiEdges,
    SplitLocalSpills,
    MaterializeCallSplits,
    CompactFrameLayout,
};

// A spill home can be in the other bank. Check the actual unit used by
// each side of a transfer as soon as it has been assigned.
bool valid_transfer(const machine::Function& function, const machine::Instruction& op) {
    if (op.kind != machine::InstructionKind::Target) return true;
    const auto opcode = decode_opcode(op.opcode);
    if (!bank_transfer(opcode)) return true;
    if (op.uses.size() != 1 || op.defs.size() != 1) return false;
    const auto matches = [&](machine::Register reg, bool floating) {
        const auto unit = reg.kind == machine::RegisterKind::Physical
            ? std::optional{machine::PhysicalRegisterId{reg.id}}
            : machine::storage_register(function, reg.id);
        if (!unit) return true;
        return floating ? unit->value >= fpr_physical_base && unit->value < fcc0.value
                        : unit->value < fpr_physical_base;
    };
    const bool to_float = opcode == Opcode::Mtc1 || opcode == Opcode::Dmtc1;
    return matches(op.defs.front(), to_float) && matches(op.uses.front(), !to_float);
}

} // namespace

bool MachineLowerer::select_integer_immediates(machine::Function& function) {
    if (!options_.machine_combine && !naked_) return false;

    std::vector<std::optional<machine::ImmediateOperand>> constants(
        function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (decode_opcode(instruction.opcode) != Opcode::Constant ||
                instruction.defs.size() != 1 ||
                instruction.defs.front().kind !=
                    machine::RegisterKind::Virtual ||
                instruction.operands.empty()) {
                continue;
            }
            const auto* immediate =
                std::get_if<machine::ImmediateOperand>(
                    &instruction.operands.front());
            const auto id = instruction.defs.front().id;
            if (immediate && id < constants.size()) {
                constants[id] = *immediate;
            }
        }
    }

    const auto constant_for = [&](machine::Register value)
        -> const machine::ImmediateOperand* {
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= constants.size() || !constants[value.id]) {
            return nullptr;
        }
        return &*constants[value.id];
    };
    const auto signed_value = [](const machine::ImmediateOperand& value,
                                 unsigned bits) {
        auto raw = value.value;
        if (bits < 64) {
            const auto mask = (std::uint64_t{1} << bits) - 1U;
            raw &= mask;
            if ((raw & (std::uint64_t{1} << (bits - 1U))) != 0) {
                raw |= ~mask;
            }
        }
        return static_cast<std::int64_t>(raw);
    };
    const auto fits_signed_16 = [](std::int64_t value) {
        return value >= std::numeric_limits<std::int16_t>::min() &&
               value <= std::numeric_limits<std::int16_t>::max();
    };

    // A nonzero equality constant that feeds a branch stays in a
    // register: BEQ/BNE compare two registers, and MIR may hoist it.
    std::unordered_set<std::uint32_t> branch_conditions;
    for (const auto& block : function.blocks) {
        if (block.instructions.empty()) continue;
        const auto& terminator = block.instructions.back();
        if (terminator.kind ==
                machine::InstructionKind::ConditionalBranch &&
            !terminator.uses.empty() &&
            terminator.uses.front().kind ==
                machine::RegisterKind::Virtual) {
            branch_conditions.insert(terminator.uses.front().id);
        }
    }

    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.kind != machine::InstructionKind::Target ||
                instruction.uses.size() != 2 ||
                instruction.defs.size() != 1) {
                continue;
            }
            auto opcode = decode_opcode(instruction.opcode);
            // Subtraction from zero subtracts from $zero.
            if (const auto* minuend = constant_for(instruction.uses[0]);
                opcode == Opcode::Sub && minuend && minuend->value == 0 &&
                minuend->high == 0 && !constant_for(instruction.uses[1]) &&
                (instruction.uses[1].mode.bits <= 32 ||
                 subtarget_.has_feature(Feature::Mips3))) {
                const auto subtrahend = instruction.uses[1];
                instruction.opcode = Opcode::Neg;
                instruction.uses = {subtrahend};
                instruction.operands = {
                    machine::RegisterOperand{subtrahend}};
                changed = true;
                continue;
            }
            // Logical operations act independently on each bit, even
            // when only a byte or halfword of the register is live.
            const bool logical = opcode == Opcode::And || opcode == Opcode::Or ||
                                 opcode == Opcode::Xor;
            const bool commutative = opcode == Opcode::Add || logical;
            const bool comparison =
                opcode >= Opcode::CmpEq && opcode <= Opcode::CmpUge;
            auto variable = instruction.uses[0];
            auto* immediate = constant_for(instruction.uses[1]);
            if (!immediate && (commutative || comparison)) {
                immediate = constant_for(instruction.uses[0]);
                variable = instruction.uses[1];
                opcode = swapped_comparison(opcode);
            }
            const bool shift = opcode == Opcode::Shl ||
                opcode == Opcode::ShrS || opcode == Opcode::ShrU;
            // Every extension of a narrower value is zero exactly when
            // the value is, so it tests against zero as a word does.
            const bool zero_test =
                (opcode == Opcode::CmpEq || opcode == Opcode::CmpNe) &&
                immediate && immediate->value == 0 && immediate->high == 0;
            // A word pair shifts by a constant without the variable
            // expansion's branches.
            if (!immediate || immediate->high != 0 ||
                (variable.mode.bits < 32 && !logical && !zero_test) ||
                variable.mode.bits > 64 ||
                (variable.mode.bits > 32 && !shift &&
                 !subtarget_.has_feature(Feature::Mips3))) {
                continue;
            }

            auto selected = *immediate;
            selected.mode = variable.mode;
            bool encodable = false;
            if (comparison) {
                // Equality uses XORI or ADDIU with the negated constant
                // before testing for zero; ordered predicates use
                // SLTI/SLTIU.
                const auto amount =
                    signed_value(selected, variable.mode.bits);
                if (opcode == Opcode::CmpEq || opcode == Opcode::CmpNe) {
                    encodable = amount == 0 ||
                        (!branch_conditions.contains(
                             instruction.defs.front().id) &&
                         ((amount > 0 && amount <= 0xffff) ||
                          (amount < 0 && amount > -32768)));
                } else {
                    encodable = compare_immediate(
                                    opcode, selected.value,
                                    variable.mode.bits)
                                    .has_value();
                }
                selected.value = static_cast<std::uint64_t>(amount);
                selected.is_signed = true;
                if (encodable) instruction.opcode = opcode;
            } else if (opcode == Opcode::Add || opcode == Opcode::Sub) {
                // ADDIU/DADDIU sign-extend their 16-bit field. Interpret
                // the source constant modulo the value width, then use
                // addition for both x+C and x-C when the resulting field
                // is representable.
                auto amount = signed_value(
                    selected, variable.mode.bits);
                if (opcode == Opcode::Sub) {
                    if (amount == std::numeric_limits<std::int64_t>::min()) {
                        continue;
                    }
                    amount = -amount;
                }
                if (fits_signed_16(amount)) {
                    selected.value =
                        static_cast<std::uint64_t>(amount);
                    selected.high = 0;
                    selected.is_signed = true;
                    instruction.opcode = Opcode::Add;
                    encodable = true;
                } else if (release6(subtarget_) && !naked_ &&
                           (variable.mode.bits == 32 || subtarget_.has_feature(Feature::Mips64r6)) &&
                           static_cast<std::int32_t>(amount) == amount &&
                           (amount & 0xffff) == 0) {
                    selected.value = static_cast<std::uint32_t>(amount) >> 16;
                    selected.is_signed = false;
                    instruction.opcode = Opcode::AddUpper;
                    encodable = true;
                }
            } else if (logical) {
                // Logical immediates are zero-extended. Wider masks keep
                // their register form so upper bits remain exact.
                encodable = selected.value <= 0xffffU;
                selected.is_signed = false;
            } else if (shift || opcode == Opcode::Rotl ||
                       opcode == Opcode::Rotr) {
                selected.value %= variable.mode.bits;
                selected.is_signed = false;
                encodable = true;
            }
            if (!encodable) continue;

            instruction.uses = {variable};
            instruction.operands = {
                machine::RegisterOperand{variable}, selected};
            changed = true;
        }
    }
    return changed;
}

// A vector that the RSP can form anywhere: zero, a literal, or a constant
// object in DMEM.
bool MachineLowerer::unchanging_vector(const machine::Instruction& value) const {
    if (!subtarget_.has_feature(Feature::Rsp) || value.has_side_effects) return false;
    const auto opcode = decode_opcode(value.opcode);
    const bool fixed = !value.uses.empty() && value.uses.front().kind == machine::RegisterKind::Physical &&
        !value.uses.front().id;
    if (opcode == Opcode::RspSplat) return !value.operands.empty() || fixed;
    const auto* symbol = opcode == Opcode::FglobalLoad ? std::get_if<machine::SymbolOperand>(&value.operands.front())
        : opcode == Opcode::FpointerLoad && fixed ? low_part_symbol(value) : nullptr;
    return symbol && symbol->object && hir::is_const_storage(hir_, hir_.object(*symbol->object).type);
}

// Loop constants leave their loops while the policy's pressure limit
// allows (native::hoist_loop_constants): first those that take more
// than an instruction to form, over the whole palette, then the rest
// as a plan that allocation keeps only when it adds no frame accesses
// (allocate_scheduled_registers).
bool MachineLowerer::hoist_constants(machine::Function& function) {
    if (!options_.move_loop_invariants ||
        !options_.register_allocation || naked_) {
        return false;
    }
    native::LoopConstantPolicy policy;
    // A 16-bit or `lui` constant, a floating constant, or the
    // high part of a global address costs an instruction on
    // every trip, an FPR transfer a hazard delay too.
    policy.is_constant = [&](const machine::Instruction& value) {
        const auto opcode = decode_opcode(value.opcode);
        if (opcode == Opcode::GlobalAddress && !value.operands.empty()) {
            const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands.front());
            if (!symbol) return false;
            if (symbol->jump_table) return true;
            return options_.code_model == CodeModel::Tiny &&
                !object_data_base(hir_, options_, *symbol) &&
                pcrel_object(subtarget_, options_, hir_, *symbol);
        }
        return opcode == Opcode::Constant || opcode == Opcode::Fconstant ||
            opcode == Opcode::GlobalHigh || pic_invariant(opcode);
    };
    // A reader that overwrites part of its input would copy a held value.
    std::unordered_set<std::uint32_t> overwritten;
    if (subtarget_.has_feature(Feature::Rsp)) {
        machine::for_each_instruction(function, [&](const machine::Instruction& value) {
            for (const auto tie : rsp_ties(value)) overwritten.insert(value.uses[tie.use].id);
        });
        policy.is_unchanging = [&](const machine::Instruction& value) {
            return unchanging_vector(value) && !overwritten.contains(value.defs.front().id);
        };
    }
    policy.is_phi = phi_instruction;
    policy.bank = [&](const machine::Register& value)
        -> std::optional<unsigned> {
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= function.virtual_register_classes.size()) {
            return std::nullopt;
        }
        const auto kind = function.virtual_register_classes[value.id];
        if (kind == machine::VirtualRegisterClass::Integer &&
            (value.mode.bits <= 32 ||
             subtarget_.has_feature(Feature::Mips3))) {
            return 0U;
        }
        if (kind == machine::VirtualRegisterClass::Floating &&
            colorable_floating(subtarget_, value.mode.bits)) {
            return 1U;
        }
        return std::nullopt;
    };
    // Leave FPR headroom for short reload ranges. For size, a hoisted
    // constant must not need a register the function would
    // then save and restore: one beyond the volatile colors
    // and the function's peak pressure.
    const bool size =
        options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize;
    const auto* abi = managed_abi_model(
        hir_, hir_.function(function.source), subtarget_,
        options_);
    const auto colors =
        [&](const std::vector<machine::PhysicalRegisterId>& list) {
            return static_cast<unsigned>(std::count_if(
                list.begin(), list.end(),
                [&](machine::PhysicalRegisterId color) {
                    if (!size) return true;
                    const auto name = color.value >= fpr_physical_base
                        ? fpr_name(color) : gpr_name(color);
                    return abi &&
                        std::find(abi->call_clobbers.begin(),
                                  abi->call_clobbers.end(),
                                  name) != abi->call_clobbers.end();
                }));
        };
    // The allocator colors t2 and t3 too where they are free, and t0
    // and t1 where no expansion needs them.
    scratch_colors_ = scratch_colors_eligible(function);
    const auto palette = allocatable_gprs(function);
    low_scratch_colors_ =
        scratch_colors_ && low_scratch_colors_eligible(function);
    const auto widest = allocatable_gprs(function);
    scratch_colors_ = false;
    low_scratch_colors_ = false;
    const auto gprs = colors(widest);
    if (subtarget_.has_feature(Feature::Rsp)) floating_scratch_channels_ = floating_scratch_channels(function);
    const auto vectors = allocatable_fprs();
    floating_scratch_channels_ = 0;
    const auto fprs = colors(vectors);
    policy.capacity = {gprs, fprs > 2U ? fprs - 2U : 0U};
    policy.colors = {static_cast<unsigned>(widest.size()),
                     static_cast<unsigned>(vectors.size())};
    // The allocator splits a value around the calls that change its
    // color, or forms a constant again where it is read.
    policy.frequencies = allocation_weights(function);
    const auto all_constants = policy.is_constant;
    policy.is_constant = [&](const machine::Instruction& value) {
        if (!all_constants(value)) return false;
        const auto opcode = decode_opcode(value.opcode);
        if (opcode == Opcode::Fconstant || opcode == Opcode::GlobalAddress ||
            pic_invariant(opcode)) return true;
        const auto* immediate = value.operands.size() == 1
            ? std::get_if<machine::ImmediateOperand>(
                  &value.operands.front())
            : nullptr;
        return opcode == Opcode::Constant && immediate &&
            value.defs.size() == 1 &&
            subtarget_.integer_constant_materialization_cost(
                {value.defs.front().mode.bits, immediate->value,
                 immediate->high, immediate->is_signed}) > 1U;
    };
    const bool changed = native::hoist_loop_constants(function, policy);
    policy.is_constant = all_constants;
    // The headroom takes only constants that cost an instruction where
    // they are: one that heads its block, or that its block's
    // conditional branch follows without reading it, can run in a delay
    // slot instead (an unconditional branch's slot can take its
    // target's first operation). A block's head runs in the slot of a
    // predecessor whose operations all feed its branch, unless that
    // branch's other edge stays in a loop the block leaves: the loop's
    // path takes the slot.
    const auto depths = native::loop_depths(function);
    const auto head_fills_slot = [&](const machine::Block& block) {
        return std::any_of(
            block.predecessors.begin(), block.predecessors.end(),
            [&](machine::BlockId id) {
                if (id.value >= function.blocks.size() ||
                    id.value >= depths.size() ||
                    block.id.value >= depths.size() ||
                    !slot_needs_operation(function.blocks[id.value])) {
                    return false;
                }
                const auto& successors =
                    function.blocks[id.value].successors;
                return std::none_of(
                    successors.begin(), successors.end(),
                    [&](machine::BlockId other) {
                        return other != block.id &&
                            other.value < depths.size() &&
                            depths[other.value] >= depths[id.value] &&
                            depths[block.id.value] < depths[id.value];
                    });
            });
    };
    std::unordered_set<std::uint32_t> slot_constants;
    for (const auto& block : function.blocks) {
        const auto& instructions = block.instructions;
        const auto first = std::find_if(
            instructions.begin(), instructions.end(),
            [](const machine::Instruction& value) {
                const auto opcode = decode_opcode(value.opcode);
                return !phi_instruction(value) &&
                    !(value.kind == machine::InstructionKind::Target &&
                      (opcode == Opcode::LifetimeStart ||
                       opcode == Opcode::LifetimeEnd ||
                       opcode == Opcode::IntrinsicNoop));
            });
        const auto slot = [&](const machine::Instruction& value) {
            const auto opcode = decode_opcode(value.opcode);
            const auto* immediate = value.operands.empty()
                ? nullptr
                : std::get_if<machine::ImmediateOperand>(
                      &value.operands.front());
            if (value.defs.size() != 1 ||
                (opcode != Opcode::GlobalHigh &&
                 (opcode != Opcode::Constant || !immediate ||
                  immediate->high != 0 ||
                  word_instructions(static_cast<std::uint32_t>(
                      immediate->value)) != 1 ||
                  (value.defs.front().mode.bits > 32 &&
                   static_cast<std::int64_t>(immediate->value) !=
                       static_cast<std::int32_t>(immediate->value))))) {
                return;
            }
            slot_constants.insert(value.defs.front().id);
        };
        if (first != instructions.end() && head_fills_slot(block)) {
            slot(*first);
        }
        if (instructions.size() >= 2) {
            const auto& branch = instructions.back();
            const auto& last = instructions[instructions.size() - 2];
            if (branch.kind ==
                    machine::InstructionKind::ConditionalBranch &&
                !last.defs.empty() &&
                std::find(branch.uses.begin(), branch.uses.end(),
                          last.defs.front()) == branch.uses.end()) {
                slot(last);
            }
        }
    }
    // Keep the ordinary budget's candidates, including a constant
    // whose old slot can then take another operation. Only extra
    // headroom candidates must leave those slot constants in place.
    auto ordinary = function;
    auto regular = policy;
    const auto regular_gprs = colors(palette);
    regular.capacity.front() =
        regular_gprs > 3U ? regular_gprs - 3U : 0U;
    regular.colors.front() = static_cast<unsigned>(palette.size());
    (void)native::hoist_loop_constants(ordinary, regular);
    std::unordered_map<std::uint32_t, machine::BlockId> placed;
    for (const auto& block : ordinary.blocks) {
        for (const auto& value : block.instructions) {
            if (policy.is_constant(value) && value.defs.size() == 1) {
                placed.emplace(value.defs.front().id, block.id);
            }
        }
    }
    std::unordered_set<std::uint32_t> regular_constants;
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            if (!policy.is_constant(value) || value.defs.size() != 1) {
                continue;
            }
            const auto id = value.defs.front().id;
            const auto found = placed.find(id);
            if (found == placed.end() || found->second != block.id) {
                regular_constants.insert(id);
            }
        }
    }
    auto headroom = policy;
    headroom.capacity = {colors(widest), fprs};
    headroom.colors.front() = static_cast<unsigned>(widest.size());
    headroom.sleepers_yield = subtarget_.has_feature(Feature::Rsp);
    headroom.is_constant = [&](const machine::Instruction& value) {
        return policy.is_constant(value) &&
            !(value.defs.size() == 1 &&
              value.defs.front().kind == machine::RegisterKind::Virtual &&
              slot_constants.contains(value.defs.front().id) &&
              !regular_constants.contains(value.defs.front().id));
    };
    auto widened = function;
    if (!native::hoist_loop_constants(widened, headroom)) return changed;
    // Constants in loops, weighted by how often their blocks run (by
    // loop depth under a size goal, whose allocation weights are flat).
    const bool size_goal =
        options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize;
    const auto loop_constants = [&](const machine::Function& value) {
        const auto weights =
            size_goal ? block_weights(value) : allocation_weights(value);
        std::uint64_t total{};
        for (const auto& block : value.blocks) {
            if (block.id.value >= weights.size() ||
                weights[block.id.value] <= allocation_unit()) {
                continue;
            }
            for (const auto& instruction : block.instructions) {
                if (policy.is_constant(instruction) ||
                    (policy.is_unchanging && policy.is_unchanging(instruction))) {
                    total += weights[block.id.value];
                }
            }
        }
        return total;
    };
    const auto kept = loop_constants(function);
    const auto hoisted = loop_constants(widened);
    if (hoisted >= kept) return changed;
    headroom_fallback_ = std::move(function);
    headroom_gain_ = kept - hoisted;
    function = std::move(widened);
    return true;
}

// An integer operation that is one instruction whatever registers it
// gets and that may run on a path that does not need its result: it
// neither touches memory nor traps.
bool MachineLowerer::carried_operation(const machine::Function& function,
                       const machine::Instruction& value) const {
    if (value.kind != machine::InstructionKind::Target ||
        value.defs.size() != 1 || value.may_load || value.may_store ||
        value.has_side_effects || value.patch ||
        !value.clobbers.empty()) {
        return false;
    }
    // One register holds each value: a word, or a doubleword from
    // MIPS III on.
    const auto single = [&](const machine::Register& reg) {
        return reg.mode.bits <= 32 ||
            (reg.mode.bits <= 64 &&
             subtarget_.has_feature(Feature::Mips3));
    };
    const auto definition = value.defs.front();
    if (definition.kind != machine::RegisterKind::Virtual ||
        definition.id >= function.virtual_register_classes.size() ||
        function.virtual_register_classes[definition.id] !=
            machine::VirtualRegisterClass::Integer ||
        !single(definition) ||
        std::any_of(value.uses.begin(), value.uses.end(),
                    [&](const machine::Register& use) {
                        return use.kind !=
                                   machine::RegisterKind::Virtual ||
                               !single(use);
                    })) {
        return false;
    }
    switch (decode_opcode(value.opcode)) {
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::And:
    case Opcode::Or:
    case Opcode::Xor:
    case Opcode::Shl:
    case Opcode::ShrS:
    case Opcode::ShrU:
    case Opcode::Neg:
    case Opcode::Not:
    case Opcode::PointerOffset:
    case Opcode::GlobalHigh:
        return value.uses.size() <= 2;
    case Opcode::IndexedAddress: {
        const auto* scale = value.operands.empty()
            ? nullptr
            : std::get_if<machine::ImmediateOperand>(
                  &value.operands.back());
        return scale && scale->value == 1 && value.uses.size() == 2;
    }
    default: return false;
    }
}

// Whether every operation of a block before its branch feeds that
// branch, so that none of them can fill its delay slot.
bool MachineLowerer::slot_needs_operation(
    const machine::Block& block, const native::MachineInstructionPredicate& eligible,
    unsigned reserved) {
    if (block.instructions.empty()) return false;
    const auto& terminator = block.instructions.back();
    if (terminator.kind != machine::InstructionKind::Branch &&
        terminator.kind != machine::InstructionKind::ConditionalBranch) {
        return false;
    }
    std::unordered_set<std::uint32_t> virtuals, fixed;
    const auto live = [&](machine::Register r) -> auto& {
        return r.kind == machine::RegisterKind::Virtual ? virtuals : fixed;
    };
    for (const auto use : terminator.uses) live(use).insert(use.id);
    for (auto instruction = block.instructions.rbegin() + 1;
         instruction != block.instructions.rend(); ++instruction) {
        if (phi_instruction(*instruction)) continue;
        const auto opcode = decode_opcode(instruction->opcode);
        if (instruction->kind == machine::InstructionKind::Target &&
            (opcode == Opcode::LifetimeStart ||
             opcode == Opcode::LifetimeEnd ||
             opcode == Opcode::IntrinsicNoop)) {
            continue;
        }
        const bool feeds = std::any_of(
            instruction->defs.begin(), instruction->defs.end(),
            [&](const machine::Register& definition) {
                return live(definition).contains(definition.id);
            });
        if (!feeds) {
            if (!eligible || eligible(*instruction)) {
                if (!reserved) return false;
                --reserved;
            }
            continue;
        }
        for (const auto def : instruction->defs) live(def).erase(def.id);
        for (const auto use : instruction->uses) live(use).insert(use.id);
    }
    return true;
}

// A store's register operands list its uses in order.
void MachineLowerer::replace_store_use(machine::Instruction& value, std::size_t index,
                              machine::Register replacement) {
    value.uses[index] = replacement;
    std::size_t ordinal = 0;
    for (auto& operand : value.operands) {
        auto* reg = std::get_if<machine::RegisterOperand>(&operand);
        if (reg && ordinal++ == index) {
            reg->value = replacement;
            break;
        }
    }
}

void MachineLowerer::optimize_machine_function(std::size_t entry_copies) {
    native::MachineFunctionPassManager passes;
    using Stage = native::MachineStage;
    // Entry code such as an `inout` copy-in may use t-register scratches
    // that carry later arguments, so every capture comes first.
    passes.add(
        {{LoweringPass::HoistParameterCaptures}, Stage::Legalization,
         "hoist-parameter-captures"},
        [entry_copies](machine::Function& function) {
            const auto hoisted = native::hoist_entry_captures(function, [](const auto& value) {
                const auto opcode = decode_opcode(value.opcode);
                return value.kind == machine::InstructionKind::Target && !value.parameter_memory &&
                    (opcode == Opcode::ReturnAddress || opcode == Opcode::IncomingLoad ||
                     opcode == Opcode::Parameter || opcode == Opcode::Fparameter);
            });
            auto first = function.blocks[function.entry.value].instructions.begin();
            auto middle = first + static_cast<std::ptrdiff_t>(hoisted);
            std::rotate(first, middle, middle + static_cast<std::ptrdiff_t>(entry_copies));
            return hoisted != 0;
        });
    passes.add(
        {{LoweringPass::PropagateCopies}, Stage::Canonicalization,
         "propagate-copies"},
        [this](machine::Function& function) {
            if (!options_.cprop_registers && !naked_) return false;
            const auto is_copy = [](const machine::Instruction& value) {
                const auto opcode = decode_opcode(value.opcode);
                return opcode == Opcode::Expect ||
                       opcode == Opcode::Reinterpret ||
                       opcode == Opcode::Freinterpret;
            };
            return native::propagate_virtual_register_copies(
                function, is_copy);
        });
    passes.add(
        {{LoweringPass::SelectIntegerImmediates},
         Stage::InstructionCombining, "select-integer-immediates"},
        [this](machine::Function& function) {
            return select_integer_immediates(function);
        });
    passes.add(
        {{LoweringPass::ExpandSelects}, Stage::InstructionCombining,
         "expand-selects"},
        [this](machine::Function& function) {
            return expand_selects(function);
        });
    passes.add(
        {{LoweringPass::SplitBoundaryPieces}, Stage::Legalization,
         "split-boundary-pieces"},
        [this](machine::Function& function) {
            const bool returns = split_boundary_results(function);
            const bool scalars = select_scalar_returns(function);
            return split_call_pieces(function) || returns || scalars;
        });
    passes.add(
        {{LoweringPass::SplitFloatingWords}, Stage::Legalization, "split-floating-words"},
        [this](machine::Function& function) { return split_floating_words(function); });
    passes.add(
        {{LoweringPass::NarrowWordLoads},
         Stage::InstructionCombining, "narrow-word-loads"},
        [this](machine::Function& function) {
            return narrow_word_loads(function);
        });
    passes.add(
        {{LoweringPass::NarrowBitRanges}, Stage::InstructionCombining,
         "narrow-bit-ranges"},
        [this](machine::Function& function) {
            // Preserve a doubleword insert across split ABI transports
            // before narrowing its individual word consumers.
            const bool selected = subtarget_.has_feature(Feature::Mips64r2) &&
                !release6(subtarget_) && abi_gpr_bits(subtarget_.abi_info()) == 32 &&
                select_bit_fields(function, true);
            return narrow_bit_ranges(function) || selected;
        });
    passes.add(
        {{LoweringPass::FoldBooleanExtensions},
         Stage::InstructionCombining, "fold-boolean-extensions"},
        [this](machine::Function& function) {
            return fold_boolean_extensions(function);
        });
    passes.add(
        {{LoweringPass::FoldNarrowExtensions},
         Stage::InstructionCombining, "fold-narrow-extensions"},
        [this](machine::Function& function) {
            return fold_narrow_extensions(function);
        });
    passes.add(
        {{LoweringPass::FoldUndemandedBits},
         Stage::InstructionCombining, "fold-undemanded-bits"},
        [this](machine::Function& function) {
            const bool changed = fold_undemanded_bits(function);
            result_width_ = options_.machine_combine ? narrow_result_width(function) : 64;
            return changed;
        });
    passes.add(
        {{LoweringPass::FoldExtendedShifts},
         Stage::InstructionCombining, "fold-extended-shifts"},
        [this](machine::Function& function) {
            return fold_extended_shifts(function);
        });
    passes.add(
        {{LoweringPass::SelectBitFields},
         Stage::InstructionCombining, "select-bit-fields"},
        [this](machine::Function& function) {
            const bool atomics = select_atomic_adds(function);
            return select_bit_fields(function) || atomics;
        });
    passes.add(
        {{LoweringPass::FoldPointerOffsets},
          Stage::InstructionCombining, "fold-pointer-offsets"},
        [this](machine::Function& function) {
            return fold_pointer_offsets(function);
        });
    passes.add(
        {{LoweringPass::SplitGlobalAddresses},
         Stage::InstructionCombining, "split-global-addresses"},
        [this](machine::Function& function) {
            return split_global_addresses(function);
        });
    passes.add(
        {{LoweringPass::SelectValueBanks},
         Stage::InstructionCombining, "select-value-banks"},
        [this](machine::Function& function) {
            return select_value_banks(function);
        });
    passes.add(
        {{LoweringPass::EliminateRedundantExpressions},
         Stage::Canonicalization, "eliminate-redundant-expressions"},
        [this](machine::Function& function) {
            if (!options_.machine_cse) return false;
            // A constant that only copies into fixed registers read
            // stays with each copy: one merged constant would hold a
            // register across the calls between them.
            std::vector<bool> placed(function.virtual_registers.size());
            std::vector<bool> operated(function.virtual_registers.size());
            for (const auto& block : function.blocks) {
                if (!options_.rematerialize) break;
                for (const auto& instruction : block.instructions) {
                    const bool placement =
                        instruction.kind == machine::InstructionKind::Copy &&
                        instruction.defs.size() == 1 &&
                        instruction.defs.front().kind == machine::RegisterKind::Physical;
                    for (const auto& use : instruction.uses) {
                        if (use.kind != machine::RegisterKind::Virtual ||
                            use.id >= placed.size()) {
                            continue;
                        }
                        (placement ? placed : operated)[use.id] = true;
                    }
                }
            }
            const bool reused = reuse_pic_values(function);
            const auto eligible = [&](const machine::Instruction& value) {
                if (pic_ != PicModel::None && pic_invariant(decode_opcode(value.opcode))) return false;
                const auto* immediate = value.operands.empty() ? nullptr
                    : std::get_if<machine::ImmediateOperand>(&value.operands.front());
                if (decode_opcode(value.opcode) == Opcode::Constant &&
                    value.defs.size() == 1 && immediate &&
                    single_instruction_constant(immediate->value, immediate->high,
                                                value.defs.front().mode.bits) &&
                    value.defs.front().id < placed.size() &&
                    placed[value.defs.front().id] &&
                    !operated[value.defs.front().id]) {
                    return false;
                }
                switch (decode_opcode(value.opcode)) {
                // MIR gives a reader that would copy it a zero of its own.
                case Opcode::RspSplat:
                case Opcode::UnalignedLoadSigned:
                case Opcode::UnalignedLoadUnsigned:
                case Opcode::UnalignedStore:
                case Opcode::AggregateLoad:
                case Opcode::AggregateStore:
                case Opcode::AggregateIndexedLoad:
                case Opcode::None:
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
                case Opcode::AtomicFetchAdd:
                case Opcode::AtomicAddDiscard:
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
                case Opcode::Invalid: return false;
                default: return true;
                }
            };
            return native::eliminate_redundant_expressions(
                function, eligible) || reused;
        });
    passes.add(
        {{LoweringPass::EliminateRedundantLoads},
         Stage::Canonicalization, "eliminate-redundant-loads"},
        [this](machine::Function& function) {
            if (!options_.machine_load_cse) return false;
            return native::eliminate_redundant_loads(
                function, [](const machine::Instruction&) {
                    return true;
                });
        });
    passes.add(
        {{LoweringPass::FuseDivisionResults},
          Stage::InstructionCombining, "fuse-division-results"},
        [this](machine::Function& function) {
            // Release 6 divides and takes remainders separately.
            if (!options_.machine_combine || release6(subtarget_)) return false;
            const unsigned native_bits =
                subtarget_.has_feature(Feature::Mips3) ? 64U : 32U;
            return native::fuse_division_results(function,
                [&](const machine::Instruction& instruction)
                    -> std::optional<native::DivisionKind> {
                    const auto opcode = decode_opcode(instruction.opcode);
                    if (instruction.uses.empty() ||
                        instruction.uses.front().mode.bits > native_bits ||
                        (opcode != Opcode::Sdiv && opcode != Opcode::Udiv &&
                         opcode != Opcode::Srem && opcode != Opcode::Urem))
                        return std::nullopt;
                    return native::DivisionKind{
                        opcode == Opcode::Sdiv || opcode == Opcode::Udiv,
                        opcode == Opcode::Sdiv || opcode == Opcode::Srem};
                },
                Opcode::Sdivrem, Opcode::Udivrem);
        });
    passes.add(
        {{LoweringPass::FuseCompareSelects},
          Stage::InstructionCombining, "fuse-compare-selects"},
        [this](machine::Function& function) {
            return fuse_compare_selects(function);
        });
    passes.add(
        {{LoweringPass::FoldSelectZeroTests},
          Stage::InstructionCombining, "fold-select-zero-tests"},
        [this](machine::Function& function) {
            return fold_select_zero_tests(function);
        });
    passes.add(
        {{LoweringPass::FuseCompareBranches},
          Stage::InstructionCombining, "fuse-compare-branches"},
        [this](machine::Function& function) {
            return fuse_compare_branches(function);
        });
    passes.add(
        {{LoweringPass::FormJumpTables}, Stage::ControlFlow, "form-jump-tables"},
        [this](machine::Function& function) {
            return form_jump_tables(function);
        });
    passes.add(
        {{LoweringPass::EliminateDeadValues}, Stage::Canonicalization,
         "eliminate-dead-machine-values"},
        [this](machine::Function& function) {
            if (!options_.machine_dce && !naked_) return false;
            return native::eliminate_dead_definitions(function, {}, false, [](const machine::Instruction& value) {
                    return value.opcode == Opcode::IncomingLoad;
                });
        });
    passes.add(
        {{LoweringPass::FoldFrameAccesses}, Stage::InstructionCombining,
         "fold-frame-accesses"},
        [this](machine::Function& function) {
            return fold_frame_accesses(function);
        });
    passes.add(
        {{LoweringPass::RematerializePhiConstants},
         Stage::InstructionCombining, "rematerialize-phi-constants"},
        [this](machine::Function& function) {
            if (!options_.rematerialize || !options_.register_allocation ||
                naked_) {
                return false;
            }
            native::PhiConstantPolicy policy;
            // A 16-bit or `lui` constant is one instruction anywhere.
            policy.is_constant = [](const machine::Instruction& value) {
                return decode_opcode(value.opcode) == Opcode::Constant &&
                    value.defs.front().mode.bits <= 32;
            };
            policy.is_phi = phi_instruction;
            policy.clone_register = [this](machine::Function& target,
                                           const machine::Register& like) {
                return create_integer_temporary(target, like.mode, {},
                                                "phi.constant");
            };
            return native::rematerialize_phi_constants(function, policy);
        });
    passes.add(
        {{LoweringPass::HoistLoopConstants}, Stage::InstructionCombining,
         "hoist-loop-constants"},
        [this](machine::Function& function) {
            return hoist_constants(function);
        });
    passes.add(
        {{LoweringPass::SinkPastCalls}, Stage::Scheduling,
         "sink-past-calls"},
        [this](machine::Function& function) {
            if (!options_.schedule_insns || !options_.register_allocation ||
                naked_) {
                return false;
            }
            const auto& entity = hir_.function(function.source);
            const auto layout = own_interface_layout(function);
            native::CallSinkingPolicy policy;
            policy.is_phi = phi_instruction;
            policy.is_movable = [&](const machine::Instruction& value) {
                if (value.opcode == Opcode::IncomingLoad) return !binds_variadic_state(entity);
                if (value.opcode != Opcode::Parameter && value.opcode != Opcode::Fparameter)
                    return carried_operation(function, value);
                // A by-value scalar carried entirely on the stack has
                // no incoming register to capture. A bound variadic
                // cursor can expose the caller's argument area.
                if (!layout || binds_variadic_state(entity) || value.defs.size() != 1 ||
                    value.parameter_byte_offset || value.parameter_address ||
                    value.input_projection) return false;
                const auto index = std::get<machine::ImmediateOperand>(value.operands.front()).value;
                const auto& argument = layout->call.arguments[index];
                const auto& parameter = entity.parameters[index];
                return parameter.mode == ParameterMode::In &&
                    !is_aggregate(hir_, parameter.type) && !is_vector(hir_, parameter.type) &&
                    !argument.indirect && argument.pieces.size() == 1 &&
                    argument.pieces.front().location.kind == LocationKind::Stack;
            };
            return native::sink_past_calls(function, policy);
        });
    passes.add(
        {{LoweringPass::CopyRotatingPhis}, Stage::Scheduling,
         "copy-rotating-phis"},
        [this](machine::Function& function) {
            return copy_rotations(function);
        });
    passes.add(
        {{LoweringPass::SplitSignExtensions}, Stage::Scheduling,
         "split-sign-extensions"},
        [this](machine::Function& function) {
            return split_sign_extensions(function);
        });
    passes.add(
        {{LoweringPass::MergeBranchTails}, Stage::Scheduling,
          "merge-branch-tails"},
        [this](machine::Function& function) {
            return merge_tails(function);
        });
    passes.add(
        {{LoweringPass::ScheduleBlockLayout}, Stage::Scheduling,
          "schedule-block-layout"},
        [this](machine::Function& function) {
            return layout_blocks(function);
        });
    passes.add(
        {{LoweringPass::SelectIntegerBranches}, Stage::Scheduling, "select-integer-branches"},
        [](machine::Function& function) { return select_integer_branches(function); });
    passes.add(
        {{LoweringPass::FormHiloReductions}, Stage::InstructionCombining,
         "form-hilo-reductions"},
        [this](machine::Function& function) { return form_hilo_reductions(function); });
    passes.add(
        {{LoweringPass::ScheduleInstructions}, Stage::Scheduling,
          "schedule-instructions"},
        [this](machine::Function& function) {
            return schedule_instructions(function);
        });
    passes.add(
        {{LoweringPass::CarryLoopOperations}, Stage::Scheduling,
          "carry-loop-operations"},
        [this](machine::Function& function) {
            return carry_operations(function);
        });
    passes.add(
        {{LoweringPass::SplitEntryParameters}, Stage::RegisterAllocation,
          "split-entry-parameters"},
        [this](machine::Function& function) {
            return split_entry_parameters(function);
        });
    passes.add(
        {{LoweringPass::AllocateRegisters}, Stage::RegisterAllocation,
          "allocate-registers", true},
        [this](machine::Function& function) {
            const auto allocated = allocate_scheduled_registers(function);
            const auto preserved = preserve_call_registers(function);
            color_home_slots(function);
            return allocated || preserved;
        });
    passes.add(
        {{LoweringPass::MaterializeSlotOperands}, Stage::RegisterAllocation,
         "materialize-slot-operands"},
        [this](machine::Function& function) {
            const bool spills = materialize_scalar_spills(function);
            const bool formed = materialize_slot_operands(function);
            if (spills) color_home_slots(function);
            return spills || formed;
        });
    passes.add(
        {{LoweringPass::ForwardSpillLoads}, Stage::RegisterAllocation,
         "forward-spill-loads"},
        [this](machine::Function& function) {
            const bool forwarded = forward_scalar_spills(function);
            const bool registers = diagnostics_.errors() == 0 &&
                materialize_register_homes(function);
            if (registers) color_home_slots(function);
            return forwarded || registers;
        });
    passes.add(
        {{LoweringPass::SplitLocalSpills}, Stage::RegisterAllocation,
         "split-local-spills"},
        [this](machine::Function& function) {
            if (diagnostics_.errors() || !materialize_scalar_spills(function, false, true, true))
                return false;
            if (!options_.register_allocation) forward_frame_reloads(function);
            color_home_slots(function);
            return true;
        });
    passes.add(
        {{LoweringPass::MaterializeCallSplits}, Stage::RegisterAllocation,
         "materialize-call-splits"},
        [this](machine::Function& function) {
            const auto calls = materialize_call_splits(function);
            if (!diagnostics_.errors()) {
                select_storage_operands(function);
                (void)native::eliminate_dead_definitions(function, [&](machine::Register reg) {
                    return !formed_value(function, reg);
                });
                preserve_custom_registers(function);
                verify_registers(function);
                native::erase_implicit_defs(function);
            }
            const bool ties = !diagnostics_.errors() && resolve_registry_ties(function);
            const auto conversions = !naked_ && split_unsigned_conversions(function);
            return describe_constant_temporaries(function) || conversions || calls || ties;
        });
    passes.add(
        {{LoweringPass::ReuseHeldConstants},
         Stage::RegisterAllocation, "reuse-held-constants"},
        [this](machine::Function& function) {
            if (!options_.machine_cse || !options_.register_allocation || naked_ ||
                pic_ != PicModel::None) return false;
            return native::reuse_held_constants(function, {
                [](const machine::Instruction& value) {
                    const auto opcode = decode_opcode(value.opcode);
                    return opcode == Opcode::Constant || opcode == Opcode::Fconstant ||
                           opcode == Opcode::GlobalAddress || opcode == Opcode::GlobalHigh ||
                           opcode == Opcode::StackAddress;
                },
                phi_instruction,
                [&](machine::Register reg, const auto& visit) {
                    allocated_register_units(subtarget_, function, reg, true, visit);
                },
                [this](const machine::Instruction& value) { return unchanging_vector(value); }});
        });
    passes.add(
        {{LoweringPass::EliminateIdentityCopies},
         Stage::RegisterAllocation, "eliminate-identity-copies"},
        [this](machine::Function& function) {
            // A copy into the register that already holds its source
            // emits nothing.
            const auto storage = [&](machine::Register value)
                -> std::optional<std::uint32_t> {
                if (value.kind == machine::RegisterKind::Physical) return value.id;
                if (value.kind != machine::RegisterKind::Virtual ||
                    value.id >= function.virtual_register_assignments.size() ||
                    !function.virtual_register_assignments[value.id]) {
                    return std::nullopt;
                }
                return function.virtual_register_assignments[value.id]->value;
            };
            bool changed = false;
            for (auto& block : function.blocks) {
                std::array<unsigned, 32> contents;
                const auto reset = [&] {
                    for (unsigned i = 0; i < contents.size(); ++i) contents[i] = i;
                };
                reset();
                // A shared return block can forward a captured call result
                // through a PHI. Keep the SSA definition for that proof.
                const auto& code = block.instructions;
                const machine::Instruction* edge_capture = code.size() >= 3 &&
                    code.back().kind == machine::InstructionKind::Branch &&
                    code[code.size() - 3].kind == machine::InstructionKind::Call
                    ? &code[code.size() - 2] : nullptr;
                changed |= std::erase_if(block.instructions, [&](const machine::Instruction& value) {
                    if (value.kind == machine::InstructionKind::Copy && !value.has_side_effects &&
                        value.defs.size() == 1 && value.uses.size() == 1 && value.operands.empty()) {
                        const auto dst = storage(value.defs.front());
                        const auto src = storage(value.uses.front());
                        if (dst && src && *dst < 32 && *src < 32 &&
                            value.defs.front().mode == value.uses.front().mode &&
                            value.defs.front().mode.bits <= subtarget_.selected_integer_bits()) {
                            if (value.defs.front().kind == machine::RegisterKind::Physical &&
                                contents[*dst] == contents[*src]) return true;
                            contents[*dst] = contents[*src];
                        } else reset();
                    } else reset();
                    return &value != edge_capture && value.kind == machine::InstructionKind::Copy &&
                        value.defs.size() == 1 && value.uses.size() == 1 &&
                        !value.source_parameter && value.operands.empty() && !value.has_side_effects &&
                        storage(value.defs.front()) &&
                        storage(value.defs.front()) == storage(value.uses.front());
                }) != 0;
            }
            return changed;
        });
    passes.add(
        {{LoweringPass::DuplicateBranchBlocks},
         Stage::RegisterAllocation, "duplicate-branch-blocks"},
        [this](machine::Function& function) {
            if (!options_.reorder_blocks ||
                !options_.register_allocation || naked_ ||
                options_.optimize_for != OptimizationGoal::Speed) {
                return false;
            }
            native::BranchDuplicationPolicy policy;
            policy.is_phi = phi_instruction;
            policy.emits_nothing = [](const machine::Instruction& value) {
                const auto opcode = decode_opcode(value.opcode);
                return value.kind == machine::InstructionKind::Target &&
                    (opcode == Opcode::LifetimeStart ||
                     opcode == Opcode::LifetimeEnd ||
                     opcode == Opcode::IntrinsicNoop);
            };
            // Every PHI result shares its incoming value's color.
            policy.copy_free = [&](machine::BlockId from,
                                   machine::BlockId to) {
                for (const auto& phi :
                     function.blocks[to.value].instructions) {
                    if (!phi_instruction(phi) || phi.defs.size() != 1) {
                        continue;
                    }
                    const auto color = [&](machine::Register value)
                        -> std::optional<machine::PhysicalRegisterId> {
                        if (value.kind != machine::RegisterKind::Virtual ||
                            value.id >= function
                                .virtual_register_assignments.size()) {
                            return std::nullopt;
                        }
                        return function.virtual_register_assignments[
                            value.id];
                    };
                    for (std::size_t index = 0;
                         index + 1 < phi.operands.size(); index += 2) {
                        const auto* edge =
                            std::get_if<machine::BlockOperand>(
                                &phi.operands[index]);
                        const auto* value =
                            std::get_if<machine::RegisterOperand>(
                                &phi.operands[index + 1]);
                        if (!edge || edge->target != from) continue;
                        const auto source = value
                            ? color(value->value) : std::nullopt;
                        if (!source ||
                            source != color(phi.defs.front())) {
                            return false;
                        }
                    }
                }
                return true;
            };
            policy.is_addressable = [&](machine::BlockId block) {
                return std::any_of(
                    function.labels.begin(), function.labels.end(),
                    [&](const machine::Function::LocalLabel& label) {
                        return label.block == block;
                    });
            };
            policy.duplicate_test = [&](const machine::Block& source,
                                        const machine::Instruction& branch) {
                // One-operation arms can leave the layout by filling a
                // predecessor's slot. Copying a test would prevent it.
                if (options_.delayed_branch &&
                    subtarget_.has_feature(Feature::BranchLikely) &&
                    std::count_if(
                        source.instructions.begin(), source.instructions.end() - 1,
                        [&](const machine::Instruction& value) {
                            return !phi_instruction(value) &&
                                !policy.emits_nothing(value) &&
                                !emits_nothing(function, value);
                        }) <= 1) {
                    return false;
                }
                return std::all_of(
                    branch.uses.begin(), branch.uses.end(),
                    [&](machine::Register value) {
                        if (value.kind == machine::RegisterKind::Physical && value.id == 0)
                            return true;
                        if (value.kind != machine::RegisterKind::Virtual ||
                            value.id >= function.virtual_register_assignments.size() ||
                            !function.virtual_register_assignments[value.id]) {
                            return false;
                        }
                        return function.virtual_register_classes[value.id] ==
                                   machine::VirtualRegisterClass::Floating ||
                            value.mode.bits <=
                                (subtarget_.has_feature(Feature::Mips3) ? 64 : 32);
                    });
            };
            if (options_.delayed_branch && subtarget_.has_feature(Feature::BranchLikely)) {
                policy.rotate_detached_loop = [&](const machine::Block& latch,
                                                  const machine::Instruction& branch) {
                    // A single-register test can replace the filled jump
                    // at the latch without growing its transfer sequence.
                    const auto predicate = decode_opcode(branch.condition_predicate);
                    return latch.sampled_executions().value_or(0) &&
                        predicate >= Opcode::Bltz && predicate <= Opcode::Bgtz &&
                        !branch.delay_slot;
                };
            }
            // Duplicate an adjacent compare and test as a unit. The
            // CFG pass substitutes predecessor PHI inputs in the test.
            // Its inputs must therefore name the compared values.
            const auto fixed = machine::Register::physical_register({1}, machine::i32);
            for (auto& block : function.blocks) {
                auto& code = block.instructions;
                if (code.size() < 2) continue;
                auto& branch = code.back();
                const auto& test = code[code.size() - 2];
                if (branch.kind != machine::InstructionKind::ConditionalBranch ||
                    !order_test(test) || test.defs.front() != fixed ||
                    branch.uses.front() != fixed) continue;
                const bool sign = test.opcode == Opcode::Slt || test.opcode == Opcode::Slti;
                const bool lt = branch.condition_predicate == Opcode::Bne;
                branch.condition_predicate = sign ? (lt ? Opcode::CmpSlt : Opcode::CmpSge)
                                                  : (lt ? Opcode::CmpUlt : Opcode::CmpUge);
                branch.uses = test.uses;
                branch.operands.resize(3);
                branch.operands[0] = register_operand(branch.uses.front());
                if (!test.operands.empty()) branch.operands.push_back(test.operands.front());
                code.erase(code.end() - 2);
            }
            const bool changed = native::duplicate_branch_blocks(function, policy);
            (void)select_integer_branches(function, changed);
            return changed;
        });
    const auto tail_policy = [this](machine::Function& function) {
        native::CrossjumpPolicy policy;
        policy.is_phi = phi_instruction;
        policy.eligible = [&](const machine::Instruction& value) {
            if (emits_nothing(function, value)) return false;
            if (value.kind != machine::InstructionKind::Target) {
                return value.kind == machine::InstructionKind::Branch ||
                    value.kind == machine::InstructionKind::ConditionalBranch ||
                    value.kind == machine::InstructionKind::Return ||
                    value.kind == machine::InstructionKind::Call ||
                    value.kind == machine::InstructionKind::Copy;
            }
            switch (decode_opcode(value.opcode)) {
            case Opcode::Phi:
            case Opcode::Parameter:
            case Opcode::Fparameter:
            case Opcode::Machine:
            case Opcode::LifetimeStart:
            case Opcode::LifetimeEnd:
            case Opcode::IntrinsicNoop: return false;
            default: return true;
            }
        };
        // A lower bound suffices: never trade a shorter shared tail
        // for a longer transfer, including an unfilled delay slot.
        policy.instruction_cost = [](const machine::Instruction&) { return 1U; };
        // Release 6 still uses the emitter's legacy jump and slot.
        policy.jump_cost = 2U;
        policy.condition_is_pure = [](const machine::Instruction& branch) {
            const auto predicate = decode_opcode(branch.condition_predicate);
            return (predicate >= Opcode::Beq && predicate <= Opcode::Bnez) ||
                predicate == Opcode::Iszero || (predicate >= Opcode::CmpEq && predicate <= Opcode::CmpUge);
        };
        // Rare code jumps to the tail that it shares with a hot path.
        if (options_.optimize_for == OptimizationGoal::Speed) {
            policy.frequencies = native::estimated_block_frequencies(function, 65536);
            policy.margin = 4;
        }
        return policy;
    };
    passes.add(
        {{LoweringPass::CrossjumpAllocatedTails}, Stage::ControlFlow,
         "crossjump-allocated-tails"},
        [this, tail_policy](machine::Function& function) {
            if (!options_.crossjumping || !options_.register_allocation ||
                naked_ || has_dynamic_stack(function)) return false;
            return native::crossjump_allocated_tails(function, tail_policy(function));
        });
    passes.add(
        {{LoweringPass::ScheduleAllocatedBody},
         Stage::Scheduling, "schedule-allocated-body"},
        [this](machine::Function& function) {
            return schedule_allocated_instructions(function);
        });
    passes.add(
        {{LoweringPass::ElideUnusedSpillSlots},
         Stage::FrameFinalization, "elide-unused-spill-slots"},
        [](machine::Function& function) {
            return native::elide_unused_virtual_spill_slots(function);
        });
    std::optional<machine::Function> unframed_phi;
    passes.add(
        {{LoweringPass::MaterializeFrameInstructions},
         Stage::FrameFinalization, "materialize-frame-instructions"},
        [this, &unframed_phi](machine::Function& function) {
            save_priced_clobbers(function);
            for (const auto& block : function.blocks) {
                if (std::ranges::any_of(block.instructions, phi_instruction)) {
                    unframed_phi = function;
                    break;
                }
            }
            record_private_clobbers(function);
            return frame_lowering_(function);
        });
    passes.add(
        {{LoweringPass::MaterializePhiEdges}, Stage::FrameFinalization,
         "materialize-phi-edges"},
        [this, &unframed_phi](machine::Function& function) {
            if (!unframed_phi) return false;
            const auto slots = function.stack_slots.size();
            const bool distant = distant_slots(function);
            const bool changed = materialize_phi_edges(function, distant);
            // A register-only edge program changes no frame offsets.
            // If a cycle needed another cell, include that cell in
            // frame layout and in the choice of the framed region.
            if (function.stack_slots.size() != slots) {
                function = std::move(*unframed_phi);
                materialize_phi_edges(function, distant);
                frame_lowering_(function);
            }
            unframed_phi.reset();
            if (changed) record_private_clobbers(function);
            return changed;
        });
    // Edge programs and frame offsets are final. The jump cost still
    // includes an empty delay slot. Schedule and relax the new order.
    if (options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize) {
        passes.add(
            {{LoweringPass::CompactFrameLayout}, Stage::ControlFlow, "compact-frame-layout"},
            [this, tail_policy](machine::Function& function) {
                if (naked_) return false;
                bool changed = false;
                if (options_.crossjumping && options_.register_allocation &&
                    function.frame.program && function.frame.components.empty() &&
                    !function.frame.regional() && !has_dynamic_stack(function) &&
                    std::ranges::none_of(function.blocks, &machine::Block::cold))
                    changed = native::crossjump_final_tails(
                        function, tail_policy(function), machine::framed_blocks(function));
                if (options_.reorder_blocks) changed |= native::compact_fallthroughs(function);
                return changed;
            });
    }
    passes.add(
        {{LoweringPass::ScheduleAllocatedInstructions},
         Stage::Scheduling, "schedule-allocated-instructions"},
        [this](machine::Function& function) {
            return schedule_frame_regions(function);
        });
    passes.add(
        {{LoweringPass::SplitAllocatedMaterializations}, Stage::Scheduling,
         "split-allocated-materializations"},
        [this](machine::Function& function) {
            return split_allocated_materializations(function);
        });
    passes.add(
        {{LoweringPass::BundleFixedDelaySlots}, Stage::Scheduling,
         "bundle-fixed-delay-slots"},
        [this](machine::Function& function) {
            return bundle_fixed_delay_slots(function);
        });
    (void)passes.run(current_, native::MachinePrinter(
                                   options_, machine_names(), hir_, diagnostics_), diagnostics_, phi_instruction, valid_transfer);
}

} // namespace detail

} // namespace cross::mips
