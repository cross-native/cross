// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/function_plan.hpp"

#include "backend/native/partition.hpp"

namespace cross::mips::detail {

// -freorder-blocks-and-partition. A part reaches the other by `j`, which
// names only the 256 MB region it runs in, so position-independent
// code and code that calls far keeps its functions whole.
void FunctionPlanner::partition_function(machine::Function& function) {
    if (!options_.reorder_blocks_and_partition || pic_ != PicModel::None ||
        far_calls()) {
        return;
    }
    native::PartitionPolicy policy;
    policy.jump_size = 2;
    policy.is_phi = phi_instruction;
    policy.emits_nothing = [&](const machine::Instruction& value) { return no_output_prefix(function, value); };
    // A REL object's HI16, as o32 writes them, takes the low half of its
    // addend from a LO16 against the same symbol in its section; every
    // MIPS ABI keeps the pairs. A `lui` of a high part kept in a register
    // is the first half, and the loads and stores that add the low part
    // the second; a high part formed again at each use has its `lui`
    // there.
    policy.second_half = low_part_symbol;
    if (!native::may_partition(function, hir_.function(function.source))) return;
    policy.stays = [&](machine::BlockId id) {
        if (labeled_block(function, id)) return true;
        const auto& block = function.blocks[id.value];
        if (block.predecessors.size() < 2) return false;
        const auto* result = result_copy(block);
        // A shared return whose only word fills the jump's delay slot
        // costs less here than two new cross-section branches.
        return result && single_delay_slot_instruction(function, *result) &&
            std::ranges::all_of(std::span(block.instructions).first(block.instructions.size() - 2),
                [&](const auto& op) { return frame_schedule_silent(function, op); });
    };
    policy.first_half = [&](const machine::Instruction& value)
        -> const machine::SymbolOperand* {
        return decode_opcode(value.opcode) == Opcode::GlobalHigh &&
                value.defs.size() == 1 && value.operands.size() == 1 &&
                !formed_value(function, value.defs.front())
            ? std::get_if<machine::SymbolOperand>(&value.operands.front())
            : nullptr;
    };
    (void)native::partition_cold_blocks(function, policy);
}

// Records where each block of the function's layout stands in it, and
// the places of the blocks that the emitted layout keeps: reachable
// ones that it does not omit. The emitter keeps them current as it
// moves blocks (place_jump_targets) and omits them (skip_layout).
void FunctionPlanner::index_layout(const machine::Function& function) {
    plan_.layout_positions.assign(function.blocks.size(), function.layout.size());
    plan_.kept_layout.clear();
    for (std::size_t at = 0; at < function.layout.size(); ++at) {
        const auto* block = find_block(function, function.layout[at]);
        if (!block) continue;
        plan_.layout_positions[block->id.value] = at;
        if (block->reachable && !plan_.skipped_layout.contains(block->id.value)) {
            plan_.kept_layout.insert(at);
        }
    }
}

// Omits a block from the emitted layout, or keeps it again.
void FunctionPlanner::skip_layout(const machine::Function& function, machine::BlockId block,
                 bool skipped) {
    if (skipped ? !plan_.skipped_layout.insert(block.value).second
                : plan_.skipped_layout.erase(block.value) == 0) {
        return;
    }
    const auto at = layout_position(function, block);
    if (at == function.layout.end() || !find_block(function, block)->reachable) {
        return;
    }
    const auto place = static_cast<std::size_t>(at - function.layout.begin());
    if (skipped) {
        plan_.kept_layout.erase(place);
    } else {
        plan_.kept_layout.insert(place);
    }
}

// A block's place in the function's layout, or the layout's end.
std::vector<machine::BlockId>::const_iterator FunctionPlanner::layout_position(
    const machine::Function& function, machine::BlockId block) const {
    return block.value < plan_.layout_positions.size()
        ? function.layout.begin() +
              static_cast<std::ptrdiff_t>(plan_.layout_positions[block.value])
        : function.layout.end();
}

// Neighbors in the emitted layout, which omits dead and skipped blocks;
// the hot and cold parts of a split function have none in the other.
std::optional<machine::BlockId> FunctionPlanner::layout_successor(
    const machine::Function& function,
    machine::BlockId block) const {
    const auto found = layout_position(function, block);
    if (found == function.layout.end()) return std::nullopt;
    const auto next = plan_.kept_layout.upper_bound(
        static_cast<std::size_t>(found - function.layout.begin()));
    if (next == plan_.kept_layout.end() ||
        find_block(function, function.layout[*next])->cold !=
            find_block(function, block)->cold) {
        return std::nullopt;
    }
    return function.layout[*next];
}

std::optional<machine::BlockId> FunctionPlanner::layout_predecessor(
    const machine::Function& function,
    machine::BlockId block) const {
    const auto found = layout_position(function, block);
    if (found == function.layout.end()) return std::nullopt;
    auto previous = plan_.kept_layout.lower_bound(
        static_cast<std::size_t>(found - function.layout.begin()));
    if (previous == plan_.kept_layout.begin()) return std::nullopt;
    --previous;
    if (find_block(function, function.layout[*previous])->cold !=
        find_block(function, block)->cold) {
        return std::nullopt;
    }
    return function.layout[*previous];
}

bool FunctionPlanner::last_in_layout(const machine::Function& function,
                    machine::BlockId block) const {
    return layout_position(function, block) != function.layout.end() &&
        !plan_.skipped_layout.contains(block.value) &&
        !layout_successor(function, block);
}

// A single move on the taken edge can be issued in the annulled
// branch slot, with control resuming directly at its destination.
bool FunctionPlanner::move_bridge(const machine::Function& function, machine::BlockId from,
                 machine::BlockId to) const {
    const auto* block = find_block(function, to);
    if (!block || block->predecessors.size() != 1 ||
        block->cold != find_block(function, from)->cold ||
        block->instructions.size() != 2 ||
        block->instructions.back().kind != machine::InstructionKind::Branch) return false;
    const auto op = decode_opcode(block->instructions.front().opcode);
    return op == Opcode::MoveGpr || op == Opcode::MovS || op == Opcode::MovD;
}

bool FunctionPlanner::forwardable_arm(const machine::Function& function, machine::BlockId to) const {
    const auto* block = find_block(function, to);
    if (!block || block->instructions.size() != 2 ||
        block->instructions.back().kind != machine::InstructionKind::Branch) return false;
    return single_delay_slot_instruction(function, block->instructions.front());
}

PhysicalSet FunctionPlanner::expansion_temporaries(const machine::Function& function) {
    PhysicalSet result{std::uint64_t{0x3f} << fpr_physical_base};
    result.set(1);
    for (unsigned slot = 0; slot < 4; ++slot) result.set(staging_gpr(function, slot).value);
    return result;
}

bool FunctionPlanner::names_temporary(const machine::Function& function, const machine::Instruction& instruction) {
    const auto temporaries = expansion_temporaries(function);
    const auto named = [&](const auto& registers) {
        return std::ranges::any_of(registers, [&](machine::Register reg) {
            return reg.kind == machine::RegisterKind::Physical && reg.id < temporaries.size() &&
                temporaries.test(reg.id);
        });
    };
    return named(instruction.defs) || named(instruction.uses);
}

bool FunctionPlanner::may_take_temporaries(const machine::Function& function,
                                           const machine::Instruction& instruction) const {
    if (const auto& frame = instruction.frame_effect)
        return !std::in_range<std::int16_t>(frame->stack_delta) ||
            std::ranges::any_of(frame->transfers, [](const auto& transfer) { return !std::in_range<std::int16_t>(transfer.offset); });
    return !no_output_prefix(function, instruction) && !single_delay_slot_instruction(function, instruction) &&
        !slot_store(function, instruction);
}

// Whether `instructions[candidate]` may run before the operations from
// `first` up to it: it reads no register they write and writes none
// they read or write, a load passes nothing that may trap, and removing
// it leaves any required hazard separation in place.
bool FunctionPlanner::may_lead(const machine::Function& function,
              const std::vector<machine::Instruction>& instructions,
              std::size_t first, std::size_t candidate, bool speculative) const {
    const auto registers = [&](const std::vector<machine::Register>& list) {
        PhysicalSet result;
        for (const auto& value : list) {
            result |= physical_registers(function, value);
        }
        return result;
    };
    const auto& value = instructions[candidate];
    const auto opcode = decode_opcode(value.opcode);
    const bool multiply = speculative &&
        (opcode == Opcode::MulStart || opcode == Opcode::MultuStart);
    if (hilo_access(function, value) && !multiply) {
        return false;
    }
    const auto silent = [&](const machine::Instruction& op) {
        return (speculative || op.opcode == Opcode::Reinterpret) && no_output_prefix(function, op);
    };
    if (candidate > first && candidate + 1 < instructions.size()) {
        auto before = candidate - 1;
        auto after = candidate + 1;
        while (before > first && silent(instructions[before])) --before;
        while (after + 1 < instructions.size() && silent(instructions[after])) ++after;
        // A split writer doesn't open the MFHI/MFLO exclusion window.
        const bool after_writer = speculative &&
            split_hilo_start(decode_opcode(instructions[before].opcode)) &&
            !hilo_access(function, instructions[after]);
        if (!after_writer && separates_hazard(function, instructions[before], instructions[after])) {
            return false;
        }
    }
    const auto reads = registers(value.uses);
    auto writes = registers(value.defs);
    if (speculative || opcode == Opcode::Machine) writes |= registers(value.clobbers);
    // An expansion can overwrite the low floating temporaries without
    // naming them in Machine IR. A frame result can also write the
    // very slot from which a prospective donor reloads.
    PhysicalSet scratches{std::uint64_t{0x3f} << fpr_physical_base};
    scratches.set(1);
    const bool touches_scratch = ((reads | writes) & scratches).any() || names_temporary(function, value);
    for (auto passed = first; passed < candidate; ++passed) {
        const auto& other = instructions[passed];
        if (silent(other)) continue;
        const auto other_writes =
            registers(other.defs) | registers(other.clobbers);
        // The fixed adjustment has explicit register effects. Saves
        // and multiword frame sequences delimit the search.
        const bool fixed_adjust = speculative && other.opcode == Opcode::FrameAdjust &&
            std::in_range<std::int16_t>(other.frame_effect->stack_delta) &&
            !value.may_load && opcode != Opcode::StackAddress;
        const bool one_word_store = speculative && !value.may_load &&
            (other.opcode == Opcode::PointerStore || other.opcode == Opcode::FpointerStore) &&
            slot_store(function, other);
        if ((other.kind != machine::InstructionKind::Target &&
             other.kind != machine::InstructionKind::Copy) ||
            ((other.has_side_effects || other.may_store) && !fixed_adjust && !one_word_store) ||
            other.patch ||
            (multiply && hilo_access(function, other)) ||
            (touches_scratch && !fixed_adjust && !one_word_store &&
             !single_delay_slot_instruction(function, other)) ||
            (value.may_load && std::ranges::any_of(other.defs, [&](auto def) {
                return def.kind == machine::RegisterKind::Virtual &&
                    !machine::storage_register(function, def.id);
            })) ||
            (value.may_load && trap_only(other)) ||
            (reads & other_writes).any() ||
            (writes & (other_writes | registers(other.uses))).any()) {
            return false;
        }
    }
    return true;
}

bool FunctionPlanner::profitable_edge_fill(const machine::Function& function,
                          const machine::Block& source, machine::BlockId edge,
                          const machine::Block& target, std::size_t candidate,
                          bool require_saving) const {
    if (options_.optimize_for != OptimizationGoal::Speed) return true;
    const auto& instructions = target.instructions;
    const auto cost = [&](bool fill) {
        LoadTiming timing(subtarget_, function);
        timing.issue(fill ? &instructions[candidate] : nullptr, require_saving);
        for (std::size_t i = 0; i < instructions.size(); ++i) {
            if ((!fill || i != candidate) && !no_output_prefix(function, instructions[i]))
                timing.issue(&instructions[i], require_saving);
        }
        return require_saving ? timing.cycles() : timing.stalls();
    };
    if (require_saving) return cost(true) < cost(false);
    return edge_probability(plan_.profile_edges, source, edge) *
        (static_cast<double>(cost(true)) - cost(false)) <= 1;
}

void FunctionPlanner::lead_branch_targets(machine::Function& function) {
    if (!options_.delayed_branch || !selects_branch_likely()) return;
    std::vector<bool> led(function.blocks.size());
    for (const auto& source : function.blocks) {
        if (source.instructions.empty()) continue;
        const auto& branch = source.instructions.back();
        if ((branch.kind != machine::InstructionKind::ConditionalBranch &&
             branch.kind != machine::InstructionKind::Branch) ||
            scan_local_slot(function, source)) {
            continue;
        }
        const auto next = layout_successor(function, source.id);
        for (const auto& operand : branch.operands) {
            const auto* target = std::get_if<machine::BlockOperand>(&operand);
            if (!target || target->target == next ||
                target->target.value >= function.blocks.size() ||
                led[target->target.value] ||
                function.blocks[target->target.value].id != target->target ||
                function.frame.begins_at(target->target)) {
                continue;
            }
            led[target->target.value] = true;
            auto& instructions =
                function.blocks[target->target.value].instructions;
            std::size_t first = 0;
            while (first + 1 < instructions.size() &&
                   no_output_prefix(function, instructions[first])) {
                ++first;
            }
            if (first + 2 >= instructions.size() ||
                single_delay_slot_instruction(function,
                                              instructions[first]) ||
                slot_store(function, instructions[first])) {
                continue;
            }
            for (auto candidate = first + 1;
                 candidate + 1 < instructions.size(); ++candidate) {
                if (!single_delay_slot_instruction(
                        function, instructions[candidate]) ||
                    !may_lead(function, instructions, first, candidate) ||
                    !profitable_edge_fill(function, source, target->target,
                                          function.blocks[target->target.value], candidate)) {
                    continue;
                }
                auto moved = std::move(instructions[candidate]);
                // One word needs no scratch. The clobbers of a longer
                // expansion would end registers that the passed operations
                // still read.
                if (moved.opcode != Opcode::Machine) moved.clobbers.clear();
                instructions.erase(instructions.begin() +
                                   static_cast<std::ptrdiff_t>(candidate));
                instructions.insert(instructions.begin() +
                                        static_cast<std::ptrdiff_t>(first),
                                    std::move(moved));
                break;
            }
        }
    }
}

// A block that jumps to a block nothing falls into takes the chain of
// blocks that block heads, each falling into the next, right after it,
// so it no longer jumps. Skipped blocks leave such heads: a latch that
// its header's branch-likely slot absorbs keeps the place before the
// header that the layout gave it. No fallthrough is lost, since the
// chain's last block and the jumping block both end in a transfer.
bool FunctionPlanner::place_jump_targets(machine::Function& function, const SlotPlanning& slots) {
    if (!options_.reorder_blocks) return false;
    // Whether `block` ends with a branch that may fall into `next`.
    const auto falls_into = [&](machine::BlockId block,
                                machine::BlockId next) {
        const auto* value = find_block(function, block);
        if (!value || value->instructions.empty()) return false;
        const auto& last = value->instructions.back();
        return (last.kind == machine::InstructionKind::Branch ||
                last.kind == machine::InstructionKind::ConditionalBranch) &&
            std::any_of(last.operands.begin(), last.operands.end(),
                        [&](const machine::Operand& operand) {
                            const auto* target =
                                std::get_if<machine::BlockOperand>(
                                    &operand);
                            return target && target->target == next;
                        });
    };
    const auto jump_target = [&](const machine::Block& block) -> std::optional<machine::BlockId> {
        using Kind = machine::InstructionKind;
        const auto& jump = block.instructions.back();
        if (jump.kind == Kind::Branch && !jump.operands.empty()) {
            if (const auto* to = std::get_if<machine::BlockOperand>(&jump.operands.front()))
                return to->target;
        }
        if (jump.kind != Kind::ConditionalBranch || jump.condition_predicate == Opcode::Machine ||
            jump.delay_slot || jump.operands.size() < 3 || !selects_branch_likely() ||
            options_.optimize_for != OptimizationGoal::Speed) return {};
        const auto yes = std::get<machine::BlockOperand>(jump.operands[1]).target;
        const auto no = std::get<machine::BlockOperand>(jump.operands[2]).target;
        const auto next = layout_successor(function, block.id);
        if (yes == no || edge_has_phi_copies(function, block.id, yes) ||
            edge_has_phi_copies(function, block.id, no)) return {};
        if (next == yes || next == no) {
            // A jump into the cold section is necessary on either layout.
            // Put it after the test if reversing the test lets the hot
            // edge fill an otherwise empty slot with a taken-only word.
            const auto other = *next == yes ? no : yes;
            const auto& bridge = function.blocks[other.value];
            if (block.cold || bridge.instructions.size() != 1 ||
                bridge.instructions.front().kind != Kind::Branch ||
                bridge.successors.size() != 1 || !function.blocks[bridge.successors.front().value].cold ||
                bridge.predecessors.size() != 1 || !options_.delayed_branch ||
                slots.preceding.contains(block.id.value) || slots.fallthrough.contains(block.id.value) ||
                slots.edges.contains(edge_key(block.id, other)) || plan_.unfilled_slots.contains(block.id.value) ||
                scan_local_slot(function, block)) return {};
            const auto& hot = function.blocks[next->value];
            if (function.frame.begins_at(*next) || hot.predecessors.size() != 1) return {};
            const auto first = std::ranges::find_if_not(hot.instructions,
                [&](const auto& op) { return no_output_prefix(function, op); });
            if (first == hot.instructions.end() || first->kind != Kind::Target ||
                !(single_delay_slot_instruction(function, *first) || slot_store(function, *first))) return {};
            const auto donor = static_cast<std::size_t>(first - hot.instructions.begin());
            if (const auto own = scan_local_slot(function, hot); own && own->candidate == donor) return {};
            if (!profitable_edge_fill(function, block, *next, hot, donor, true)) return {};
            return other;
        }
        const auto primary = slots.edges.find(edge_key(block.id, yes));
        const auto secondary = slots.edges.find(edge_key(block.id, no));
        if (primary == slots.edges.end() ||
            (secondary != slots.edges.end() && secondary->second.forward)) return {};
        // A preferred fallthrough can already belong to another chain.
        // The false path then pays for an annul and a jump with its own
        // slot. Credit only the jump words left after returning its donor,
        // and allow for losing the entire likely fill when replanning.
        const auto& offer = primary->second;
        const bool forwards = offer.forward && layout_successor(function, offer.successor) != offer.forward;
        const auto probability = edge_probability(plan_.profile_edges, block, no);
        const auto saved = secondary == slots.edges.end() ? 2 : 1;
        if (probability * saved > (1 - probability) * (forwards ? 2 : 1)) return no;
        return {};
    };
    bool changed = false;
    for (bool moved = true; moved;) {
        moved = false;
        for (const auto source : function.layout) {
            const auto* block = find_block(function, source);
            if (!block || plan_.skipped_layout.contains(source.value) ||
                labeled_block(function, source) ||
                block->instructions.empty()) {
                continue;
            }
            const auto to = jump_target(*block);
            if (!to) continue;
            const auto target = *to;
            const auto before = layout_predecessor(function, target);
            if (target == source || target == function.entry ||
                find_block(function, target)->cold != block->cold ||
                plan_.skipped_layout.contains(target.value) ||
                layout_successor(function, source) == target ||
                (before && falls_into(*before, target))) {
                continue;
            }
            std::vector<machine::BlockId> chain{target};
            while (const auto next =
                       layout_successor(function, chain.back())) {
                if (!falls_into(chain.back(), *next)) break;
                chain.push_back(*next);
            }
            const auto* last = find_block(function, chain.back());
            if (!last || last->instructions.empty() ||
                last->instructions.back().kind ==
                    machine::InstructionKind::Return ||
                std::any_of(chain.begin(), chain.end(),
                            [&](machine::BlockId id) {
                                return id == source ||
                                    labeled_block(function, id);
                            })) {
                continue;
            }
            // The chain's layout run, skipped blocks among it included,
            // moves after the jumping block.
            const auto first = std::find(function.layout.begin(),
                                         function.layout.end(), target);
            const auto end = std::find(first, function.layout.end(),
                                       chain.back()) + 1;
            std::vector<machine::BlockId> run(first, end);
            function.layout.erase(first, end);
            const auto at = std::find(function.layout.begin(),
                                      function.layout.end(), source);
            function.layout.insert(at + 1, run.begin(), run.end());
            index_layout(function);
            moved = true;
            changed = true;
            break;
        }
    }
    return changed;
}

// Blocks are numbered by their place in the function.
const machine::Block* FunctionPlanner::find_block(const machine::Function& function,
                                        machine::BlockId id) {
    return id.value < function.blocks.size() ? &function.blocks[id.value]
                                             : nullptr;
}

bool FunctionPlanner::labeled_block(const machine::Function& function,
                   machine::BlockId id) const {
    return std::any_of(function.labels.begin(), function.labels.end(),
                       [&](const machine::Function::LocalLabel& label) {
                           return label.block == id;
                       });
}

// Instructions that emit no code, including copies allocation coalesced.
bool FunctionPlanner::no_output_prefix(const machine::Function& function,
                      const machine::Instruction& value) const {
    if (in_frame_region(value, machine::FrameRegion::Entry)) return true;
    const auto opcode = decode_opcode(value.opcode);
    if (value.kind == machine::InstructionKind::Target &&
        (opcode == Opcode::Phi || opcode == Opcode::LifetimeStart ||
         opcode == Opcode::LifetimeEnd || opcode == Opcode::IntrinsicNoop)) {
        return true;
    }
    if (value.has_side_effects || value.patch || value.may_load ||
        value.may_store || !value.clobbers.empty()) return false;
    // A coalesced view emits no word even when its width changes.
    if (value.kind == machine::InstructionKind::Target && opcode == Opcode::Reinterpret)
        return emits_nothing(function, value);
    if (options_.optimize_for != OptimizationGoal::Speed ||
        value.kind != machine::InstructionKind::Copy ||
        value.defs.size() != 1 || value.uses.size() != 1) return false;
    const auto destination = value.defs.front();
    const auto source = value.uses.front();
    return destination.mode == source.mode &&
        ((assigned_gpr(function, destination) && assigned_gpr(function, source)) ||
         (assigned_fpr(function, destination) && assigned_fpr(function, source))) &&
        same_physical_assignment(function, destination, source);
}

// The target of `block`'s unconditional branch when the instructions
// from `first` on emit nothing else and the branch carries no PHI
// copies, so a jump straight to that target skips nothing.
std::optional<machine::BlockId> FunctionPlanner::branch_after(
    const machine::Function& function, const machine::Block& block,
    std::size_t first) const {
    if (block.instructions.empty() || block.id == function.entry ||
        function.frame.begins_at(block.id) ||
        labeled_block(function, block.id)) {
        return std::nullopt;
    }
    const auto& terminator = block.instructions.back();
    const auto* target =
        terminator.kind == machine::InstructionKind::Branch &&
                terminator.operands.size() == 1
            ? std::get_if<machine::BlockOperand>(
                  &terminator.operands.front())
            : nullptr;
    if (!target || target->target == block.id ||
        target->target == function.entry ||
        plan_.framed[block.id.value] != plan_.framed[target->target.value] ||
        find_block(function, target->target)->cold != block.cold ||
        edge_has_phi_copies(function, block.id, target->target)) {
        return std::nullopt;
    }
    for (std::size_t index = first; index + 1 < block.instructions.size();
         ++index) {
        if (!no_output_prefix(function, block.instructions[index])) {
            return std::nullopt;
        }
    }
    return target->target;
}

// The first block with code that a branch to `target` reaches: empty
// blocks pass control on to their successors.
machine::BlockId FunctionPlanner::threaded_target(const machine::Function& function,
                                 machine::BlockId target) const {
    std::unordered_set<std::uint32_t> visited;
    while (visited.insert(target.value).second) {
        const auto* block = find_block(function, target);
        const auto next = block ? branch_after(function, *block, 0)
                                : std::nullopt;
        if (!next) break;
        target = *next;
    }
    return target;
}

// Whether a block emits no code and only falls into its layout
// successor, so that control reaching its label reaches the successor.
std::optional<machine::BlockId> FunctionPlanner::falls_into_successor(
    const machine::Function& function, const BlockTransfers& layout,
    machine::BlockId id) const {
    const auto* block = find_block(function, id);
    const auto next = block ? branch_after(function, *block, 0)
                            : std::nullopt;
    if (!next || layout_successor(function, id) != *next ||
        layout.block(id).forwarded_or_returned ||
        layout.block(*next).forwarded_or_returned ||
        layout.block(id).filled_from_neighbor ||
        inlined_return(function, id, *next, false)) {
        return std::nullopt;
    }
    return next;
}

// Whether control that leaves `block` at its end reaches `target`
// without code between them: the blocks laid out between only fall
// into the next.
bool FunctionPlanner::falls_through_to(const machine::Function& function,
                      const BlockTransfers& layout, machine::BlockId block,
                      machine::BlockId target) const {
    auto next = layout_successor(function, block);
    for (std::size_t step = 0; next && *next != target &&
                               step < function.blocks.size();
         ++step) {
        next = falls_into_successor(function, layout, *next);
    }
    return next && *next == target && !layout.block(target).forwarded_or_returned;
}

} // namespace cross::mips::detail
