// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/function_cache.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/allocation.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/lowering_jobs.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// Whether the callers of a function read its exact clobbers
// (record_private_clobbers).
bool MachineLowerer::private_clobbers(const hir::Function& entity) const {
    return options_.ipa_ra && options_.private_abi && summarized(entity);
}

AllocatedInterface MachineLowerer::allocated_interface(
    const machine::Function& function, const std::optional<PrivateCallSummary>& summary) const {
    const auto& entity = hir_.function(function.source);
    const auto* base = abi_model(entity.abi);
    const auto* chosen = abi_model(function.abi);
    AllocatedInterface result{chosen != base || entity.dynamic_registers.has_value(), {}};
    if (!summary) return result;
    const auto layout = classify_function_interface(entity, *chosen);
    if (!layout) return result;
    const auto file = register_file(function);
    const auto fixed = native::call_preservation(file, subtarget_.target(), *base,
        pic_ != PicModel::None, physical_register_id);
    const auto gpr_bits = subtarget_.integer_register_bits();
    auto kept_bits = preserved_integer_bits(*chosen, gpr_bits);
    if (entity.dynamic_registers)
        kept_bits = std::min<unsigned>(kept_bits, summary->kept_bits);
    for (const auto& unit : file.units) {
        const auto id = unit.id;
        const bool floating = id.value >= fpr_physical_base;
        const auto name = floating ? fpr_name(id) : gpr_name(id);
        if (file.reserved.contains(id.value) || data_base_register(id) ||
            (find_register(subtarget_.target(), name)->hard_scalar_modes.empty() && name != "fp") ||
            (name == "t9" && pic_ != PicModel::None) ||
            (floating && (!colorable_floating(subtarget_, 32) ||
                          (id.value % 2 && !odd_single_fprs(subtarget_)))) ||
            std::ranges::find(summary->clobbers, id) != summary->clobbers.end() ||
            layout_uses_register(*layout, name)) continue;
        const unsigned bits = floating || keeps_whole(entity, name, hir_.address_bits == 32)
            ? unit.bits : kept_bits;
        if (bits > fixed.preserved_bits[id.value])
            result.kept.push_back(std::string(name) +
                (bits < unit.bits ? "/" + std::to_string(bits) : ""));
    }
    return result;
}

void MachineLowerer::save_priced_clobbers(machine::Function& function) const {
    const auto& entity = hir_.function(function.source);
    if ((entity.dynamic_save_if_written.empty() && entity.dynamic_save_budget.empty()) ||
        function.frame.elide_incoming_saves) return;
    const auto paths = machine::save_paths(function);
    const auto written = clobbered_registers(function, true, true, paths);
    // Leave the existing transitive pricing in charge of colors
    // clobbered only by calls. It accounts for sibling exits and
    // narrower views that can pass through this function.
    const auto local = clobbered_registers(function, true, false, paths);
    for (const auto& name : entity.dynamic_save_if_written) {
        const auto reg = *gpr_id(name);
        if (written.contains(reg.value) && !local.contains(reg.value)) {
            save_register(function, reg);
        }
    }

    // Inspect a single frame layout for all the newly priced colors.
    // This leaves the allocation and the call endpoints unchanged.
    std::vector<std::pair<machine::PhysicalRegisterId, std::uint64_t>> candidates;
    for (const auto& [name, budget] : entity.dynamic_save_budget) {
        const auto reg = *physical_register_id(name);
        const bool pair = reg.value >= fpr_physical_base && paired_fprs(subtarget_);
        if ((!local.contains(reg.value) && !(pair && local.contains(reg.value + 1))) ||
            (pair && split_fpr_save(reg)) ||
            std::ranges::find(function.callee_saved_registers, reg) !=
                function.callee_saved_registers.end()) continue;
        candidates.emplace_back(reg, budget);
    }
    if (candidates.empty()) return;
    const bool size = options_.optimize_for == OptimizationGoal::Size ||
                      options_.optimize_for == OptimizationGoal::MinimumSize;
    std::array<std::uint64_t, 64> costs{};
    costs.fill(branch_certain);
    const bool new_frame = function.callee_saved_registers.empty() && !function.frame.local_size &&
                           !function.frame.outgoing_argument_size;
    std::uint64_t frame_runs = branch_certain;
    if (!size && options_.shrink_wrap) {
        auto trial = function;
        for (const auto& [reg, budget] : candidates) save_register(trial, reg);
        FunctionPlan plan(subtarget_);
        FunctionPlanner planner(managed_, hir_, subtarget_, options_, diagnostics_, plan);
        planner.prepare_frame(trial);
        const auto weight = native::estimated_block_frequencies(trial, branch_certain);
        const auto entry = trial.frame.prologue_block.value_or(trial.entry);
        costs.fill(weight[entry.value]);
        for (const auto& item : trial.frame.components) costs[item.saved.id] = 0;
        for (const auto& block : trial.blocks) {
            for (const auto& op : block.instructions) {
                if (!op.frame_effect || op.frame_effect->operation != machine::FrameOperation::Save)
                    continue;
                for (const auto& piece : op.frame_effect->transfers)
                    costs[piece.reg.id] += weight[block.id.value];
            }
        }
        frame_runs = weight[entry.value];
    }
    // The first save in a frameless leaf also pays for stack adjustment.
    // Price memory transfers against those two ALU instructions
    // using the same reload and store costs as register homes.
    if (new_frame) {
        __uint128_t saving = 0;
        for (const auto& [reg, budget] : candidates) {
            if (budget <= costs[reg.value]) continue;
            const bool fp = reg.value >= fpr_physical_base;
            const auto store = fp ? (subtarget_.has_feature(Feature::SingleFloat)
                                          ? Instruction::Swc1 : Instruction::Sdc1)
                : kept_register_bits(hir_, subtarget_, options_, function, reg) > 32
                    ? Instruction::Sd : Instruction::Sw;
            const auto transfer = size ? 2 : frame_access_cycles + memory_issue_cycles(store);
            saving += static_cast<__uint128_t>(budget - costs[reg.value]) * transfer;
        }
        const auto adjust = hir_.address_bits > 32 ? Instruction::Daddiu : Instruction::Addiu;
        const auto issue = size ? 1 : subtarget_.instruction_cost(adjust).issue;
        if (saving <= 2 * frame_runs * issue) return;
    }
    for (const auto& [reg, budget] : candidates)
        if (budget > costs[reg.value]) save_register(function, reg);
}

void MachineLowerer::record_private_clobbers(const machine::Function& function) {
    const auto& entity = hir_.function(function.source);
    if (!private_clobbers(entity)) return;
    const auto clobbered = clobbered_registers(function, true, true, machine::return_paths(function));
    std::vector<machine::PhysicalRegisterId> summary;
    summary.reserve(clobbered.size());
    for (const auto id : clobbered) summary.push_back({id});
    std::sort(summary.begin(), summary.end(),
              [](machine::PhysicalRegisterId left,
                 machine::PhysicalRegisterId right) {
                  return left.value < right.value;
              });
    (inputs_ ? summary_ : group_->summaries[entity.id.value]) = PrivateCallSummary{
        std::move(summary), private_kept_bits(function), static_cast<std::uint16_t>(result_width_)};
}

// Whether the function may write a floating register other than through
// its calls: it has floating values, or an expansion stages through F0,
// F2, or F4.
bool MachineLowerer::uses_floating_registers(const machine::Function& function) {
    return std::ranges::find(function.virtual_register_classes, machine::VirtualRegisterClass::Floating) !=
            function.virtual_register_classes.end() ||
        std::ranges::any_of(function.blocks, [](const auto& block) {
            return std::ranges::any_of(block.instructions, [](const auto& value) {
                return written_floating_scratches(value) != 0;
            });
        });
}

// The registers that a function changes for its callers. Omitting
// call effects counts only actual local definitions, so a value
// read directly from a call's result register is not a local write.
std::unordered_set<std::uint32_t> MachineLowerer::clobbered_registers(
    const machine::Function& function, bool homes, bool include_calls,
    const ReturnPaths& paths) const {
    if (!paths.contains(function.entry)) return {};
    const auto& entity = hir_.function(function.source);
    // With paired FPRs a frame saves an even FPR as a doubleword,
    // which keeps its odd partner too.
    std::unordered_set<std::uint32_t> preserved;
    for (const auto physical : function.callee_saved_registers) {
        preserved.insert(physical.value);
        if (paired_fprs(subtarget_) && physical.value >= fpr_physical_base &&
            (physical.value - fpr_physical_base) % 2U == 0 &&
            !split_fpr_save(physical)) {
            preserved.insert(physical.value + 1U);
        }
    }
    std::unordered_set<std::uint32_t> clobbered;
    const auto append = [&](machine::PhysicalRegisterId physical) {
        if (!preserved.contains(physical.value)) {
            clobbered.insert(physical.value);
        }
    };
    const auto append_name = [&](std::string_view name) {
        if (const auto physical = physical_register_id(name)) {
            append(*physical);
        }
    };
    // A double in FR=0 mode also changes the odd half of its pair.
    const auto append_value = [&](machine::Register value, bool home) {
        allocated_register_units(subtarget_, function, value, home, [&](auto unit) { append({unit}); });
    };
    const auto append_wide = [&](std::string_view name, bool wide) {
        if (const auto physical = physical_register_id(name))
            append_value(machine::Register::physical_register(*physical, wide ? machine::i64 : machine::i32), false);
    };

    // These registers are reserved from allocation because emitter
    // expansions may use them as scratch. Advertising them is harmless
    // to callers and keeps the summary sound without duplicating every
    // target expansion's internal sequence here.
    for (unsigned slot = 0; slot < 4; ++slot) append(staging_gpr(function, slot));
    for (const auto name : {"at", "ra"}) append_name(name);
    if (uses_floating_registers(function))
        for (const auto name : {"f0", "f2", "f4"}) append_wide(name, paired_fprs(subtarget_));
    if (release6(subtarget_)) append_name(release6_condition_fpr(subtarget_));
    if (pic_ != PicModel::None && hir_.address_bits > 32) append_name("t9");
    if (include_calls) {
        const auto written = machine::virtual_writes(function, paths);
        for (std::uint32_t id = 0; id < function.virtual_register_assignments.size(); ++id) {
            if (!written[id]) continue;
            append_value(machine::Register::virtual_register({id}, function.virtual_registers[id]), false);
            if (homes) if (auto home = machine::home_register(function, id)) append(*home);
        }
    }
    for (const auto& block : function.blocks) {
        if (!paths.contains(block.id)) continue;
        for (const auto& instruction : block.instructions) {
            // Frame saves, restores and SP updates implement the
            // callee's preservation contract.
            if (instruction.frame_effect ||
                (!include_calls && instruction.kind == machine::InstructionKind::Call)) continue;
            for (const auto& definition : instruction.defs)
                if (!include_calls || definition.kind == machine::RegisterKind::Physical)
                    append_value(definition, homes);
            for (const auto& clobber : instruction.clobbers) {
                if (clobber.kind == machine::RegisterKind::Physical) {
                    append({clobber.id});
                }
            }
            if (decode_opcode(instruction.opcode) ==
                Opcode::AtomicCompareExchange) {
                append(staging_gpr(function, 4));
                append(staging_gpr(function, 5));
            }
        }
    }
    for (const auto& name : entity.clobbers) append_name(name);
    // A returned cell's register changes even where the cell stays
    // unassigned.
    for (const auto& name : entity.dynamic_outputs) {
        if (!name.empty()) append_name(name);
    }

    if (const auto* abi = managed_abi_model(
            hir_, entity, subtarget_, options_)) {
        if (const auto signature =
                classify_function_interface(entity, *abi)) {
            for (const auto& result : signature->results) {
                for (const auto& piece : result.pieces) {
                    if (piece.location.kind == LocationKind::Register) {
                        append_wide(piece.location.reg, piece.carrier_bits > 32);
                    }
                }
            }
        }
    }
    return clobbered;
}

std::uint16_t MachineLowerer::private_kept_bits(const machine::Function& function) const {
    const auto& entity = hir_.function(function.source);

    // The common width excludes the registers that the interface
    // promises whole. Callers apply those exceptions individually.
    std::uint16_t kept = subtarget_.has_feature(Feature::Mips3) ? 64U : 32U;
    if (entity.dynamic_registers) {
        const auto paths = machine::return_paths(function);
        for (const auto& block : function.blocks) {
            if (!paths.contains(block.id)) continue;
            for (const auto& instruction : block.instructions) {
                for (const auto& view : instruction.call_preserved_views) {
                    if (view.id < fpr_physical_base &&
                        !keeps_whole(entity, gpr_name({view.id}), hir_.address_bits == 32)) {
                        kept = std::min(kept, view.mode.bits);
                    }
                }
            }
        }
    }
    return kept;
}

} // namespace detail

} // namespace cross::mips
