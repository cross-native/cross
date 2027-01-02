// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/register_allocation.hpp"
#include "common/control_flow.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/abi_lowering.hpp"
#include "target/mips/abi.hpp"
#include "target/mips/allocation.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/issue.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/registers.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// The second pass of schedule_instructions, over the blocks that
// `blocks` selects or over all; latency_changed_ records the blocks
// whose code it changes.
bool MachineLowerer::latency_pass(machine::Function& function,
                  const std::vector<bool>& blocks) {
    placed_stores_ = placed_store_blocks(function);
    const bool ordered = std::ranges::none_of(placed_stores_, [](bool placed) { return placed; });
    ordered_stores_ = ordered;
    latency_schedules_ = true;
    latency_gain_ = 0;
    latency_blocks_ = blocks;
    latency_changed_.assign(function.blocks.size(), false);
    latency_clocks_.assign(function.blocks.size(), 0);
    const auto waiting = release_condition_registers(function);
    const bool latency = schedule_regions(function) || !waiting.empty();
    ordered_stores_ = ordered;
    bind_adjacent_conditions(function, waiting);
    ordered_stores_ = false;
    latency_schedules_ = false;
    latency_blocks_.clear();
    return latency;
}

// The accumulator parts and flags that the code of a block from `from` on
// needs, if each block needs `entry` at its start.
unsigned MachineLowerer::units_needed(const std::vector<unsigned>& entry, const machine::Block& block,
                                      std::size_t from) const {
    unsigned live = 0;
    for (const auto next : block.successors) live |= entry[next.value];
    for (std::size_t i = block.instructions.size(); i-- > from;) {
        const auto [reads, writes] = implicit_units(block.instructions[i]);
        live = (live & ~writes) | reads;
    }
    return live;
}

std::vector<unsigned> MachineLowerer::units_on_entry(const machine::Function& function) const {
    std::vector<unsigned> entry(function.blocks.size());
    for (bool again = true; again;) {
        again = false;
        for (const auto& block : std::views::reverse(function.blocks)) {
            const auto live = units_needed(entry, block, 0);
            again |= live != entry[block.id.value];
            entry[block.id.value] = live;
        }
    }
    return entry;
}

MachineLowerer::Carry MachineLowerer::carry_behind(std::span<const machine::Instruction> code, Carry carry) const {
    for (const auto& word : code) {
        // Flags do not survive a call.
        if (word.kind == machine::InstructionKind::Call) carry = Carry::Unspecified;
        const auto facts = issue_facts(word);
        if (facts.writes & rsp_carry) carry = facts.clears & rsp_carry ? Carry::Clear : Carry::Set;
    }
    return carry;
}

// The carry at the start of each block: where the blocks in front disagree,
// it counts as set.
std::vector<MachineLowerer::Carry> MachineLowerer::carry_on_entry(const machine::Function& function) const {
    std::vector<std::optional<Carry>> before(function.blocks.size());
    before[function.entry.value] = Carry::Unspecified;
    for (bool again = true; again;) {
        again = false;
        for (const auto& block : function.blocks) {
            if (!before[block.id.value]) continue;
            const auto behind = carry_behind(block.instructions, *before[block.id.value]);
            for (const auto next : block.successors) {
                auto& entry = before[next.value];
                const auto joined = !entry || *entry == behind ? behind : Carry::Set;
                again |= entry != joined;
                entry = joined;
            }
        }
    }
    std::vector<Carry> result;
    for (const auto& carry : before) result.push_back(carry.value_or(Carry::Set));
    return result;
}

// An address that an access shares with the step of its pointer is formed at
// the access. The step moves behind the last read of the old pointer, so that
// both can have one register.
bool MachineLowerer::place_loop_steps(machine::Function& function) {
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        std::unordered_map<std::uint32_t, std::uint32_t> phi_of;
        for (const auto& phi : code) {
            if (!phi_instruction(phi)) break;
            for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2)
                if (std::get<machine::BlockOperand>(phi.operands[i]).target == block.id)
                    if (const auto* from = std::get_if<machine::RegisterOperand>(&phi.operands[i + 1]))
                        phi_of.emplace(from->value.id, phi.defs.front().id);
        }
        for (std::size_t i = 0; i < code.size(); ++i) {
            const auto& step = code[i];
            if (step.kind != machine::InstructionKind::Target || phi_instruction(step) || step.defs.size() != 1 ||
                step.may_load || step.may_store || step.has_side_effects || !step.clobbers.empty() ||
                step.defs.front().kind != machine::RegisterKind::Virtual) continue;
            const auto phi = phi_of.find(step.defs.front().id);
            const auto reads = [&](const machine::Instruction& op, std::uint32_t id) {
                return std::ranges::any_of(op.uses, [&](auto use) {
                    return use.kind == machine::RegisterKind::Virtual && use.id == id;
                });
            };
            if (phi == phi_of.end() || !reads(step, phi->second)) continue;
            auto last = i;
            for (auto at = i + 1; at < code.size() && !reads(code[at], phi->first); ++at)
                if (reads(code[at], phi->second)) last = at;
            if (last == i) continue;
            const auto first = code.begin() + static_cast<std::ptrdiff_t>(i);
            std::rotate(first, first + 1, code.begin() + static_cast<std::ptrdiff_t>(last) + 1);
            changed = true;
            --i;
        }
    }
    return changed;
}

// Copying a vector takes one word, which writes the low accumulator, or
// sixteen inside a sum, and a vector of zeros one word or a load. They move
// up to where the sum has not started, a copy only where its source lives on.
bool MachineLowerer::place_vector_copies(machine::Function& function) const {
    std::vector<unsigned> reads(function.virtual_registers.size());
    machine::for_each_instruction(function, [&](const machine::Instruction& op) {
        for (const auto use : op.uses) if (use.kind == machine::RegisterKind::Virtual) ++reads[use.id];
    });
    const auto entry = units_on_entry(function);
    bool changed = false;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        std::vector<bool> needed(code.size());
        auto live = units_needed(entry, block, code.size());
        for (std::size_t i = code.size(); i-- > 0;) {
            const auto [in, out] = implicit_units(code[i]);
            live = (live & ~out) | in;
            needed[i] = live & rsp_low;
        }
        // The first place for a copy of each value, and its reads so far.
        std::unordered_map<std::uint32_t, std::size_t> behind;
        std::unordered_map<std::uint32_t, unsigned> seen;
        const auto place = [&](std::size_t i) {
            std::size_t first = 0;
            if (!zero_vector(code[i])) {
                if (code[i].kind != machine::InstructionKind::Copy || code[i].defs.front().mode.bits != 128 ||
                    code[i].uses.front().kind != machine::RegisterKind::Virtual) return i;
                const auto source = code[i].uses.front().id;
                if (const auto def = behind.find(source); def != behind.end()) {
                    if (seen[source] == reads[source]) return i;
                    first = def->second;
                }
            }
            auto at = i;
            while (at > first && needed[at] && !phi_instruction(code[at - 1]) && !scheduling_barrier(code[at - 1])) --at;
            return needed[at] ? i : at;
        };
        for (std::size_t i = 0; i < code.size(); ++i) {
            for (const auto use : code[i].uses) if (use.kind == machine::RegisterKind::Virtual) ++seen[use.id];
            const auto at = place(i);
            if (at != i) {
                const auto begin = code.begin() + static_cast<std::ptrdiff_t>(at);
                const auto end = code.begin() + static_cast<std::ptrdiff_t>(i);
                std::rotate(begin, end, end + 1);
                // The place in front of the copy stays as it was.
                std::rotate(needed.begin() + static_cast<std::ptrdiff_t>(at), needed.begin() + static_cast<std::ptrdiff_t>(i),
                            needed.begin() + static_cast<std::ptrdiff_t>(i) + 1);
                needed[at] = false;
                for (auto& [id, next] : behind) if (next > at) ++next;
                changed = true;
            }
            for (const auto def : code[at].defs) if (def.kind == machine::RegisterKind::Virtual) behind[def.id] = at + 1;
        }
    }
    return changed;
}

// Whether the latency pass leaves the block at `index` as it is.
bool MachineLowerer::latency_skips(std::size_t index) const {
    return latency_schedules_ && !latency_blocks_.empty() &&
        (index >= latency_blocks_.size() || !latency_blocks_[index]);
}

// Whether a block has registry forms with hazard facts.
bool MachineLowerer::has_hazard_forms(const machine::Block& block) const {
    return std::any_of(
        block.instructions.begin(), block.instructions.end(),
        [&](const machine::Instruction& value) {
            if (decode_opcode(value.opcode) != Opcode::Machine) {
                return false;
            }
            const auto& form = subtarget_.target().instructions.at(
                std::get<machine::ImmediateOperand>(
                    value.operands.front()).value);
            return !form.hazard_uses.empty() ||
                   !form.hazard_writes.empty();
        });
}

bool MachineLowerer::has_hazard_forms(const machine::Function& function) const {
    return std::any_of(function.blocks.begin(), function.blocks.end(),
                       [&](const auto& block) { return has_hazard_forms(block); });
}

// The blocks whose stores keep their places. A store's pending data-cache
// write is a hazard event of such a form, so a store that moved towards
// one in its block or the next would cost NOPs.
std::vector<bool> MachineLowerer::placed_store_blocks(const machine::Function& function) const {
    std::vector<bool> result(function.blocks.size());
    for (const auto& block : function.blocks) {
        if (!has_hazard_forms(block)) continue;
        result[block.id.value] = true;
        for (const auto from : block.predecessors) result[from.value] = true;
    }
    return result;
}

// Price the extra reads when ABI lowering transfers an uncolored
// argument or return value in separate pieces.
std::vector<std::pair<machine::Register, std::uint64_t>> MachineLowerer::piece_reads(
    const machine::Instruction& instruction,
    const std::optional<ManagedSignatureLayout>& function_layout) const {
    std::vector<std::pair<machine::Register, std::uint64_t>> reads;
    const auto add = [&](const machine::Register& value,
                         std::size_t pieces) {
        if (value.kind == machine::RegisterKind::Virtual && pieces > 1) {
            reads.emplace_back(value, pieces - 1U);
        }
    };
    if (instruction.kind == machine::InstructionKind::Return) {
        if (instruction.result_composition ==
                machine::ResultComposition::None &&
            function_layout && function_layout->results.size() == 1 &&
            instruction.uses.size() == 1) {
            add(instruction.uses.front(),
                function_layout->results.front().pieces.size());
        }
        return reads;
    }
    if (instruction.kind != machine::InstructionKind::Call || instruction.fixed_arguments) return reads;
    const auto site =
        classify_call_site(hir_, subtarget_, options_, instruction);
    if (!site) return reads;
    const auto& arguments = site->second.call.arguments;
    for (std::size_t index = 0; index < arguments.size() &&
         index < instruction.call_argument_types.size();
         ++index) {
        const auto operands =
            machine::call_argument_operands(instruction, index);
        const auto* operand = operands.count == 1
            ? std::get_if<machine::RegisterOperand>(
                  &instruction.operands[operands.first])
            : nullptr;
        const auto type = instruction.call_argument_types[index];
        if (!operand || is_aggregate(hir_, type) ||
            single_register_argument(arguments[index],
                                     is_floating(hir_, type),
                                     type_bits(hir_, type),
                                     operand->value.mode.bits,
                                     subtarget_)) {
            continue;
        }
        add(operand->value, arguments[index].pieces.size() +
                                arguments[index].shadows.size());
    }
    return reads;
}

// The frame accesses that an allocation leaves, each weighted by
// `weights` of the block where it runs: a load for each read (see
// piece_reads) and a store for each definition of a value without a
// color (for a PHI, the store of its result and the load of its
// incoming value on each edge), and for each value that calls split, a
// store in each block and a load after each call that does not keep it
// in its home.
//
// Colorings are compared as without home registers: a value with one
// counts as uncolored, and the splits and stores of its home register
// count nothing, so home registers, which replace frame homes only where
// that costs less (native::color_home_registers), never change which
// coloring or schedule wins.
std::uint64_t MachineLowerer::frame_accesses(
    const machine::Function& function,
    const std::vector<std::uint64_t>& weights,
    std::span<std::uint64_t> per_block) const {
    const auto layout = own_interface_layout(function);
    const auto uncolored = [&](const machine::Register& value) {
        return value.kind == machine::RegisterKind::Virtual &&
            value.id < function.virtual_register_assignments.size() &&
            function.virtual_register_classes[value.id] !=
                machine::VirtualRegisterClass::Memory &&
            !function.virtual_register_assignments[value.id];
    };
    std::uint64_t total{};
    const auto add = [&](std::uint32_t block, std::uint64_t accesses) {
        total += accesses;
        if (!per_block.empty()) per_block[block] += accesses;
    };
    const auto stored = stored_homes(function);
    for (const auto& block : function.blocks) {
        if (block.id.value >= weights.size()) continue;
        const auto weight = weights[block.id.value];
        std::uint64_t accesses{};
        // A home that the value's definition stores needs no store at
        // a call.
        auto split = stored;
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            const auto& instruction = block.instructions[index];
            if (const auto stored_value = home_store_value(function, instruction)) {
                if (machine::home_register(function, *stored_value)) continue;
                accesses += weight;
            }
            if (decode_opcode(instruction.opcode) != Opcode::Phi) {
                for (const auto* list :
                     {&instruction.defs, &instruction.uses}) {
                    accesses += weight * static_cast<std::uint64_t>(
                        std::count_if(list->begin(), list->end(),
                                      uncolored));
                }
                for (const auto& [value, reads] :
                     piece_reads(instruction, layout)) {
                    if (uncolored(value)) accesses += weight * reads;
                }
                if (!instruction.live_across_call.empty()) {
                    const auto kept = native::kept_in_home(function, block, index);
                    for (const auto value : instruction.live_across_call) {
                        if (machine::home_register(function, value.id)) continue;
                        accesses += weight *
                            ((split.insert(value.id).second ? 1U : 0U) +
                             (kept.contains(value.id) ? 0U : 1U));
                    }
                }
                continue;
            }
            for (std::size_t operand = 0;
                 operand + 1 < instruction.operands.size(); operand += 2) {
                const auto* from = std::get_if<machine::BlockOperand>(
                    &instruction.operands[operand]);
                const auto* value = std::get_if<machine::RegisterOperand>(
                    &instruction.operands[operand + 1]);
                if (!from || from->target.value >= weights.size()) continue;
                const auto edge = weights[from->target.value];
                const auto stores = std::count_if(instruction.defs.begin(),
                                                  instruction.defs.end(), uncolored);
                const auto load = value && uncolored(value->value);
                add(from->target.value, edge * (static_cast<std::uint64_t>(stores) + load));
            }
        }
        add(block.id.value, accesses);
    }
    return total;
}

// The moves between registers that an allocation's register copies and
// PHIs whose incoming values have other colors cost, each weighted by
// `weights` of the block where it runs, by default how often it runs.
// A value without a color moves through its home (frame_accesses).
std::uint64_t MachineLowerer::weighted_moves(
    const machine::Function& function,
    const std::vector<std::uint64_t>& weights,
    const EdgeCounts* odds,
    std::span<std::uint64_t> per_block) {
    const auto color = [&](const machine::Register& value)
        -> std::optional<machine::PhysicalRegisterId> {
        if (value.kind == machine::RegisterKind::Physical) {
            return machine::PhysicalRegisterId{value.id};
        }
        if (value.id >= function.virtual_register_assignments.size()) {
            return std::nullopt;
        }
        return function.virtual_register_assignments[value.id];
    };
    const auto moves_between = [&](const machine::Register& from,
                                   const machine::Register& to) {
        const auto source = color(from);
        const auto target = color(to);
        return source && target && *source != *target;
    };
    std::uint64_t moves{};
    const auto add = [&](std::uint32_t block, std::uint64_t count) {
        moves += count;
        if (!per_block.empty()) per_block[block] += count;
    };
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (decode_opcode(instruction.opcode) == Opcode::Phi &&
                instruction.defs.size() == 1) {
                for (std::size_t index = 0;
                     index + 1 < instruction.operands.size(); index += 2) {
                    const auto* from = std::get_if<machine::BlockOperand>(
                        &instruction.operands[index]);
                    const auto* value = std::get_if<machine::RegisterOperand>(
                        &instruction.operands[index + 1]);
                    if (from && value &&
                        moves_between(value->value,
                                      instruction.defs.front()) &&
                        from->target.value < weights.size()) {
                        const auto count = weights[from->target.value];
                        add(from->target.value, odds ? apply_branch_probability(count,
                            native::edge_probability(*odds, from->target.value, block.id.value)) : count);
                    }
                }
            } else if (instruction.kind == machine::InstructionKind::Copy &&
                       instruction.defs.size() == 1 &&
                       instruction.uses.size() == 1 &&
                       moves_between(instruction.uses.front(),
                                     instruction.defs.front()) &&
                       block.id.value < weights.size()) {
                add(block.id.value, weights[block.id.value]);
            } else if (decode_opcode(instruction.opcode) == Opcode::Insert &&
                       instruction.defs.size() == 1 &&
                       instruction.uses.size() == 2 &&
                       block.id.value < weights.size() &&
                       moves_between(instruction.uses.front(),
                                     instruction.defs.front())) {
                // INS copies its base into the result first, and a result
                // in the field's register works in a scratch and moves.
                const auto result = color(instruction.defs.front());
                add(block.id.value, weights[block.id.value] *
                    (result && result == color(instruction.uses.back()) ? 2U : 1U));
            }
        }
    }
    return moves;
}

std::uint64_t MachineLowerer::weighted_moves(const machine::Function& function) {
    return weighted_moves(function, block_weights(function));
}

// The registers an allocation saves, less those that only home
// registers use, as frame_accesses compares colorings: without home
// registers. The others hold colors, are written by instructions, or
// keep the Release 6 condition.
std::size_t MachineLowerer::coloring_saves(const machine::Function& function) const {
    std::unordered_set<std::uint32_t> colors, homes;
    for (std::uint32_t id = 0; id < function.virtual_register_assignments.size(); ++id) {
        if (const auto color = function.virtual_register_assignments[id]) {
            colors.insert(save_register_identity(*color).value);
            if (color->value >= fpr_physical_base &&
                occupies_fpr_pair(subtarget_, function.virtual_registers[id].bits) &&
                !subtarget_.has_feature(Feature::Mips2)) {
                colors.insert(color->value + 1U);
            }
        } else if (const auto home = machine::home_register(function, id)) {
            homes.insert(save_register_identity(*home).value);
        }
    }
    if (homes.empty()) return function.callee_saved_registers.size();
    machine::for_each_instruction(function, [&](const machine::Instruction& value) {
        for (const auto& clobber : value.clobbers) {
            if (clobber.kind == machine::RegisterKind::Physical) {
                colors.insert(save_register_identity({clobber.id}).value);
            }
        }
    });
    if (writes_release6_condition(subtarget_, function)) {
        colors.insert(save_register_identity(release6_condition_register(subtarget_)).value);
    }
    return static_cast<std::size_t>(std::count_if(
        function.callee_saved_registers.begin(), function.callee_saved_registers.end(),
        [&](machine::PhysicalRegisterId saved) {
            return !homes.contains(saved.value) || colors.contains(saved.value);
        }));
}

// Allocates the scheduled function, and when loop constants were also
// hoisted into the headroom, the function hoisted below it, scheduled
// the same way. Hoists may not add weighted frame accesses; the moves
// and preserved registers they add must be repaid by the constants
// taken out of loops. Under a size goal they may add none of these.
bool MachineLowerer::allocate_scheduled_registers(machine::Function& function) {
    const bool changed = allocate_schedule(function);
    if (!headroom_fallback_) return changed;
    auto hoisted = std::move(function);
    function = std::move(*headroom_fallback_);
    headroom_fallback_.reset();
    (void)copy_rotations(function);
    (void)split_sign_extensions(function);
    (void)merge_tails(function);
    (void)layout_blocks(function);
    (void)select_integer_branches(function);
    (void)form_hilo_reductions(function);
    (void)schedule_instructions(function);
    (void)carry_operations(function);
    (void)split_entry_parameters(function);
    (void)allocate_schedule(function);
    const bool size =
        options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize;
    const auto accesses = [&](const machine::Function& value) {
        return frame_accesses(value, allocation_weights(value));
    };
    const auto cost = [&](const machine::Function& value) {
        const auto odds = native::estimated_edge_probabilities(value);
        return preserved_register_cycles * allocation_unit() *
                   coloring_saves(value) +
               weighted_moves(value, allocation_weights(value), &odds) +
               frame_access_cycles * accesses(value);
    };
    const bool pairs = subtarget_.has_feature(Feature::Rsp) && pair_schedule(subtarget_);
    const bool keep = pairs
        ? (stacked(function) || !stacked(hoisted)) &&
              pair_clocks(hoisted) + pair_traffic(hoisted) < pair_clocks(function) + pair_traffic(function)
        : size
        ? accesses(hoisted) <= accesses(function) &&
              coloring_saves(hoisted) <= coloring_saves(function) &&
              weighted_moves(hoisted) <= weighted_moves(function)
        : accesses(hoisted) <= accesses(function) &&
              cost(hoisted) < cost(function) + headroom_gain_;
    if (keep) function = std::move(hoisted);
    return true;
}

// The cycles of the frame accesses and moves of an allocated function
// in each block, weighted by how often it runs, by block id; a move on
// a PHI's edge counts in the predecessor.
std::vector<std::uint64_t> MachineLowerer::block_costs(
    const machine::Function& function) const {
    const auto weights = allocation_weights(function);
    std::vector<std::uint64_t> costs(weights.size());
    // Each event contributes to exactly one block. Accumulate all
    // blocks together instead of rewalking the function once per ID.
    frame_accesses(function, weights, costs);
    for (auto& cost : costs) cost *= frame_access_cycles;
    weighted_moves(function, weights, nullptr, costs);
    return costs;
}

// Whether an allocated function needs a stack. A program of the RSP that
// needs none in the order of its source, and may have none, gets none.
bool MachineLowerer::stacked(const machine::Function& function) const {
    return coloring_saves(function) || frame_accesses(function, block_weights(function));
}

// The cost of saves, frame accesses and copies beside the clocks of pairs.
std::uint64_t MachineLowerer::pair_traffic(const machine::Function& function) const {
    return frame_access_cycles * frame_accesses(function, block_weights(function)) + weighted_moves(function) +
        preserved_register_cycles * coloring_saves(function);
}

bool MachineLowerer::allocate_schedule(machine::Function& function) {
    if (!schedule_fallback_) return allocate_selected_registers(function);
    auto fallback = std::move(*schedule_fallback_);
    schedule_fallback_.reset();
    // The first-pass function, from which a latency pass over fewer
    // blocks starts again.
    const auto first = fallback;
    const auto changed_blocks = latency_changed_;
    const auto gain = latency_gain_;
    (void)split_entry_parameters(fallback);
    const bool changed = allocate_selected_registers(function);
    (void)allocate_selected_registers(fallback);
    // The latency schedules stay when they need no further frame access
    // or move, and no further preserved register beyond what the cycles
    // saved by moving a load before a store or away from a HI/LO writer
    // repay, weighted by how often their blocks run.
    const auto saves = [&](const machine::Function& value) {
        return preserved_register_cycles * coloring_saves(value);
    };
    const auto costs_more = [&](const machine::Function& value,
                                std::uint64_t repaid) {
        return frame_accesses(value, allocation_weights(value)) >
                frame_accesses(fallback, allocation_weights(fallback)) ||
            weighted_moves(value) > weighted_moves(fallback) ||
            saves(value) > saves(fallback) + repaid;
    };
    // On two pipes an order saves many cycles, which pay for a copy or two.
    // Each try leaves more registers to the allocator.
    if (subtarget_.has_feature(Feature::Rsp) && pair_schedule(subtarget_)) {
        const auto least = pair_traffic(fallback);
        const bool stackless = !stacked(fallback);
        auto best = pair_clocks(fallback) + least;
        const auto schedule = [&](const machine::Function& start) {
            function = start;
            (void)latency_pass(function);
            (void)carry_operations(function);
            (void)split_entry_parameters(function);
            (void)allocate_selected_registers(function);
        };
        // Keeps the function if it is the best so far. Where little more
        // traffic than in the order of the source remains, or after two that
        // were worse, no other need be tried.
        unsigned worse = 0;
        const auto weigh = [&] {
            const auto added = pair_traffic(function);
            const auto price = pair_clocks(function) + added;
            const bool stack = stackless && stacked(function);
            const bool better = !stack && price < best;
            worse = better ? 0 : worse + 1;
            if (better) {
                best = price;
                fallback = std::move(function);
            }
            return added > least && (stack || (added - least) * 32 > price) && worse < 2;
        };
        for (spared_colors_ = 0; weigh() && (spared_colors_ += 2) <= 8;) schedule(first);
        if (scheduled_) {
            const auto start = std::move(*scheduled_);
            const auto clocks = latency_clocks_ = std::move(scheduled_clocks_);
            scheduled_.reset();
            for (spared_colors_ = worse = 0; spared_colors_ <= 4; spared_colors_ += 2) {
                function = start;
                latency_clocks_ = clocks;
                if (!overlap_loops(function)) break;
                schedule(machine::Function(function));
                if (!weigh()) break;
            }
            pass_plans_.clear();
        }
        spared_colors_ = 0;
        function = std::move(fallback);
        return changed;
    }
    if (!costs_more(function, gain)) return changed;
    // Otherwise the blocks where they cost more take back their
    // first-pass orders, and a block that costs more without a latency
    // order of its own takes back those of its innermost loop (of the
    // blocks outside loops, when in none), so that the regions whose
    // orders cost nothing keep them; the function is scheduled and
    // allocated again from its first pass under the same rule.
    if (options_.optimize_for == OptimizationGoal::Speed &&
        changed_blocks.size() == function.blocks.size()) {
        const auto headers = native::innermost_loop_headers(first);
        const auto costs = block_costs(function);
        const auto fallback_costs = block_costs(fallback);
        auto kept = changed_blocks;
        for (std::size_t block = 0; block < kept.size(); ++block) {
            if (costs[block] <= fallback_costs[block]) continue;
            if (changed_blocks[block]) {
                kept[block] = false;
                continue;
            }
            for (std::size_t other = 0; other < kept.size(); ++other) {
                if (headers[other] == headers[block]) kept[other] = false;
            }
        }
        // Should that cost more still, the orders of the blocks
        // outside loops, which run once a call, stay alone.
        auto outside = kept;
        for (std::size_t block = 0; block < outside.size(); ++block) {
            if (headers[block]) outside[block] = false;
        }
        for (const auto* blocks : {&kept, &outside}) {
            if (*blocks == changed_blocks ||
                (blocks == &outside && outside == kept) ||
                std::find(blocks->begin(), blocks->end(), true) ==
                    blocks->end()) {
                continue;
            }
            auto mixed = first;
            (void)(!naked_ && options_.combine_addresses &&
                   share_index_scales(mixed, 1));
            (void)latency_pass(mixed, *blocks);
            const auto repaid = latency_gain_;
            (void)carry_operations(mixed);
            (void)split_entry_parameters(mixed);
            (void)allocate_selected_registers(mixed);
            if (!costs_more(mixed, repaid)) {
                function = std::move(mixed);
                return changed;
            }
        }
    }
    function = std::move(fallback);
    return changed;
}

bool MachineLowerer::schedule_regions(machine::Function& function) {
    bool changed = false;
    const auto live_out = virtual_live_out(function);
    const auto weights = block_weights(function);
    // Only speed goals read the pressure of values live through a region.
    RegionContext context;
    if (const auto* abi = managed_abi_model(
            hir_, hir_.function(function.source), subtarget_, options_)) {
        const auto clobbered = [&](std::string_view name) {
            return std::find(abi->call_clobbers.begin(),
                             abi->call_clobbers.end(),
                             name) != abi->call_clobbers.end();
        };
        for (const auto color : allocatable_gprs(function)) {
            context.volatile_colors[static_cast<std::size_t>(
                machine::VirtualRegisterClass::Integer)] +=
                clobbered(gpr_name(color));
        }
        for (const auto color : allocatable_fprs()) {
            context.volatile_colors[static_cast<std::size_t>(
                machine::VirtualRegisterClass::Floating)] +=
                clobbered(fpr_name(color));
        }
    }
    if (latency_schedules_ && subtarget_.has_feature(Feature::Rsp)) {
        // Allocation compares actual spills, copies and saved registers
        // with the fallback. Let all available colors hide latency.
        const auto colors = [&](std::size_t count) { return static_cast<unsigned>(count - std::min(count, spared_colors_)); };
        context.volatile_colors[static_cast<unsigned>(machine::VirtualRegisterClass::Integer)] =
            colors(allocatable_gprs(function).size());
        floating_scratch_channels_ = floating_scratch_channels(function);
        context.volatile_colors[static_cast<unsigned>(machine::VirtualRegisterClass::Floating)] =
            colors(allocatable_fprs().size());
        floating_scratch_channels_ = 0;
    }
    const auto bank_of = [&](std::uint32_t id) -> std::optional<std::size_t> {
        if (id >= function.virtual_register_classes.size() ||
            function.virtual_register_classes[id] ==
                machine::VirtualRegisterClass::Memory) {
            return std::nullopt;
        }
        return static_cast<std::size_t>(function.virtual_register_classes[id]);
    };
    // A PHI's block reaches the block that defines one of its incoming
    // values, so it reaches that block back, and the value updates the
    // PHI around a loop, exactly when the two blocks share a strongly
    // connected component. For each value, the components of the blocks
    // whose PHIs it enters, with those PHIs, in block order; like the
    // register classes that schedule_region reads, they come from the
    // function being lowered.
    const auto component = strongly_connected_components(
        current_.blocks.size(),
        [&](std::uint32_t block) -> const std::vector<machine::BlockId>& {
            return current_.blocks[block].successors;
        });
    std::unordered_map<std::uint32_t,
                       std::vector<std::pair<std::uint32_t, std::uint32_t>>>
        phi_entries;
    // The component of each PHI's block, by the PHI's value.
    std::unordered_map<std::uint32_t, std::uint32_t> phi_components;
    for (const auto& block : current_.blocks) {
        if (block.instructions.empty() ||
            decode_opcode(block.instructions.front().opcode) != Opcode::Phi) {
            continue;
        }
        for (const auto& phi : block.instructions) {
            if (decode_opcode(phi.opcode) != Opcode::Phi ||
                phi.defs.size() != 1 ||
                phi.defs.front().kind != machine::RegisterKind::Virtual) {
                continue;
            }
            phi_components.emplace(phi.defs.front().id,
                                   component[block.id.value]);
            for (std::size_t operand = 0;
                 operand + 1 < phi.operands.size(); operand += 2) {
                const auto* edge = std::get_if<machine::BlockOperand>(
                    &phi.operands[operand]);
                const auto* source = std::get_if<machine::RegisterOperand>(
                    &phi.operands[operand + 1]);
                if (edge && source &&
                    source->value.kind == machine::RegisterKind::Virtual) {
                    phi_entries[source->value.id].push_back(
                        {component[block.id.value], phi.defs.front().id});
                }
            }
        }
    }
    // The loop PHIs that each loop PHI feeds: those of its component
    // that it enters, or that a value computed from it enters.
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> feeds;
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            const bool phi = decode_opcode(instruction.opcode) == Opcode::Phi;
            for (const auto& value : instruction.defs) {
                if (value.kind != machine::RegisterKind::Virtual) continue;
                const auto entered = phi_entries.find(value.id);
                if (entered == phi_entries.end()) continue;
                const auto feed = [&](std::uint32_t from) {
                    const auto found = phi_components.find(from);
                    if (found == phi_components.end()) return;
                    for (const auto& [entry, target] : entered->second) {
                        if (entry == found->second) feeds[from].push_back(target);
                    }
                };
                if (phi) {
                    feed(value.id);
                    continue;
                }
                for (const auto& use : instruction.uses) {
                    if (use.kind == machine::RegisterKind::Virtual) feed(use.id);
                }
            }
        }
    }
    // Whether a loop PHI feeds another, through any number of PHIs.
    const auto feeds_back = [&](std::uint32_t from, std::uint32_t to) {
        std::unordered_set<std::uint32_t> seen{from};
        std::vector<std::uint32_t> pending{from};
        while (!pending.empty()) {
            const auto phi = pending.back();
            pending.pop_back();
            if (phi == to) return true;
            const auto found = feeds.find(phi);
            if (found == feeds.end()) continue;
            for (const auto next : found->second) {
                if (seen.insert(next).second) pending.push_back(next);
            }
        }
        return false;
    };
    // Outside the latency pass, a later instruction of a region's block
    // or an instruction of another block reads a value after the region:
    // the block that reads each value, or `several`, and the block in
    // whose remainder the walk below last saw it read.
    constexpr auto none = std::numeric_limits<std::uint32_t>::max();
    constexpr auto several = none - 1;
    std::vector<std::uint32_t> reader;
    std::vector<std::uint32_t> read_later;
    if (!latency_schedules_) {
        reader.assign(function.virtual_registers.size(), none);
        read_later.assign(reader.size(), none);
        for (const auto& block : function.blocks) {
            for (const auto& instruction : block.instructions) {
                for (const auto& use : instruction.uses) {
                    if (use.kind != machine::RegisterKind::Virtual ||
                        use.id >= reader.size()) {
                        continue;
                    }
                    auto& found = reader[use.id];
                    found = found == none || found == block.id.value
                        ? block.id.value : several;
                }
            }
        }
    }
    std::vector<unsigned> units;
    std::vector<Carry> carries;
    if (latency_schedules_ && subtarget_.has_feature(Feature::Rsp)) {
        units = units_on_entry(function);
        carries = carry_on_entry(function);
    }
    for (auto& block : function.blocks) {
        if (latency_skips(static_cast<std::size_t>(
                &block - function.blocks.data()))) {
            continue;
        }
        if (latency_schedules_) ordered_stores_ = !placed_stores_[block.id.value];
        std::vector<std::pair<std::size_t, std::size_t>> regions;
        std::size_t begin{};
        while (begin < block.instructions.size()) {
            if (scheduling_barrier(block.instructions[begin])) {
                ++begin;
                continue;
            }
            auto end = begin + 1;
            while (end < block.instructions.size() &&
                   !scheduling_barrier(block.instructions[end])) {
                ++end;
            }
            regions.push_back({begin, end});
            begin = end;
        }
        // Live values after each region, from the block's end backward.
        std::vector<RegionContext> region_context(regions.size(), context);
        auto live = live_out[block.id.value];
        auto at = block.instructions.size();
        for (std::size_t region = regions.size(); region-- > 0;) {
            const auto [first, last] = regions[region];
            for (; at > last; --at) {
                const auto& instruction = block.instructions[at - 1];
                for (const auto& definition : instruction.defs) {
                    if (definition.kind == machine::RegisterKind::Virtual) {
                        live.erase(definition.id);
                    }
                }
                for (const auto& use : instruction.uses) {
                    if (use.kind == machine::RegisterKind::Virtual &&
                        use.id < read_later.size()) {
                        read_later[use.id] = block.id.value;
                    }
                }
                if (decode_opcode(instruction.opcode) == Opcode::Phi) continue;
                for (const auto& use : instruction.uses) {
                    if (use.kind == machine::RegisterKind::Virtual) {
                        live.insert(use.id);
                    }
                }
            }
            std::unordered_set<std::uint32_t> touched;
            for (auto index = first; index < last; ++index) {
                for (const auto* list : {&block.instructions[index].defs,
                                         &block.instructions[index].uses}) {
                    for (const auto& value : *list) {
                        if (value.kind == machine::RegisterKind::Virtual) {
                            touched.insert(value.id);
                        }
                    }
                }
            }
            auto& facts = region_context[region];
            if (latency_schedules_ && subtarget_.has_feature(Feature::Rsp)) {
                facts.units_after = units_needed(units, block, last);
                if (carry_behind(std::span(block.instructions).first(first), carries[block.id.value]) == Carry::Clear)
                    facts.clear_before = rsp_carry;
                if (const auto* head = pass_head(function, block))
                    for (const auto& phi : head->instructions) {
                        if (!phi_instruction(phi)) break;
                        for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2)
                            if (std::get<machine::BlockOperand>(phi.operands[i]).target == block.id)
                                if (const auto* from = std::get_if<machine::RegisterOperand>(&phi.operands[i + 1]))
                                    facts.carried.emplace(phi.defs.front().id, from->value.id);
                    }
            }
            for (const auto id : live) {
                if (touched.contains(id)) continue;
                if (const auto bank = bank_of(id)) ++facts.through[*bank];
            }
            for (const auto id : touched) {
                const bool read = latency_schedules_
                    ? live.contains(id)
                    : id < reader.size() &&
                          (read_later[id] == block.id.value ||
                           (reader[id] != none &&
                            reader[id] != block.id.value));
                if (read) facts.read_after.push_back(id);
            }
            if (block.id.value >= current_.blocks.size()) continue;
            for (auto index = first; index < last; ++index) {
                const auto& instruction = block.instructions[index];
                for (const auto& value : instruction.defs) {
                    if (value.kind != machine::RegisterKind::Virtual) {
                        continue;
                    }
                    const auto found = phi_entries.find(value.id);
                    if (found == phi_entries.end()) continue;
                    const auto add = [&](std::uint32_t phi) {
                        const auto [first_entry, last_entry] =
                            facts.phi_updates.equal_range(value.id);
                        if (std::none_of(first_entry, last_entry,
                                         [&](const auto& entry) {
                                             return entry.second == phi;
                                         })) {
                            facts.phi_updates.emplace(value.id, phi);
                        }
                    };
                    std::vector<std::uint32_t> entered;
                    for (const auto& [entry, phi] : found->second) {
                        if (entry == component[block.id.value]) {
                            add(phi);
                            entered.push_back(phi);
                        }
                    }
                    // An update also takes the place of a loop PHI it
                    // reads that the PHIs it enters feed back, as the
                    // next value of one variable around the loop.
                    for (const auto& use : instruction.uses) {
                        if (use.kind != machine::RegisterKind::Virtual ||
                            !phi_components.contains(use.id)) {
                            continue;
                        }
                        if (std::any_of(entered.begin(), entered.end(),
                                        [&](std::uint32_t phi) {
                                            return feeds_back(phi, use.id);
                                        })) {
                            add(use.id);
                        }
                    }
                }
            }
        }
        region_weight_ = block.id.value < weights.size()
            ? weights[block.id.value] : 1U;
        for (std::size_t region = 0; region < regions.size(); ++region) {
            changed = schedule_region(block.instructions,
                                      regions[region].first,
                                      regions[region].second, block.id,
                                      region_context[region]) ||
                changed;
        }
    }
    return changed;
}

} // namespace detail

} // namespace cross::mips
