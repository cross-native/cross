// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "target/mips/allocation.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/register_allocation.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/dynamic_abi_plan.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"
#include "target/mips/scratch_registers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

namespace {

// Whether every piece moves a floating value whole: in an FPR or as one
// stack copy of its memory image.
bool whole_floating_pieces(const std::vector<ValuePiece>& pieces,
                           unsigned bits) {
    return std::all_of(pieces.begin(), pieces.end(),
                       [&](const ValuePiece& piece) {
                           return piece.location.kind ==
                                      LocationKind::Register
                               ? fpr_id(piece.location.reg).has_value()
                               : piece.value_bit_offset == 0 &&
                                     piece.value_bits == bits;
                       });
}

} // namespace

namespace {

// A vector of the RSP that is written in parts is one register all along
// where nothing else reads what an earlier part left. A copy between two
// parts would take sixteen transfers inside a sum. Maps such a result to
// the first part. A value that may live over a call is saved by itself.
std::unordered_map<std::uint32_t, std::uint32_t> partial_writes(const machine::Function& function) {
    const auto call = [](const machine::Instruction& op) { return op.kind == machine::InstructionKind::Call; };
    const bool calls = std::ranges::any_of(function.blocks, [&](const auto& block) {
        return std::ranges::any_of(block.instructions, call);
    });
    const auto count = function.virtual_registers.size();
    std::vector<unsigned> reads(count), written(count);
    std::vector<bool> crosses(count);
    unsigned stretch = 0;
    for (const auto& block : function.blocks) {
        ++stretch;
        for (const auto& op : block.instructions) {
            for (const auto use : op.uses) if (use.kind == machine::RegisterKind::Virtual) {
                ++reads[use.id];
                if (calls && written[use.id] != stretch) crosses[use.id] = true;
            }
            if (call(op)) ++stretch;
            for (const auto def : op.defs) if (def.kind == machine::RegisterKind::Virtual) written[def.id] = stretch;
        }
    }
    std::unordered_map<std::uint32_t, std::uint32_t> first;
    for (const auto& block : function.blocks) {
        std::unordered_set<std::uint32_t> here;
        for (const auto& op : block.instructions) {
            const auto join = [&](machine::Register from, machine::Register to) {
                if (from.kind != machine::RegisterKind::Virtual || to.kind != machine::RegisterKind::Virtual ||
                    to.mode.bits != 128 || from.mode.bits != 128 || reads[from.id] != 1 || !here.contains(from.id) ||
                    crosses[from.id] || crosses[to.id]) return;
                const auto known = first.find(from.id);
                first.emplace(to.id, known == first.end() ? from.id : known->second);
            };
            if (op.kind == machine::InstructionKind::Copy && op.defs.size() == 1 && op.uses.size() == 1)
                join(op.uses.front(), op.defs.front());
            for (const auto tie : op.ties) join(op.uses[tie.use], op.defs[tie.definition]);
            if (!phi_instruction(op)) for (const auto def : op.defs)
                if (def.kind == machine::RegisterKind::Virtual) here.insert(def.id);
        }
    }
    return first;
}

// Names each of these parts after the first one.
void join_parts(machine::Function& function, const std::unordered_map<std::uint32_t, std::uint32_t>& first) {
    const auto rename = [&](machine::Register& value) {
        if (value.kind != machine::RegisterKind::Virtual) return;
        if (const auto it = first.find(value.id); it != first.end()) value.id = it->second;
    };
    for (auto& block : function.blocks) for (auto& op : block.instructions) {
        for (auto& def : op.defs) rename(def);
        for (auto& use : op.uses) rename(use);
        for (auto& operand : op.operands)
            if (auto* value = std::get_if<machine::RegisterOperand>(&operand)) rename(value->value);
    }
}

// The RSP never issues two writes of one register together. A result that
// nothing reads, as of most steps of a sum, takes one of the function's
// registers that is free there and that the words around it do not write.
void spread_unread_results(machine::Function& function, const native::RegisterFile& file,
                           const native::AllocationProblem& problem) {
    auto& colors = function.virtual_register_assignments;
    std::vector<bool> read(colors.size());
    std::set<std::uint32_t> used;
    machine::for_each_instruction(function, [&](const machine::Instruction& op) {
        for (const auto use : op.uses) if (use.kind == machine::RegisterKind::Virtual) read[use.id] = true;
        for (const auto def : op.defs)
            if (def.kind == machine::RegisterKind::Virtual && colors[def.id]) used.insert(colors[def.id]->value);
    });
    for (const auto& block : function.blocks) {
        const auto& code = block.instructions;
        for (std::size_t n = 0; n < code.size(); ++n) {
            if (decode_opcode(code[n].opcode) != Opcode::Machine || code[n].defs.size() != 1 ||
                code[n].defs[0].kind != machine::RegisterKind::Virtual || code[n].defs[0].mode.bits != 128 ||
                !code[n].ties.empty()) continue;
            const auto id = code[n].defs[0].id;
            if (read[id] || !colors[id]) continue;
            std::set<std::uint32_t> taken;
            for (const auto other : problem.values[id].neighbors) if (colors[other]) taken.insert(colors[other]->value);
            for (auto m = n - std::min<std::size_t>(n, 2); m < std::min(n + 3, code.size()); ++m) if (m != n)
                for (const auto def : code[m].defs)
                    if (def.kind == machine::RegisterKind::Virtual && colors[def.id]) taken.insert(colors[def.id]->value);
            for (const auto candidate : problem.values[id].candidates)
                if (used.contains(candidate.first) && !taken.contains(candidate.first) &&
                    !file.intersects(problem.values[id].forbidden, candidate)) {
                    colors[id] = machine::PhysicalRegisterId{candidate.first};
                    break;
                }
        }
    }
}

} // namespace

bool MachineLowerer::allocate_selected_registers(machine::Function& function) {
    if (hard_units_.any()) {
        forward_bound_reads(function);
        (void)native::eliminate_dead_definitions(function, {}, true);
    }
    native::place_implicit_defs(function, phi_instruction);
    floating_scratch_channels_ = floating_scratch_channels(function);
    select_floating_scratches(function);
    if (scratch_colors_eligible(function)) {
        scratch_colors_ = true;
        low_scratch_colors_ = low_scratch_colors_eligible(function);
        select_scratch_clobbers(function, false);
        if (low_scratch_colors_) select_scratch_clobbers(function, true);
    }
    const auto changed = allocate_registers(function);
    scratch_colors_ = false;
    low_scratch_colors_ = false;
    floating_scratch_channels_ = 0;
    return changed;
}

bool MachineLowerer::split_fpr_save(machine::PhysicalRegisterId physical) const {
    if (physical.value < fpr_physical_base || !paired_fprs(subtarget_)) return false;
    const auto& entity = hir_.function(current_.source);
    if (hir::manual_interface(entity)) {
        const auto writable = manual_writes(subtarget_, hir_, entity);
        return writable.test(physical.value) != writable.test(physical.value ^ 1U);
    }
    const auto& abi = *abi_model(current_.abi);
    const auto clobbered = [&](unsigned id) {
        const auto name = fpr_name({id});
        return abi_clobbers(abi, name, pic_ != PicModel::None) ||
            std::ranges::any_of(abi.banks, [&](const auto& bank) {
                return std::ranges::find(bank.results, name) != bank.results.end();
            });
    };
    return clobbered(physical.value) != clobbered(physical.value ^ 1U);
}

machine::PhysicalRegisterId MachineLowerer::save_register_identity(machine::PhysicalRegisterId physical) const {
    if (physical.value > fpr_physical_base &&
        physical.value < fpr_physical_base + fpr_names.size() &&
        (physical.value - fpr_physical_base) % 2U != 0 &&
        subtarget_.has_feature(Feature::Mips2) &&
        !subtarget_.has_feature(Feature::Fp64) &&
        !subtarget_.has_feature(Feature::SingleFloat)) {
        if (!split_fpr_save(physical)) --physical.value;
    }
    return physical;
}

bool MachineLowerer::save_register(machine::Function& function, machine::PhysicalRegisterId physical) const {
    // A fully specified RSP interface has no backing saves. Check the
    // actual words after all copies and scratch uses have been selected.
    if (subtarget_.has_feature(Feature::Rsp) && managed_fully_custom(hir_, hir_.function(function.source)))
        return false;
    physical = save_register_identity(physical);
    if (std::find(function.callee_saved_registers.begin(),
                  function.callee_saved_registers.end(), physical) !=
        function.callee_saved_registers.end()) return false;
    const auto floating_name = fpr_name(physical);
    const auto name = floating_name.empty() ? gpr_name(physical) : floating_name;
    // A GPR's save keeps what its callers assume it keeps, as an o32
    // callee saves the low words of its s-registers.
    const bool interrupt_quad = physical.value < fpr_physical_base &&
        subtarget_.has_feature(Feature::Mmi) && !abi_model(function.abi)->interrupt.empty();
    const auto size = interrupt_quad ? 16U : split_fpr_save(physical) ? 4U : !floating_name.empty()
        ? subtarget_.has_feature(Feature::Fp64) ||
                  (subtarget_.has_feature(Feature::Mips2) &&
                   !subtarget_.has_feature(Feature::SingleFloat)) ? 8U : 4U
        : subtarget_.has_feature(Feature::Mips3) &&
                  kept_register_bits(hir_, subtarget_, options_, function, physical) > 32U
              ? 8U : 4U;
    native::add_callee_save(function, machine::Register::physical_register(
        physical, {static_cast<std::uint16_t>(size * 8U)}),
        "$callee.save." + std::string(name));
    return true;
}

// The registers of the function's own contract that one of its calls
// changes, which it saves whatever its values hold.
native::DenseSet MachineLowerer::call_required_saves(const machine::Function& function,
                                     const native::RegisterFile& file) const {
    native::DenseSet saves(file.units.size());
    if (naked_ || function.frame.elide_incoming_saves) return saves;
    auto own = native::call_preservation(file, subtarget_.target(),
        *abi_model(function.abi), pic_ != PicModel::None, physical_register_id);
    const auto& entity = hir_.function(function.source);
    if (managed_fully_custom(hir_, entity)) {
        // Ordinary o32 calls can destroy the upper halves of preserved
        // GPRs even when they keep their low words.
        const auto writable = manual_writes(subtarget_, hir_, entity);
        for (const auto& unit : file.units) {
            const auto id = unit.id.value;
            if (id > 0 && id < 26 && !writable.test(id))
                own.preserved_bits[id] = unit.bits;
        }
    }
    unpreserve_planned(entity, file, function, own,
                       hir_.address_bits == 32);
    // The frame lowering preserves the stack pointer, and the frame
    // pointer unless $fp is free to hold values.
    own.preserved_bits[29] = 0;
    if (!frame_pointer_free(function)) own.preserved_bits[30] = 0;
    for (const auto& name : hir_.function(function.source).clobbers) {
        if (auto id = physical_register_id(name)) own.preserved_bits[id->value] = 0;
    }
    const auto paths = machine::save_paths(function);
    for (const auto& block : function.blocks) for (const auto& instruction : block.instructions) {
        if (instruction.kind == machine::InstructionKind::Call && paths.contains(block.id)) {
            saves.unite(own.required_saves(native::instruction_preservation(file, instruction)));
            // Even a callee that keeps a scalar can use its upper half.
            if (subtarget_.has_feature(Feature::Mmi) && !abi_model(function.abi)->interrupt.empty()) {
                for (unsigned id = 1; id < 32; ++id)
                    if (id != 26 && id != 27 && id != 29) saves.insert(id);
            }
        }
    }
    return saves;
}

// Binding reserves storage, but only a write makes the callee
// responsible for restoring the incoming value. Include paired FPRs.
PhysicalSet MachineLowerer::physical_writes(const machine::Function& function, const ReturnPaths& paths) const {
    PhysicalSet written;
    const auto note = [&](machine::Register r) {
        if (r.kind == machine::RegisterKind::Physical)
            written |= register_units(subtarget_, function, r);
    };
    for (const auto& block : function.blocks) {
        if (!paths.contains(block.id)) continue;
        for (const auto& op : block.instructions) {
            for (auto reg : op.defs) note(reg);
            for (auto reg : op.clobbers) note(reg);
        }
    }
    return written;
}

// After scheduling, a read of an untouched bound register can use
// the register itself. Keep snapshots across calls and at constrained
// uses, which may need their own staging register.
void MachineLowerer::forward_bound_reads(machine::Function& function) const {
    if (hard_units_.none() || !options_.register_allocation) return;
    const auto written = physical_writes(function);
    for (auto& block : function.blocks) {
        std::unordered_map<std::uint32_t, machine::Register> reads;
        for (auto& op : block.instructions) {
            if (op.kind == machine::InstructionKind::Call) reads.clear();
            if (op.kind == machine::InstructionKind::Copy && !op.has_side_effects &&
                op.defs.size() == 1 && op.uses.size() == 1 &&
                op.defs.front().kind == machine::RegisterKind::Virtual) {
                const auto src = op.uses.front();
                if (src.kind == machine::RegisterKind::Physical && src.id < hard_units_.size() &&
                    hard_units_.test(src.id) && (register_units(subtarget_, function, src) & written).none())
                    reads.emplace(op.defs.front().id, src);
            }
            if (reads.empty() || op.kind != machine::InstructionKind::Target ||
                !op.constraints.empty() || !op.ties.empty() || op.opcode == Opcode::Machine ||
                phi_instruction(op)) continue;
            for (auto& use : op.uses) {
                if (use.kind != machine::RegisterKind::Virtual) continue;
                const auto found = reads.find(use.id);
                if (found == reads.end() || found->second.mode != use.mode) continue;
                for (auto& operand : op.operands)
                    if (auto* reg = std::get_if<machine::RegisterOperand>(&operand); reg && reg->value == use)
                        reg->value = found->second;
                use = found->second;
            }
        }
    }
}

bool MachineLowerer::preserve_call_registers(machine::Function& function) {
    bool changed = false;
    call_required_saves(function, register_file(function)).each([&](std::size_t unit) {
        changed |= save_register(function, {static_cast<std::uint32_t>(unit)});
    });
    if (hard_units_.any() && !function.frame.elide_incoming_saves) {
        const auto& entity = hir_.function(function.source);
        const auto* abi = managed_abi_model(hir_, entity, subtarget_, options_);
        const auto written = physical_writes(function, machine::save_paths(function));
        for (unsigned id = 0; id < 64; ++id) {
            if (!hard_units_.test(id) || !written.test(id) ||
                (id < fpr_physical_base && !hard_widths_.contains(id))) continue;
            const auto name = id < fpr_physical_base ? gpr_name({id}) : fpr_name({id});
            if (!abi_clobbers(*abi, name, pic_ != PicModel::None) &&
                std::ranges::find(entity.clobbers, name) == entity.clobbers.end())
                changed |= save_register(function, {id});
        }
    }
    return changed;
}

// Fully custom managed bodies preserve scratch registers too. Use the
// same conservative write set as the private-call summary, including
// registers used by late instruction expansions.
void MachineLowerer::preserve_custom_registers(machine::Function& function) {
    const auto& entity = hir_.function(function.source);
    if (!managed_fully_custom(hir_, entity) || subtarget_.has_feature(Feature::Rsp)) return;
    const auto writable = manual_writes(subtarget_, hir_, entity);
    const bool uses_fp = std::ranges::find(function.virtual_register_classes,
        machine::VirtualRegisterClass::Floating) != function.virtual_register_classes.end() ||
        std::ranges::any_of(function.blocks, [](const auto& block) {
            return std::ranges::any_of(block.instructions, [](const auto& insn) {
                return std::ranges::any_of(insn.clobbers, [](auto reg) {
                    return reg.kind == machine::RegisterKind::Physical && reg.id >= fpr_physical_base;
                });
            });
        });
    const auto paths = machine::save_paths(function);
    auto changed = clobbered_registers(function, true, true, paths);
    for (const auto& block : function.blocks) {
        if (!paths.contains(block.id)) continue;
        for (const auto& insn : block.instructions) for (const auto reg : insn.defs)
            allocated_register_units(subtarget_, function, reg, true, [&](auto unit) {
                changed.insert(unit);
            });
    }
    for (unsigned id = 1; id < 64; ++id) {
        if (!changed.contains(id) || writable.test(id) || (id >= 26 && id <= 31) ||
            (id >= fpr_physical_base && !uses_fp)) continue;
        save_register(function, {id});
    }
}

bool MachineLowerer::allocate_registers(machine::Function& function, bool separate_call_views) {
    const auto& entity = hir_.function(function.source);
    function.virtual_register_homes.clear();
    if (naked_) {
        // A constant index can have become a zero displacement. Let
        // its base coalesce directly with the bound destination.
        (void)native::propagate_virtual_register_copies(function, [](const auto& op) {
            if (op.opcode != Opcode::PointerOffset || op.operands.size() != 2) return false;
            const auto* offset = std::get_if<machine::ImmediateOperand>(&op.operands.back());
            return offset && offset->value == 0;
        });
        // Split before allocation so each arm and the bias constant
        // get ordinary colors and their own expansion constraints.
        split_unsigned_conversions(function);
        form_naked_values_at_uses(function);
        add_expansion_scratches(function);
    }
    const auto save_paths = machine::save_paths(function);
    if (!options_.register_allocation && !naked_) {
        const auto* abi = managed_abi_model(hir_, entity, subtarget_, options_);
        bool changed = false;
        std::unordered_set<std::uint32_t> saved;
        const auto add_save = [&](machine::PhysicalRegisterId physical) {
            physical = save_register_identity(physical);
            const auto integer_name = gpr_name(physical);
            const auto floating_name = fpr_name(physical);
            const auto name = floating_name.empty() ? integer_name
                                                    : floating_name;
            if (name.empty() || !saved.insert(physical.value).second ||
                (hir::manual_interface(entity) && std::ranges::find(entity.clobbers, name) != entity.clobbers.end()) ||
                (abi && abi_clobbers(*abi, name, false))) {
                return;
            }
            changed |= save_register(function, physical);
        };
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                // Even a frame-based lowering needs a register for a
                // value which has no backing store. Nothing is written.
                if (instruction.kind == machine::InstructionKind::ImplicitDef) {
                    const auto id = instruction.defs.front().id;
                    const bool fp = function.virtual_register_classes[id] ==
                        machine::VirtualRegisterClass::Floating;
                    function.virtual_register_assignments[id] =
                        machine::PhysicalRegisterId{fp ? fpr_physical_base : 8U};
                }
                if (!save_paths.contains(block.id)) continue;
                for (const auto& clobber : instruction.clobbers) {
                    if (clobber.kind ==
                        machine::RegisterKind::Physical) {
                        const auto units = register_units(subtarget_, function, clobber);
                        for (unsigned unit = 0; unit < units.size(); ++unit)
                            if (units.test(unit)) add_save({unit});
                    }
                }
            }
        }
        if (writes_release6_condition(subtarget_, function)) {
            add_save(release6_condition_register(subtarget_));
        }
        return changed;
    }
    const auto count = function.virtual_registers.size();
    if (count == 0) return false;

    auto file = register_file(function);
    // The parts of one vector have one name until each has its register.
    std::unordered_map<std::uint32_t, std::uint32_t> parts;
    std::vector<machine::Block> separate;
    if (subtarget_.has_feature(Feature::Rsp) && !naked_) parts = partial_writes(function);
    if (!parts.empty()) {
        separate = function.blocks;
        join_parts(function, parts);
    }
    auto prepared = build_home_allocation(function, file, separate_call_views);
    auto& problem = prepared.problem;
    if (!naked_) for (std::uint32_t id = 0; id < count; ++id) {
        const auto cls = file.class_for(function.virtual_register_classes[id], function.virtual_registers[id].bits);
        if (!cls) continue;
        const auto& colors = file.classes[*cls].order;
        std::erase_if(problem.values[id].candidates, [&](auto color) {
            return std::find(colors.begin(), colors.end(), color) == colors.end();
        });
    }
    if (subtarget_.has_feature(Feature::Rsp) && managed_fully_custom(hir_, entity)) {
        const auto writable = manual_writes(subtarget_, hir_, entity);
        // Prefer declared temporaries. Keep the inputs as coalescing
        // candidates and let the final write audit name any shortfall.
        for (auto& value : problem.values)
            std::stable_partition(value.candidates.begin(), value.candidates.end(),
                [&](auto color) { return writable.test(color.first); });
    }
    const auto& function_layout = prepared.layout;
    const auto block_count = function.blocks.size();
    const auto virtual_id = [&](const machine::Register& value) -> std::optional<std::uint32_t> {
        return value.kind == machine::RegisterKind::Virtual && value.id < count
            ? std::optional<std::uint32_t>{value.id} : std::nullopt;
    };
    const auto* function_abi = managed_abi_model(hir_, entity, subtarget_, options_);
    const auto function_clobbers = [&](std::string_view name) {
        return (function_abi && abi_clobbers(*function_abi, name, pic_ != PicModel::None)) ||
            (entity.dynamic_registers && !planned_preserves(entity, name)) ||
            std::find(entity.clobbers.begin(), entity.clobbers.end(), name) != entity.clobbers.end();
    };
    native::AllocationPolicy policy;
    policy.priority = native::AllocationPriority::Degree;
    policy.is_phi = phi_instruction;
    if (subtarget_.has_feature(Feature::Rsp)) policy.destructive = rsp_ties;
    bool changed = false;
    std::vector<std::uint64_t> spill_weight;
    const auto color_values = [&](bool evict) {
        policy.evict = evict;
        if (evict) for (std::uint32_t id = 0; id < count; ++id) problem.values[id].weight = spill_weight[id];
        const auto before = function.virtual_register_assignments;
        (void)native::color_registers(function, file, {}, policy, problem);
        changed = changed || before != function.virtual_register_assignments;
    };
    const auto fully_colored = [&] {
        for (std::uint32_t id = 0; id < count; ++id) {
            if (problem.values[id].active &&
                !function.virtual_register_assignments[id]) {
                return false;
            }
        }
        return true;
    };
    // Whether some value's color splits it around a call.
    const auto splits_values = [&] {
        for (std::uint32_t id = 0; id < count; ++id) {
            const auto color = function.virtual_register_assignments[id];
            if (!problem.values[id].active || !color || problem.values[id].calls.empty()) continue;
            const auto& candidates = problem.values[id].candidates;
            const auto candidate = std::find_if(candidates.begin(), candidates.end(),
                [&](auto entry) { return entry.first == color->value; });
            if (candidate != candidates.end() &&
                problem.needs_call_split(id, *candidate, function.virtual_registers[id].bits)) {
                return true;
            }
        }
        return false;
    };
    const auto initial_assignments = function.virtual_register_assignments;
    std::vector<bool> formed_values(count);
    color_values(false);
    // A forward join can separate a parameter from the loop PHIs
    // that carry it. Try reserving its color through the copy web
    // before unrelated temporaries take it. Keep the original palette.
    if (entity.dynamic_registers && options_.cprop_registers && problem.calls.empty() && fully_colored()) {
        bool retry = false;
        for (const auto& block : function.blocks) {
            for (const auto& copy : block.instructions) {
                if (!copy.source_parameter || copy.kind != machine::InstructionKind::Copy ||
                    copy.defs.size() != 1 || copy.uses.size() != 1 ||
                    copy.uses.front().kind != machine::RegisterKind::Physical) continue;
                const auto id = virtual_id(copy.defs.front());
                if (!id) continue;
                auto& value = problem.values[*id];
                if (value.affinities.empty()) continue;
                const auto unit = static_cast<std::uint16_t>(copy.uses.front().id);
                value.ranked_endpoints.push_back({unit, 0, true});
                retry = true;
            }
        }
        auto& colors = function.virtual_register_assignments;
        const auto moves = retry ? weighted_moves(function) : 0;
        if (moves) {
            const auto original = colors;
            RegisterUnits used;
            for (const auto color : colors) if (color) used.set(color->value);
            colors = initial_assignments;
            color_values(false);
            if (!fully_colored() || weighted_moves(function) >= moves ||
                std::ranges::any_of(colors, [&](auto color) {
                    return color && !used.test(color->value);
                })) colors = original;
        }
    }
    // The order colors long ranges first, so the values it leaves
    // without a color are mostly short ones, although a long range
    // that went home instead would free its register for many of them.
    // So coloring runs again with eviction by spill weight, as LLVM's
    // greedy allocator weighs: the frame accesses a value costs without
    // a color, weighted by how often their blocks run, over the
    // instructions it is live in plus twenty-five, so that short ranges
    // weigh by their accesses and long ones by their density. That
    // coloring stays when its frame accesses, moves, and preserved
    // registers cost less.
    //
    // The order also decides which values that cross calls take the
    // preserved colors, and a value left in a volatile color is split
    // around each call. So coloring also runs again where a value that a
    // split would cost more takes its preserved color from neighbors
    // whose splits together cost less, weighing the frame accesses by how
    // often their blocks run, and that coloring too stays when it costs
    // less. It runs too where a value that crosses calls holds a color
    // that the function's ABI preserves, whose save and restore a split
    // may undercut.
    const auto preserves_values = [&] {
        for (std::uint32_t id = 0; id < count; ++id) {
            const auto color = function.virtual_register_assignments[id];
            if (!problem.values[id].active || !color || problem.values[id].calls.empty()) continue;
            const auto name = color->value >= fpr_physical_base ? fpr_name(*color) : gpr_name(*color);
            if (!name.empty() && !function_clobbers(name)) return true;
        }
        return false;
    };
    const auto preservation = [&] {
        native::CallPreservation own;
        for (std::uint32_t unit = 0; unit < file.units.size(); ++unit) {
            const machine::PhysicalRegisterId physical{unit};
            const auto name = unit >= fpr_physical_base ? fpr_name(physical) : gpr_name(physical);
            own.preserved_bits.push_back(name.empty() || !function_clobbers(name) ? file.units[unit].bits : 0U);
        }
        return own;
    };
    // The colorings leave copies between webs whose colors were each free
    // for the other alone.
    const auto merge_copies = [&] {
        if (!options_.cprop_registers || naked_) return;
        native::recolor_copies(function, file, preservation(), policy, problem, allocation_weights(function));
    };
    if (naked_ || (fully_colored() && !splits_values() && !preserves_values())) {
        merge_copies();
    } else {
        const auto weights = allocation_weights(function);
        const auto unit = allocation_unit();
        // A load that occupies memory for several cycles also costs
        // those cycles when its consumer can wait. Account for them
        // only on reads, including the restore half of a save pair.
        const auto reload_issue = memory_issue_cycles(Instruction::Lw);
        const auto extra = reload_issue - 1U;
        const auto save_cycles = preserved_register_cycles + extra;
        // `splits` counts what splitting a value around the calls it
        // crosses costs under split placement: a load after each call
        // unless the block's next call splits it again before anything
        // reads it, and one store in each block, or one where the value
        // is defined when that runs less often (store_split_definitions).
        std::vector<std::uint64_t> accesses(count), splits(count),
            length(count), stores(count),
            defined(count, std::numeric_limits<std::uint64_t>::max());
        // The weighted loads (`reads`) and stores (`writes`) among a
        // value's frame accesses, where a read by the instruction after
        // its definition takes the register that the store left it in.
        std::vector<std::uint64_t> reads(count), writes(count);
        // When an argument arrives in t0 or t1, which captures use as
        // scratches, one parameter capture without a color sends every
        // incoming register through its home: a store and a load each.
        std::vector<bool> capture(count);
        std::uint64_t capture_homes = 0;
        // What forming a constant or an address again at each read costs
        // instead (formation_instructions), in cycles: an absolute
        // address read as an access's base, only its high part.
        std::vector<unsigned> formation(count);
        std::vector<bool> high_part(count), phi_input(count);
        std::vector<bool> expensive_literal(count), read_home(count);
        std::vector<std::uint64_t> formed(count);
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                const auto id = instruction.defs.size() == 1
                    ? virtual_id(instruction.defs.front()) : std::nullopt;
                if (id && instruction.opcode == Opcode::Constant &&
                    !instruction.patch && !instruction.operands.empty() &&
                    !problem.values[*id].calls.empty()) {
                    const auto* immediate = std::get_if<machine::ImmediateOperand>(
                        &instruction.operands.front());
                    const auto bits = instruction.defs.front().mode.bits;
                    const auto reload = subtarget_.integer_reload_latency(bits);
                    expensive_literal[*id] = immediate && reload &&
                        subtarget_.integer_constant_materialization_cost(
                            {bits, immediate->value, immediate->high, immediate->is_signed}) > *reload;
                }
                if (id) {
                    formation[*id] = formation_instructions(function, instruction).value_or(0U);
                    high_part[*id] = formation[*id] == 2 &&
                        decode_opcode(instruction.opcode) == Opcode::GlobalAddress;
                }
            }
        }
        if (function_layout) {
            bool scratch_argument = false;
            std::uint64_t register_pieces = 0;
            for (const auto& assignment :
                 function_layout->call.arguments) {
                for (const auto& piece : assignment.pieces) {
                    if (piece.location.kind != LocationKind::Register) {
                        continue;
                    }
                    ++register_pieces;
                    scratch_argument = scratch_argument ||
                        piece.location.reg == gpr_name(staging_gpr(function, 0)) ||
                        piece.location.reg == gpr_name(staging_gpr(function, 1));
                }
            }
            if (scratch_argument) capture_homes = (1U + reload_issue) * register_pieces * unit;
        }
        // The calls of the allocation problem by block and position.
        std::unordered_map<std::uint64_t, std::size_t> call_at;
        for (std::size_t call = 0; call < problem.calls.size(); ++call) {
            call_at.emplace((std::uint64_t{problem.calls[call].block} << 32U) |
                                problem.calls[call].instruction, call);
        }
        // Each call a value crosses, for its splits in a color only
        // some of them change: the weight of the call's block, whether
        // the reload after it waits for the block's next call, which
        // reads nothing of the value first, and that call.
        struct CrossedCall {
            std::size_t call{}, block{};
            std::uint64_t weight{};
            std::optional<std::size_t> next;
        };
        std::vector<std::vector<CrossedCall>> crossings(count);
        for (const auto& block : function.blocks) {
            if (block.id.value >= block_count) continue;
            const auto weight = weights[block.id.value];
            const auto block_position = static_cast<std::size_t>(&block - function.blocks.data());
            auto live = problem.live.blocks[problem.live.index(block.id)].out;
            LiveSet read, crossed;
            bool later_call = false;
            std::optional<std::size_t> next_call;
            for (auto item = block.instructions.rbegin();
                 item != block.instructions.rend(); ++item) {
                live.each([&](std::size_t id) { ++length[id]; });
                for (const auto& definition : item->defs) {
                    if (const auto id = virtual_id(definition)) {
                        if (!live.contains(*id)) ++length[*id];
                        live.erase(*id);
                    }
                }
                if (item->kind == machine::InstructionKind::Call) {
                    const auto position = static_cast<std::size_t>(
                        block.instructions.rend() - item - 1);
                    const auto found = call_at.find(
                        (std::uint64_t{block_position} << 32U) | position);
                    live.each([&](std::size_t id) {
                        const bool reloads = !later_call || read.contains(static_cast<std::uint32_t>(id));
                        if (reloads) splits[id] += weight * reload_issue;
                        crossed.insert(static_cast<std::uint32_t>(id));
                        if (found != call_at.end()) {
                            crossings[id].push_back({found->second, block_position, weight,
                                                     reloads ? std::nullopt : next_call});
                        }
                    });
                    read.clear();
                    later_call = true;
                    next_call = found != call_at.end()
                        ? std::optional<std::size_t>{found->second} : std::nullopt;
                }
                for (const auto& definition : item->defs) {
                    if (const auto id = virtual_id(definition)) defined[*id] = weight;
                }
                if (item->opcode == Opcode::Phi) {
                    // The result is stored and an incoming value loaded
                    // on each edge.
                    for (std::size_t index = 0;
                         index + 1 < item->operands.size(); index += 2) {
                        const auto* predecessor =
                            std::get_if<machine::BlockOperand>(
                                &item->operands[index]);
                        const auto* incoming =
                            std::get_if<machine::RegisterOperand>(
                                &item->operands[index + 1]);
                        if (!predecessor ||
                            predecessor->target.value >= block_count) {
                            continue;
                        }
                        const auto edge =
                            weights[predecessor->target.value];
                        for (const auto& definition : item->defs) {
                            if (const auto id = virtual_id(definition)) {
                                accesses[*id] += edge;
                                writes[*id] += edge;
                            }
                        }
                        if (incoming) {
                            if (const auto id =
                                    virtual_id(incoming->value)) {
                                phi_input[*id] = true;
                                accesses[*id] += edge;
                                reads[*id] += edge;
                            }
                        }
                    }
                    continue;
                }
                const bool captures =
                    item->opcode == Opcode::Parameter ||
                    item->opcode == Opcode::Fparameter;
                for (const auto& definition : item->defs) {
                    if (const auto id = virtual_id(definition)) {
                        accesses[*id] += weight;
                        writes[*id] += weight;
                        capture[*id] = capture[*id] || captures;
                    }
                }
                const auto previous = std::next(item);
                const auto defined_before = [&](machine::Register value) {
                    return previous != block.instructions.rend() &&
                        previous->opcode != Opcode::Phi &&
                        std::find(previous->defs.begin(), previous->defs.end(), value) !=
                            previous->defs.end();
                };
                for (std::size_t index = 0; index < item->uses.size(); ++index) {
                    if (const auto id = virtual_id(item->uses[index])) {
                        accesses[*id] += weight;
                        if (!defined_before(item->uses[index])) reads[*id] += weight;
                        formed[*id] += weight *
                            (index == 0 && high_part[*id] &&
                             displacement_access(*item, subtarget_) ? 1U : formation[*id]);
                        live.insert(*id);
                        read.insert(*id);
                    }
                }
                for (const auto& [value, times] :
                     piece_reads(*item, function_layout)) {
                    if (const auto id = virtual_id(value)) {
                        accesses[*id] += weight * times;
                        reads[*id] += weight * times;
                        formed[*id] += weight * times * formation[*id];
                    }
                }
            }
            for (const auto id : crossed) stores[id] += weight;
        }
        for (std::uint32_t id = 0; id < count; ++id) {
            accesses[id] += extra * reads[id];
            splits[id] += std::min(stores[id], defined[id]);
            problem.values[id].split_weight =
                problem.values[id].calls.empty() ? 0U : splits[id];
        }
        // What splitting a value costs in a color: a reload after each
        // call that changes the color, unless the block's next call
        // also changes it before anything reads the value, and a store
        // in each block with such a call, or one where it is defined.
        const auto split_accesses = [&](std::uint32_t id, native::RegisterCandidate color) {
            const auto bits = function.virtual_registers[id].bits;
            const auto changes = [&](std::size_t call) {
                return !problem.calls[call].preservation.preserves(color, bits);
            };
            std::uint64_t reloads = 0, stored = 0;
            std::optional<std::size_t> last_block;
            for (const auto& crossing : crossings[id]) {
                if (!changes(crossing.call)) continue;
                if (!crossing.next || !changes(*crossing.next)) reloads += crossing.weight;
                if (last_block != crossing.block) {
                    stored += crossing.weight;
                    last_block = crossing.block;
                }
            }
            return std::pair{reloads, std::min(stored, defined[id])};
        };
        const auto split_cost = [&](std::uint32_t id, native::RegisterCandidate color) {
            const auto [reloads, saves] = split_accesses(id, color);
            return reloads * reload_issue + saves;
        };
        policy.split_cost = split_cost;
        spill_weight.resize(count);
        for (std::uint32_t id = 0; id < count; ++id) {
            spill_weight[id] =
                ((accesses[id] + (capture[id] ? capture_homes : 0U))
                 << 10U) /
                (length[id] + 25U);
        }
        const auto preserved = [&](machine::PhysicalRegisterId color) {
            const auto name = color.value >= fpr_physical_base
                ? fpr_name(color) : gpr_name(color);
            return !name.empty() && !function_clobbers(name);
        };
        // A preserved color that a call changes costs its save anyway.
        std::unordered_set<std::uint32_t> saved_anyway;
        call_required_saves(function, file).each([&](std::size_t saved_unit) {
            saved_anyway.insert(save_register_identity({static_cast<std::uint32_t>(saved_unit)}).value);
        });
        const auto costs_save = [&](machine::PhysicalRegisterId color) {
            return preserved(color) &&
                !saved_anyway.contains(save_register_identity(color).value);
        };
        const bool size =
            options_.optimize_for == OptimizationGoal::Size ||
            options_.optimize_for == OptimizationGoal::MinimumSize;
        // With explicit multi-cycle loads the counts already include
        // the bus time. Otherwise use the usual blended estimate.
        const std::uint64_t access_cycles = size || extra ? 1U : frame_access_cycles;
        // The frame accesses of values without a color and of those
        // that calls which clobber their color split, the incoming
        // registers' homes, the weighted moves, and the saves of
        // preserved colors.
        const auto coloring_cost = [&] {
            std::uint64_t frame{};
            std::unordered_set<std::uint32_t> saved;
            bool homed = false;
            for (std::uint32_t id = 0; id < count; ++id) {
                if (!problem.values[id].active) continue;
                const auto color =
                    function.virtual_register_assignments[id];
                if (!color) {
                    frame += accesses[id];
                    homed = homed || capture[id];
                    continue;
                }
                const auto& candidates = problem.values[id].candidates;
                const auto candidate = std::find_if(candidates.begin(), candidates.end(),
                    [&](auto entry) { return entry.first == color->value; });
                frame += split_cost(id, *candidate);
                if (costs_save(*color)) saved.insert(save_register_identity(*color).value);
            }
            if (homed) frame += capture_homes;
            return access_cycles * frame +
                   weighted_moves(function, weights) +
                   save_cycles * unit * saved.size();
        };
        auto best = function.virtual_register_assignments;
        auto best_cost = coloring_cost();
        const auto scratch_colored = [&] {
            return scratch_colors_ && scratch_values_colored(function);
        };
        const auto retry = [&](bool traffic) {
            const bool scratch_full = scratch_colored();
            function.virtual_register_assignments = initial_assignments;
            if (traffic) {
                auto trial = policy;
                trial.evict = true;
                trial.prioritize_spill_cost = true;
                (void)native::color_registers(function, file, preservation(), trial, problem);
            } else {
                color_values(true);
            }
            // Prefer a scratch-safe trial even with floating spills;
            // never lose one merely to reduce floating spill cost.
            const bool scratch_trial = scratch_colored();
            if ((scratch_full && !scratch_trial) ||
                ((scratch_full || !scratch_trial) &&
                 coloring_cost() >= best_cost)) {
                function.virtual_register_assignments = best;
            } else {
                changed = changed || best != function.virtual_register_assignments;
                best = function.virtual_register_assignments;
                best_cost = coloring_cost();
            }
        };
        if (!fully_colored()) retry(false);
        // An eviction can keep a long live range through a loop at
        // the cost of spilling several short ones. On machines where
        // dependent loads take longer than the ordinary frame access
        // estimate, also try the common allocator's traffic orders.
        if (options_.optimize_for == OptimizationGoal::Speed &&
            subtarget_.latency(Instruction::Lw) + extra > frame_access_cycles &&
            !fully_colored() && !scratch_colored()) {
            for (std::uint32_t id = 0; id < count; ++id) {
                auto& value = problem.values[id];
                value.spill_cost = accesses[id] + (capture[id] ? capture_homes : 0U);
                value.length = length[id];
            }
            retry(true);
        }
        if (splits_values()) {
            const bool full = fully_colored();
            const bool scratch_full = scratch_colored();
            function.virtual_register_assignments = initial_assignments;
            policy.evict_splits = true;
            color_values(false);
            policy.evict_splits = false;
            const bool scratch_trial = scratch_colored();
            if ((full && !fully_colored()) ||
                (scratch_full && !scratch_trial) ||
                ((scratch_full || !scratch_trial) &&
                 coloring_cost() >= best_cost)) {
                function.virtual_register_assignments = best;
            }
        }
        // Keep an expensive literal in its cell when its reads cost
        // less than restoring a volatile color around the calls.
        for (std::uint32_t id = 0; id < count && !size; ++id) {
            const auto color = function.virtual_register_assignments[id];
            const auto& value = problem.values[id];
            if (!expensive_literal[id] || !color || !value.active || value.unspillable) continue;
            const auto candidate = std::find_if(value.candidates.begin(), value.candidates.end(),
                [&](auto entry) { return entry.first == color->value; });
            if (candidate == value.candidates.end()) continue;
            const auto [reloads, saves] = split_accesses(id, *candidate);
            if (reloads > reads[id] && saves >= writes[id]) {
                function.virtual_register_assignments[id].reset();
                read_home[id] = true;
            }
        }
        // A constant or an address that the coloring leaves without a
        // color, or in one that its calls split, is formed again where
        // it is read when that costs no more than its frame accesses.
        // Those reads need the scratches, which their trial colors.
        const bool colored_scratch = scratch_colors_ && std::any_of(
            function.virtual_register_assignments.begin(),
            function.virtual_register_assignments.end(), [&](const auto& color) {
                return color && is_scalar_staging(function, *color);
            });
        for (std::uint32_t id = 0; id < count && !colored_scratch; ++id) {
            if (!formation[id] || phi_input[id] || !problem.values[id].active) continue;
            const auto color = function.virtual_register_assignments[id];
            const auto& candidates = problem.values[id].candidates;
            const auto candidate = color
                ? std::find_if(candidates.begin(), candidates.end(),
                               [&](auto entry) { return entry.first == color->value; })
                : candidates.end();
            const auto frame = !color ? accesses[id]
                : candidate != candidates.end() ? split_cost(id, *candidate) : 0U;
            if (frame == 0 || formed[id] > access_cycles * frame) continue;
            function.virtual_register_assignments[id].reset();
            formed_values[id] = true;
        }
        // A preserved color costs a save and a restore on each run of
        // the function. The values in it take a volatile color that no
        // neighbor holds instead when the frame accesses that split
        // them around the calls that change it cost less, as a caller
        // saves registers around the calls of a cold path (GCC's IRA
        // weighs caller saves against callee saves alike). Only values
        // whose calls lie outside loops, no two on one path, qualify:
        // a run then stores and reloads one at most once, so a wrong
        // estimate of how often the calls run costs at most the save.
        const bool measured = !size && function.entry.value < function.blocks.size() &&
            function.blocks[function.entry.value].sampled_executions().value_or(0) != 0;
        const auto depths = native::loop_depths(function);
        std::unordered_map<std::uint32_t, std::size_t> block_index;
        for (std::size_t index = 0; index < function.blocks.size(); ++index) {
            block_index.emplace(function.blocks[index].id.value, index);
        }
        const auto reaches = [&](std::size_t from, std::size_t to) {
            std::vector<bool> seen(function.blocks.size());
            std::vector<std::size_t> pending{from};
            while (!pending.empty()) {
                const auto next = pending.back();
                pending.pop_back();
                for (const auto successor : function.blocks[next].successors) {
                    const auto found = block_index.find(successor.value);
                    if (found == block_index.end() || seen[found->second]) continue;
                    if (found->second == to) return true;
                    seen[found->second] = true;
                    pending.push_back(found->second);
                }
            }
            return false;
        };
        const auto bounded_splits = [&](std::uint32_t id) {
            const auto& crossed = problem.values[id].calls;
            for (const auto call : crossed) {
                const auto block = problem.calls[call].block;
                if (block >= depths.size() || depths[block] != 0) return false;
                for (const auto other : crossed) {
                    if (other != call && (problem.calls[other].block == block ||
                                          reaches(block, problem.calls[other].block))) {
                        return false;
                    }
                }
            }
            return true;
        };
        for (const auto& order : file.classes) {
            for (const auto held : order.order) {
                if (!costs_save({held.first})) continue;
                // The save goes only when no value keeps a register it
                // covers, such as the other half of an FPR pair.
                const auto saved_as = save_register_identity({held.first}).value;
                std::vector<std::uint32_t> members;
                bool shared = false;
                for (std::uint32_t id = 0; id < count; ++id) {
                    const auto color = function.virtual_register_assignments[id];
                    if (!problem.values[id].active || !color ||
                        save_register_identity(*color).value != saved_as) {
                        continue;
                    }
                    if (color->value == held.first) {
                        members.push_back(id);
                    } else {
                        shared = true;
                    }
                }
                if (members.empty() || shared ||
                    std::any_of(members.begin(), members.end(), [&](std::uint32_t id) {
                        const auto& endpoints = problem.values[id].endpoints;
                        return problem.values[id].unspillable || problem.values[id].calls.empty() ||
                            !bounded_splits(id) ||
                            std::find(endpoints.begin(), endpoints.end(), held.first) != endpoints.end();
                    })) {
                    continue;
                }
                std::optional<std::uint16_t> target;
                auto target_cost = save_cycles * unit;
                unsigned target_endpoints = 0;
                for (const auto other : order.order) {
                    if (preserved({other.first})) continue;
                    std::uint64_t cost = 0;
                    bool fits = true;
                    unsigned endpoints = 0;
                    for (const auto id : members) {
                        const auto& value = problem.values[id];
                        const auto candidate = std::find_if(value.candidates.begin(), value.candidates.end(),
                            [&](auto entry) { return entry.first == other.first; });
                        if (candidate == value.candidates.end() || file.intersects(value.forbidden, *candidate) ||
                            std::any_of(value.neighbors.begin(), value.neighbors.end(), [&](std::uint32_t neighbor) {
                                const auto color = function.virtual_register_assignments[neighbor];
                                if (!color) return false;
                                const auto& theirs = problem.values[neighbor].candidates;
                                const auto found = std::find_if(theirs.begin(), theirs.end(),
                                    [&](auto entry) { return entry.first == color->value; });
                                return file.overlaps(found == theirs.end()
                                    ? native::RegisterCandidate{static_cast<std::uint16_t>(color->value)} : *found,
                                    *candidate);
                            })) {
                            fits = false;
                            break;
                        }
                        cost += split_cost(id, *candidate);
                        if (std::find(value.endpoints.begin(), value.endpoints.end(), other.first) !=
                            value.endpoints.end()) ++endpoints;
                    }
                    // A measured split that ties the save can still
                    // remove a copy at a call or function boundary.
                    if (fits && (cost < target_cost ||
                        ((target || measured) && cost == target_cost && endpoints > target_endpoints))) {
                        target_endpoints = endpoints;
                        target = other.first;
                        target_cost = cost;
                    }
                }
                if (!target) continue;
                for (const auto id : members) {
                    function.virtual_register_assignments[id] = machine::PhysicalRegisterId{*target};
                }
            }
        }
        merge_copies();
        // A split restores the final color, including one taken in
        // place of a callee save. Unlike a spill reloaded at a read,
        // a post-call load can issue ahead of its consumer. Charge
        // issue cycles for both transfers and count shared saves once.
        // On a speed tie, avoid the dependency on the frame slot.
        for (std::uint32_t id = 0; id < count; ++id) {
            const auto& value = problem.values[id];
            const auto color = function.virtual_register_assignments[id];
            if (!formation[id] || !color || !value.active || value.calls.empty()) continue;
            const auto candidate = std::ranges::find(value.candidates, color->value,
                                                     &native::RegisterCandidate::first);
            if (candidate == value.candidates.end()) continue;
            const auto [reloads, saves] = split_accesses(id, *candidate);
            if (!reloads) continue;
            const bool wide = function.virtual_registers[id].bits > 32;
            const auto load = memory_issue_cycles(wide ? Instruction::Ld : Instruction::Lw);
            const auto store = memory_issue_cycles(wide ? Instruction::Sd : Instruction::Sw);
            const auto frame = reloads * load + saves * store;
            const auto restore = reloads * formation[id];
            formed_values[id] = restore < frame || (!size && restore == frame);
        }
        // A value left without a color may live in a free register of
        // the other bank instead of its frame home (GCC's spill classes,
        // -fspill-to-registers) when the moves there and back cost less
        // than the home's loads and stores; a register that a call it
        // crosses changes adds what splitting it around that call
        // costs, a preserved one its save. Entry parameters keep the
        // homes their DWARF locations cover, and the values of a
        // function with registry forms keep theirs. A value that a call
        // or return reads or writes avoids the registers its ABI pieces
        // travel in, which that boundary moves without reading the home
        // first. A function whose callers read its exact clobbers takes
        // only registers it preserves or changes anyway, so that its
        // home registers change nothing more for its callers.
        const bool registry_forms = std::any_of(
            function.blocks.begin(), function.blocks.end(), [](const machine::Block& block) {
                return std::any_of(block.instructions.begin(), block.instructions.end(),
                    [](const machine::Instruction& value) {
                        return decode_opcode(value.opcode) == Opcode::Machine;
                    });
            });
        if (options_.spill_to_registers && !fully_colored() && !file.transfers.empty() &&
            !registry_forms) {
            std::vector<std::vector<std::uint32_t>> boundary(count);
            const auto add_boundary = [&](const machine::Instruction& instruction,
                                          const SignatureLayout& layout, bool call) {
                std::vector<std::uint32_t> units;
                const auto add = [&](const std::vector<ValuePiece>& pieces) {
                    for (const auto& piece : pieces) {
                        if (piece.location.kind != LocationKind::Register) continue;
                        if (const auto physical = physical_register_id(piece.location.reg)) {
                            units.push_back(physical->value);
                        }
                    }
                };
                if (call) {
                    for (const auto& assignment : layout.call.arguments) {
                        add(assignment.pieces);
                        add(assignment.shadows);
                    }
                    for (const auto& hidden : layout.call.implicit_register_values) {
                        if (const auto physical = physical_register_id(hidden.reg)) {
                            units.push_back(physical->value);
                        }
                    }
                }
                for (const auto& result : layout.results) add(result.pieces);
                for (const auto* values : {&instruction.uses, &instruction.defs}) {
                    for (const auto& value : *values) {
                        if (const auto id = virtual_id(value)) {
                            boundary[*id].insert(boundary[*id].end(), units.begin(), units.end());
                        }
                    }
                }
            };
            for (const auto& block : function.blocks) {
                for (const auto& instruction : block.instructions) {
                    if (instruction.kind == machine::InstructionKind::Call) {
                        if (const auto site = classify_call_site(hir_, subtarget_, options_, instruction)) {
                            add_boundary(instruction, site->second, true);
                        }
                    } else if (instruction.kind == machine::InstructionKind::Return &&
                               function_layout) {
                        add_boundary(instruction, *function_layout, false);
                    }
                }
            }
            std::unordered_set<std::uint32_t> saves_held;
            for (std::uint32_t id = 0; id < count; ++id) {
                const auto color = function.virtual_register_assignments[id];
                if (problem.values[id].active && color && costs_save(*color)) {
                    saves_held.insert(save_register_identity(*color).value);
                }
            }
            native::HomeRegisterPolicy homes;
            homes.is_phi = phi_instruction;
            homes.frame_cost = [&](std::uint32_t id) -> std::optional<std::uint64_t> {
                if (formed_values[id] || read_home[id] || capture[id] || problem.values[id].unspillable) {
                    return std::nullopt;
                }
                const bool floating = function.virtual_register_classes[id] ==
                    machine::VirtualRegisterClass::Floating;
                const bool wide = function.virtual_registers[id].bits > 32;
                const auto store = floating ? (wide ? Instruction::Sdc1 : Instruction::Swc1)
                                            : (wide ? Instruction::Sd : Instruction::Sw);
                const auto load = floating ? (wide ? Instruction::Ldc1 : Instruction::Lwc1)
                                           : (wide ? Instruction::Ld : Instruction::Lw);
                return reads[id] * std::max<std::uint64_t>(access_cycles, memory_issue_cycles(load)) +
                    writes[id] * memory_issue_cycles(store);
            };
            const bool exact_clobbers = private_clobbers(entity);
            const auto changed_anyway = exact_clobbers
                ? clobbered_registers(function, false, true, machine::return_paths(function)) : std::unordered_set<std::uint32_t>{};
            homes.register_cost = [&](std::uint32_t id, native::RegisterCandidate home,
                                      const native::RegisterTransfer& transfer)
                -> std::optional<std::uint64_t> {
                if (std::find(boundary[id].begin(), boundary[id].end(), home.first) !=
                        boundary[id].end() ||
                    (exact_clobbers && !preserved({home.first}) &&
                     !changed_anyway.contains(home.first))) {
                    return std::nullopt;
                }
                // A call that splits a register home adds a load before
                // the transfer to the reader's bank. Charge the load's
                // result latency on this chain, even when normal frame
                // reads can overlap other work.
                const bool fpr_home = home.first >= fpr_physical_base;
                const bool wide = function.virtual_registers[id].bits > 32;
                const auto [reloads, saves] = split_accesses(id, home);
                const auto load = fpr_home ? (wide ? Instruction::Ldc1 : Instruction::Lwc1)
                                           : (wide ? Instruction::Ld : Instruction::Lw);
                const auto reload_cycles = size ? 1U : subtarget_.latency(load) + memory_issue_cycles(load) - 1U;
                auto cost = reads[id] * transfer.reload_cycles + writes[id] * transfer.store_cycles +
                    reloads * reload_cycles +
                    saves * memory_issue_cycles(fpr_home ? (wide ? Instruction::Sdc1 : Instruction::Swc1)
                                                          : (wide ? Instruction::Sd : Instruction::Sw));
                const machine::PhysicalRegisterId physical{home.first};
                if (costs_save(physical) &&
                    !saves_held.contains(save_register_identity(physical).value)) {
                    cost += save_cycles * unit;
                }
                return cost;
            };
            homes.taken = [&](std::uint32_t, native::RegisterCandidate home) {
                const machine::PhysicalRegisterId physical{home.first};
                if (costs_save(physical)) saves_held.insert(save_register_identity(physical).value);
            };
            if (native::color_home_registers(function, file, problem, homes) != 0) changed = true;
        }
        policy.split_cost = {};
    }

    if (!parts.empty()) {
        function.blocks = std::move(separate);
        for (const auto [part, whole] : parts)
            function.virtual_register_assignments[part] = function.virtual_register_assignments[whole];
    }
    if (subtarget_.has_feature(Feature::Rsp) && !naked_) spread_unread_results(function, file, problem);

    // F0 is normally kept out of the palette because several complex
    // expansions use it as a fixed scratch. In a fully colored leaf that
    // contains only direct floating operations, no fallback can need that
    // scratch. Rename the return value's entire existing color class to
    // the ABI result endpoint. Values already sharing one color are
    // pairwise noninterfering, so this preserves PHI coalescing while
    // removing the final MOV.D/MOV.S.
    const auto uses_fixed_f0 = [](const machine::Instruction& value) {
        switch (decode_opcode(value.opcode)) {
        case Opcode::Fiszero:
        case Opcode::FcmpEq:
        case Opcode::FcmpNe:
        case Opcode::FcmpLt:
        case Opcode::FcmpLe:
        case Opcode::FcmpGt:
        case Opcode::FcmpGe:
        case Opcode::Select:
        case Opcode::Fselect:
            return true;
        case Opcode::Uitofp:
            // Only a u32 source takes the fix-up through F0.
            return value.uses.empty() || value.uses.front().mode.bits == 32;
        default:
            return false;
        }
    };
    bool can_rename_floating_result = std::none_of(
        function.blocks.begin(), function.blocks.end(),
        [&](const machine::Block& block) {
            return std::any_of(
                block.instructions.begin(), block.instructions.end(),
                [&](const machine::Instruction& instruction) {
                    return instruction.kind ==
                               machine::InstructionKind::Call ||
                           uses_fixed_f0(instruction);
                });
        });
    if (can_rename_floating_result) {
        for (std::uint32_t id = 0; id < count; ++id) {
            if (problem.values[id].active &&
                function.virtual_register_classes[id] ==
                    machine::VirtualRegisterClass::Floating &&
                !function.virtual_register_assignments[id]) {
                can_rename_floating_result = false;
                break;
            }
        }
    }
    if (can_rename_floating_result &&
        !register_reserved(subtarget_.target(), options_, *abi_model(function.abi), "f0")) {
        const machine::PhysicalRegisterId f0{fpr_physical_base};
        for (std::uint32_t id = 0; id < count; ++id) {
            const auto& preferences = problem.values[id].endpoints;
            const auto old = function.virtual_register_assignments[id];
            if (!old || *old == f0 ||
                std::find(preferences.begin(), preferences.end(), f0.value) ==
                    preferences.end()) {
                continue;
            }
            std::vector<std::uint32_t> color_class;
            for (std::uint32_t member = 0; member < count; ++member) {
                if (function.virtual_register_assignments[member] == *old) {
                    color_class.push_back(member);
                }
            }
            const bool legal = std::all_of(
                color_class.begin(), color_class.end(),
                [&](std::uint32_t member) {
                    const native::RegisterCandidate candidate{static_cast<std::uint16_t>(f0.value),
                        static_cast<std::uint16_t>(occupies_fpr_pair(subtarget_, function.virtual_registers[member].bits) ? 2 : 1)};
                    if (file.intersects(problem.values[member].forbidden, candidate)) {
                        return false;
                    }
                    return std::none_of(
                        problem.values[member].neighbors.begin(),
                        problem.values[member].neighbors.end(),
                        [&](std::uint32_t neighbor) {
                            return neighbor < count &&
                                function.virtual_register_assignments[
                                    neighbor] == f0;
                        });
                });
            if (!legal) continue;
            for (const auto member : color_class) {
                function.virtual_register_assignments[member] = f0;
            }
        }
    }
    // Preserve only volatile assignments that actually cross a specific
    // call. Stable colors need no traffic; volatile colors retain their
    // existing spill home for one store/reload pair around that call.
    const auto call_live_homes = native::mark_call_splits(function, problem);
    if (!separate_call_views && call_live_homes.count() > 1) {
        // Coalesced views hold the same bits, but a call that clobbers
        // their register gives each its own reload. Allocate again with
        // views that cross a common call kept apart.
        for (const auto& call : problem.calls) {
            std::vector<std::uint32_t> colors;
            for (const auto value : function.blocks[call.block].instructions[call.instruction].live_across_call) {
                if (const auto reg = machine::storage_register(function, value.id)) colors.push_back(reg->value);
            }
            std::ranges::sort(colors);
            if (std::ranges::adjacent_find(colors) != colors.end()) {
                function.virtual_register_assignments = initial_assignments;
                return allocate_registers(function, true);
            }
        }
    }
    // Each value's home slots.
    std::vector<std::vector<std::size_t>> homes(count);
    for (std::size_t slot = 0; slot < function.stack_slots.size(); ++slot) {
        const auto& owner = function.stack_slots[slot].spill_for;
        if (owner && owner->value < count) homes[owner->value].push_back(slot);
    }
    // Neither a recipe at each read nor one restoring a split
    // register after a call needs a frame home.
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            const auto id = instruction.defs.size() == 1
                ? virtual_id(instruction.defs.front()) : std::nullopt;
            if (!id || !formed_values[*id] ||
                (function.virtual_register_assignments[*id] && !call_live_homes.contains(*id))) continue;
            if (decode_opcode(instruction.opcode) == Opcode::Constant) {
                auto immediate = std::get<machine::ImmediateOperand>(instruction.operands.front());
                immediate.mode = instruction.defs.front().mode;
                function.rematerialized_immediates[*id] = immediate;
            } else {
                function.rematerialized_definitions.resize(count);
                function.rematerialized_definitions[*id] = true;
            }
            for (const auto slot : homes[*id]) {
                function.stack_slots[slot].elided = true;
                function.stack_slots[slot].frame_offset.reset();
            }
            changed = true;
        }
    }

    std::unordered_set<std::uint32_t> saved;
    const auto preserve_storage = [&](machine::PhysicalRegisterId physical) {
        // A naked function's contract is the programmer's: it saves
        // nothing.
        if (naked_) return;
        physical = save_register_identity(physical);
        const auto integer_name = gpr_name(physical);
        const auto floating_name = fpr_name(physical);
        // Any GPR the function's ABI preserves, including gp when a
        // callee's contract clobbers it.
        const bool preserved_integer = !integer_name.empty() && physical.value != 29 &&
            !function_clobbers(integer_name);
        const bool preserved_floating = !floating_name.empty() &&
            !function_clobbers(floating_name);
        if ((!preserved_integer && !preserved_floating) ||
            function.frame.elide_incoming_saves ||
            !saved.insert(physical.value).second) {
            return;
        }
        changed |= save_register(function, physical);
    };
    // An f64 whose words pass between its FPR pair and GPRs through
    // memory keeps its home as the transfer cell.
    std::unordered_set<std::uint32_t> word_homes;
    if (fpr_words_through_memory(subtarget_)) {
        const auto note = [&](const machine::Register& value,
                              const ArgumentAssignment& assignment) {
            const auto id = virtual_id(value);
            if (id && function.virtual_register_classes[*id] ==
                          machine::VirtualRegisterClass::Floating &&
                value.mode.bits == 64 &&
                (!whole_floating_pieces(assignment.pieces, 64) ||
                 !whole_floating_pieces(assignment.shadows, 64))) {
                word_homes.insert(*id);
            }
        };
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                if (instruction.opcode == Opcode::Freinterpret &&
                    (instruction.input_projection || instruction.uses.size() == 2)) {
                    const auto keep = [&](machine::Register value) {
                        const auto id = virtual_id(value);
                        if (id && value.mode.bits == 64 &&
                            function.virtual_register_classes[*id] ==
                                machine::VirtualRegisterClass::Floating)
                            word_homes.insert(*id);
                    };
                    for (const auto value : instruction.uses) keep(value);
                    for (const auto value : instruction.defs) keep(value);
                }
                if ((instruction.opcode == Opcode::Parameter ||
                     instruction.opcode == Opcode::Fparameter) &&
                    function_layout && !instruction.defs.empty() &&
                    !instruction.operands.empty()) {
                    const auto index = std::get<machine::ImmediateOperand>(
                        instruction.operands.front()).value;
                    if (index < function_layout->call.arguments.size()) {
                        note(instruction.defs.front(),
                             function_layout->call.arguments[index]);
                    }
                } else if (instruction.kind ==
                               machine::InstructionKind::Return &&
                           instruction.result_composition ==
                               machine::ResultComposition::None &&
                           function_layout &&
                           function_layout->results.size() == 1 &&
                           !instruction.uses.empty()) {
                    ArgumentAssignment result;
                    result.pieces = function_layout->results.front().pieces;
                    note(instruction.uses.front(), result);
                } else if (instruction.kind ==
                           machine::InstructionKind::Call) {
                    const auto site = classify_call_site(
                        hir_, subtarget_, options_, instruction);
                    if (!site) continue;
                    const auto& arguments = site->second.call.arguments;
                    for (std::size_t index = 0;
                         index < arguments.size() &&
                         index < instruction.call_argument_types.size();
                         ++index) {
                        const auto operands =
                            machine::call_argument_operands(instruction,
                                                            index);
                        if (const auto* operand =
                                operands.count == 1
                                    ? std::get_if<machine::RegisterOperand>(
                                          &instruction.operands[
                                              operands.first])
                                    : nullptr) {
                            note(operand->value, arguments[index]);
                        }
                    }
                    if (instruction.defs.size() == 1 &&
                        site->second.results.size() == 1) {
                        ArgumentAssignment result;
                        result.pieces = site->second.results.front().pieces;
                        note(instruction.defs.front(), result);
                    }
                }
            }
        }
    }
    const auto written = machine::virtual_writes(function, save_paths);
    for (std::size_t id = 0; id < count; ++id) {
        const auto assignment =
            function.virtual_register_assignments[id];
        // A home register replaces the frame home, which stays only as
        // the cell that calls splitting the value store it in.
        if (const auto home = machine::home_register(function, static_cast<std::uint32_t>(id))) {
            if (!homes[id].empty() &&
                !call_live_homes.contains(static_cast<std::uint32_t>(id))) {
                auto& slot = function.stack_slots[homes[id].front()];
                slot.elided = true;
                slot.frame_offset.reset();
            }
            if (written[id]) preserve_storage(*home);
            continue;
        }
        if (!assignment) continue;
        if (!homes[id].empty() &&
            !call_live_homes.contains(static_cast<std::uint32_t>(id)) &&
            !word_homes.contains(static_cast<std::uint32_t>(id))) {
            auto& slot = function.stack_slots[homes[id].front()];
            slot.elided = true;
            slot.frame_offset.reset();
        }
        if (!written[id]) continue;
        preserve_storage(*assignment);
        // MIPS I saves FPRs by words, so a double's odd register needs
        // its own save.
        if (assignment->value >= fpr_physical_base &&
            occupies_fpr_pair(subtarget_,
                              function.virtual_registers[id].bits) &&
            !subtarget_.has_feature(Feature::Mips2)) {
            preserve_storage({assignment->value + 1U});
        }
    }
    // A registered entry may call a private dynamic interface that uses
    // registers its own ABI promises to preserve as argument or scratch
    // storage. Those bridge clobbers need homes even when none of the
    // caller's virtual values happens to allocate to the register.
    for (const auto& block : function.blocks) {
        if (!save_paths.contains(block.id)) continue;
        for (const auto& instruction : block.instructions) {
            for (const auto& clobber : instruction.clobbers) {
                if (clobber.kind == machine::RegisterKind::Physical) {
                    const auto units = register_units(subtarget_, function, clobber);
                        for (unsigned unit = 0; unit < units.size(); ++unit)
                            if (units.test(unit)) preserve_storage({unit});
                }
            }
        }
    }
    if (writes_release6_condition(subtarget_, function)) {
        preserve_storage(release6_condition_register(subtarget_));
    }
    if (!naked_ && options_.optimize_for == OptimizationGoal::Speed &&
        std::ranges::any_of(problem.values, [](const auto& v) { return !v.backedges.empty(); })) {
        policy.lending_phi = Opcode::Phi;
        policy.split_reload_regions = true;
        policy.loop_constants = options_.move_loop_invariants;
        policy.is_rematerializable = [](const machine::Instruction& i) {
            return i.opcode == Opcode::Constant || i.opcode == Opcode::GlobalHigh;
        };
        policy.recipe_instructions = [this](const machine::Instruction& i) {
            const auto* value = std::get_if<machine::ImmediateOperand>(&i.operands.front());
            return value ? subtarget_.integer_constant_materialization_cost(
                {i.defs.front().mode.bits, value->value, value->high, value->is_signed}) : 1U;
        };
        const auto slots = function.stack_slots.size();
        const auto values = function.virtual_registers.size();
        // Include both issue and the wait for a dependent read.
        const unsigned load = memory_issue_cycles(Instruction::Lw) +
            std::max(1U, subtarget_.latency(Instruction::Lw)) - 1U;
        // defer_split_restores already removes redundant stores and
        // follows unread restores across blocks on every path.
        native::lend_home_registers(function, file, preservation(), policy, problem,
            {load, load, memory_issue_cycles(Instruction::Sw), options_.machine_dce});
        for (auto i = slots; i < function.stack_slots.size(); ++i) {
            auto& home = function.stack_slots[i];
            if (home.size < 4) home.size = home.alignment = 4;
        }
        changed |= function.virtual_registers.size() != values;
    }
    if (!naked_) changed |= store_split_definitions(function);
    return changed;
}

} // namespace detail

} // namespace cross::mips
