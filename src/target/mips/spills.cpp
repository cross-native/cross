// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/register_allocation.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/dynamic_abi_plan.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/operands.hpp"
#include "target/mips/registers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

machine::Instruction MachineLowerer::spill_access(machine::StackSlotId home, machine::Register reg,
                                   bool floating, bool load, const machine::Instruction& near,
                                   machine::VirtualRegisterId owner) const {
    const auto mode = reg.mode.bits > 32 ? machine::i64 : machine::i32;
    const auto opcode = load ? (floating ? Opcode::Fload : Opcode::LoadSigned)
                             : (floating ? Opcode::Fstore : Opcode::Store);
    auto value = target_instruction(opcode, near.location);
    value.inline_site = near.inline_site;
    // A reload can be scheduled before an earlier source assignment.
    // Keep the state belonging to its own source position.
    value.take_debug_place(near);
    value.spill_value = owner;
    value.operands = {stack_operand(home, mode)};
    if (load) {
        value.defs = {reg};
        value.may_load = true;
    } else {
        value.operands.push_back(register_operand(reg));
        value.uses = {reg};
        value.may_store = value.has_side_effects = true;
    }
    return value;
}

void MachineLowerer::rename_split_ranges(machine::Function& function, const native::MachineLiveness& live,
                         const SplitNames& versions,
                         std::vector<std::optional<machine::StackSlotId>>& homes,
                         const auto& split_name,
                         std::span<const std::optional<machine::StackSlotId>> eviction_slots) const {
    if (versions.empty()) return;
    using Reg = machine::Register;
    using Name = std::optional<Reg>;
    struct Site {
        std::size_t instruction;
        Name definition;
    };
    struct BlockSites {
        std::size_t block;
        bool live_in = false;
        Name last;
        std::vector<Site> instructions;
    };
    struct Range {
        std::uint32_t owner;
        std::vector<BlockSites> blocks;
    };
    std::vector<Range> ranges;
    ranges.reserve(versions.size());
    std::vector<Range*> by_name(function.virtual_registers.size());
    for (const auto& [owner, reloads] : versions) {
        auto& range = ranges.emplace_back(Range{owner, {}});
        by_name[owner] = &range;
        for (auto reload : reloads) by_name[reload] = &range;
    }
    std::vector<machine::Instruction*> phis;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        auto& block = function.blocks[b];
        const auto block_sites = [&](Range& range) -> BlockSites& {
            if (range.blocks.empty() || range.blocks.back().block != b)
                range.blocks.push_back({b, false, {}, {}});
            return range.blocks.back();
        };
        live.blocks[block.id.value].in.each([&](std::size_t id) {
            if (auto* range = by_name[id]; range && range->owner == id)
                block_sites(*range).live_in = true;
        });
        for (std::size_t i = 0; i < block.instructions.size(); ++i) {
            auto& insn = block.instructions[i];
            const auto site = [&](BlockSites& sites) -> Site& {
                if (sites.instructions.empty() || sites.instructions.back().instruction != i)
                    sites.instructions.push_back({i, {}});
                return sites.instructions.back();
            };
            const auto use = [&](Reg reg) {
                if (reg.kind != machine::RegisterKind::Virtual) return;
                if (auto* range = by_name[reg.id]; range && range->owner == reg.id)
                    site(block_sites(*range));
            };
            if (phi_instruction(insn)) {
                phis.push_back(&insn);
            } else {
                for (auto reg : insn.uses) use(reg);
                if (!eviction_slots.empty())
                    for (auto reg : insn.live_across_call) use(reg);
            }
            for (const auto& operand : insn.operands)
                if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand))
                    use(reg->value);
            for (auto reg : insn.defs) {
                if (reg.kind != machine::RegisterKind::Virtual) continue;
                if (auto* range = by_name[reg.id]) {
                    auto& sites = block_sites(*range);
                    site(sites).definition = sites.last = reg;
                }
            }
        }
    }

    // Each reload starts a new SSA range in the victim's original
    // register. At a join, merge only distinct reaching names. All
    // these names have the same location, so the PHI needs no move.
    struct ReachingNames {
        Name entry, out, merge;
    };
    std::vector<ReachingNames> reaching(function.blocks.size());
    std::vector<std::vector<machine::Instruction>> joins(function.blocks.size());
    for (const auto& [owner, blocks] : ranges) {
        const auto original_reg = Reg::virtual_register({owner}, function.virtual_registers[owner]);
        // Keep block order within each sweep. Blocks with neither a
        // definition nor a live-in name always have empty output.
        bool progress;
        do {
            progress = false;
            for (const auto& sites : blocks) {
                const auto& block = function.blocks[sites.block];
                auto& [entry, out, merge] = reaching[block.id.value];
                Name in = merge;
                if (!in && sites.live_in) {
                    for (const auto pred : block.predecessors) {
                        const auto edge = reaching[pred.value].out;
                        if (!edge) continue;
                        if (!in) in = edge;
                        else if (edge != in) { in = merge = split_name(original_reg); break; }
                    }
                }
                entry = in;
                const auto next = sites.last ? sites.last : in;
                if (out != next) { out = next; progress = true; }
            }
        } while (progress);
        for (const auto& sites : blocks) {
            auto& block = function.blocks[sites.block];
            const auto& names = reaching[block.id.value];
            auto current = names.entry;
            for (const auto& site : sites.instructions) {
                auto& insn = block.instructions[site.instruction];
                if (phi_instruction(insn)) {
                    for (std::size_t j = 0; j + 1 < insn.operands.size(); j += 2) {
                        const auto from = std::get<machine::BlockOperand>(insn.operands[j]).target;
                        auto& value = std::get<machine::RegisterOperand>(insn.operands[j+1]).value;
                        if (value == original_reg && reaching[from.value].out)
                            value = *reaching[from.value].out;
                    }
                } else if (current && current != original_reg) {
                    std::ranges::replace(insn.uses, original_reg, *current);
                    for (auto& operand : insn.operands)
                        if (auto* item = std::get_if<machine::RegisterOperand>(&operand);
                            item && item->value == original_reg) item->value = *current;
                    for (auto& across : insn.live_across_call) {
                        if (eviction_slots.empty() || across != original_reg || across == current) continue;
                        across = *current;
                        // A rematerialized input may only have its full-width
                        // eviction cell. Give the renamed split its own home.
                        const auto cell = homes[owner] ? homes[owner] : eviction_slots[owner];
                        if (!cell) continue;
                        homes.resize(function.virtual_registers.size());
                        if (homes[across.id]) continue;
                        auto slot = function.stack_slots[cell->value];
                        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
                        slot.spill_for = machine::VirtualRegisterId{across.id};
                        slot.frame_color.reset();
                        slot.name = "$v" + std::to_string(across.id);
                        homes[across.id] = slot.id;
                        function.stack_slots.push_back(std::move(slot));
                    }
                }
                if (site.definition) current = site.definition;
            }
            if (!names.merge) continue;
            auto phi = target_instruction(Opcode::Phi, block.location);
            phi.defs = {*names.merge};
            for (const auto pred : block.predecessors) {
                const auto value = reaching[pred.value].out.value_or(original_reg);
                phi.operands.emplace_back(machine::BlockOperand{pred});
                phi.operands.emplace_back(machine::RegisterOperand{value});
                if (std::ranges::find(phi.uses, value) == phi.uses.end()) phi.uses.push_back(value);
            }
            joins[sites.block].push_back(std::move(phi));
        }
        for (const auto& sites : blocks)
            reaching[function.blocks[sites.block].id.value] = {};
    }
    for (auto* phi : phis) {
        phi->uses.clear();
        for (std::size_t j = 1; j < phi->operands.size(); j += 2) {
            const auto value = std::get<machine::RegisterOperand>(phi->operands[j]).value;
            if (std::ranges::find(phi->uses, value) == phi->uses.end()) phi->uses.push_back(value);
        }
    }
    // Each join mentions only its own range. Insert them together in
    // reverse creation order, as with repeated insertion at the front.
    for (std::size_t b = 0; b < joins.size(); ++b) {
        auto& prefix = joins[b];
        if (prefix.empty()) continue;
        auto& code = function.blocks[b].instructions;
        code.insert(code.begin(), std::make_move_iterator(prefix.rbegin()),
                    std::make_move_iterator(prefix.rend()));
    }
}

// Stores each value without a color after its definitions and reloads
// it before its uses through short ranges in registers free both
// before and after the instruction, so later passes see the accesses.
// The first pass uses free scalar colors. Once forwarding and bank
// selection are settled, a local split can borrow a live-through
// register, including a paired FPR, for the duration of an operation.
bool MachineLowerer::materialize_scalar_spills(machine::Function& function,
                               bool scratch_temporaries,
                               bool register_homes,
                               bool local_splits) const {
    const bool frame_values = !options_.register_allocation;
    if (naked_ || ((frame_values || has_hazard_forms(function)) && !local_splits)) {
        return false;
    }
    const auto count = function.virtual_registers.size();
    std::vector<std::optional<machine::StackSlotId>> homes(count);
    for (const auto& slot : function.stack_slots) {
        if (!slot.elided && slot.spill_for) {
            homes[slot.spill_for->value] = slot.id;
        }
    }
    std::unordered_map<std::uint32_t, machine::Instruction> recipes;
    if (local_splits) {
        for (const auto& block : function.blocks)
            for (const auto& insn : block.instructions)
                if (insn.defs.size() == 1 && formed_value(function, insn.defs.front()))
                    recipes.emplace(insn.defs.front().id, insn);
    }
    const auto spilled = [&](machine::Register reg) {
        return reg.kind == machine::RegisterKind::Virtual &&
            reg.id < count &&
            function.virtual_register_classes[reg.id] != machine::VirtualRegisterClass::Memory &&
            !function.virtual_register_assignments[reg.id] &&
            (machine::home_register(function, reg.id) ? register_homes :
             formed_value(function, reg) ? recipes.contains(reg.id) : homes[reg.id].has_value());
    };
    bool needed = false;
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto* list : {&instruction.uses, &instruction.defs}) {
                for (auto reg : *list) needed |= spilled(reg);
            }
        }
    }
    if (!needed) return false;
    if (scratch_temporaries && scratch_channels_ != 0) {
        select_scratch_clobbers(function, true);
        select_scratch_clobbers(function, false);
    }
    auto returning = spill_register_file(function, scratch_temporaries, local_splits, true);
    std::optional<native::CallPreservation> preservation;
    if (frame_values) {
        // For frame values the scratch registers alone may not suffice.
        // Try the remaining legal colors last. New volatile writes enter
        // the private clobber summary later, and preserved ones are saved
        // below.
        const auto full = register_file(function);
        preservation = native::call_preservation(full, subtarget_.target(), *abi_model(function.abi),
                                                  pic_ != PicModel::None, physical_register_id);
        unpreserve_planned(hir_.function(function.source), full, function, *preservation,
                           hir_.address_bits == 32);
        for (std::size_t cls = 0; cls < returning.classes.size(); ++cls) {
            auto& colors = returning.classes[cls].order;
            for (auto candidate : full.classes[cls].order) {
                if (!full.available(candidate) || std::ranges::find(colors, candidate) != colors.end()) continue;
                colors.push_back(candidate);
            }
        }
    }
    const auto paths = machine::return_paths(function);
    const auto diverging = frame_values || paths.all()
        ? returning : spill_register_file(function, scratch_temporaries, local_splits, false);
    // Only values backed by registers can occupy a scratch unit or
    // require a split. Filter once at the operands instead of looking
    // up every live stack home at every instruction it spans.
    const auto virtual_id =
        [&](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind == machine::RegisterKind::Virtual &&
            machine::storage_register(function, reg.id)) return reg.id;
        return std::nullopt;
    };
    const auto live = native::compute_liveness(function, count, virtual_id, phi_instruction);
    const auto physical = native::unit_liveness(
        function, returning.units.size(), phi_instruction);
    const auto occupy = [&](native::DenseSet& set, machine::Register reg) {
        std::optional<machine::PhysicalRegisterId> unit;
        if (reg.kind == machine::RegisterKind::Physical) {
            unit = machine::PhysicalRegisterId{reg.id};
        } else {
            unit = machine::storage_register(function, reg.id);
        }
        if (!unit) return;
        set.insert(unit->value);
        if (unit->value >= fpr_physical_base && paired_fprs(subtarget_)) {
            set.insert(unit->value | 1U);
        }
    };
    const auto fresh = [&](machine::Register old, std::uint16_t color) {
        const auto id =
            static_cast<std::uint32_t>(function.virtual_registers.size());
        function.virtual_registers.push_back(old.mode);
        function.virtual_register_classes.push_back(
            function.virtual_register_classes[old.id]);
        function.virtual_register_assignments.push_back(
            machine::PhysicalRegisterId{color});
        function.rematerialized_immediates.push_back(std::nullopt);
        return machine::Register::virtual_register({id}, old.mode);
    };
    const auto replace = [](machine::Instruction& instruction,
                            machine::Register old, machine::Register reg,
                            bool definition) {
        auto& list = definition ? instruction.defs : instruction.uses;
        std::replace(list.begin(), list.end(), old, reg);
        for (auto& operand : instruction.operands) {
            auto* value = std::get_if<machine::RegisterOperand>(&operand);
            if (value && value->value == old) value->value = reg;
        }
    };
    const auto describe_capture = [&](machine::Instruction& store, const machine::Instruction& source) {
        if (!frame_values) return;
        auto parameter = source.source_parameter;
        if (!parameter && (source.opcode == Opcode::Parameter || source.opcode == Opcode::Fparameter))
            parameter = std::get<machine::ImmediateOperand>(source.operands.front()).value;
        if (!parameter) return;
        store.source_parameter = parameter;
        store.parameter_byte_offset = source.parameter_byte_offset;
        store.parameter_address = source.parameter_address;
    };
    // Integer homes are whole words or doublewords, whatever the
    // value's width.
    const auto access = [&](machine::Register old, machine::Register reg,
                            bool load, const machine::Instruction& near) {
        if (const auto found = recipes.find(old.id); found != recipes.end()) {
            auto recipe = found->second;
            recipe.defs = {reg};
            // Constants formed directly in the destination need no
            // scratch. A literal-pool load may form its address in t0.
            if (recipe.opcode == Opcode::Constant) {
                const auto& immediate =
                    std::get<machine::ImmediateOperand>(recipe.operands.front());
                if (!prefer_integer_literal(options_, hir_.address_bits, immediate))
                    recipe.clobbers.clear();
            }
            recipe.location = near.location;
            recipe.inline_site = near.inline_site;
            recipe.take_debug_place(near);
            return recipe;
        }
        if (machine::home_register(function, old.id)) {
            const auto dest = load ? reg : old;
            const auto src = load ? old : reg;
            const auto unit = dest.kind == machine::RegisterKind::Physical ? dest.id :
                machine::storage_register(function, dest.id)->value;
            const auto fpr = unit >= fpr_physical_base;
            const auto opcode = fpr ? (old.mode.bits > 32 ? Opcode::Dmtc1 : Opcode::Mtc1)
                                    : (old.mode.bits > 32 ? Opcode::Dmfc1 : Opcode::Mfc1);
            auto move = target_instruction(opcode, near.location);
            move.inline_site = near.inline_site;
            move.take_debug_place(near);
            move.defs = {dest};
            move.uses = {src};
            return move;
        }
        const bool floating = function.virtual_register_classes[old.id] ==
            machine::VirtualRegisterClass::Floating;
        return spill_access(*homes[old.id], reg, floating, load, near, {old.id});
    };
    const auto physical_id =
        [](machine::Register reg) -> std::optional<std::size_t> {
        if (reg.kind == machine::RegisterKind::Physical) return reg.id;
        return std::nullopt;
    };
    using Reg = machine::Register;
    std::map<std::uint32_t, std::unordered_set<std::uint32_t>> versions;
    const auto split_name = [&](Reg source) {
        const auto unit = machine::storage_register(function, source.id)->value;
        const auto name = fresh(source, static_cast<std::uint16_t>(unit));
        if (const auto home = machine::home_register(function, source.id)) {
            function.virtual_register_assignments[name.id].reset();
            function.virtual_register_homes.resize(name.id + 1);
            function.virtual_register_homes[name.id] = home;
        }
        return name;
    };
    std::vector<std::optional<machine::StackSlotId>> eviction_slots(count);
    const bool distant = local_splits && distant_slots(function);
    struct EdgeReloads {
        machine::BlockId from;
        std::vector<machine::Instruction> code;
        std::vector<Reg> owners;
    };
    std::vector<EdgeReloads> pending;

    bool changed = false;
    for (std::size_t b = 0; b < function.blocks.size(); ++b) {
        auto& block = function.blocks[b];
        const auto& file = paths.contains(block.id) ? returning : diverging;
        // The registers live before or after each instruction.
        std::vector<native::DenseSet> occupied(
            block.instructions.size(), native::DenseSet(file.units.size()));
        std::vector<std::vector<machine::Register>> live_values(block.instructions.size());
        std::vector<native::DenseSet> fixed(block.instructions.size(), native::DenseSet(file.units.size()));
        native::walk_liveness(
            block, live.blocks[b], virtual_id, phi_instruction,
            [&](std::size_t i, const auto& before, const auto& after) {
                for (const auto* set : {&before, &after}) {
                    set->each([&](std::size_t id) {
                        if (local_splits && set == &before && after.contains(id)) {
                            live_values[i].push_back(machine::Register::virtual_register(
                                {static_cast<std::uint32_t>(id)}, function.virtual_registers[id]));
                        }
                        occupy(occupied[i],
                               machine::Register::virtual_register(
                                   {static_cast<std::uint32_t>(id)},
                                   function.virtual_registers[id]));
                    });
                }
            });
        // Coalesced views may be simultaneously live in the same
        // register. An independent reload for each would destroy the
        // equivalence that permits the overlapping live ranges. Views
        // of an integer return together.
        for (std::size_t i = 0; i < live_values.size(); ++i) {
            PhysicalSet seen;
            for (const auto reg : live_values[i]) {
                const auto units = register_units(subtarget_, function, reg);
                // FPXX word projections and boundary pieces address the
                // backing slot of their original double by its SSA name.
                if (fpr_words_through_memory(subtarget_) && reg.mode.bits == 64 &&
                    function.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Floating &&
                    homes[reg.id]) {
                    occupy(fixed[i], reg);
                }
                const auto aliases = units & seen;
                for (unsigned unit = fpr_physical_base; aliases.any() && unit < aliases.size(); ++unit)
                    if (aliases.test(unit)) fixed[i].insert(unit);
                seen |= units;
            }
        }
        native::walk_liveness(
            block, physical.blocks[b], physical_id, phi_instruction,
            [&](std::size_t i, const auto& before, const auto& after) {
                for (const auto* set : {&before, &after}) {
                    set->each([&](std::size_t id) {
                        occupied[i].insert(id);
                        if (local_splits) fixed[i].insert(id);
                    });
                }
            });
        std::vector<machine::Instruction> code;
        for (std::size_t i = 0; i < block.instructions.size(); ++i) {
            auto instruction = block.instructions[i];
            if (instruction.kind == machine::InstructionKind::Copy && !instruction.patch &&
                instruction.operands.empty() && instruction.defs.size() == 1 && instruction.uses.size() == 1 &&
                instruction.uses.front().kind == machine::RegisterKind::Virtual &&
                assigned_gpr(function, instruction.defs.front())) {
                const auto recipe = recipes.find(instruction.uses.front().id);
                if (recipe != recipes.end()) {
                    auto formed = recipe->second;
                    formed.defs = instruction.defs;
                    formed.inline_site = instruction.inline_site;
                    formed.location = instruction.location;
                    formed.take_debug_place(instruction);
                    code.push_back(std::move(formed));
                    changed = true;
                    continue;
                }
            }
            if (instruction.defs.size() == 1 && recipes.contains(instruction.defs.front().id) &&
                instruction.defs.front().kind == machine::RegisterKind::Virtual) {
                // PHI edges can still reference this recipe until edge selection.
                code.push_back(std::move(instruction));
                continue;
            }
            // A colored endpoint can access the frame cell directly.
            // In particular, do not stage a loop entry or exit copy
            // through another register and then move it to its color.
            if (instruction.kind == machine::InstructionKind::Copy &&
                instruction.defs.size() == 1 && instruction.uses.size() == 1 &&
                instruction.operands.empty() && !instruction.patch) {
                const auto to = instruction.defs.front();
                const auto from = instruction.uses.front();
                const bool colored = options_.optimize_for == OptimizationGoal::Speed &&
                    to.kind == machine::RegisterKind::Virtual && from.kind == machine::RegisterKind::Virtual;
                const bool load = to.kind == machine::RegisterKind::Physical || (colored && spilled(from));
                const auto reg = load ? to : from;
                const auto memory = load ? from : to;
                const bool fp = !colored && reg.id >= fpr_physical_base;
                if ((reg.kind == machine::RegisterKind::Physical || (colored && assigned_gpr(function, reg))) &&
                    spilled(memory) &&
                    homes[memory.id] && !machine::home_register(function, memory.id) &&
                    !formed_value(function, memory) && to.mode == from.mode &&
                    function.stack_slots[homes[memory.id]->value].size * 8U >= reg.mode.bits &&
                    fp == (function.virtual_register_classes[memory.id] == machine::VirtualRegisterClass::Floating) &&
                    (fp || reg.mode.bits <= subtarget_.selected_integer_bits())) {
                    auto transfer = spill_access(*homes[memory.id], reg, fp, load, instruction, {memory.id});
                    transfer.take_debug_place(instruction);
                    if (!load) describe_capture(transfer, instruction);
                    code.push_back(std::move(transfer));
                    changed = true;
                    continue;
                }
            }
            // These instructions already name their storage bank. Inserting
            // another transfer for an operand in the other bank would
            // reinterpret the very register that this word refers to.
            if (instruction.opcode == Opcode::Fconstant && instruction.defs.size() == 1 &&
                instruction.defs.front().kind == machine::RegisterKind::Virtual) {
                const auto def = instruction.defs.front();
                const auto home = machine::home_register(function, def.id);
                const auto& bits = std::get<machine::ImmediateOperand>(instruction.operands.front());
                if (home && home->value < fpr_physical_base && bits.value &&
                    def.mode.bits <= subtarget_.selected_integer_bits()) {
                    // The bits are already an integer constant in this bank.
                    // Let word selection construct them in their final home.
                    code.push_back(std::move(instruction));
                    continue;
                }
            }
            const auto selected_opcode = decode_opcode(instruction.opcode);
            if (bank_transfer(selected_opcode) || selected_opcode == Opcode::MoveGpr ||
                selected_opcode == Opcode::MovS || selected_opcode == Opcode::MovD) {
                code.push_back(std::move(instruction));
                continue;
            }
            const auto homed = [&](machine::Register reg) {
                return reg.kind == machine::RegisterKind::Virtual &&
                    machine::home_register(function, reg.id).has_value();
            };
            if (!local_splits && register_homes && !std::ranges::any_of(instruction.uses, homed) &&
                !std::ranges::any_of(instruction.defs, homed)) {
                code.push_back(std::move(instruction));
                continue;
            }
            // The memory opcode already consumes this operand in its home.
            const auto direct = register_homes
                ? register_home_access(function, instruction) : std::nullopt;
            const bool separate_address = direct && stored_value(instruction) == 1U &&
                instruction.uses.front() == *direct;
            native::DenseSet operands(file.units.size());
            const bool branch = instruction.kind == machine::InstructionKind::ConditionalBranch;
            const auto live_units = occupied[i];
            // The save of an evicted register and the restore of a floating
            // one form the address of a distant slot in $at.
            const auto names_at = [](const auto& registers) {
                return std::ranges::any_of(registers, [](machine::Register reg) {
                    return reg.kind == machine::RegisterKind::Physical && reg.id == 1;
                });
            };
            const bool reads_at = distant && names_at(instruction.uses);
            const bool writes_at = distant && names_at(instruction.defs);
            std::unordered_set<std::uint32_t> branch_sources;
            const bool simple = keeps_low_scratches(function, instruction);
            const auto word = decode_opcode(instruction.opcode);
            const auto condition = decode_opcode(instruction.condition_predicate);
            const bool explicit_fp = (word >= Opcode::Fadd && word <= Opcode::FcmpGe) ||
                word == Opcode::Fload || word == Opcode::Fstore || word == Opcode::FpointerLoad ||
                word == Opcode::FpointerStore || word == Opcode::Fconstant ||
                word == Opcode::Sitofp || word == Opcode::Uitofp ||
                word == Opcode::Fextend || word == Opcode::Ftruncate ||
                word == Opcode::Freinterpret || word == Opcode::FnegSign ||
                word == Opcode::Fptosi || word == Opcode::Fptoui ||
                instruction.kind == machine::InstructionKind::Copy ||
                (branch && condition >= Opcode::FcmpEq && condition <= Opcode::FcmpGe);
            bool ordinary = (simple || local_splits) && !phi_instruction(instruction) && (frame_values || !instruction.patch);
            // An indirect jump reads its target before the callee
            // clobbers registers. With fixed arguments already placed,
            // it reads only its assigned target register.
            const bool indirect_call = instruction.kind == machine::InstructionKind::Call &&
                instruction.fixed_arguments && !instruction.operands.empty() &&
                std::holds_alternative<machine::RegisterOperand>(instruction.operands.front());
            if (local_splits && !simple && !indirect_call) {
                // Until the multiword operation is split, keep short
                // ranges outside its fixed scratch registers.
                occupied[i].insert(1);
                fixed[i].insert(1);
                for (unsigned slot = 0; slot < 4; ++slot) {
                    const auto unit = staging_gpr(function, slot).value;
                    occupied[i].insert(unit);
                    fixed[i].insert(unit);
                }
                if (!explicit_fp) for (auto unit = fpr_physical_base; unit < fpr_physical_base + 6; ++unit) {
                    occupied[i].insert(unit);
                    fixed[i].insert(unit);
                }
            }
            // An FPXX word projection or assembly uses the original
            // double's frame slot as its architectural transfer cell.
            if (fpr_words_through_memory(subtarget_) &&
                instruction.opcode == Opcode::Freinterpret &&
                (instruction.input_projection || instruction.uses.size() == 2))
                ordinary = false;
            for (const auto* list : {&instruction.uses, &instruction.defs,
                                     &instruction.clobbers}) {
                for (auto reg : *list) {
                    if (list == &instruction.clobbers && instruction.kind == machine::InstructionKind::Call)
                        continue; // The call consumes its target before changing volatile registers.
                    occupy(occupied[i], reg);
                    if (local_splits) occupy(operands, reg);
                    if (list == &instruction.clobbers) continue;
                    if (reg.kind != machine::RegisterKind::Virtual) {
                        if (!local_splits) ordinary = false;
                        continue;
                    }
                    const auto kind =
                        function.virtual_register_classes[reg.id];
                    if ((!local_splits && kind == machine::VirtualRegisterClass::Floating &&
                         occupies_fpr_pair(subtarget_, reg.mode.bits)) ||
                        (!register_homes && machine::home_register(function, reg.id)) ||
                        (formed_value(function, reg) && !local_splits)) {
                        ordinary = false;
                    }
                }
            }
            // A distinct free register for each spilled operand.
            std::vector<std::pair<machine::Register, std::uint16_t>> reads;
            std::vector<std::pair<machine::Register, std::uint16_t>> writes;
            native::DenseSet borrowed(file.units.size());
            const auto constraints = allocation_constraints(function, instruction);
            const auto choose = [&](const auto& list, auto& selected) {
                for (auto old : list) {
                    if ((old == direct && !separate_address) || !spilled(old) ||
                        std::any_of(selected.begin(), selected.end(),
                                    [&](auto entry) {
                                        return entry.first == old;
                                    })) {
                        continue;
                    }
                    const auto cls = file.class_for(
                        function.virtual_register_classes[old.id],
                        old.mode.bits);
                    if (!cls) return false;
                    const auto& colors = file.classes[*cls].order;
                    const auto permitted = [&](native::RegisterCandidate candidate) {
                        if (candidate.first >= fpr_physical_base &&
                            candidate.first < fpr_physical_base + 6) {
                            if (!explicit_fp && !branch) return false;
                            // The unsigned conversion forms its bias in f4 and
                            // its adjusted input in f2. Keep the source in f0.
                            if ((word == Opcode::Fptoui || word == Opcode::Fptosi) &&
                                candidate.first != fpr_physical_base) return false;
                        }
                        const auto next = machine::Register::physical_register({candidate.first}, old.mode);
                        const auto units = register_units(subtarget_, function, next);
                        const auto overlaps = [&](machine::Register other, unsigned unit) {
                            const auto held = machine::Register::physical_register({unit}, other.mode);
                            return (register_units(subtarget_, function, held) & units).any();
                        };
                        for (const auto& [other, unit] : selected) {
                            if (overlaps(other, unit)) return false;
                        }
                        if (word == Opcode::Machine) {
                            for (const auto& [left, right] : constraints.distinct) {
                                if (left != old && right != old) continue;
                                const auto other = left == old ? right : left;
                                if (other.kind == machine::RegisterKind::Physical) {
                                    if (overlaps(other, other.id)) return false;
                                } else if (const auto color = machine::storage_register(function, other.id)) {
                                    if (overlaps(other, color->value)) return false;
                                }
                                for (const auto& [reg, unit] : reads) {
                                    if (reg == other && overlaps(reg, unit)) return false;
                                }
                                for (const auto& [reg, unit] : writes) {
                                    if (reg == other && overlaps(reg, unit)) return false;
                                }
                            }
                        }
                        if (&selected == &writes) {
                            if (local_splits && !simple && std::ranges::any_of(reads, [&](auto input) {
                                return overlaps(input.first, input.second);
                            })) return false;
                            for (const auto& [def, use] : constraints.distinct) {
                                if (def != old) continue;
                                for (const auto& [input, first] : reads) {
                                    if (input == use && overlaps(input, first)) return false;
                                }
                            }
                        }
                        return true;
                    };
                    auto color = std::ranges::find_if(colors, [&](auto c) {
                        return permitted(c) && !file.intersects(occupied[i], c);
                    });
                    // Split a live-through location around one instruction.
                    // Its old bits return before any later use. A branch
                    // has no local point at which to restore them.
                    if (color == colors.end() && local_splits && !frame_values && !reads_at &&
                        !(writes_at && function.virtual_register_classes[old.id] ==
                            machine::VirtualRegisterClass::Floating) &&
                        (instruction.kind == machine::InstructionKind::Target ||
                         instruction.kind == machine::InstructionKind::Copy || branch ||
                         (indirect_call && !instruction.must_tail && &selected == &reads))) {
                        color = std::ranges::find_if(colors, [&](auto c) {
                            return permitted(c) && !file.intersects(operands, c) && !file.intersects(fixed[i], c);
                        });
                        if (color != colors.end()) file.insert_units(borrowed, *color);
                    }
                    // A computed jump can also reload into a declared
                    // scratch. Its unknown destinations preclude the
                    // live-through borrowing used for direct branches.
                    if (color == colors.end() && local_splits && &selected == &reads &&
                        (branch || instruction.kind == machine::InstructionKind::IndirectBranch)) {
                        // Some full-pressure branches already reserve both input
                        // registers. Publish that load at the end of this block.
                        const bool fp = function.virtual_register_classes[old.id] ==
                            machine::VirtualRegisterClass::Floating;
                        const auto choose_input = [&](unsigned unit) {
                            const native::RegisterCandidate candidate{static_cast<std::uint16_t>(unit),
                                static_cast<std::uint16_t>(fp && occupies_fpr_pair(subtarget_, old.mode.bits) ? 2 : 1)};
                            if (file.intersects(live_units, candidate) || !permitted(candidate) ||
                                std::ranges::any_of(reads, [&](auto item) {return item.second == unit;}))
                                return false;
                            const bool declared = std::ranges::any_of(instruction.clobbers, [&](auto r) {
                                return r.kind == machine::RegisterKind::Physical && r.id == unit;
                            });
                            // Floating comparisons consume both operands before producing
                            // their condition. A free, volatile FPR can hold either input.
                            if (!declared && !(fp && std::ranges::find(colors, candidate) != colors.end() &&
                                decode_opcode(instruction.condition_predicate) >= Opcode::FcmpEq &&
                                decode_opcode(instruction.condition_predicate) <= Opcode::FcmpGe)) return false;
                            branch_sources.insert(old.id);
                            selected.emplace_back(old, unit);
                            return true;
                        };
                        if (fp ? (choose_input(fpr_physical_base) || choose_input(fpr_physical_base + 2)) :
                            (choose_input(staging_gpr(function, 0).value) ||
                             choose_input(staging_gpr(function, 1).value))) continue;
                    }
                    if (color == colors.end() && local_splits && &selected == &writes &&
                        word == Opcode::Uitofp && instruction.uses.front().mode.bits == 32) {
                        // The conversion already produces its answer in f2.
                        // A selected spill may read that fixed result directly.
                        constexpr auto unit = fpr_physical_base + 2;
                        const native::RegisterCandidate accumulator{unit, static_cast<std::uint16_t>(
                            occupies_fpr_pair(subtarget_, old.mode.bits) ? 2 : 1)};
                        if (std::ranges::find(colors, accumulator) != colors.end() &&
                            !file.intersects(live_units, accumulator)) {
                            selected.emplace_back(old, unit);
                            std::erase_if(instruction.clobbers, [&](auto reg) {
                                return reg.kind == machine::RegisterKind::Physical && reg.id == unit;
                            });
                            continue;
                        }
                    }
                    if (color != colors.end()) {
                        selected.emplace_back(old, color->first);
                        continue;
                    }
                    if (!local_splits || !indirect_call || instruction.must_tail ||
                        &selected != &reads ||
                        old != std::get<machine::RegisterOperand>(instruction.operands.front()).value) {
                        return false;
                    }
                    // With arguments already placed, the transfer
                    // consumes its address before any staging is needed.
                    const auto staging = function.expansion_registers
                        ? std::span(*function.expansion_registers).first(4)
                        : std::span<const machine::PhysicalRegisterId>{};
                    const auto temp = std::ranges::find_if(staging, [&](auto reg) {
                        const native::RegisterCandidate candidate{static_cast<std::uint16_t>(reg.value)};
                        return file.available(candidate) && permitted(candidate) &&
                            !file.intersects(occupied[i], candidate);
                    });
                    if (temp != staging.end()) {
                        selected.emplace_back(old, static_cast<std::uint16_t>(temp->value));
                        continue;
                    }
                    // A call with enough record arguments may use all
                    // staging registers. It reads the address before
                    // writing its result, so a result GPR that carries
                    // no input can hold the address.
                    native::DenseSet inputs(file.units.size());
                    for (auto use : instruction.uses) occupy(inputs, use);
                    const auto result = std::ranges::find_if(instruction.defs, [&](auto reg) {
                        if (reg.kind != machine::RegisterKind::Physical || reg.id >= fpr_physical_base)
                            return false;
                        const native::RegisterCandidate candidate{static_cast<std::uint16_t>(reg.id)};
                        return file.available(candidate) && permitted(candidate) &&
                            !file.intersects(inputs, candidate);
                    });
                    if (result == instruction.defs.end()) return false;
                    selected.emplace_back(old, static_cast<std::uint16_t>(result->id));
                }
                return true;
            };
            ordinary = ordinary && choose(instruction.uses, reads) &&
                choose(instruction.defs, writes);
            if (!ordinary || (reads.empty() && writes.empty())) {
                code.push_back(std::move(instruction));
                continue;
            }
            std::vector<machine::Instruction> restores;
            std::vector<Reg> restored_values;
            native::DenseSet resumed(file.units.size());
            for (const auto first : live_values[i]) {
                const auto unit = machine::storage_register(function, first.id)->value;
                const auto units = register_units(subtarget_, function, first);
                bool evicted = false;
                borrowed.each([&](std::size_t k) { evicted |= units.test(k); });
                if (!evicted || resumed.contains(unit)) continue;
                resumed.insert(unit);
                // Save the widest view of the register and define the
                // others from it again.
                auto work = first;
                std::vector<Reg> views;
                for (const auto other : live_values[i]) {
                    if (other == first || machine::storage_register(function, other.id)->value != unit) continue;
                    const bool wider = other.mode.bits > work.mode.bits;
                    views.push_back(wider ? work : other);
                    if (wider) work = other;
                }
                const bool floating = unit >= fpr_physical_base;
                const auto mode = work.mode.bits > 32 ? machine::i64 : machine::i32;
                auto& cell = eviction_slots[work.id];
                if (!cell) {
                    machine::StackSlot slot;
                    slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
                    slot.location = instruction.location;
                    slot.kind = machine::StackSlotKind::Spill;
                    slot.size = slot.alignment = mode.bits / 8U;
                    slot.name = "$evict." + std::to_string(work.id);
                    function.stack_slots.push_back(slot);
                    cell = slot.id;
                }
                auto save = target_instruction(floating ? Opcode::Fstore : Opcode::Store,
                                               instruction.location);
                save.inline_site = instruction.inline_site;
                save.uses = {work};
                save.operands = {stack_operand(*cell, mode), machine::RegisterOperand{work}};
                save.may_store = save.has_side_effects = true;
                code.push_back(std::move(save));
                auto restore = target_instruction(floating ? Opcode::Fload : Opcode::LoadSigned,
                                                  instruction.location);
                restore.inline_site = instruction.inline_site;
                const auto restored = split_name(work);
                versions[work.id].insert(restored.id);
                restore.defs = {restored};
                restore.operands = {stack_operand(*cell, mode)};
                restore.may_load = true;
                restores.push_back(std::move(restore));
                if (branch) restored_values.push_back(work);
                std::erase(instruction.live_across_call, work);
                for (const auto view : views) {
                    auto copy = target_instruction(Opcode::Reinterpret, instruction.location);
                    copy.inline_site = instruction.inline_site;
                    const auto name = split_name(view);
                    versions[view.id].insert(name.id);
                    copy.defs = {name};
                    copy.uses = {restored};
                    copy.operands = {register_operand(restored)};
                    restores.push_back(std::move(copy));
                    if (branch) restored_values.push_back(view);
                    std::erase(instruction.live_across_call, view);
                }
            }
            for (const auto& [old, color] : reads) {
                const auto reg = branch_sources.contains(old.id) ? Reg::physical_register({color}, old.mode)
                                                                : fresh(old, color);
                if (branch_sources.contains(old.id)) {
                    const auto units = register_units(subtarget_, function, reg);
                    std::erase_if(instruction.clobbers, [&](auto r) {
                        return r.kind == machine::RegisterKind::Physical && units.test(r.id);
                    });
                }
                code.push_back(access(old, reg, true, instruction));
                // A pointer can also be the bits written by the store.
                // Only its address use needs the GPR transfer.
                if (old == direct && separate_address) {
                    instruction.uses.front() = reg;
                    std::get<machine::RegisterOperand>(instruction.operands.front()).value = reg;
                } else {
                    replace(instruction, old, reg, false);
                }
            }
            std::vector<machine::Instruction> stores;
            for (const auto& [old, color] : writes) {
                // The constant builder already produces these bits in t0.
                // Store them directly when the new range only feeds its home.
                const auto constant_staging = staging_gpr(function, 0).value;
                if (instruction.opcode == Opcode::Fconstant && homes[old.id] &&
                    !machine::home_register(function, old.id) &&
                    old.mode.bits <= subtarget_.selected_integer_bits() &&
                    (!live_units.contains(constant_staging) ||
                     std::ranges::any_of(instruction.clobbers, [&](auto r) {
                        return r.kind == machine::RegisterKind::Physical && r.id == constant_staging;
                    }))) {
                    const auto* imm = std::get_if<machine::ImmediateOperand>(&instruction.operands.front());
                    if (imm && imm->value && !prefer_float_literal(options_, subtarget_, hir_.address_bits, *imm)) {
                        const auto bits = fresh(old, static_cast<std::uint16_t>(constant_staging));
                        function.virtual_register_classes[bits.id] = machine::VirtualRegisterClass::Integer;
                        instruction.opcode = Opcode::Constant;
                        instruction.clobbers.clear();
                        instruction.defs = {bits};
                        stores.push_back(spill_access(*homes[old.id], bits, false, false, instruction, {old.id}));
                        continue;
                    }
                }
                const auto reg = fresh(old, color);
                stores.push_back(access(old, reg, false, instruction));
                describe_capture(stores.back(), instruction);
                replace(instruction, old, reg, true);
            }
            code.push_back(std::move(instruction));
            code.insert(code.end(), std::make_move_iterator(stores.begin()),
                        std::make_move_iterator(stores.end()));
            if (branch && !restores.empty())
                pending.push_back({block.id, std::move(restores), std::move(restored_values)});
            else
                code.insert(code.end(), std::make_move_iterator(restores.begin()),
                            std::make_move_iterator(restores.end()));
            changed = true;
        }
        block.instructions = std::move(code);
    }
    // A terminator has no point after it for a borrowed register to
    // resume its live range. Restore it on each real outgoing edge.
    for (auto& plan : pending) {
        const auto targets = function.blocks[plan.from.value].successors;
        std::vector<machine::BlockId> edges;
        std::unordered_set<std::uint32_t> seen;
        for (auto target : targets) {
            if (!seen.insert(target.value).second) continue;
            auto& pred = function.blocks[plan.from.value];
            auto& succ = function.blocks[target.value];
            machine::Block edge;
            edge.id = {static_cast<std::uint32_t>(function.blocks.size())};
            edge.location = pred.instructions.back().location;
            edge.reachable = pred.reachable;
            edge.cold = pred.cold;
            edge.predecessors = {pred.id};
            edge.successors = {target};
            edge.instructions = plan.code;
            if (!edges.empty()) for (std::size_t i = 0; i < plan.owners.size(); ++i) {
                const auto name = split_name(plan.owners[i]);
                versions[plan.owners[i].id].insert(name.id);
                for (auto& view : edge.instructions) replace(view, edge.instructions[i].defs.front(), name, false);
                edge.instructions[i].defs = {name};
            }
            machine::Instruction jump;
            jump.kind = machine::InstructionKind::Branch;
            jump.location = edge.location;
            jump.operands = {block_operand(target)};
            edge.instructions.push_back(std::move(jump));
            pred.redirect_successor(target, edge.id);
            for (auto& operand : pred.instructions.back().operands) {
                auto* child = std::get_if<machine::BlockOperand>(&operand);
                if (child && child->target == target) child->target = edge.id;
            }
            std::ranges::replace(succ.predecessors, pred.id, edge.id);
            for (auto& phi : succ.instructions) {
                if (!phi_instruction(phi)) continue;
                for (auto& operand : phi.operands) {
                    auto* from = std::get_if<machine::BlockOperand>(&operand);
                    if (from && from->target == pred.id) from->target = edge.id;
                }
            }
            edges.push_back(edge.id);
            function.blocks.push_back(std::move(edge));
        }
        const auto at = std::ranges::find(function.layout, plan.from);
        if (at != function.layout.end()) function.layout.insert(at + 1, edges.begin(), edges.end());
    }
    if (pending.empty()) rename_split_ranges(function, live, versions, homes, split_name, eviction_slots);
    else rename_split_ranges(function, native::virtual_liveness(function, phi_instruction),
                             versions, homes, split_name, eviction_slots);
    if (preservation) {
        // Include split reloads on the new edges, in creation order.
        const auto written = machine::virtual_writes(function, machine::save_paths(function));
        for (auto id = static_cast<std::uint32_t>(count); id < written.size(); ++id) {
            const auto color = machine::storage_register(function, id);
            if (!written[id] || !color) continue;
            const auto reg = machine::Register::physical_register(*color, function.virtual_registers[id]);
            const auto units = register_units(subtarget_, function, reg);
            for (unsigned unit = 0; unit < units.size(); ++unit)
                if (units.test(unit) && preservation->preserved_bits[unit])
                    save_register(function, {unit});
        }
    }
    return changed;
}

bool MachineLowerer::materialize_register_homes(machine::Function& function) const {
    if (std::ranges::none_of(function.virtual_register_homes,
                             [](auto home) { return home.has_value(); })) return false;
    bool changed = false;
    for (auto& block : function.blocks) {
        for (auto& value : block.instructions) {
            if (!register_home_access(function, value)) continue;
            value.opcode = *other_bank(decode_opcode(value.opcode));
            changed = true;
        }
    }
    return materialize_scalar_spills(function, false, true) || changed;
}

// Unallocated code only needs adjacent-store forwarding. Moving each
// copy across an entire block has quadratic cost on unrolled functions.
void MachineLowerer::forward_frame_reloads(machine::Function& function) const {
    for (auto& block : function.blocks) {
        const machine::Instruction* preceding = nullptr;
        for (auto& insn : block.instructions) {
            if (insn.opcode == Opcode::LifetimeStart || insn.opcode == Opcode::LifetimeEnd ||
                emits_nothing(function, insn)) continue;
            const auto* cell = insn.operands.empty() ? nullptr :
                std::get_if<machine::StackSlotOperand>(&insn.operands.front());
            if (preceding && cell && insn.defs.size() == 1 &&
                ((insn.opcode == Opcode::LoadSigned && preceding->opcode == Opcode::Store) ||
                 (insn.opcode == Opcode::Fload && preceding->opcode == Opcode::Fstore)) &&
                std::get<machine::StackSlotOperand>(preceding->operands.front()) == *cell &&
                preceding->uses.front().mode == insn.defs.front().mode) {
                insn.kind = machine::InstructionKind::Copy;
                insn.opcode = {};
                insn.uses = preceding->uses;
                insn.operands.clear();
                insn.may_load = false;
                preceding = nullptr;
                continue;
            }
            preceding = cell && (insn.opcode == Opcode::Store || insn.opcode == Opcode::Fstore) &&
                insn.uses.size() == 1 && function.stack_slots[cell->slot.value].spill_for ? &insn : nullptr;
        }
    }
}

bool MachineLowerer::forward_scalar_spills(machine::Function& function) const {
    if (!options_.register_allocation || naked_ ||
        has_hazard_forms(function)) {
        return false;
    }
    const auto storage = [&](machine::Register reg) {
        return reg.kind == machine::RegisterKind::Physical
            ? std::optional{machine::PhysicalRegisterId{reg.id}}
            : machine::storage_register(function, reg.id);
    };
    const auto overlaps = [&](machine::Register a, machine::Register b) {
        const auto left = storage(a), right = storage(b);
        return left && right &&
            (left == right ||
             (paired_fprs(subtarget_) && left->value >= fpr_physical_base &&
              right->value >= fpr_physical_base &&
              (left->value | 1U) == (right->value | 1U)));
    };
    const auto aliases = [&](machine::StackSlotId a, machine::StackSlotId b) {
        const auto& left = function.stack_slots[a.value];
        const auto& right = function.stack_slots[b.value];
        return a == b ||
            (left.frame_color && left.frame_color == right.frame_color);
    };
    std::vector<std::optional<machine::StackSlotId>> homes(
        function.virtual_registers.size());
    for (const auto& slot : function.stack_slots) {
        if (!slot.elided && slot.spill_for) {
            homes[slot.spill_for->value] = slot.id;
        }
    }
    native::SpillForwardingPolicy policy;
    policy.access = [&](const machine::Instruction& instruction)
        -> std::optional<native::SpillAccess> {
        if (instruction.kind != machine::InstructionKind::Target ||
            instruction.has_side_effects != instruction.may_store ||
            instruction.may_trap || instruction.patch ||
            !instruction.clobbers.empty()) return std::nullopt;
        const auto opcode = decode_opcode(instruction.opcode);
        const bool load = opcode == Opcode::LoadSigned || opcode == Opcode::Fload;
        if (!load && opcode != Opcode::Store && opcode != Opcode::Fstore)
            return std::nullopt;
        const auto& values = load ? instruction.defs : instruction.uses;
        if (values.size() != 1 || instruction.operands.empty()) return std::nullopt;
        const auto reg = values.front();
        const auto* home = std::get_if<machine::StackSlotOperand>(
            &instruction.operands.front());
        if (!home || function.stack_slots[home->slot.value].kind !=
                         machine::StackSlotKind::Spill ||
            reg.kind != machine::RegisterKind::Virtual ||
            !function.virtual_register_assignments[reg.id] ||
            (function.virtual_register_classes[reg.id] ==
                 machine::VirtualRegisterClass::Floating &&
             occupies_fpr_pair(subtarget_, reg.mode.bits))) return std::nullopt;
        return native::SpillAccess{*home, reg, load};
    };
    policy.invalidates = [&](const machine::Instruction& instruction,
                             const native::SpillAccess& stored) {
        // The remaining emitter expansions have hidden scratch writes.
        if (!keeps_low_scratches(function, instruction)) return true;
        for (const auto* list : {&instruction.uses, &instruction.defs}) {
            for (const auto reg : *list) {
                if (!storage(reg)) return true;
            }
        }
        for (const auto* list : {&instruction.defs, &instruction.clobbers}) {
            for (const auto reg : *list) {
                if (overlaps(reg, stored.value)) return true;
            }
        }
        if (instruction.may_store) {
            for (const auto& operand : instruction.operands) {
                const auto* home =
                    std::get_if<machine::StackSlotOperand>(&operand);
                if (home && aliases(home->slot, stored.home.slot)) return true;
            }
        }
        return false;
    };
    policy.implicit_reload = [&](const machine::Instruction& instruction,
                                 machine::Register use,
                                 const native::SpillAccess& stored) {
        if (use.kind != machine::RegisterKind::Virtual || storage(use) ||
            !homes[use.id] || *homes[use.id] != stored.home.slot ||
            stored.home.offset != 0 || phi_instruction(instruction) ||
            (instruction.kind != machine::InstructionKind::Call &&
             !keeps_low_scratches(function, instruction))) return false;
        const auto color = *storage(stored.value);
        // The short ranges selected for other operands may occupy
        // these channels before this use reads its forwarded value.
        if (color.value == 1 || (color.value >= 8 && color.value <= 11) ||
            (color.value >= fpr_physical_base &&
             color.value < fpr_physical_base + 6)) return false;
        if (instruction.kind == machine::InstructionKind::Call) {
            const auto site =
                classify_call_site(hir_, subtarget_, options_, instruction);
            if (!site || color.value == 25 || instruction.patch) return false;
            const auto& layout = site->second.call;
            if (!layout.implicit_register_values.empty()) return false;
            for (const auto& argument : layout.arguments) {
                if (argument.indirect ||
                    argument.value.transport != ValueTransport::Direct ||
                    (argument.value.mode.kind != ScalarKind::Integer &&
                     argument.value.mode.kind != ScalarKind::Floating) ||
                    argument.pieces.size() != 1 || !argument.shadows.empty() ||
                    argument.value.mode.bits > 32) return false;
                const auto& piece = argument.pieces.front();
                if (piece.location.kind == LocationKind::Register) {
                    const auto unit = physical_register_id(piece.location.reg);
                    if (!unit ||
                        overlaps(machine::Register::physical_register(
                                     *unit, use.mode),
                                 stored.value)) {
                        return false;
                    }
                }
            }
            return true;
        }
        // An expansion may write its scratches before it reads.
        if (std::ranges::any_of(instruction.clobbers, [&](auto reg) {
                return overlaps(reg, stored.value);
            })) return false;
        const auto constraints = allocation_constraints(function, instruction);
        for (const auto& [def, input] : constraints.distinct) {
            if (input == use && storage(def) == color) return false;
        }
        return true;
    };
    policy.touches = [&](const machine::Instruction& instruction,
                         machine::Register reg) {
        for (const auto* list : {&instruction.uses, &instruction.defs,
                                 &instruction.clobbers}) {
            for (const auto value : *list) {
                if (overlaps(value, reg)) return true;
            }
        }
        return false;
    };
    return native::forward_spill_loads(function, policy);
}

// A value that calls split is stored to its home once, after its
// definition, instead of before the first such call in each block, when
// the definition runs less often than those blocks together
// (allocation_weights); the calls then only reload it. A PHI's result is
// stored after its block's PHIs, and an entry parameter after the last
// capture, so that the captures stay together.
bool MachineLowerer::store_split_definitions(machine::Function& function) const {
    const auto weights = allocation_weights(function);
    const auto count = function.virtual_registers.size();
    std::vector<std::uint64_t> stores(count);
    // A profile captured after entry can count the competing store
    // sites even though it cannot scale them to a cost per invocation.
    const bool partial = allocation_unit() != 1 && function.entry.value < weights.size() &&
        function.blocks[function.entry.value].sampled_executions() == 0;
    struct SplitSamples {
        std::optional<std::uint64_t> total{0};
        const machine::Block* single_block = nullptr;
    };
    std::vector<SplitSamples> samples(partial ? count : 0);
    std::vector<std::optional<machine::StackSlotId>> homes(count);
    for (const auto& slot : function.stack_slots) {
        if (!slot.elided && slot.spill_for && slot.spill_for->value < count) {
            homes[slot.spill_for->value] = slot.id;
        }
    }
    std::vector<bool> defined(count);
    for (const auto& block : function.blocks) {
        if (block.id.value >= weights.size()) continue;
        std::unordered_set<std::uint32_t> stored;
        for (const auto& instruction : block.instructions) {
            // A single stored home must hold the value on every split path.
            for (const auto reg : instruction.defs) {
                if (reg.kind != machine::RegisterKind::Virtual || reg.id >= count || !homes[reg.id]) continue;
                if (defined[reg.id]) homes[reg.id].reset();
                defined[reg.id] = true;
            }
            for (const auto value : instruction.live_across_call) {
                if (value.id < count && stored.insert(value.id).second) {
                    if (partial) {
                        auto& sample = samples[value.id];
                        sample.single_block = stores[value.id] ? nullptr : &block;
                        if (const auto hits = block.sampled_executions(); hits && sample.total) {
                            auto& sum = *sample.total;
                            sum += std::min(*hits, std::numeric_limits<std::uint64_t>::max() - sum);
                        } else {
                            sample.total.reset();
                        }
                    }
                    stores[value.id] += weights[block.id.value];
                }
            }
        }
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        if (block.id.value >= weights.size()) continue;
        std::vector<machine::Instruction> code, pending;
        for (auto& instruction : block.instructions) {
            const auto opcode = decode_opcode(instruction.opcode);
            const bool capture = opcode == Opcode::Parameter || opcode == Opcode::Fparameter;
            if (!capture && opcode != Opcode::Phi) {
                code.insert(code.end(), std::make_move_iterator(pending.begin()),
                            std::make_move_iterator(pending.end()));
                pending.clear();
            }
            const auto definitions = instruction.defs;
            const auto location = instruction.location;
            const auto site = instruction.inline_site;
            code.push_back(std::move(instruction));
            for (const auto definition : definitions) {
                if (definition.kind != machine::RegisterKind::Virtual ||
                    definition.id >= count || !homes[definition.id] || !stores[definition.id]) {
                    continue;
                }
                const auto id = definition.id;
                bool cheaper = weights[block.id.value] < stores[id];
                if (partial) {
                    const auto& sample = samples[id];
                    const auto hits = block.sampled_executions();
                    const auto* single = sample.single_block;
                    // Consolidating several sites also saves code. Moving a
                    // single site on profile evidence alone needs a direct
                    // observation at both ends of the proposed move.
                    if (hits && sample.total && (*hits || *sample.total) &&
                        (!single || (block.count->observed && single->count->observed))) {
                        cheaper = *hits < *sample.total;
                    }
                }
                if (!cheaper) {
                    continue;
                }
                const bool floating = function.virtual_register_classes[definition.id] ==
                    machine::VirtualRegisterClass::Floating;
                auto store = target_instruction(floating ? Opcode::Fstore : Opcode::Store,
                                                location);
                store.inline_site = site;
                // An integer fills the word or doubleword that the
                // reloads read.
                const machine::IntegerMode mode{static_cast<std::uint16_t>(
                    floating ? definition.mode.bits : definition.mode.bits > 32 ? 64U : 32U)};
                store.spill_value = machine::VirtualRegisterId{definition.id};
                store.operands.push_back(stack_operand(*homes[definition.id], mode));
                store.operands.push_back(machine::RegisterOperand{definition});
                store.uses.push_back(definition);
                store.may_store = true;
                store.has_side_effects = true;
                (capture || opcode == Opcode::Phi ? pending : code).push_back(std::move(store));
                changed = true;
            }
        }
        code.insert(code.end(), std::make_move_iterator(pending.begin()),
                    std::make_move_iterator(pending.end()));
        block.instructions = std::move(code);
    }
    return changed;
}

// Check the stores actually reaching each call and reload. A store to a
// cell with the same frame color invalidates the previous contents, even
// when its virtual slot number differs.
void MachineLowerer::verify_split_cells(const machine::Function& function,
                        const std::vector<std::optional<machine::StackSlotId>>& homes,
                        const std::unordered_map<std::uint32_t, std::uint32_t>& roots,
                        std::unordered_set<const machine::Instruction*>* redundant) {
    const auto owner = [&](machine::Register r) {
        const auto name = roots.find(r.id);
        return name == roots.end() ? r.id : name->second;
    };
    std::unordered_map<std::uint32_t, unsigned> index;
    std::vector<machine::StackSlotId> cells;
    for (const auto& block : function.blocks) for (const auto& op : block.instructions)
        for (auto reg : op.live_across_call) {
            const auto id = owner(reg);
            if (machine::rematerialized(function, id) || !homes[id] || index.contains(id)) continue;
            index.emplace(id, cells.size());
            cells.push_back(*homes[id]);
        }
    if (cells.empty()) return;
    const auto storage = machine::frame_slot_alias_roots(function, function.stack_slots.size());
    std::vector<std::vector<unsigned>> aliases(function.stack_slots.size());
    for (unsigned i = 0; i < cells.size(); ++i)
        aliases[storage[cells[i].value]].push_back(i);
    const auto apply = [&](const machine::Block& block, native::DenseSet stored, bool check) {
        for (const auto& op : block.instructions) {
            const auto* field = op.operands.empty() ? nullptr :
                std::get_if<machine::StackSlotOperand>(&op.operands.front());
            if (check) for (auto value : op.live_across_call) {
                const auto bit = index.find(owner(value));
                if (bit != index.end() && !stored.contains(bit->second))
                    diagnostics_.error(op.location, "MIPS call split has no reaching full-width store");
            }
            for (const auto def : op.defs) {
                if (def.kind != machine::RegisterKind::Virtual) continue;
                const auto bit = index.find(owner(def));
                if (bit == index.end()) continue;
                if (!roots.contains(def.id)) {
                    stored.erase(bit->second);
                } else if (check && !phi_instruction(op) &&
                    (!op.may_load || (op.opcode != Opcode::Fload && op.opcode != Opcode::LoadSigned) ||
                     !field || field->slot != cells[bit->second] || field->offset != 0 ||
                     field->mode.bits < def.mode.bits || !stored.contains(bit->second))) {
                    diagnostics_.error(op.location, "MIPS call split reload does not read the saved value");
                }
            }
            if (!op.may_store || !field) continue;
            const auto& slot = function.stack_slots[field->slot.value];
            auto saved = index.end();
            if ((op.opcode == Opcode::Store || op.opcode == Opcode::Fstore) && op.uses.size() == 1 &&
                op.uses.front().kind == machine::RegisterKind::Virtual) {
                const auto value = op.uses.front();
                const auto bit = index.find(owner(value));
                if (bit != index.end() && field->slot == cells[bit->second] &&
                    field->offset == 0 && field->mode.bits >= value.mode.bits)
                    saved = bit;
            }
            if (check && redundant && saved != index.end() && stored.contains(saved->second))
                redundant->insert(&op);
            if (!slot.elided && slot.kind == machine::StackSlotKind::Spill)
                for (auto i : aliases[storage[slot.id.value]]) stored.erase(i);
            if (saved != index.end()) stored.insert(saved->second);
        }
        return stored;
    };
    native::DenseSet top(cells.size()), empty(cells.size());
    for (unsigned i = 0; i < cells.size(); ++i) top.insert(i);
    std::vector<native::DenseSet> out(function.blocks.size(), top);
    const auto entry = [&](const machine::Block& block) {
        if (block.id == function.entry || block.predecessors.empty()) return empty;
        auto first = top;
        for (auto pred : block.predecessors) first.intersect(out[pred.value]);
        return first;
    };
    bool changed;
    do {
        changed = false;
        for (const auto& block : function.blocks) {
            auto next = apply(block, entry(block), false);
            if (next != out[block.id.value]) {
                out[block.id.value] = std::move(next);
                changed = true;
            }
        }
    } while (changed);
    for (const auto& block : function.blocks)
        if (block.reachable) apply(block, entry(block), true);
}

// A marked split kills its color at this value's width. Find the
// colors read before another definition on any path, including
// physical inputs left by coalescing and PHI reads on outgoing edges.
bool MachineLowerer::defer_split_restores(machine::Function& function, const native::MachineLiveness& live,
                          const std::vector<std::optional<machine::StackSlotId>>& homes,
                          const std::unordered_map<std::uint32_t, std::uint32_t>& roots) {
    // Do not reload a register just to store it back into a cell
    // that already holds the value on every incoming path.
    std::unordered_set<const machine::Instruction*> redundant;
    verify_split_cells(function, homes, roots, &redundant);
    if (!redundant.empty()) {
        for (auto& block : function.blocks)
            std::erase_if(block.instructions, [&](const auto& op) { return redundant.contains(&op); });
    }

    struct Demand {
        PhysicalSet reads, kills, edge, in;
    };
    std::vector<Demand> demand(function.blocks.size());
    const auto units = [&](const auto& regs) { return register_units(subtarget_, function, regs); };
    const auto reads = [&](const machine::Instruction& op) {
        if (phi_instruction(op)) return PhysicalSet{};
        auto result = units(op.uses);
        for (const auto& operand : op.operands)
            if (const auto* r = std::get_if<machine::RegisterOperand>(&operand))
                result |= units(r->value);
        return result;
    };
    const auto kills = [&](const machine::Instruction& op) {
        return units(op.defs) | units(op.live_across_call);
    };
    for (const auto& block : function.blocks) {
        auto& local = demand[block.id.value];
        for (const auto& op : block.instructions) {
            if (phi_instruction(op)) {
                for (std::size_t j = 0; j + 1 < op.operands.size(); j += 2) {
                    const auto pred = std::get<machine::BlockOperand>(op.operands[j]).target;
                    const auto input = std::get<machine::RegisterOperand>(op.operands[j + 1]).value;
                    demand[pred.value].edge |= units(input);
                }
            }
            local.reads |= reads(op) & ~local.kills;
            local.kills |= kills(op);
        }
    }
    const auto outgoing = [&](const machine::Block& block) {
        auto out = demand[block.id.value].edge;
        for (auto succ : block.successors) out |= demand[succ.value].in;
        return out;
    };
    bool progress;
    do {
        progress = false;
        for (const auto& block : std::views::reverse(function.blocks)) {
            auto& local = demand[block.id.value];
            const auto in = local.reads | (outgoing(block) & ~local.kills);
            progress |= in != std::exchange(local.in, in);
        }
    } while (progress);

    // A single incoming edge keeps the call and its store on every
    // path to the new site. Never duplicate a restore or move it
    // across a join. At size goals only delete dead restores, since
    // even moving one word can leave a delay slot empty.
    const auto weights = allocation_weights(function);
    const auto destination = [&](const machine::Block& source, std::uint32_t owner, PhysicalSet color) {
        auto target = source.id;
        auto from = source.id;
        while (options_.optimize_for == OptimizationGoal::Speed && (demand[from.value].edge & color).none()) {
            const auto& successors = function.blocks[from.value].successors;
            std::optional<machine::BlockId> next;
            for (auto succ : successors) {
                if ((demand[succ.value].in & color).none()) continue;
                if (next) return target;
                next = succ;
            }
            if (!next || *next == source.id) break;
            const auto& block = function.blocks[next->value];
            if (block.predecessors.size() != 1 || !live.blocks[next->value].in.contains(owner)) break;
            const auto before = source.sampled_executions(), after = block.sampled_executions();
            if (successors.size() > 1 && weights[next->value] <= weights[source.id.value] &&
                (!before || !after || *after <= *before)) target = *next;
            from = *next;
            if ((demand[from.value].reads & color).any()) break;
        }
        return target;
    };

    bool changed = !redundant.empty();
    std::vector<std::vector<machine::Instruction>> incoming(function.blocks.size());
    for (auto& block : function.blocks) {
        auto need = outgoing(block);
        PhysicalSet local;
        auto& code = block.instructions;
        std::vector<std::optional<machine::BlockId>> targets;
        for (std::size_t i = code.size(); i-- > 0;) {
            const auto& op = code[i];
            const auto written = kills(op);
            if (op.defs.size() == 1 && op.defs.front().kind == machine::RegisterKind::Virtual &&
                (local & written).none()) {
                const auto root = roots.find(op.defs.front().id);
                if (root != roots.end()) {
                    const auto dest = (need & written).none() ? std::nullopt :
                        std::optional{destination(block, root->second, written)};
                    if (dest != block.id) {
                        if (targets.empty()) targets.resize(code.size(), block.id);
                        targets[i] = dest;
                    }
                }
            }
            const auto used = reads(op);
            need = used | (need & ~written);
            local = used | (local & ~written);
        }
        if (targets.empty()) continue;
        changed = true;
        std::size_t kept = 0;
        for (std::size_t i = 0; i < code.size(); ++i) {
            if (targets[i] == block.id) {
                if (kept != i) code[kept] = std::move(code[i]);
                ++kept;
            } else if (targets[i]) {
                incoming[targets[i]->value].push_back(std::move(code[i]));
            }
        }
        code.resize(kept);
    }
    for (auto& block : function.blocks) {
        auto& prefix = incoming[block.id.value];
        if (prefix.empty()) continue;
        auto& code = block.instructions;
        const auto entry = std::ranges::find_if_not(code, phi_instruction);
        code.insert(entry, std::make_move_iterator(prefix.begin()), std::make_move_iterator(prefix.end()));
    }
    return changed;
}

bool MachineLowerer::materialize_call_splits(machine::Function& function) {
    if (std::ranges::none_of(function.blocks, [](const machine::Block& block) {
            return std::ranges::any_of(block.instructions, [](const auto& instruction) {
                return !instruction.live_across_call.empty();
            });
        })) return false;

    const auto count = function.virtual_registers.size();
    std::vector<std::optional<machine::StackSlotId>> homes(count);
    for (const auto& slot : function.stack_slots) {
        if (slot.spill_for && !slot.elided) homes[slot.spill_for->value] = slot.id;
    }
    const native::CallSplitRecipes recipes(function, [&](const auto& instruction) {
        return machine::rematerialized(function, instruction.defs.front().id);
    });
    auto live = native::virtual_liveness(function, phi_instruction);
    SplitNames versions;
    std::unordered_map<std::uint32_t, std::uint32_t> roots;
    const auto split_name = [&](machine::Register source) {
        const auto id = static_cast<std::uint32_t>(function.virtual_registers.size());
        function.virtual_registers.push_back(source.mode);
        function.virtual_register_classes.push_back(function.virtual_register_classes[source.id]);
        function.virtual_register_assignments.push_back(function.virtual_register_assignments[source.id]);
        function.rematerialized_immediates.push_back(std::nullopt);
        if (auto home = machine::home_register(function, source.id)) {
            function.virtual_register_homes.resize(id + 1);
            function.virtual_register_homes[id] = home;
        }
        roots.emplace(id, source.id);
        return machine::Register::virtual_register({id}, source.mode);
    };
    const auto restored_name = [&](machine::Register value) {
        const auto restored = split_name(value);
        versions[value.id].insert(restored.id);
        return restored;
    };
    const auto at_definition = stored_homes(function);
    for (auto& block : function.blocks) {
        auto saved = at_definition;
        std::vector<machine::Instruction> code;
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            auto& call = block.instructions[index];
            if (call.live_across_call.empty()) {
                code.push_back(std::move(call));
                continue;
            }
            const auto kept = native::kept_in_home(function, block, index);
            std::vector<machine::Instruction> restores;
            for (auto value : call.live_across_call) {
                const auto storage = machine::storage_register(function, value.id);
                if (!storage) {
                    diagnostics_.error(call.location, "MIPS call split needs a storage register");
                    continue;
                }
                const auto reg = value;
                if (machine::rematerialized(function, value.id)) {
                    if (!kept.contains(value.id)) {
                        auto restore = recipes.restore(value.id, restored_name(value), call);
                        if (restore) {
                            // A constant formed in its color needs no staging register.
                            if (restore->opcode == Opcode::Constant) restore->clobbers.clear();
                            restores.push_back(std::move(*restore));
                        } else {
                            diagnostics_.error(call.location, "MIPS call split lost its rematerialization");
                        }
                    }
                    continue;
                }
                if (!homes[value.id]) {
                    diagnostics_.error(call.location, "MIPS call split needs a frame home");
                    continue;
                }
                const bool floating = storage->value >= fpr_physical_base;
                const auto transfer = [&](bool load) {
                    auto access = spill_access(*homes[value.id], load ? restored_name(value) : reg, floating, load, call, {value.id});
                    access.take_debug_place(call);
                    return access;
                };
                if (saved.insert(value.id).second) code.push_back(transfer(false));
                if (!kept.contains(value.id)) restores.push_back(transfer(true));
            }
            code.push_back(std::move(call));
            code.insert(code.end(), std::make_move_iterator(restores.begin()),
                        std::make_move_iterator(restores.end()));
        }
        block.instructions = std::move(code);
    }
    if (options_.machine_dce && defer_split_restores(function, live, homes, roots)) {
        // A reload starts a fresh range. Do not make a join for a
        // color that only lives in its home on the incoming edges.
        live = native::compute_liveness(function, count, [&](machine::Register reg)
            -> std::optional<std::size_t> {
            if (reg.kind != machine::RegisterKind::Virtual) return std::nullopt;
            const auto it = roots.find(reg.id);
            return it == roots.end() ? reg.id : it->second;
        }, phi_instruction);
    }
    rename_split_ranges(function, live, versions, homes, split_name);
    verify_split_cells(function, homes, roots);
    // A narrower coalesced view can live across a call that clobbers
    // only the high bits of its register. After the whole register is
    // reloaded, define that view from the restored name as well.
    std::unordered_map<std::uint32_t, std::unordered_map<std::uint32_t, machine::Instruction>> views;
    const auto root = [&](std::uint32_t name) {
        const auto it = roots.find(name);
        return it == roots.end() ? name : it->second;
    };
    for (const auto& block : function.blocks) for (const auto& op : block.instructions) {
        if (op.defs.size() != 1 || op.uses.size() != 1 || !allocation_constraints(function, op).same_bits) continue;
        const auto to = op.defs.front(), from = op.uses.front();
        if (to.kind != machine::RegisterKind::Virtual || from.kind != machine::RegisterKind::Virtual ||
            to.mode.bits == from.mode.bits) continue;
        const auto wide = to.mode.bits > from.mode.bits ? to : from;
        const auto narrow = to.mode.bits < from.mode.bits ? to : from;
        const auto storage = machine::storage_register(function, wide.id);
        if (!storage || storage != machine::storage_register(function, narrow.id) ||
            !versions.contains(root(wide.id))) continue;
        auto view = target_instruction(Opcode::Reinterpret, op.location);
        view.inline_site = op.inline_site;
        view.take_debug_place(op);
        view.defs = {narrow};
        views[root(wide.id)].try_emplace(root(narrow.id), std::move(view));
    }
    if (!views.empty()) {
        const auto live_now = native::virtual_liveness(function, phi_instruction);
        SplitNames view_names;
        for (auto& block : function.blocks) {
            std::vector<std::vector<machine::Instruction>> after(block.instructions.size());
            native::walk_liveness(block, live_now.blocks[block.id.value],
                [](machine::Register reg) -> std::optional<std::size_t> {
                    if (reg.kind == machine::RegisterKind::Virtual) return reg.id;
                    return std::nullopt;
                }, phi_instruction, [&](std::size_t i, const auto&, const auto& live_after) {
                    const auto& reload = block.instructions[i];
                    if (!reload.may_load || reload.defs.size() != 1) return;
                    const auto restored = reload.defs.front();
                    if (!roots.contains(restored.id)) return;
                    const auto related = views.find(root(restored.id));
                    if (related == views.end()) return;
                    // A previous call can already have split the narrow
                    // view. Its name at the reload may be a join, even
                    // when the original reinterpretation dominates it.
                    live_after.each([&](std::size_t id) {
                        const auto live_id = static_cast<std::uint32_t>(id);
                        const auto match = related->second.find(root(live_id));
                        if (match == related->second.end()) return;
                        auto view = match->second;
                        const auto old = machine::Register::virtual_register({live_id}, function.virtual_registers[id]);
                        const auto name = split_name(old);
                        view_names[old.id].insert(name.id);
                        view.defs = {name};
                        view.uses = {restored};
                        view.operands = {register_operand(restored)};
                        after[i].push_back(std::move(view));
                    });
                });
            std::vector<machine::Instruction> code;
            for (std::size_t i = 0; i < block.instructions.size(); ++i) {
                code.push_back(std::move(block.instructions[i]));
                for (auto& view : after[i]) code.push_back(std::move(view));
            }
            block.instructions = std::move(code);
        }
        rename_split_ranges(function, live_now, view_names, homes, split_name);
    }
    return true;
}

} // namespace detail

} // namespace cross::mips
