// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/scratch_registers.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <ranges>
#include <unordered_set>

namespace cross::mips {

namespace detail {

bool has_dynamic_stack(const machine::Function& function) {
    if (function.frame.outgoing_argument_alignment > function.frame.stack_alignment &&
        !function.frame.realign_outgoing_arguments) return true;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::StackSave ||
                instruction.opcode == Opcode::StackAllocate ||
                instruction.opcode == Opcode::StackRestore) return true;
        }
    }
    return false;
}

// The largest required alignment beyond the ABI stack guarantee, or zero.
std::uint32_t frame_realignment(const machine::Function& function) {
    const auto stack = function.frame.stack_alignment;
    auto result = function.frame.realign_outgoing_arguments
        ? function.frame.outgoing_argument_alignment : 0U;
    for (const auto& slot : function.stack_slots)
        if (!slot.elided && slot.alignment > stack)
            result = std::max({result, slot.alignment, function.frame.outgoing_argument_alignment});
    return result;
}

// The anchor holds the fixed frame bottom while SP addresses outgoing
// arguments and FP addresses the aligned locals.
std::optional<machine::PhysicalRegisterId> MachineLowerer::find_frame_anchor(
    const hir::Function& entity, bool static_stack) const {
    const auto* abi = managed_abi_model(hir_, entity, subtarget_, options_);
    if (!abi) return std::nullopt;
    std::unordered_set<std::uint32_t> unavailable;
    if (current_.expansion_registers) {
        for (auto reg : *current_.expansion_registers) unavailable.insert(reg.value);
    } else {
        for (unsigned slot = 0; slot < 4; ++slot)
            unavailable.insert(staging_gpr(current_, slot).value);
    }
    const auto exclude_layout = [&](const ManagedSignatureLayout& layout) {
        for (unsigned id = 2; id < 25; ++id) {
            if (interface_uses_gpr(layout, gpr_name({id}))) unavailable.insert(id);
        }
        if (interface_uses_gpr(layout, "fp")) unavailable.insert(30);
    };
    if (const auto layout = classify_managed_interface(
            hir_, entity, subtarget_, *abi)) {
        exclude_layout(*layout);
    }
    const auto exclude_outputs = [&](const hir::Function& owner) {
        for (const auto& name : owner.dynamic_outputs) {
            if (const auto reg = gpr_id(name)) unavailable.insert(reg->value);
        }
    };
    exclude_outputs(entity);
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::AtomicCompareExchange) {
                unavailable.insert(staging_gpr(current_, 4).value);
                unavailable.insert(staging_gpr(current_, 5).value);
            }
            for (const auto* registers :
                 {&instruction.defs, &instruction.uses,
                  &instruction.clobbers}) {
                for (const auto& value : *registers) {
                    if (value.kind == machine::RegisterKind::Physical) {
                        unavailable.insert(value.id);
                    }
                }
            }
            if (instruction.kind != machine::InstructionKind::Call) {
                continue;
            }
            for (const auto& view : instruction.call_preserved_views) {
                if (view.mode.bits < hir_.address_bits) unavailable.insert(view.id);
            }
            if (instruction.direct_callee) exclude_outputs(hir_.function(*instruction.direct_callee));
            if (const auto site = classify_call_site(
                    hir_, subtarget_, options_, instruction)) {
                exclude_layout(site->second);
            }
        }
    }
    const auto available = [&](unsigned id) {
        const auto name = gpr_name({id});
        return !unavailable.contains(id) && !hard_units_.test(id) &&
            (abi->no_caller ||
             (!abi_clobbers(*abi, name, pic_ != PicModel::None) &&
              gpr_preserved_view_bits(*abi, name, subtarget_.integer_register_bits()) >=
                  hir_.address_bits)) &&
            std::ranges::find(entity.clobbers, name) == entity.clobbers.end() &&
            !register_reserved(subtarget_.target(), options_, *abi, name);
    };
    // A fixed aligned SP already addresses the locals. Prefer FP as
    // the anchor so the frame takes only one preserved color.
    if (static_stack && available(30)) return machine::PhysicalRegisterId{30};
    for (std::uint32_t id = 23; id >= 16; --id) {
        if (available(id)) return machine::PhysicalRegisterId{id};
    }
    for (unsigned id = 2; id < 25; ++id) {
        if (available(id) && !data_base_register({id}))
            return machine::PhysicalRegisterId{id};
    }
    return std::nullopt;
}

void MachineLowerer::select_frame_anchor(const hir::Function& entity) {
    if (naked_ || !has_dynamic_stack(current_) ||
        frame_realignment(current_) == 0) return;
    current_.frame.cfa_anchor_register = find_frame_anchor(entity);
    if (!current_.frame.cfa_anchor_register) {
        diagnostics_.error(current_.location,
                           "MIPS has no preserved register to anchor a frame "
                           "that realigns and allocates on the stack");
    }
}

} // namespace detail

} // namespace cross::mips
