// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "target/mips/registers.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/register_file.hpp"
#include "middle/shrink_wrap.hpp"
#include "model/model.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <vector>

namespace cross::mips {

namespace detail {

std::optional<machine::PhysicalRegisterId> gpr_id(std::string_view name) {
    if (name == "q0") return machine::PhysicalRegisterId{0};
    const auto found = std::find(gpr_names.begin(), gpr_names.end(), name);
    if (found == gpr_names.end()) return std::nullopt;
    return machine::PhysicalRegisterId{
        static_cast<std::uint32_t>(found - gpr_names.begin())};
}

// The word of an instruction table entry from the values of its operands
// in assembler order: register numbers, immediates, and the offsets of
// memory operands, whose bases are in `bases`. Encodings that generic
// assemblers do not know, such as Allegrex's, are emitted as words.
std::uint32_t encode_entry(const ModelInstruction& entry,
                           std::span<const std::int64_t> values,
                           std::span<const std::int64_t> bases) {
    auto word = static_cast<std::uint32_t>(entry.fixed_bits);
    for (const auto& field : entry.fields) {
        std::int64_t value =
            field.register_number ? *field.register_number : field.constant;
        for (const auto& term : field.terms) {
            const auto part =
                term.part == 1 ? bases[term.operand] : values[term.operand];
            value += term.negative ? -part : part;
        }
        const auto mask =
            field.width >= 32 ? 0xffffffffU : (1U << field.width) - 1U;
        word |= (static_cast<std::uint32_t>(
                     static_cast<std::uint64_t>(value) >> field.low) &
                 mask)
                << field.shift;
    }
    return word;
}

std::string_view gpr_name(machine::PhysicalRegisterId id) {
    return id.value < gpr_names.size() ? gpr_names[id.value]
                                       : std::string_view{};
}

std::optional<machine::PhysicalRegisterId> fpr_id(std::string_view name) {
    if (name.size() == 3 && name.front() == 'v') {
        const auto it = std::ranges::find(rsp_names, name);
        if (it != rsp_names.end())
            return machine::PhysicalRegisterId{fpr_physical_base + static_cast<unsigned>(it - rsp_names.begin())};
    }
    const auto found = std::find(fpr_names.begin(), fpr_names.end(), name);
    if (found == fpr_names.end()) return std::nullopt;
    return machine::PhysicalRegisterId{
        fpr_physical_base +
        static_cast<std::uint32_t>(found - fpr_names.begin())};
}

std::string_view fpr_name(machine::PhysicalRegisterId id) {
    if (id.value < fpr_physical_base ||
        id.value >= fpr_physical_base + fpr_names.size()) {
        return {};
    }
    return fpr_names[id.value - fpr_physical_base];
}

std::optional<machine::PhysicalRegisterId> physical_register_id(
    std::string_view name) {
    if (const auto gpr = gpr_id(name)) return gpr;
    return fpr_id(name);
}

// Floating values take FPR colors on every hard-float CPU; a
// single-precision FPU holds no f64.
bool colorable_floating(const Subtarget& subtarget, unsigned bits) {
    if (subtarget.has_feature(Feature::Rsp)) return bits == 128;
    return subtarget.has_feature(Feature::HardFloat) &&
           (bits <= 32 ||
            (bits <= 64 && !subtarget.has_feature(Feature::SingleFloat)));
}

// The FPR that holds a floating comparison's result on Release 6, which no
// value takes: F1, or F4 when the result must use an even register.
std::string_view release6_condition_fpr(const Subtarget& subtarget) {
    return odd_single_fprs(subtarget) ? "f1" : "f4";
}

// release6_condition_fpr as a physical register.
machine::PhysicalRegisterId release6_condition_register(const Subtarget& subtarget) {
    return {fpr_physical_base + (odd_single_fprs(subtarget) ? 1U : 4U)};
}

// Whether the function's code may write release6_condition_fpr, which its
// floating comparisons write without an instruction naming it.
bool writes_release6_condition(const Subtarget& subtarget,
                               const machine::Function& function) {
    return release6(subtarget) &&
           std::ranges::any_of(function.virtual_register_classes,
                               [](machine::VirtualRegisterClass kind) {
                                   return kind == machine::VirtualRegisterClass::Floating;
                               });
}

// Whether the FPRs of an FR=0 FPU with doubles pair up, so that an f64 in
// an even register also occupies the odd one.
bool paired_fprs(const Subtarget& subtarget) {
    return subtarget.has_feature(Feature::HardFloat) &&
           !subtarget.has_feature(Feature::SingleFloat) &&
           !subtarget.has_feature(Feature::Fp64);
}

// Whether an FPR value of `bits` holds an even register and the odd one
// above it, as an f64 does in FR=0 mode.
bool occupies_fpr_pair(const Subtarget& subtarget, unsigned bits) {
    return bits > 32 && !subtarget.has_feature(Feature::Rsp) && !subtarget.has_feature(Feature::Fp64);
}

// Without 64-bit GPRs, an f64's words reach its FR=0 register pair directly
// on MIPS I, which names the odd register, and on MIPS32 Release 2, which
// has MTHC1/MFHC1. FPXX code for MIPS II and MIPS32R1 can do neither, so the
// words pass through memory there.
bool fpr_words_through_memory(const Subtarget& subtarget) {
    return subtarget.has_feature(Feature::Mips2) &&
           !subtarget.has_feature(Feature::Mips3) &&
           !subtarget.has_feature(Feature::Mips32r2);
}

// Whether $fp is free to hold values like s0-s7 because `function`
// needs no frame pointer: none is asked for (-fomit-frame-pointer), the
// stack never grows dynamically, no slot needs a realigned frame, and
// the function is not naked, whose temporaries use only its clobbers.
bool MachineLowerer::frame_pointer_free(const machine::Function& function) const {
    return !naked_ && options_.omit_frame_pointer &&
           !has_dynamic_stack(function) &&
           (function.frame.realign_outgoing_arguments
                ? function.frame.cfa_anchor_register != machine::PhysicalRegisterId{30}
                : frame_realignment(function) == 0);
}

// The GPR colors of `function`'s values, preferred first.
std::vector<machine::PhysicalRegisterId> MachineLowerer::allocatable_gprs(
    const machine::Function& function) const {
    std::vector<machine::PhysicalRegisterId> integer_colors;
    // An abicalls call loads the callee's address into $t9 after the
    // arguments are in place.
    const bool calls_through_t9 = pic_ != PicModel::None &&
        std::any_of(function.blocks.begin(), function.blocks.end(),
            [](const machine::Block& block) {
                return std::any_of(
                    block.instructions.begin(), block.instructions.end(),
                    [](const machine::Instruction& instruction) {
                        return instruction.kind == machine::InstructionKind::Call;
                    });
            });
    // Prefer ordinary colors. Add a staging register later, with the
    // restrictions on its role's live ranges.
    for (const auto id : {2U, 3U, 4U, 5U, 6U, 7U,
                          14U, 15U, 24U, 25U}) {
        if (id != 25 || !calls_through_t9) integer_colors.push_back({id});
    }
    const bool needs_atomic_compare_scratch = std::any_of(
        function.blocks.begin(), function.blocks.end(),
        [](const machine::Block& block) {
            return std::any_of(
                block.instructions.begin(), block.instructions.end(),
                [](const machine::Instruction& instruction) {
                    return decode_opcode(instruction.opcode) ==
                        Opcode::AtomicCompareExchange;
                });
        });
    // The compare-exchange expansion needs both t4 and t5.
    if (function.expansion_registers || !needs_atomic_compare_scratch) {
        integer_colors.push_back({12});
        integer_colors.push_back({13});
    }
    if (function.expansion_registers) {
        for (unsigned id = 8; id <= 11; ++id) integer_colors.push_back({id});
    }
    if (function.expansion_registers) {
        std::erase_if(integer_colors, [&](auto color) {
            return std::ranges::find(*function.expansion_registers, color) !=
                function.expansion_registers->end();
        });
    }
    const auto add_scratch = [&](unsigned slot) {
        if ((scratch_channels_ & (1U << slot)) != 0)
            integer_colors.push_back(staging_gpr(function, slot));
    };
    if (scratch_colors_) for (unsigned slot : {2U, 3U}) add_scratch(slot);
    if (low_scratch_colors_) for (unsigned slot : {0U, 1U}) add_scratch(slot);
    // A planned function takes the s-registers it changes freely before
    // those it keeps for its callers.
    const auto& entity = hir_.function(function.source);
    for (const bool kept : {false, true}) {
        for (std::uint32_t id = 16; id <= 23; ++id) {
            if (function.frame.cfa_anchor_register == machine::PhysicalRegisterId{id} ||
                (function.expansion_registers &&
                 std::ranges::find(*function.expansion_registers, machine::PhysicalRegisterId{id}) !=
                     function.expansion_registers->end())) {
                continue;
            }
            const bool keeps =
                !entity.dynamic_registers || planned_preserves(entity, gpr_name({id}));
            if (keeps == kept) integer_colors.push_back({id});
        }
    }
    if (frame_pointer_free(function)) integer_colors.push_back({30});
    const auto& abi = *abi_model(function.abi);
    if (!entity.dynamic_registers) {
        std::stable_partition(integer_colors.begin(), integer_colors.end(), [&](auto color) {
            return abi_clobbers(abi, gpr_name(color), pic_ != PicModel::None);
        });
    }
    std::erase_if(integer_colors, [&](machine::PhysicalRegisterId color) {
        return function.frame.cfa_anchor_register == color || hard_units_.test(color.value) ||
            register_reserved(subtarget_.target(), options_, *abi_model(function.abi), gpr_name(color));
    });
    return integer_colors;
}

// F0/F2/F4 are the temporaries of conversions, comparisons, and ABI
// transport. During allocation they are colors too, unless a boundary of
// the function carries a value in them (floating_scratch_channels). On
// Release 6, F1 stays reserved for comparison results outside FPXX code
// (release6_condition_fpr). Even registers hold FR=0 doubles and the
// singles of FPUs without odd single-precision registers; odd ones hold
// values in the functions that odd_fpr_colors_ permits, except that the
// odd halves of the FR=0 reserved pairs stay free. Volatile registers
// come first.
std::vector<machine::PhysicalRegisterId> MachineLowerer::allocatable_fprs() const {
    std::vector<machine::PhysicalRegisterId> floating_colors;
    const auto add_colors = [&](unsigned first, unsigned last,
                                unsigned step) {
        for (unsigned number = first; number <= last; number += step) {
            if (number % 2U == 0 || odd_fpr_colors_ || odd_double_fprs(subtarget_)) {
                floating_colors.push_back({fpr_physical_base + number});
            }
        }
    };
    add_colors(6, 19, 1);
    if (!paired_fprs(subtarget_)) add_colors(release6(subtarget_) ? 3 : 1, 5, 2);
    for (unsigned slot = 0; slot < 3; ++slot)
        if (floating_scratch_channels_ & (1U << slot)) floating_colors.push_back(floating_scratch(slot));
    add_colors(20, 31, 1);
    const auto& abi = *abi_model(current_.abi);
    if (!hir_.function(current_.source).dynamic_registers) {
        std::stable_partition(floating_colors.begin(), floating_colors.end(), [&](auto color) {
            return abi_clobbers(abi, fpr_name(color), pic_ != PicModel::None) &&
                (!paired_fprs(subtarget_) ||
                 abi_clobbers(abi, fpr_name({color.value ^ 1U}), pic_ != PicModel::None));
        });
    }
    std::erase_if(floating_colors, [&](machine::PhysicalRegisterId color) {
        return hard_units_.test(color.value) ||
            register_reserved(subtarget_.target(), options_, *abi_model(current_.abi), fpr_name(color));
    });
    return floating_colors;
}

native::RegisterFile MachineLowerer::register_file(const machine::Function& function) const {
    auto file = native::build_register_file(subtarget_.target(), options_,
        *abi_model(function.abi), physical_register_id);
    const std::uint16_t gpr_bits = subtarget_.has_feature(Feature::Mips3) ? 64 : 32;
    const std::uint16_t fpr_bits = subtarget_.has_feature(Feature::Rsp) ? 128 :
        subtarget_.has_feature(Feature::Fp64) ? 64 : 32;
    for (auto& unit : file.units) {
        unit.bits = unit.id.value < fpr_physical_base ? gpr_bits : fpr_bits;
    }
    file.classes.resize(3);
    for (const auto color : allocatable_gprs(function)) {
        file.classes[0].order.push_back({static_cast<std::uint16_t>(color.value)});
        // A free $fp is an ordinary preserved color.
        file.reserved.erase(color.value);
    }
    for (const auto color : allocatable_fprs()) {
        const auto first = static_cast<std::uint16_t>(color.value);
        if (first % 2U == 0 || odd_fpr_colors_)
            file.classes[1].order.push_back({first});
        if (!paired_fprs(subtarget_) || first % 2U == 0) {
            file.classes[2].order.push_back({first,
                static_cast<std::uint16_t>(paired_fprs(subtarget_) ? 2 : 1)});
        }
    }
    for (unsigned id = 0; hard_units_.any() && id < hard_units_.size(); ++id)
        if (hard_units_.test(id)) file.reserved.insert(id);
    file.class_rules.push_back({machine::VirtualRegisterClass::Integer, 1, gpr_bits, 0});
    // Both views require the same low unit. Keep that as the color
    // and its width as the maximum preserved by an ordinary call.
    if (subtarget_.has_feature(Feature::Mmi))
        file.class_rules.push_back({machine::VirtualRegisterClass::Integer, 128, 128, 0});
    if (colorable_floating(subtarget_, 128))
        file.class_rules.push_back({machine::VirtualRegisterClass::Floating, 128, 128, 1});
    if (colorable_floating(subtarget_, 32)) {
        file.class_rules.push_back({machine::VirtualRegisterClass::Floating, 1, 32, 1});
    }
    if (colorable_floating(subtarget_, 64)) {
        file.class_rules.push_back({machine::VirtualRegisterClass::Floating, 64, 64, 2});
    }
    // MTC1 and MFC1 move a word between the banks, and DMTC1 and DMFC1
    // a doubleword where GPRs and FPRs both hold one, so a value that
    // gets no register of its own bank may live in one of the other
    // (native::color_home_registers). An FR=0 double needs two moves.
    // Integers live in FPRs only in a function with floating values: a
    // function without them may run with the FPU disabled.
    const bool floating = std::find(function.virtual_register_classes.begin(),
                                    function.virtual_register_classes.end(),
                                    machine::VirtualRegisterClass::Floating) !=
        function.virtual_register_classes.end();
    if (colorable_floating(subtarget_, 32)) {
        file.transfers.push_back({1, 0, 32, transfer_cycles(Instruction::Mtc1, true),
                                  transfer_cycles(Instruction::Mfc1, false)});
        if (floating) {
            file.transfers.push_back({0, 1, 32, transfer_cycles(Instruction::Mfc1, true),
                                      transfer_cycles(Instruction::Mtc1, false)});
        }
    }
    if (colorable_floating(subtarget_, 64) && gpr_bits == 64 && fpr_bits == 64 &&
        subtarget_.has_instruction(Instruction::Dmtc1) &&
        subtarget_.has_instruction(Instruction::Dmfc1)) {
        file.transfers.push_back({2, 0, 64, transfer_cycles(Instruction::Dmtc1, true),
                                  transfer_cycles(Instruction::Dmfc1, false)});
        if (floating) {
            file.transfers.push_back({0, 2, 64, transfer_cycles(Instruction::Dmfc1, true),
                                      transfer_cycles(Instruction::Dmtc1, false)});
        }
    }
    return file;
}

// What a move between the banks costs in place of a frame access: its
// issue cycles, and in place of a reload also the cycles its reader then
// waits for the result, a NOP where the CPU does not interlock
// transfers. A reload itself costs what the colorings charge a frame
// access, the access and its reader's load delay (frame_access_cycles),
// and a store its issue cycles. A size goal counts the instruction.
std::uint16_t MachineLowerer::transfer_cycles(Instruction move, bool reload) const {
    if (options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize) {
        return 1;
    }
    const auto& cost = subtarget_.instruction_cost(move);
    const unsigned issue = std::max(1U, static_cast<unsigned>(cost.issue));
    if (!reload) return static_cast<std::uint16_t>(issue);
    const unsigned wait = std::max(1U, static_cast<unsigned>(cost.latency)) - 1U +
        (subtarget_.has_feature(Feature::FpuTransferInterlocks) ? 0U : 1U);
    return static_cast<std::uint16_t>(issue + wait);
}

std::uint16_t MachineLowerer::memory_issue_cycles(Instruction op) const {
    if (options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize) {
        return 1;
    }
    return static_cast<std::uint16_t>(
        std::max(1U, static_cast<unsigned>(subtarget_.instruction_cost(op).issue)));
}

} // namespace detail

} // namespace cross::mips
