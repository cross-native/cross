// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/function_plan.hpp"

#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"

#include <limits>

namespace cross::mips::detail {

// Whether a constant comes from a literal pool, as its emission
// decides: by size under size goals, and for an FR=0 double in FPRs
// whose words pass through memory.
bool FunctionPlanner::loads_literal(const machine::Function& function,
                   const machine::Instruction& value) const {
    if (value.defs.empty()) return false;
    const auto target = value.defs.front();
    const auto* immediate = std::get_if<machine::ImmediateOperand>(&value.operands.front());
    if (!immediate) return false;
    if (value.opcode != Opcode::Fconstant) {
        return prefer_integer_literal(options_, hir_.address_bits, *immediate);
    }
    const auto pair_fpr = doubleword_transfer(target) ? assigned_fpr(function, target)
                                                    : std::nullopt;
    if (pair_fpr && immediate->value == 0) return false;
    if (doubleword_transfer(target) &&
        !(pair_fpr && (prefer_float_literal(options_, subtarget_, hir_.address_bits, *immediate) ||
                       fpr_words_through_memory(subtarget_)))) {
        return false;
    }
    const auto destination = assigned_fpr(function, target);
    if (destination && immediate->value == 0 && immediate->high == 0) return false;
    return destination && (prefer_float_literal(options_, subtarget_, hir_.address_bits, *immediate) || pair_fpr);
}

// The allocated scheduler can advance a producer before one independent
// operation, leaving the consumer and its delay slot at the exit. The
// slot scan uses the same search to reserve that operation before binding.
bool FunctionPlanner::can_hide_condition_latency(const machine::Function& function,
                                const machine::Instruction& compare) const {
    return options_.schedule_insns2 && compare.uses.size() == 2 &&
        condition_latency(subtarget_, compare) > 1 &&
        std::ranges::all_of(compare.uses, [&](const auto use) {
            return assigned_fpr(function, use).has_value();
        });
}

std::optional<std::pair<std::size_t, std::int64_t>> FunctionPlanner::schedule_exit_producer(
    const machine::Function& function, const machine::Block& block,
    const BlockPlan& plan, const machine::Instruction& producer,
    const machine::Instruction& consumer) const {
    if (block.instructions.size() < 2 ||
        !can_hide_condition_latency(function, producer) ||
        producer.defs != consumer.uses ||
        (plan.resume && (plan.resume->fused_compare || plan.resume->forward))) {
        return std::nullopt;
    }
    std::vector<const machine::Instruction*> sequence;
    std::vector<std::size_t> indices;
    std::optional<std::size_t> lent;
    bool saves = false;
    for (std::size_t index = 0; index + 1 < block.instructions.size(); ++index) {
        if (plan.moved.contains(index)) continue;
        if (plan.resume && index == plan.resume->instruction) lent = sequence.size();
        sequence.push_back(&block.instructions[index]);
        indices.push_back(index);
        saves = saves || movable_frame_save(block.instructions[index]);
    }
    auto frame_kept_from = sequence.size();
    if (saves) {
        if (const auto gap = branch_load_gap(subtarget_, function, block.instructions);
            gap && gap->spare < 2) {
            frame_kept_from = static_cast<std::size_t>(
                std::lower_bound(indices.begin(), indices.end(), gap->load + 1) -
                indices.begin());
        }
    }
    // The exit's original inputs describe the reads crossed by the
    // candidate. The selected producer adds the condition write.
    const auto found = scan_delay_candidates(
        function, sequence, sequence.size(), block.instructions.back(),
        block.id, lent, sequence.size(), frame_kept_from);
    if (!found) return std::nullopt;
    const auto& candidate = block.instructions[indices[found->first]];
    const auto writes = register_units(subtarget_, function, producer.defs);
    if ((writes & (register_units(subtarget_, function, candidate.uses) |
                   register_units(subtarget_, function, candidate.defs) |
                   register_units(subtarget_, function, candidate.clobbers))).any()) {
        return std::nullopt;
    }
    return std::pair{indices[found->first], found->second};
}

// A return whose result copies already placed in its registers.
bool FunctionPlanner::placed_result(const machine::Instruction& value) {
    return !value.uses.empty() &&
        std::all_of(value.uses.begin(), value.uses.end(), [](machine::Register use) {
            return use.kind == machine::RegisterKind::Physical;
        });
}

// The one copy left to place a return block's result in its registers.
const machine::Instruction* FunctionPlanner::result_copy(const machine::Block& block) {
    const auto size = block.instructions.size();
    if (size < 2 || !placed_result(block.instructions.back())) return nullptr;
    const auto& uses = block.instructions.back().uses;
    const auto placing = [&](const machine::Instruction& value) {
        return value.kind == machine::InstructionKind::Copy && value.defs.size() == 1 &&
            std::find(uses.begin(), uses.end(), value.defs.front()) != uses.end();
    };
    const auto& copy = block.instructions[size - 2];
    return placing(copy) && (size < 3 || !placing(block.instructions[size - 3]))
        ? &copy : nullptr;
}

// The return of a block that holds only that return and PHIs, when a
// branch from `predecessor` can return directly instead: `jr $ra` with
// the edge's last copy, the result move, or a planned instruction in its
// delay slot. A fallthrough edge returns early only for speed and only
// when the slot has work.
const machine::Instruction* FunctionPlanner::inlined_return(
    const machine::Function& function, machine::BlockId predecessor,
    machine::BlockId successor, bool candidate) const {
    // A block that ends a frame's region has released the frame.
    if (!options_.delayed_branch || function.frame.begins_at(successor) ||
        (!direct_return() && !function.frame.ends_at(predecessor))) {
        return nullptr;
    }
    const auto* block = find_block(function, successor);
    if (!block || block->instructions.empty()) {
        return nullptr;
    }
    const auto& value = block->instructions.back();
    // The copy that places the result may precede the return.
    const auto body_end = block->instructions.end() -
        (result_copy(*block) ? 2 : 1);
    const bool pure = value.kind == machine::InstructionKind::Return &&
        std::all_of(block->instructions.begin(), body_end,
                    [](const machine::Instruction& instruction) {
                        return instruction.kind ==
                                   machine::InstructionKind::Target &&
                            (instruction.opcode == Opcode::Phi ||
                             instruction.opcode == Opcode::LifetimeStart ||
                             instruction.opcode == Opcode::LifetimeEnd ||
                             instruction.opcode == Opcode::IntrinsicNoop);
                    });
    if (!pure) return nullptr;
    if (const auto* copy = result_copy(*block); copy && !single_delay_slot_instruction(function, *copy))
        return nullptr;
    if (layout_successor(function, predecessor) == successor &&
        (options_.optimize_for != OptimizationGoal::Speed ||
         (!edge_has_phi_copies(function, predecessor, successor) && !candidate))) return nullptr;
    return &value;
}

// Whether `candidate` may run in a call's delay slot rather than before
// the call's argument placement: the placement neither reads nor
// overwrites the registers it writes, except a value it defines in the
// register its argument travels in, writes no register it reads, and the
// call splits no value held in a register it writes.
bool FunctionPlanner::fills_call_slot(const machine::Function& function,
                     const machine::Instruction& candidate,
                     const machine::Instruction& call,
                     const SignatureLayout& layout) const {
    if ((candidate.kind != machine::InstructionKind::Target &&
         candidate.kind != machine::InstructionKind::Copy) ||
        (candidate.has_side_effects && !slot_store(function, candidate)) ||
        (!single_delay_slot_instruction(function, candidate) &&
         !slot_store(function, candidate))) {
        return false;
    }
    // A body store can follow register-only argument placement at a
    // near direct call. Callee-address loads and memory placements,
    // including call-split homes, must still follow the store.
    if (candidate.may_store &&
        (!std::holds_alternative<machine::SymbolOperand>(
             call.operands.front()) || got_call(call) || far_calls() ||
         !call.live_across_call.empty() ||
         !call.call_memory_alignments.empty() ||
         std::any_of(layout.results.begin(), layout.results.end(),
                     [](const auto& result) { return result.indirect; }) ||
         std::any_of(layout.call.arguments.begin(),
                     layout.call.arguments.end(), [](const auto& argument) {
                         const auto stack = [](const auto& piece) {
                             return piece.location.kind !=
                                 LocationKind::Register;
                         };
                         return std::any_of(argument.pieces.begin(),
                                            argument.pieces.end(), stack) ||
                             std::any_of(argument.shadows.begin(),
                                         argument.shadows.end(), stack);
                     }))) {
        return false;
    }
    const auto color = [&](machine::Register value)
        -> std::optional<std::uint32_t> {
        if (value.kind == machine::RegisterKind::Physical) return value.id;
        if (value.id < function.virtual_register_assignments.size() &&
            function.virtual_register_assignments[value.id]) {
            return function.virtual_register_assignments[value.id]->value;
        }
        return std::nullopt;
    };
    // The jump reads its target register before the slot runs.
    const auto* target = std::get_if<machine::RegisterOperand>(&call.operands.front());
    if (std::any_of(candidate.uses.begin(), candidate.uses.end(),
                    [&](machine::Register use) { return color(use) == 31U; }) ||
        std::any_of(candidate.defs.begin(), candidate.defs.end(), [&](machine::Register def) {
            return color(def) == 31U || (target && color(def) == color(target->value));
        })) {
        return false;
    }
    // The placement stores each value the call splits from its register.
    // A no-op reinterpret that the candidate passes leaves its result in
    // such a value under another name, so registers are compared.
    const auto split = [&](std::uint32_t storage) {
        return std::any_of(call.live_across_call.begin(), call.live_across_call.end(),
                           [&](machine::Register live) { return color(live) == storage; });
    };
    // An instruction that leaves an argument in the register a copy
    // placed it in may wait in the slot, before the callee runs, when
    // the emitter places nothing after it.
    if (candidate.defs.size() == 1 && color(candidate.defs.front()) &&
        std::any_of(call.uses.begin(), call.uses.end(), [&](machine::Register use) {
            return use.kind == machine::RegisterKind::Physical &&
                use.id == *color(candidate.defs.front());
        })) {
        // Loading a fixed argument in the slot leaves no separation
        // before a callee that reads it on entry. Leave the latency
        // across the jump and let an independent argument move fill it.
        if (options_.optimize_for == OptimizationGoal::Speed &&
            candidate.defs.front().kind == machine::RegisterKind::Physical &&
            candidate.opcode == Opcode::Fload &&
            load_gap(subtarget_, candidate) != 0) return false;
        return layout.call.implicit_register_values.empty() &&
            call.call_memory_alignments.empty() && !call.result_slot &&
            !split(*color(candidate.defs.front()));
    }
    const auto physical = [](const ValuePiece& piece)
        -> std::optional<std::uint32_t> {
        if (piece.location.kind != LocationKind::Register) {
            return std::nullopt;
        }
        const auto id = physical_register_id(piece.location.reg);
        return id ? std::optional<std::uint32_t>{id->value}
                  : std::nullopt;
    };
    // The registers placement writes, and the argument values it moves
    // into each of them.
    std::unordered_set<std::uint32_t> written;
    for (std::size_t index = 0; index < layout.call.arguments.size() &&
                                index < call.call_argument_types.size();
         ++index) {
        const auto& assignment = layout.call.arguments[index];
        for (const auto* pieces :
             {&assignment.pieces, &assignment.shadows}) {
            for (const auto& piece : *pieces) {
                if (const auto id = physical(piece)) written.insert(*id);
            }
        }
    }
    for (const auto& hidden : layout.call.implicit_register_values) {
        if (const auto id = physical_register_id(hidden.reg)) {
            written.insert(id->value);
        }
    }
    for (const auto& result : layout.results) {
        if (!result.indirect) continue;
        for (const auto& piece : result.pieces) {
            if (const auto id = physical(piece)) written.insert(*id);
        }
    }
    // Records that cross through memory use $at, $t0, and $t1.
    if (!call.call_memory_alignments.empty() || call.result_slot) {
        written.insert({1U, 8U, 9U});
    }
    for (const auto definition : candidate.defs) {
        const auto storage = color(definition);
        if (!storage || split(*storage)) return false;
        if (written.contains(*storage) || std::any_of(call.uses.begin(), call.uses.end(),
            [&](machine::Register use) { return color(use) == storage; })) return false;
    }
    for (const auto use : candidate.uses) {
        const auto storage = color(use);
        if (!storage || written.contains(*storage)) return false;
    }
    return true;
}

// The instruction a call or frameless tail's otherwise empty delay slot takes
// when no argument move fills it: the last one before the call that
// every instruction after it lets pass.
std::optional<std::size_t> FunctionPlanner::scan_call_slot(
    const machine::Function& function, const machine::Block& block,
    std::size_t call_index) {
    const auto& call = block.instructions[call_index];
    const bool tail = call.tail_transfer;
    if (call.delay_slot || !options_.delayed_branch || (call.must_tail && !tail) ||
        call.kind != machine::InstructionKind::Call ||
        (tail && (plan_.frame_size != 0 || got_call(call) || far_calls()))) {
        return std::nullopt;
    }
    const auto site = classify_call_site(hir_, subtarget_, options_, call);
    if (!site) return std::nullopt;
    // The last instruction before a direct call can run in its slot.
    // Only skip operations that emit nothing and register saves to
    // their private slots. A fixed input then crosses no expansion
    // that might use it as a scratch register.
    if (call.fixed_arguments && !tail &&
        !far_calls() && !got_call(call) && call.live_across_call.empty() &&
        std::holds_alternative<machine::SymbolOperand>(call.operands.front())) {
        auto index = call_index;
        while (index && (emits_nothing(function, block.instructions[index - 1]) ||
                         prologue_save(block.instructions[index - 1]))) {
            --index;
        }
        if (index) {
            const auto& candidate = block.instructions[index - 1];
            // The ordinary GPRs from $v0 through $t9 are available
            // here. The jump writes $ra and the frame owns $sp.
            if (candidate.kind == machine::InstructionKind::Copy && !candidate.patch &&
                candidate.defs.size() == 1 && candidate.uses.size() == 1 &&
                candidate.defs.front().kind == machine::RegisterKind::Virtual &&
                candidate.uses.front().kind == machine::RegisterKind::Physical &&
                candidate.uses.front().id >= 2 && candidate.uses.front().id < 26 &&
                !doubleword_transfer(candidate.defs.front()) &&
                call.call_memory_alignments.empty() && !call.result_slot) {
                const auto to = assigned_gpr(function, candidate.defs.front());
                if (to && *to != "ra") return index - 1;
            }
            if (candidate.kind == machine::InstructionKind::Target &&
                decode_opcode(candidate.opcode) == Opcode::OutgoingStore) {
                const auto& offset = std::get<machine::ImmediateOperand>(candidate.operands.back());
                const auto source = candidate.uses.front();
                const auto gpr = assigned_gpr(function, source);
                if (offset.value <= 32767 &&
                    ((gpr && *gpr != "ra" &&
                      offset.mode.bits <= subtarget_.selected_integer_bits()) ||
                     (assigned_fpr(function, source) &&
                      (offset.mode.bits == 32 || single_doubleword_fpr_access(false))))) {
                    return index - 1;
                }
            }
        }
    }
    std::size_t first = call_index;
    while (first != 0 &&
           block.instructions[first - 1].kind !=
               machine::InstructionKind::Call) {
        --first;
    }
    std::vector<const machine::Instruction*> sequence;
    for (std::size_t index = first; index < call_index; ++index) {
        sequence.push_back(&block.instructions[index]);
    }
    auto kept_from = sequence.size();
    if (options_.optimize_for == OptimizationGoal::Speed) {
        const auto* target = std::get_if<machine::RegisterOperand>(&call.operands.front());
        if (target) {
            unsigned spacing = 0;
            for (auto i = sequence.size(); i-- > 0;) {
                const auto& value = *sequence[i];
                if (frame_schedule_silent(function, value)) continue;
                if (std::ranges::any_of(value.defs, [&](auto def) {
                        return same_physical_assignment(function, def, target->value);
                    })) {
                    if (load_gap(subtarget_, value) > spacing - std::min(spacing, 1U))
                        kept_from = i + 1;
                    break;
                }
                ++spacing;
            }
        }
    }
    // A single private spill store can run in a call's slot when the
    // jump changes only $ra. An indirect jump must already have its
    // target in a GPR and retain enough separation from a target load.
    const auto* target = std::get_if<machine::RegisterOperand>(&call.operands.front());
    const bool simple_jump = target
        ? call.fixed_arguments && pic_ == PicModel::None &&
            assigned_gpr(function, target->value).has_value() &&
            kept_from == sequence.size()
        : std::holds_alternative<machine::SymbolOperand>(call.operands.front());
    if (!tail && !far_calls() && !got_call(call) &&
        call_index && !call.live_across_call.empty() && simple_jump) {
        const auto split_save = [&](const machine::Instruction& save) {
            const auto* cell = save.operands.empty() ? nullptr
                : std::get_if<machine::StackSlotOperand>(&save.operands.front());
            if (!cell || save.uses.size() != 1 || save.patch) return false;
            const auto source = save.uses.front();
            const auto gpr = assigned_gpr(function, source);
            const bool word = save.opcode == Opcode::Store
                ? gpr && *gpr != "ra" && cell->mode.bits <= subtarget_.selected_integer_bits()
                : save.opcode == Opcode::Fstore && assigned_fpr(function, source) &&
                    (cell->mode.bits == 32 || single_doubleword_fpr_access(false));
            const auto& slot = function.stack_slots[cell->slot.value];
            return word && slot.spill_for && slot.frame_offset &&
                std::in_range<std::int16_t>(static_cast<std::int64_t>(*slot.frame_offset) + cell->offset);
        };
        if (split_save(block.instructions[call_index - 1])) {
            // Preserve a register argument's position in the slot across
            // the newly selected stores. A non-memory word may cross
            // one-word GPR saves when none reads its result.
            auto before = call_index;
            while (before && block.instructions[before - 1].opcode == Opcode::Store &&
                   split_save(block.instructions[before - 1])) --before;
            if (call.fixed_arguments && before && before != call_index) {
                const auto& argument = block.instructions[before - 1];
                if (argument.defs.size() == 1 && !argument.may_load &&
                    !argument.may_store && !argument.has_side_effects) {
                    const auto dest = argument.defs.front();
                    const auto conflicts = [&](machine::Register write) {
                        const auto gpr = assigned_gpr(function, write);
                        if (gpr && (*gpr == "ra" || *gpr == "sp" || *gpr == "fp" || *gpr == "s8"))
                            return true;
                        if (target && same_physical_assignment(function, write, target->value)) return true;
                        return std::any_of(block.instructions.begin() + static_cast<std::ptrdiff_t>(before),
                                           block.instructions.begin() + static_cast<std::ptrdiff_t>(call_index),
                            [&](const auto& store) {
                                return same_physical_assignment(function, write, store.uses.front());
                            });
                    };
                    // A one-word register copy writes only its destination.
                    // Earlier allocation may reserve an expansion scratch
                    // for the same copy before its endpoints are known.
                    if (!conflicts(dest) &&
                        (argument.kind == machine::InstructionKind::Copy ||
                         std::ranges::none_of(argument.clobbers, conflicts)) &&
                        std::ranges::any_of(call.uses, [&](auto use) {
                            return use.kind == machine::RegisterKind::Physical &&
                                same_physical_assignment(function, dest, use);
                        }) &&
                        fills_call_slot(function, argument, call, site->second)) return before - 1;
                }
            }
            return call_index - 1;
        }
    }
    plan_.call_slot_layout = &site->second;
    const auto found = scan_delay_candidates(
        function, sequence, sequence.size(), call, block.id, {}, kept_from);
    plan_.call_slot_layout = nullptr;
    if (found && found->second == 0) return first + found->first;

    // A fixed argument move can follow private frame saves and stack
    // stores if only the direct jump and its slot remain to be issued.
    if (!options_.schedule_insns2 || release6(subtarget_) ||
        options_.optimize_for != OptimizationGoal::Speed ||
        !call.fixed_arguments || tail || far_calls() ||
        got_call(call) ||
        !std::holds_alternative<machine::SymbolOperand>(call.operands.front())) {
        return std::nullopt;
    }
    const auto one_word_save = [&](const machine::Instruction& op) {
        if (op.frame_effect && op.opcode == Opcode::FrameSave &&
            op.frame_effect->transfers.size() == 1) {
            const auto& transfer = op.frame_effect->transfers.front();
            return transfer.reg.mode.bits <= subtarget_.selected_integer_bits() &&
                transfer.reg.id < fpr_physical_base &&
                std::in_range<std::int16_t>(transfer.offset);
        }
        if (op.opcode != Opcode::Store || op.patch || op.uses.size() != 1 ||
            !assigned_gpr(function, op.uses.front())) return false;
        const auto* cell = std::get_if<machine::StackSlotOperand>(&op.operands.front());
        if (!cell || cell->mode.bits > subtarget_.selected_integer_bits()) return false;
        const auto offset = function.stack_slots[cell->slot.value].frame_offset;
        return offset && std::in_range<std::int16_t>(std::int64_t{*offset} + cell->offset);
    };
    auto end = call_index;
    bool passed_save = false;
    while (end > first) {
        const auto& op = block.instructions[end - 1];
        if (!frame_schedule_silent(function, op)) {
            if (!one_word_save(op)) break;
            passed_save = true;
        }
        --end;
    }
    if (!passed_save || end == first) return std::nullopt;
    const auto index = end - 1;
    const auto& candidate = block.instructions[index];
    if (candidate.kind != machine::InstructionKind::Copy || candidate.patch ||
        candidate.defs.size() != 1 || candidate.uses.size() != 1 ||
        candidate.defs.front().kind != machine::RegisterKind::Physical ||
        candidate.defs.front().id < 2 || candidate.defs.front().id >= 26 ||
        !assigned_gpr(function, candidate.defs.front()) ||
        !assigned_gpr(function, candidate.uses.front()) ||
        doubleword_transfer(candidate.defs.front()) ||
        !std::ranges::any_of(call.uses, [&](auto use) {
            return use.kind == machine::RegisterKind::Physical &&
                same_physical_assignment(function, use, candidate.defs.front());
        })) return std::nullopt;
    auto move = candidate;
    move.kind = machine::InstructionKind::Target;
    move.opcode = Opcode::MoveGpr;
    if (!fills_call_slot(function, move, call, site->second)) return std::nullopt;
    const auto writes = register_units(subtarget_, function, candidate.defs);
    const auto reads = register_units(subtarget_, function, candidate.uses);
    for (auto between = end; between < call_index; ++between) {
        const auto& op = block.instructions[between];
        const auto changed = register_units(subtarget_, function, op.defs) |
            register_units(subtarget_, function, op.clobbers);
        if (((changed & (writes | reads)) |
             (register_units(subtarget_, function, op.uses) & writes)).any()) return std::nullopt;
    }
    const auto cycles = [&](bool fill) {
        LoadTiming timing(subtarget_, function);
        for (auto i = first; i < call_index; ++i) {
            const auto& op = block.instructions[i];
            if ((!fill || i != index) && !frame_schedule_silent(function, op))
                timing.issue(&op, true);
        }
        timing.issue(&call);
        timing.issue(fill ? &candidate : nullptr);
        timing.enter_callee(call);
        return timing.cycles();
    };
    return cycles(true) < cycles(false) ? std::optional{index} : std::nullopt;
}

// A return that leaves through `jr $ra` or a branch to the shared
// epilogue rather than falling into it.
bool FunctionPlanner::return_transfers(const machine::Function& function,
                      machine::BlockId block) const {
    const bool fallthrough_epilogue = plan_.frame_size != 0 && plan_.frame_active &&
        last_in_layout(function, block);
    return direct_return() || !fallthrough_epilogue;
}

// A scheduled local restore already executed part of the exit sequence.
bool FunctionPlanner::duplicate_epilogue(const machine::Function& function,
                        machine::BlockId block) const {
    if (plan_.frame_size == 0 || !plan_.framed[block.value] ||
        !plan_.duplicated_epilogues[block.value]) return false;
    if (!last_in_layout(function, block)) return true;
    const bool partial = std::ranges::any_of(find_block(function, block)->instructions,
        [](const auto& op) { return in_frame_region(op, machine::FrameRegion::BodyRestore); });
    return partial && std::ranges::any_of(function.blocks, [&](const auto& other) {
        return other.reachable && other.cold == function.blocks[block.value].cold &&
            plan_.framed[other.id.value] && !plan_.duplicated_epilogues[other.id.value] &&
            !other.instructions.empty() &&
            other.instructions.back().kind == machine::InstructionKind::Return;
    });
}

bool FunctionPlanner::short_epilogue(const machine::Function& function) const {
    if (!options_.reorder_blocks || options_.optimize_for == OptimizationGoal::Debug ||
        !function.frame.program || pinned_frame(function)) return false;
    const auto& code = function.frame.program->epilogue;
    std::size_t words = 2;
    for (const auto& value : code) {
        const auto& effect = *value.frame_effect;
        words += effect.operation == machine::FrameOperation::Restore
            ? effect.transfers.size() : 1;
    }
    return words <= 8;
}

std::vector<bool> FunctionPlanner::price_epilogue_copies(
    const machine::Function& function, const std::vector<bool>& framed) const {
    std::vector<bool> copies(function.blocks.size());
    if (!short_epilogue(function)) return copies;
    std::array<unsigned, 2> exits{};
    for (const auto& block : function.blocks) {
        if (!block.reachable || !framed[block.id.value] || block.instructions.empty() ||
            block.instructions.back().kind != machine::InstructionKind::Return) continue;
        copies[block.id.value] = true;
        ++exits[block.cold];
    }
    if (options_.optimize_for != OptimizationGoal::Speed) {
        // A sole return in a section can place the shared epilogue here.
        // There is no second copy, and a nonfinal return loses its jump.
        for (const auto& block : function.blocks)
            if (exits[block.cold] != 1) copies[block.id.value] = false;
        return copies;
    }
    // A local return and a jump to the shared return each issue a transfer
    // and its slot. Each extra restore adds one word to the local return.
    std::size_t growth = 0;
    for (const auto& op : function.frame.program->epilogue) {
        if (op.opcode != Opcode::FrameAdjust) {
            growth += std::max<std::size_t>(1, op.frame_effect->transfers.size());
        }
    }
    // Spend up to two four-word cache lines per part before pricing the
    // additional words. Then charge one branch saved per 32 entries for
    // each additional word, and keep copies where the return pays for it.
    if (std::ranges::max(exits) <= 1 || growth == 0 ||
        (std::ranges::max(exits) - 1) * growth <= 8) return copies;
    constexpr std::uint64_t entry_weight = 1024;
    const auto weights = native::estimated_block_frequencies(function, entry_weight);
    for (const auto& block : function.blocks) {
        if (copies[block.id.value] && (exits[block.cold] - 1) * growth > 8 &&
            weights[block.id.value] < growth * (entry_weight / 32) &&
            std::ranges::none_of(block.instructions, [](const auto& op) {
                return in_frame_region(op, machine::FrameRegion::BodyRestore);
            })) {
            copies[block.id.value] = false;
        }
    }
    return copies;
}

// Whether a branch tests a floating comparison that may trap in place
// (`strict`).
bool FunctionPlanner::trapping_branch(const machine::Instruction& terminator) const {
    if (!plan_.traps_in_place || terminator.condition_predicate.empty()) {
        return false;
    }
    const auto predicate = decode_opcode(terminator.condition_predicate);
    return predicate == Opcode::Fiszero ||
        (predicate >= Opcode::FcmpEq && predicate <= Opcode::FcmpGe);
}

bool FunctionPlanner::single_delay_slot_instruction(
    const machine::Function& function,
    const machine::Instruction& candidate, bool adjacent) const {
    if (subtarget_.has_feature(Feature::Rsp) &&
        (std::ranges::any_of(candidate.defs, [](auto r) { return r.mode.bits == 128; }) ||
         std::ranges::any_of(candidate.uses, [](auto r) { return r.mode.bits == 128; }))) return false;
    if (!options_.delayed_branch ||
        (candidate.kind != machine::InstructionKind::Target &&
         candidate.kind != machine::InstructionKind::Copy) ||
        (candidate.has_side_effects && !trap_only(candidate) &&
         !(adjacent && candidate.kind == machine::InstructionKind::Copy)) ||
        candidate.patch) {
        return false;
    }

    const auto allocated = [&](machine::Register value) {
        if (value.kind == machine::RegisterKind::Physical) return true;
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= function.virtual_register_classes.size()) {
            return false;
        }
        const auto kind = function.virtual_register_classes[value.id];
        if (kind == machine::VirtualRegisterClass::Floating) {
            return assigned_fpr(function, value).has_value();
        }
        if (kind != machine::VirtualRegisterClass::Integer) return false;
        return assigned_gpr(function, value).has_value();
    };
    if (candidate.kind == machine::InstructionKind::Copy) {
        // A fixed input can also be an expansion scratch, such as
        // $f0 in an unsigned conversion. Capture it before scanning
        // past operations whose implicit writes are invisible here.
        if (!adjacent && !candidate.uses.empty() &&
            candidate.uses.front().kind == machine::RegisterKind::Physical &&
            candidate.uses.front().id != 0) return false;
        // A move between two different assigned registers; MOV.D moves
        // an FR=0 pair at once, unlike a pair of GPRs.
        const auto definition = candidate.defs.empty() ? machine::Register{} : candidate.defs.front();
        const bool floating = definition.kind == machine::RegisterKind::Physical
            ? definition.id >= fpr_physical_base
            : definition.id < function.virtual_register_classes.size() &&
                  function.virtual_register_classes[definition.id] ==
                      machine::VirtualRegisterClass::Floating;
        return candidate.defs.size() == 1 && candidate.uses.size() == 1 &&
            allocated(definition) && allocated(candidate.uses.front()) &&
            !same_physical_assignment(function, definition,
                                      candidate.uses.front()) &&
            (floating || !doubleword_transfer(definition));
    }
    const auto opcode = decode_opcode(candidate.opcode);
    if (!candidate.operands.empty()) {
        if (const auto* cell = std::get_if<machine::StackSlotOperand>(&candidate.operands.front())) {
            const auto& slot = function.stack_slots[cell->slot.value];
            if (slot.frame_offset &&
                !std::in_range<std::int16_t>(std::int64_t{*slot.frame_offset} + cell->offset))
                return false;
        }
    }
    if (opcode == Opcode::MoveGpr || opcode == Opcode::MovS || opcode == Opcode::MovD)
        return true;
    // A global load is one instruction off a data base's register.
    const auto* symbol = candidate.operands.empty()
        ? nullptr
        : std::get_if<machine::SymbolOperand>(&candidate.operands.front());
    const bool data_base =
        symbol && object_data_base(hir_, options_, *symbol);
    // A load's MIPS I delay NOP would land on only one path, and a
    // doubleword FPR load before MIPS II is two word loads. Stores have
    // side effects and stay in place.
    if (opcode == Opcode::PointerLoadSigned ||
        opcode == Opcode::PointerLoadUnsigned ||
        opcode == Opcode::FpointerLoad ||
        opcode == Opcode::LoadSigned ||
        opcode == Opcode::LoadUnsigned || opcode == Opcode::Fload ||
        (data_base && (opcode == Opcode::GlobalLoadSigned ||
                       opcode == Opcode::GlobalLoadUnsigned ||
                       opcode == Opcode::FglobalLoad))) {
        const bool floating = opcode == Opcode::FpointerLoad ||
            opcode == Opcode::Fload || opcode == Opcode::FglobalLoad;
        return subtarget_.has_feature(Feature::LoadInterlocks) &&
            candidate.defs.size() == 1 &&
            std::all_of(candidate.defs.begin(), candidate.defs.end(),
                        allocated) &&
            std::all_of(candidate.uses.begin(), candidate.uses.end(),
                        allocated) &&
            (floating ? candidate.defs.front().mode.bits <= 32 ||
                            single_doubleword_fpr_access(true)
                      : !doubleword_transfer(candidate.defs.front()));
    }
    if (candidate.may_load || candidate.may_store ||
        candidate.defs.size() != 1) {
        return false;
    }
    if (split_hilo_start(opcode)) {
        const auto memory_token = [&](machine::Register value) {
            return value.kind == machine::RegisterKind::Virtual &&
                value.id < function.virtual_register_classes.size() &&
                function.virtual_register_classes[value.id] ==
                    machine::VirtualRegisterClass::Memory;
        };
        if (candidate.uses.size() < 2 ||
            !assigned_gpr(function, candidate.uses[0]) ||
            !assigned_gpr(function, candidate.uses[1]) ||
            !memory_token(candidate.defs.front()) ||
            !std::all_of(candidate.uses.begin() + 2,
                         candidate.uses.end(), memory_token)) {
            return false;
        }
        return candidate.uses.front().mode.bits <= 32 ||
            subtarget_.has_feature(Feature::Mips3);
    }
    if (!std::all_of(candidate.defs.begin(), candidate.defs.end(),
                     allocated) ||
        !std::all_of(candidate.uses.begin(), candidate.uses.end(),
                     allocated)) {
        return false;
    }
    if (!subtarget_.has_feature(Feature::Mips3) &&
        std::any_of(candidate.defs.begin(), candidate.defs.end(),
                    [](machine::Register value) {
                        return value.mode.bits > 32;
                    })) {
        return false;
    }

    // Only admit Machine IR operations whose allocated form is exactly
    // one architectural instruction.  The delay-slot emitter can then
    // move it as a unit without parsing assembly text or splitting a
    // legalization sequence.
    if (opcode == Opcode::Constant && candidate.operands.size() == 1) {
        // LI of a word that a 16-bit form or LUI alone loads is one
        // instruction (word_instructions).
        const auto* immediate =
            std::get_if<machine::ImmediateOperand>(
                &candidate.operands.front());
        if (!immediate || immediate->high != 0) return false;
        const auto value = static_cast<std::int64_t>(immediate->value);
        const auto bits = candidate.defs.front().mode.bits;
        const auto word = static_cast<std::int32_t>(
            static_cast<std::uint32_t>(immediate->value));
        return word_instructions(static_cast<std::uint32_t>(word)) == 1 &&
            (bits <= 32 || value == word);
    }
    if (opcode == Opcode::GlobalHigh || opcode == Opcode::StackAddress ||
        (opcode == Opcode::GlobalAddress && data_base)) {
        return true;
    }
    // EXT and DEXT are one instruction.
    if (opcode == Opcode::Extract) return true;
    // A pure registry form is one instruction where each operand that
    // it reads and writes already holds its result's register. Hazard
    // classes and -mfix4300's multiply separation stay in place.
    if (opcode == Opcode::Machine) {
        const auto& form = machine_form(candidate);
        const auto& entry = registry_entry(subtarget_.target(), form);
        if (!entry.hazards.empty() ||
            (subtarget_.has_feature(Feature::Fix4300) &&
             form.assembly_mnemonic.starts_with("mul."))) {
            return false;
        }
        std::size_t next = 1;
        for (const auto& field : form.operands) {
            if (field.allow_register &&
                field.role == InstructionOperandRole::InOut) {
                const auto output = std::get<machine::RegisterOperand>(
                    candidate.operands[next]).value;
                const auto input = std::get<machine::RegisterOperand>(
                    candidate.operands[next + 1]).value;
                if (!same_physical_assignment(function, output, input)) {
                    return false;
                }
                ++next;
            }
            next += field.allow_memory ? 2 : 1;
        }
        return true;
    }
    if (opcode == Opcode::Movn || opcode == Opcode::Movz) return true;
    // ROTR and ROTRV.
    if (opcode == Opcode::Rotl || opcode == Opcode::Rotr) {
        const auto* amount = candidate.operands.size() >= 2
            ? std::get_if<machine::ImmediateOperand>(&candidate.operands[1])
            : nullptr;
        return candidate.defs.front().mode.bits <= 32 && selects_rotate() &&
            (amount ? amount->value % 32U != 0 : opcode == Opcode::Rotr);
    }
    // CLZ, CLO, DCLZ, and DCLO, and Allegrex's WSBW for 32 bits.
    if (opcode == Opcode::Clz || opcode == Opcode::Clo) return true;
    if (opcode == Opcode::Bswap) {
        return candidate.uses.front().mode.bits == 32 &&
            subtarget_.has_feature(Feature::Allegrex);
    }
    if (opcode == Opcode::ScaledAdd || opcode == Opcode::AddUpper ||
        opcode == Opcode::AlignBytes || opcode == Opcode::ReverseByteBits ||
        opcode == Opcode::Dahi || opcode == Opcode::Dati) return true;
    // Unscaled and Release 6 scaled addresses can take one word.
    if (opcode == Opcode::IndexedAddress) {
        const auto* scale = candidate.operands.empty()
            ? nullptr
            : std::get_if<machine::ImmediateOperand>(
                  &candidate.operands.back());
        return scale && candidate.uses.size() == 2 &&
            (scale->value == 1 ||
             (release6(subtarget_) && scale->value <= 16 && std::has_single_bit(scale->value) &&
              (!wide_addresses_ || subtarget_.has_feature(Feature::Mips64r6))));
    }
    // ANDI, SEB, SEH, or the SLL that sign-extends a word.
    if (opcode == Opcode::Zext || opcode == Opcode::Sext ||
        opcode == Opcode::Trunc) {
        const auto bits = opcode == Opcode::Trunc
            ? candidate.defs.front().mode.bits
            : candidate.uses.front().mode.bits;
        if (bits == 8 || bits == 16) {
            return opcode != Opcode::Sext || selects_sign_extension(subtarget_);
        }
        return bits == 32 && opcode != Opcode::Zext &&
            subtarget_.has_feature(Feature::Mips3);
    }
    // An integer copy between two registers is one move.
    if (opcode == Opcode::Reinterpret) {
        const auto integer = [&](machine::Register value) {
            return value.kind == machine::RegisterKind::Physical
                ? value.id < fpr_physical_base
                : value.id < function.virtual_register_classes.size() &&
                    function.virtual_register_classes[value.id] ==
                        machine::VirtualRegisterClass::Integer;
        };
        return candidate.uses.size() == 1 &&
            candidate.defs.front().mode == candidate.uses.front().mode &&
            integer(candidate.defs.front()) && integer(candidate.uses.front()) &&
            !same_physical_assignment(function, candidate.defs.front(),
                                      candidate.uses.front());
    }
    if (opcode == Opcode::PointerOffset) {
        const auto* offset = candidate.operands.size() >= 2
            ? std::get_if<machine::ImmediateOperand>(
                  &candidate.operands.back())
            : nullptr;
        return offset && (offset->value != 0 ||
                          !same_physical_assignment(
                              function, candidate.defs.front(),
                              candidate.uses.front()));
    }
    // Selected SLT(U), SLTI(U), and XORI words include branch tests with
    // an explicit physical destination and parts of split comparisons.
    if (order_test(candidate) || opcode == Opcode::Xori || opcode == Opcode::XorWord) return !candidate.may_trap;
    if (opcode >= Opcode::CmpEq && opcode <= Opcode::CmpUge) {
        const auto* immediate = candidate.operands.size() == 2
            ? std::get_if<machine::ImmediateOperand>(
                  &candidate.operands[1])
            : nullptr;
        if (!immediate) {
            return opcode == Opcode::CmpSlt ||
                opcode == Opcode::CmpSgt ||
                opcode == Opcode::CmpUlt || opcode == Opcode::CmpUgt;
        }
        switch (opcode) {
        case Opcode::CmpEq:
        case Opcode::CmpNe:
        case Opcode::CmpUgt: return immediate->value == 0;
        case Opcode::CmpSlt:
        case Opcode::CmpSle:
        case Opcode::CmpUlt:
        case Opcode::CmpUle: return true;
        default: return false;
        }
    }
    switch (opcode) {
    case Opcode::Neg:
    case Opcode::Not:
    case Opcode::Iszero:
    case Opcode::Fneg:
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::And:
    case Opcode::Or:
    case Opcode::Xor:
    case Opcode::Shl:
    case Opcode::ShrS:
    case Opcode::ShrU:
    case Opcode::Fadd:
    case Opcode::Fsub:
    case Opcode::Fdiv: return true;
    case Opcode::Fmul:
        // -mfix4300 emits a second architectural instruction after the
        // multiply. Moving only the multiply into a branch delay slot
        // could skip that separation on the taken edge.
        return !subtarget_.has_feature(Feature::Fix4300);
    default: return false;
    }
}

// A floating zero is one transfer. Only successor plans may use it:
// their resume keeps the target's transfer-to-use hazard padding.
bool FunctionPlanner::successor_zero_transfer(const machine::Function& function,
                             const machine::Instruction& value) const {
    if (!options_.delayed_branch ||
        options_.optimize_for != OptimizationGoal::Speed ||
        subtarget_.has_feature(Feature::FixR5900) ||
        value.kind != machine::InstructionKind::Target ||
        decode_opcode(value.opcode) != Opcode::Fconstant ||
        value.defs.size() != 1 || !value.uses.empty() ||
        value.operands.size() != 1 || value.has_side_effects ||
        value.patch || value.may_load || value.may_store ||
        !value.clobbers.empty() ||
        !assigned_fpr(function, value.defs.front()) ||
        (value.defs.front().mode.bits != 32 &&
         !subtarget_.has_feature(Feature::Mips3))) {
        return false;
    }
    const auto* immediate =
        std::get_if<machine::ImmediateOperand>(&value.operands.front());
    return immediate && immediate->value == 0 && immediate->high == 0;
}

// A store that is one instruction: a pointer store, or a global store
// off a data base's register, of an assigned register that needs no
// word pair. A delay slot may run it where nothing it would pass reads
// or writes memory. The issued stream checks its cache hazards on
// each edge that executes the slot.
bool FunctionPlanner::slot_store(const machine::Function& function,
                const machine::Instruction& candidate) const {
    if (!options_.delayed_branch ||
        candidate.kind != machine::InstructionKind::Target ||
        candidate.patch || !candidate.defs.empty()) {
        return false;
    }
    const auto opcode = decode_opcode(candidate.opcode);
    const bool pointer = opcode == Opcode::PointerStore ||
        opcode == Opcode::FpointerStore;
    const auto* symbol = candidate.operands.empty()
        ? nullptr
        : std::get_if<machine::SymbolOperand>(&candidate.operands.front());
    const bool global = (opcode == Opcode::GlobalStore ||
                         opcode == Opcode::FglobalStore) &&
        symbol && object_data_base(hir_, options_, *symbol);
    if ((!pointer && !global) ||
        candidate.uses.size() != (pointer ? 2U : 1U)) {
        return false;
    }
    const auto source = candidate.uses.back();
    const bool floating = opcode == Opcode::FpointerStore ||
        opcode == Opcode::FglobalStore;
    if (floating ? !assigned_fpr(function, source) ||
                       (source.mode.bits > 32 &&
                        !single_doubleword_fpr_access(false))
                 : !assigned_gpr(function, source) ||
                       doubleword_transfer(source)) {
        return false;
    }
    return !pointer || assigned_gpr(function, candidate.uses.front());
}

// Whether LDC1 or SDC1 is one instruction rather than two word
// accesses in a pair.
bool FunctionPlanner::single_doubleword_fpr_access(bool load) const {
    return subtarget_.has_feature(Feature::Mips2) &&
        (subtarget_.has_instruction(load ? Instruction::Ldc1
                                         : Instruction::Sdc1) ||
         !subtarget_.has_feature(Feature::Fp32));
}

bool FunctionPlanner::can_fill_delay_slot(const machine::Function& function,
                         const machine::Instruction& candidate,
                         const machine::Instruction& terminator,
                         machine::BlockId predecessor,
                         bool materializations, bool adjacent) const {
    if (terminator.condition_predicate == Opcode::Machine) return false;
    const bool frame_save = movable_frame_save(candidate) &&
        (terminator.kind == machine::InstructionKind::Branch ||
         terminator.kind == machine::InstructionKind::ConditionalBranch);
    // The release of a frame whose region ends in front of the branch.
    const bool release = adjacent && candidate.opcode == Opcode::FrameAdjust &&
        in_frame_region(candidate, machine::FrameRegion::BodyRestore) &&
        std::in_range<std::int16_t>(candidate.frame_effect->stack_delta);
    // Both edges of a direct integer test can use the floating zero
    // already computed before it. The transfer must need no padding
    // at either successor.
    const bool floating_zero = candidate.opcode == Opcode::Fconstant &&
        terminator.kind == machine::InstructionKind::ConditionalBranch &&
        terminator.uses.size() == 1 &&
        subtarget_.has_feature(Feature::FpuTransferInterlocks) &&
        function.blocks[predecessor.value].sampled_executions().value_or(0) &&
        successor_zero_transfer(function, candidate);
    const bool materialization = materializations &&
        (candidate.opcode == Opcode::Lui || candidate.opcode == Opcode::LuiHi ||
         candidate.opcode == Opcode::Ori || candidate.opcode == Opcode::AddLo ||
         candidate.opcode == Opcode::AddGotOfst) &&
        candidate.defs.front().kind == machine::RegisterKind::Virtual &&
        assigned_gpr(function, candidate.defs.front()).value_or("ra") != "ra";
    if (!materialization && !floating_zero && !release &&
        !single_delay_slot_instruction(function, candidate, adjacent) &&
        (!slot_store(function, candidate) ||
         trapping_branch(terminator)) &&
        (!frame_save || trapping_branch(terminator))) {
        return false;
    }
    // A return's result is already in place; `jr $ra` and a branch to
    // the epilogue read no allocatable register.
    if (terminator.kind == machine::InstructionKind::Return) return true;
    if (terminator.kind == machine::InstructionKind::Call) {
        return plan_.call_slot_layout &&
            fills_call_slot(function, candidate, terminator,
                            *plan_.call_slot_layout);
    }
    const auto touches = [&](machine::Register value, const std::vector<machine::Register>& registers) {
        return std::ranges::any_of(registers, [&](machine::Register other) {
            return same_physical_assignment(function, value, other);
        });
    };
    // The transfer reads its target before the slot runs.
    if (terminator.kind == machine::InstructionKind::IndirectBranch) {
        return std::ranges::none_of(candidate.defs, [&](auto definition) {
            return touches(definition, terminator.uses);
        });
    }
    // A registry transfer also writes its link before the slot runs.
    if (terminator.opcode == Opcode::Machine) {
        return std::ranges::none_of(candidate.defs, [&](auto definition) {
            return touches(definition, terminator.uses) || touches(definition, terminator.defs) ||
                touches(definition, terminator.clobbers);
        }) && std::ranges::none_of(candidate.uses, [&](auto use) {
            return touches(use, terminator.defs) || touches(use, terminator.clobbers);
        });
    }
    if (terminator.kind != machine::InstructionKind::Branch &&
        terminator.kind != machine::InstructionKind::ConditionalBranch) {
        return false;
    }

    if (terminator.kind == machine::InstructionKind::Branch) {
        if (terminator.operands.empty()) return false;
        const auto successor = std::get<machine::BlockOperand>(
            terminator.operands.front()).target;
        if (edge_has_phi_copies(function, predecessor, successor)) {
            return false;
        }
        const auto* returned =
            inlined_return(function, predecessor, successor, true);
        if (returned) {
            // An explicit result copy already occupies this return slot.
            return !result_copy(*find_block(function, successor));
        }
        if (layout_successor(function, predecessor) == successor) {
            return false;
        }
    } else {
        if (terminator.operands.size() < 3) return false;
        const auto yes = std::get<machine::BlockOperand>(
            terminator.operands[1]).target;
        const auto no = std::get<machine::BlockOperand>(
            terminator.operands[2]).target;
        const bool yes_copies =
            edge_has_phi_copies(function, predecessor, yes);
        const bool no_copies =
            edge_has_phi_copies(function, predecessor, no);
        const auto next = layout_successor(function, predecessor);
        // A taken-only move in a one-word bridge can bypass its
        // jump altogether. Leave the conditional slot for that move.
        if (!yes_copies && !no_copies && selects_branch_likely() &&
            (((next == yes || next == no) &&
              move_bridge(function, predecessor, next == yes ? no : yes)) ||
             (plan_.skipped_layout.contains(yes.value) &&
              move_bridge(function, predecessor, yes)))) return false;
        // When only one edge has copies, the branch encodes the other
        // edge and the copies follow the architectural delay slot,
        // unless a branch-likely form puts that edge's single copy in
        // the slot. Keep the candidate before stubs for both edges.
        if (yes_copies || no_copies) {
            const bool copy_in_slot =
                options_.delayed_branch && selects_branch_likely() &&
                ((next == yes && !yes_copies &&
                  single_assigned_gpr_phi_copy(function, predecessor,
                                               no)) ||
                 (next == no && !no_copies &&
                  single_assigned_gpr_phi_copy(function, predecessor,
                                               yes)));
            if (yes_copies == no_copies || copy_in_slot) return false;
        }
        for (const auto definition : candidate.defs) {
            if (touches(definition, terminator.uses)) return false;
        }
    }
    return true;
}

bool FunctionPlanner::single_fused_compare_instruction(const machine::Function& function,
                                      const machine::Instruction& candidate) const {
    return options_.delayed_branch && !release6(subtarget_) &&
        options_.optimize_for == OptimizationGoal::Speed &&
        candidate.kind == machine::InstructionKind::ConditionalBranch &&
        candidate.uses.size() == 2 &&
        floating_predicate(decode_opcode(candidate.condition_predicate)) &&
        std::ranges::all_of(candidate.uses, [&](auto use) {
            return assigned_fpr(function, use).has_value();
        });
}

std::optional<DelayPlan> FunctionPlanner::scan_local_slot(
    const machine::Function& function,
    const machine::Block& block, bool allow_saves, bool price_edges,
    bool materializations) const {
    if (!options_.delayed_branch || block.instructions.empty() ||
        plan_.unfilled_slots.contains(block.id.value)) {
        return std::nullopt;
    }
    const auto terminator_index = block.instructions.size() - 1;
    const auto& terminator = block.instructions[terminator_index];
    if (terminator.delay_slot) return std::nullopt;
    if (terminator.kind == machine::InstructionKind::Return) {
        // Result placement and all body operations precede restores.
        if (duplicate_epilogue(function, block.id)) return std::nullopt;
        if (!return_transfers(function, block.id)) {
            return std::nullopt;
        }
    } else if (terminator.kind != machine::InstructionKind::Branch &&
               terminator.kind != machine::InstructionKind::ConditionalBranch &&
               terminator.kind != machine::InstructionKind::IndirectBranch) {
        return std::nullopt;
    }
    std::vector<const machine::Instruction*> sequence;
    const auto body_end = terminator_index - block_epilogue(block).size();
    bool saves = false;
    for (std::size_t index = 0; index < body_end; ++index) {
        sequence.push_back(&block.instructions[index]);
        saves = saves || movable_frame_save(block.instructions[index]);
    }
    // Leave an uninterrupted group of spill restores before a branch
    // testing the call result. A load issued in the branch slot loses
    // one cycle of separation from the code on either outgoing edge.
    if (options_.optimize_for == OptimizationGoal::Speed &&
        terminator.kind == machine::InstructionKind::ConditionalBranch) {
        auto first = body_end;
        unsigned restores = 0;
        while (first) {
            const auto& instr = block.instructions[first - 1];
            if (emits_nothing(function, instr)) { --first; continue; }
            const auto* cell = instr.operands.empty() ? nullptr :
                std::get_if<machine::StackSlotOperand>(&instr.operands.front());
            const bool load = instr.opcode == Opcode::Fload ||
                instr.opcode == Opcode::LoadSigned || instr.opcode == Opcode::LoadUnsigned;
            if (!load || !cell ||
                !function.stack_slots[cell->slot.value].spill_for) break;
            ++restores;
            --first;
        }
        if (restores >= 2 && first) {
            const auto& call = block.instructions[first - 1];
            if (call.kind == machine::InstructionKind::Call &&
                std::ranges::any_of(terminator.uses, [&](auto use) {
                    return std::ranges::any_of(call.defs, [&](auto def) {
                        return same_physical_assignment(function, def, use);
                    });
                })) return std::nullopt;
        }
    }
    // The compare slot, which only its block fills, takes the last
    // instruction that may move first. At a speed goal, a branch that
    // reads a load's result keeps between them the instructions that
    // the load's latency needs (branch_load_gap).
    std::optional<std::size_t> reserved;
    auto kept_from = sequence.size();
    const bool has_compare_slot = terminator.kind == machine::InstructionKind::ConditionalBranch &&
        floating_predicate(decode_opcode(terminator.condition_predicate)) &&
        can_hide_condition_latency(function, terminator);
    const bool speed_gap = !has_compare_slot &&
        options_.optimize_for == OptimizationGoal::Speed;
    const auto gap = saves || speed_gap
        ? branch_load_gap(subtarget_, function, block.instructions)
        : std::nullopt;
    // A slot cannot take a save that covers the load feeding the
    // branch's condition or its fused compare.
    const auto frame_kept_from = gap && saves && gap->spare < (has_compare_slot ? 2 : 1)
        ? gap->load + 1 : sequence.size();
    if (has_compare_slot) {
        if (const auto compare = scan_delay_candidates(
                function, sequence, sequence.size(), terminator,
                block.id, {}, sequence.size(), frame_kept_from)) {
            reserved = compare->first;
        }
    } else if (speed_gap && gap && gap->spare < 1) {
        kept_from = gap->load + 1;
    }
    auto found = scan_delay_candidates(
        function, sequence, sequence.size(), terminator, block.id,
        reserved, kept_from, frame_kept_from, allow_saves, materializations);
    if (!found && terminator.kind == machine::InstructionKind::Return &&
        body_end == terminator_index && !sequence.empty()) {
        // Complete the materialization in the otherwise empty slot.
        // The result stays ready at the caller's entry.
        const auto& last = *sequence.back();
        if ((last.opcode == Opcode::Ori || last.opcode == Opcode::AddLo ||
             last.opcode == Opcode::AddGotOfst) &&
            last.defs.front().kind == machine::RegisterKind::Virtual &&
            assigned_gpr(function, last.defs.front()).value_or("ra") != "ra") {
            return DelayPlan{sequence.size() - 1, 0};
        }
    }
    if (!found) return std::nullopt;
    // An annulled slot can remove a jump as well as its delay word.
    // Don't displace it with a local fill that only trades a NOP for
    // a load interlock, even when optimizing for size.
    const auto skips_jump = [&] {
        if (!selects_branch_likely() || block.successors.size() != 2 ||
            terminator.kind != machine::InstructionKind::ConditionalBranch) return false;
        const auto next = layout_successor(function, block.id);
        for (const auto to : block.successors) {
            const auto& arm = function.blocks[to.value];
            if (to == next || arm.cold != block.cold || arm.predecessors.size() != 1 ||
                edge_has_phi_copies(function, block.id, to)) continue;
            const auto bridge = forwarded_operation(function, SlotPlanning{}, to);
            if (bridge && layout_successor(function, to) != bridge->target) return true;
        }
        return false;
    };
    if (price_edges && !block.successors.empty() &&
        std::ranges::any_of(sequence, [&](const auto* value) {
            return load_gap(subtarget_, *value, &function) != 0;
        }) && (options_.optimize_for == OptimizationGoal::Speed || skips_jump())) {
        std::vector<LoadReader> followers;
        for (const auto to : block.successors) {
            const auto& target = *find_block(function, to);
            const auto own = scan_local_slot(function, target, false, false);
            followers.push_back({edge_entry_reads(subtarget_, function, block.id, target,
                own ? std::optional{own->candidate} : std::nullopt),
                edge_probability(plan_.profile_edges, block, to)});
        }
        // Moving the first load to the end can leave its incoming
        // slot empty. If that also creates a load-use wait, charge
        // the lost issue cycle when comparing local candidates.
        const auto incoming_slot = [&](std::size_t slot) {
            if (!sequence[slot]->may_load || block.predecessors.size() != 1 ||
                function.frame.begins_at(block.id) ||
                !std::ranges::all_of(std::span(sequence).first(slot),
                    [&](const auto* op) { return no_output_prefix(function, *op); })) return false;
            const auto& from = function.blocks[block.predecessors.front().value];
            if (from.instructions.empty() || from.cold != block.cold ||
                layout_successor(function, from.id) == block.id ||
                edge_has_phi_copies(function, from.id, block.id)) return false;
            const auto kind = from.instructions.back().kind;
            return (kind == machine::InstructionKind::Branch ||
                    (kind == machine::InstructionKind::ConditionalBranch && selects_branch_likely())) &&
                !scan_local_slot(function, from, false, false) &&
                profitable_edge_fill(function, from, block.id, block, slot);
        };
        // A one-operation bridge can donate its instruction to an
        // unconditional jump's slot and the jump can skip the bridge.
        const machine::Instruction* forwarded = nullptr;
        std::optional<LoadReader> continuation;
        if (terminator.kind == machine::InstructionKind::Branch &&
            block.successors.size() == 1) {
            const auto id = block.successors.front();
            const auto* target = find_block(function, id);
            if (target && target->cold == block.cold &&
                !function.frame.begins_at(id) &&
                layout_successor(function, block.id) != id &&
                !edge_has_phi_copies(function, block.id, id)) {
                if (const auto bridge = forwarded_operation(function, SlotPlanning{}, id)) {
                    forwarded = &target->instructions[bridge->instruction];
                    continuation = LoadReader{edge_entry_reads(subtarget_, function, id,
                        *find_block(function, bridge->target)), 1};
                }
            }
        }
        const auto cost = [&](std::size_t slot) -> double {
            LoadTiming timing(subtarget_, function);
            for (std::size_t i = 0; i < sequence.size(); ++i) {
                if (i != slot && i != reserved && !frame_schedule_silent(function, *sequence[i]))
                    timing.issue(sequence[i]);
            }
            if (reserved) timing.issue(sequence[*reserved]);
            timing.issue(&terminator);
            if (slot < sequence.size()) {
                timing.issue(sequence[slot]);
                const auto wait = successor_load_wait(timing, followers);
                return timing.stalls() + wait + (wait > 0 && incoming_slot(slot));
            }
            if (forwarded) {
                timing.issue(forwarded);
                return timing.stalls() + timing.wait(continuation->reads);
            }
            timing.issue();
            return timing.stalls() + successor_load_wait(timing, followers) + 1;
        };
        auto best = cost(found->first);
        for (auto limit = found->first; best > 0 && limit != 0;) {
            const auto other = scan_delay_candidates(
                function, sequence, limit, terminator, block.id,
                reserved, kept_from, frame_kept_from, allow_saves, materializations);
            if (!other) break;
            const auto candidate = cost(other->first);
            if (candidate < best) {
                best = candidate;
                found = other;
            }
            limit = other->first;
        }
        const auto empty = cost(sequence.size());
        if (empty < best || (empty == best && skips_jump())) return std::nullopt;
    }
    return DelayPlan{found->first, found->second};
}

// The last of `sequence[0, limit)` that can move past the rest of
// `sequence` into the delay slot of `terminator`, which ends `block`,
// with the displacement a moved load adds; `reserved` goes elsewhere,
// those from `kept_from` on stay, and a candidate passes them as the
// rest.
std::optional<std::pair<std::size_t, std::int64_t>> FunctionPlanner::scan_delay_candidates(
    const machine::Function& function,
    const std::vector<const machine::Instruction*>& sequence,
    std::size_t limit, const machine::Instruction& terminator,
    machine::BlockId block,
    std::optional<std::size_t> reserved,
    std::size_t kept_from,
    std::size_t frame_kept_from,
    bool allow_saves, bool materializations) const {
    // Instructions the scan cannot move a candidate across. Loads pass
    // loads.
    const auto barrier = [](const machine::Instruction& value) {
        return (value.kind != machine::InstructionKind::Target &&
                value.kind != machine::InstructionKind::Copy) ||
            value.may_store || value.has_side_effects || value.patch;
    };
    // Same virtual register or same physical storage, including
    // physical uses, definitions, clobbers, and home registers.
    const auto physical = [&](machine::Register value)
        -> std::optional<std::uint32_t> {
        if (value.kind == machine::RegisterKind::Physical) {
            return value.id;
        }
        if (const auto color = machine::storage_register(function, value.id)) {
            return color->value;
        }
        return std::nullopt;
    };
    const auto conflicts = [&](machine::Register left,
                               const std::vector<machine::Register>&
                                   right) {
        const auto storage = physical(left);
        return std::any_of(right.begin(), right.end(),
                           [&](machine::Register value) {
                               return value == left ||
                                   (storage && physical(value) == storage);
                           });
    };
    // A load or store through a base register and a displacement.
    const auto pointer_access = [](const machine::Instruction& value) {
        switch (decode_opcode(value.opcode)) {
        case Opcode::PointerLoadSigned:
        case Opcode::PointerLoadUnsigned:
        case Opcode::FpointerLoad:
        case Opcode::PointerStore:
        case Opcode::FpointerStore:
            return value.kind == machine::InstructionKind::Target &&
                !std::holds_alternative<machine::SymbolOperand>(
                    value.operands.back());
        default: return false;
        }
    };
    // The constant an in-place increment `base = base + k` adds.
    const auto base_increment =
        [&](const machine::Instruction& crossed,
            machine::Register base) -> std::optional<std::int64_t> {
        const auto opcode = decode_opcode(crossed.opcode);
        if ((opcode != Opcode::Add && opcode != Opcode::PointerOffset) ||
            crossed.kind != machine::InstructionKind::Target ||
            crossed.defs.size() != 1 || crossed.uses.size() != 1 ||
            crossed.operands.size() != 2 || !physical(base) ||
            physical(crossed.defs.front()) != physical(base) ||
            physical(crossed.uses.front()) != physical(base)) {
            return std::nullopt;
        }
        const auto* amount =
            std::get_if<machine::ImmediateOperand>(&crossed.operands[1]);
        if (!amount) return std::nullopt;
        return static_cast<std::int64_t>(amount->value);
    };
    // A copy within one register emits nothing: it neither moves nor
    // stands in the way, even when it writes a bound register.
    const auto silent = [&](const machine::Instruction& value) {
        return (value.kind == machine::InstructionKind::Copy && emits_nothing(function, value)) ||
            (value.opcode == Opcode::Reinterpret && no_output_prefix(function, value));
    };
    bool adjacent = limit == sequence.size();
    const bool naked_jump = hir_.function(function.source).naked &&
        terminator.kind == machine::InstructionKind::IndirectBranch;
    for (std::size_t candidate_index = limit; candidate_index-- > 0;) {
        const auto& candidate = *sequence[candidate_index];
        if (silent(candidate)) continue;
        // A bound destination makes the copy observable. Only move it
        // over the jump itself, after checking the target register. The
        // release of a frame moves over nothing else either.
        const bool last = std::exchange(adjacent, false) &&
            (naked_jump ? candidate.kind == machine::InstructionKind::Copy
                        : in_frame_region(candidate, machine::FrameRegion::BodyRestore));
        // An operation that may trap is still the last one before the
        // slot unless the branch's own comparison may trap; nothing
        // earlier passes it. A store passes no memory access.
        const bool trapping = trap_only(candidate);
        const bool frame_save = movable_frame_save(candidate);
        if (prologue_save(candidate) && !(frame_save && allow_saves)) continue;
        const bool store = frame_save || slot_store(function, candidate);
        if ((barrier(candidate) && !trapping && !store && !last) ||
            (trapping && trapping_branch(terminator))) {
            break;
        }
        // A load keeps its order with a comparison that may trap.
        if (candidate_index == reserved || candidate_index >= kept_from ||
            (frame_save && candidate_index >= frame_kept_from) ||
            !can_fill_delay_slot(function, candidate, terminator,
                                 block, materializations, last) ||
            (candidate.may_load && trapping_branch(terminator))) {
            if (trapping || store || (last && candidate.has_side_effects)) break;
            continue;
        }
        bool legal = true;
        const bool temporary = names_temporary(function, candidate);
        std::int64_t displacement{};
        for (std::size_t between = candidate_index + 1;
             between < sequence.size() && legal; ++between) {
            const auto& crossed = *sequence[between];
            if (silent(crossed)) continue;
            // A load or store follows an increment of its base by
            // subtracting the increment from its displacement; a store
            // of the base itself would store the incremented value.
            if (pointer_access(candidate)) {
                const auto base = candidate.uses.front();
                if (const auto amount = base_increment(crossed, base)) {
                    legal = std::none_of(
                        candidate.defs.begin(), candidate.defs.end(),
                        [&](machine::Register definition) {
                            return conflicts(definition, crossed.uses);
                        }) &&
                        (!store ||
                         !conflicts(candidate.uses.back(), {base}));
                    displacement -= *amount;
                    continue;
                }
            }
            legal = (!barrier(crossed) || prologue_save(crossed)) &&
                !(store && crossed.may_load) && !(temporary && may_take_temporaries(function, crossed)) &&
                std::none_of(candidate.defs.begin(), candidate.defs.end(),
                             [&](machine::Register definition) {
                                 return conflicts(definition,
                                                  crossed.uses) ||
                                     conflicts(definition, crossed.defs) ||
                                     conflicts(definition,
                                               crossed.clobbers);
                             }) &&
                std::none_of(candidate.uses.begin(), candidate.uses.end(),
                             [&](machine::Register use) {
                                 if (frame_save && use.id >= fpr_physical_base) {
                                     const auto writes = [&](const auto& regs) {
                                         return std::ranges::any_of(regs, [&](auto reg) {
                                             const auto id = physical(reg);
                                             return id && same_storage(use.id, *id);
                                         });
                                     };
                                     return writes(crossed.defs) || writes(crossed.clobbers);
                                 }
                                 return conflicts(use, crossed.defs) ||
                                     conflicts(use, crossed.clobbers);
                             });
        }
        if (legal && displacement != 0) {
            const auto* immediate =
                std::get_if<machine::ImmediateOperand>(
                    &candidate.operands.back());
            const auto moved = displacement +
                (immediate ? static_cast<std::int64_t>(immediate->value)
                           : 0);
            legal = moved >= std::numeric_limits<std::int16_t>::min() &&
                moved <= std::numeric_limits<std::int16_t>::max();
        }
        if (legal) return std::pair{candidate_index, displacement};
        if (trapping || store) break;
    }
    return std::nullopt;
}

// A branch whose own block offers no delay-slot instruction can take one
// from the block that falls into it, when that is its only predecessor.
void FunctionPlanner::plan_cross_block_delays(const machine::Function& function, SlotPlanning& slots) {
    slots.preceding.clear();
    if (!options_.delayed_branch) return;
    for (const auto& block : function.blocks) {
        if (block.instructions.empty() || block.id == function.entry ||
            block.predecessors.size() != 1 ||
            plan_.unfilled_slots.contains(block.id.value) ||
            function.frame.begins_at(block.id) ||
            block.instructions.back().kind ==
                machine::InstructionKind::Return ||
            scan_local_slot(function, block) ||
            std::any_of(function.labels.begin(), function.labels.end(),
                        [&](const machine::Function::LocalLabel& label) {
                            return label.block == block.id;
                        })) {
            continue;
        }
        const auto predecessor_id = block.predecessors.front();
        const auto* predecessor = find_block(function, predecessor_id);
        if (!predecessor ||
            predecessor->id == block.id ||
            predecessor->instructions.empty() ||
            predecessor->instructions.back().kind !=
                machine::InstructionKind::Branch ||
            layout_successor(function, predecessor->id) != block.id ||
            edge_has_phi_copies(function, predecessor->id, block.id) ||
            plan_.framed[predecessor->id.value] != plan_.framed[block.id.value]) {
            continue;
        }
        // With two non-fallthrough destinations the conditional and
        // the following jump each have a slot. Preserve the successor
        // donors before pulling an instruction out of the predecessor.
        const auto& branch = block.instructions.back();
        bool latch = false;
        if (selects_branch_likely() && branch.kind == machine::InstructionKind::ConditionalBranch &&
            branch.operands.size() >= 3) {
            const auto yes = std::get<machine::BlockOperand>(branch.operands[1]).target;
            const auto no = std::get<machine::BlockOperand>(branch.operands[2]).target;
            const auto next = layout_successor(function, block.id);
            if (next != yes && next != no &&
                (forwardable_arm(function, yes) || forwardable_arm(function, no))) continue;
            // A split latch can put an already executed update in its
            // ordinary slot. Keep the exit jump's own successor slot.
            if (next != yes && next != no &&
                options_.optimize_for == OptimizationGoal::Speed &&
                block.sampled_executions().value_or(0) &&
                !edge_has_phi_copies(function, block.id, yes) &&
                !edge_has_phi_copies(function, block.id, no)) {
                const auto& exit = function.blocks[no.value];
                const auto first = std::ranges::find_if_not(exit.instructions,
                    [&](const auto& op) { return no_output_prefix(function, op); });
                if (first != exit.instructions.end() && slot_store(function, *first)) {
                    const auto headers = native::innermost_loop_headers(function);
                    latch = headers[block.id.value] == yes.value &&
                            headers[no.value] != yes.value;
                }
            }
        }
        std::vector<const machine::Instruction*> sequence;
        const auto limit = predecessor->instructions.size() - 1;
        for (std::size_t index = 0; index < limit; ++index) {
            sequence.push_back(&predecessor->instructions[index]);
        }
        for (std::size_t index = 0;
             index + 1 < block.instructions.size(); ++index) {
            const auto& op = block.instructions[index];
            if (!latch || !phi_instruction(op)) sequence.push_back(&op);
        }
        const auto found = scan_delay_candidates(
            function, sequence, limit, block.instructions.back(),
            block.id);
        if (latch && found) {
            const auto& op = *sequence[found->first];
            if (op.may_load || op.may_store || op.has_side_effects ||
                op.may_trap || op.frame_effect || !op.clobbers.empty()) continue;
        }
        if (found) {
            slots.preceding.emplace(
                block.id.value,
                CrossBlockDelay{predecessor->id, found->first,
                                found->second, latch});
        }
    }
}

// Physical registers by number, the FPRs after the GPRs.
PhysicalSet FunctionPlanner::physical_registers(const machine::Function& function,
                               machine::Register value) const {
    return register_units(subtarget_, function, value);
}

// A branch whose own block offers nothing for its delay slot may run
// its target's first operation there and resume after it
// (plan_successor_delay_slots). When that operation cannot run in a
// slot, the first later one of the target that can, and that may move
// before every operation ahead of it, leads the target instead.
// Whether an operation reads or writes HI or LO, which value tokens
// rather than registers order.
bool FunctionPlanner::hilo_access(const machine::Function& function,
                        const machine::Instruction& value) {
    const auto token = [&](const machine::Register& register_value) {
        return register_value.kind == machine::RegisterKind::Virtual &&
            register_value.id < function.virtual_register_classes.size() &&
            function.virtual_register_classes[register_value.id] ==
                machine::VirtualRegisterClass::Memory;
    };
    if (value.kind == machine::InstructionKind::Target) {
        switch (decode_opcode(value.opcode)) {
        case Opcode::MulStart:
        case Opcode::MultuStart:
        case Opcode::DivStart:
        case Opcode::DivuStart:
        case Opcode::MoveFromLo:
        case Opcode::MoveFromHi:
        case Opcode::Mul:
        case Opcode::Mulhs:
        case Opcode::Mulhu:
        case Opcode::Sdiv:
        case Opcode::Udiv:
        case Opcode::Srem:
        case Opcode::Urem:
        case Opcode::Sdivrem:
        case Opcode::Udivrem:
        case Opcode::MulAcc:
        case Opcode::WordAccumulatorInit:
        case Opcode::UnsignedProductAccumulate:
        case Opcode::WordProductAccumulate:
        case Opcode::WordProductSubtract:
        case Opcode::WordAccumulatorResult:
            return true;
        default: break;
        }
    }
    return std::any_of(value.uses.begin(), value.uses.end(), token) ||
        std::any_of(value.defs.begin(), value.defs.end(), token);
}

// Whether an operation separates two that the emitter would otherwise
// separate with a NOP: floating multiplies under -mfix4300, an FPU
// transfer and a reader of its register, and HI/LO accesses.
bool FunctionPlanner::separates_hazard(const machine::Function& function,
                      const machine::Instruction& before,
                      const machine::Instruction& after) const {
    if (hilo_access(function, before) || hilo_access(function, after)) {
        return true;
    }
    const auto opcode_of = [](const machine::Instruction& value) {
        return value.kind == machine::InstructionKind::Target
            ? decode_opcode(value.opcode) : Opcode::None;
    };
    const auto first = opcode_of(before);
    // Lending this word to an incoming transfer can reopen the merge
    // load-use gap on every other traversal of the block.
    if (options_.optimize_for == OptimizationGoal::Speed &&
        (first == Opcode::MemoryLwr || first == Opcode::MemoryLdr) &&
        load_gap(subtarget_, before, &function) &&
        (register_units(subtarget_, function, before.defs) &
         register_units(subtarget_, function, after.uses)).any()) return true;
    if (first == Opcode::Fmul && opcode_of(after) == Opcode::Fmul) {
        return subtarget_.has_feature(Feature::Fix4300);
    }
    return (first == Opcode::Freinterpret || first == Opcode::Fconstant ||
            bank_transfer(first)) &&
        !subtarget_.has_feature(Feature::FpuTransferInterlocks) &&
        std::any_of(after.uses.begin(), after.uses.end(),
                    [&](const machine::Register& use) {
                        return std::find(before.defs.begin(),
                                         before.defs.end(),
                                         use) != before.defs.end();
                    });
}

// The registers a block's PHIs take from `predecessor` and those they
// define, as the edge's parallel copies read and write them.
std::pair<PhysicalSet, PhysicalSet> FunctionPlanner::phi_edge_registers(
    const machine::Function& function, const machine::Block& block,
    machine::BlockId predecessor) const {
    PhysicalSet read;
    PhysicalSet written;
    for (const auto& phi : block.instructions) {
        if (!phi_instruction(phi) || phi.defs.size() != 1) continue;
        written |= physical_registers(function, phi.defs.front());
        for (std::size_t index = 0; index + 1 < phi.operands.size();
             index += 2) {
            const auto* from =
                std::get_if<machine::BlockOperand>(&phi.operands[index]);
            const auto* value = std::get_if<machine::RegisterOperand>(
                &phi.operands[index + 1]);
            if (from && value && from->target == predecessor) {
                read |= physical_registers(function, value->value);
            }
        }
    }
    return {read, written};
}

// The physical registers live on the edge from `predecessor` into
// `successor`, before that edge's PHI copies.
PhysicalSet FunctionPlanner::live_on_edge(const machine::Function& function,
                         machine::BlockId predecessor,
                         machine::BlockId successor) const {
    const auto* block = find_block(function, successor);
    if (!block || successor.value >= plan_.live_in.size()) {
        return PhysicalSet{}.set();
    }
    // A write taken from a nonreturning arm need not have a save or
    // appear in our call summary. Never speculate it onto a return path.
    if (!plan_.return_paths.all() && plan_.return_paths.contains(successor)) {
        const auto* source = find_block(function, predecessor);
        if (!source || std::ranges::any_of(source->successors, [&](auto id) {
                return !plan_.return_paths.contains(id);
            })) return PhysicalSet{}.set();
    }
    const auto [read, written] =
        phi_edge_registers(function, *block, predecessor);
    return (plan_.live_in[successor.value] & ~written) | read;
}

// A backward solution of the physical registers live into each block.
// An instruction reads the registers of its uses and, for a call, those
// of the values split around it; it writes those of its definitions
// and clobbers. A block's PHIs read their incoming registers on each
// edge. Functions whose registers have effects outside Machine IR
// operands (naked bodies, implicit register effects, a branch back to the entry
// with its parameter captures) get no solution.
void FunctionPlanner::compute_physical_liveness(const machine::Function& function) {
    plan_.return_paths = machine::return_paths(function);
    plan_.live_in.clear();
    plan_.static_addresses.clear();
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            const auto* symbol =
                (value.opcode == Opcode::GlobalAddress ||
                 value.opcode == Opcode::AddLo || value.opcode == Opcode::AddGotOfst) &&
                        value.defs.size() == 1 &&
                        value.defs.front().kind ==
                            machine::RegisterKind::Virtual &&
                        value.operands.size() == 1
                    ? std::get_if<machine::SymbolOperand>(
                          &value.operands.front())
                    : nullptr;
            if (symbol && symbol->object && !symbol->is_function) {
                plan_.static_addresses.emplace(value.defs.front().id, *symbol);
            }
        }
    }
    const auto count = function.blocks.size();
    if (plan_.naked_writable || plan_.opaque_forms) return;
    for (const auto& block : function.blocks) {
        if (block.id.value >= count) return;
        if (std::find(block.successors.begin(), block.successors.end(),
                      function.entry) != block.successors.end()) {
            return;
        }
    }
    const auto transfer = [&](const machine::Block& block,
                              PhysicalSet live) {
        for (auto item = block.instructions.rbegin();
             item != block.instructions.rend(); ++item) {
            if (phi_instruction(*item)) continue;
            for (const auto& definition : item->defs) {
                live &= ~physical_registers(function, definition);
            }
            for (const auto& clobber : item->clobbers) {
                live &= ~physical_registers(function, clobber);
            }
            for (const auto& use : item->uses) {
                live |= physical_registers(function, use);
            }
            for (const auto& split : item->live_across_call) {
                live |= physical_registers(function, split);
            }
        }
        return live;
    };
    std::vector<PhysicalSet> live_in(count);
    for (bool changed = true; changed;) {
        changed = false;
        for (auto item = function.layout.rbegin();
             item != function.layout.rend(); ++item) {
            const auto* block = find_block(function, *item);
            if (!block) continue;
            PhysicalSet out;
            for (const auto successor : block->successors) {
                const auto* next = find_block(function, successor);
                if (!next) continue;
                const auto [read, written] =
                    phi_edge_registers(function, *next, block->id);
                out |= (live_in[successor.value] & ~written) | read;
            }
            const auto in = transfer(*block, out);
            if (in != live_in[block->id.value]) {
                live_in[block->id.value] = in;
                changed = true;
            }
        }
    }
    plan_.live_in = std::move(live_in);
}

// A load that cannot fault wherever it runs: a naturally aligned load
// inside a defined, ordinary static object, whose storage the program
// may read for its whole run. Weak, aliased, and fixed-address objects
// may lack that storage.
bool FunctionPlanner::nonfaulting_load(const machine::Instruction& load) const {
    const auto opcode = decode_opcode(load.opcode);
    if (load.has_side_effects || load.may_store || load.defs.size() != 1 ||
        load.operands.empty()) {
        return false;
    }
    std::optional<machine::SymbolOperand> address;
    if (opcode == Opcode::GlobalLoadSigned ||
        opcode == Opcode::GlobalLoadUnsigned ||
        opcode == Opcode::FglobalLoad) {
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(
                &load.operands.front())) {
            address = *symbol;
        }
    } else if ((opcode == Opcode::PointerLoadSigned ||
                opcode == Opcode::PointerLoadUnsigned ||
                opcode == Opcode::FpointerLoad) &&
               !load.uses.empty()) {
        if (const auto* low = std::get_if<machine::SymbolOperand>(
                &load.operands.back())) {
            // The base of a %lo access can include a runtime index.
            // Check the effective address of the original memory access.
            if (!load.memory || !low->object) return false;
            const auto& effective = load.memory->address;
            if (effective.base != mir::MemoryAddress::Base::Object ||
                effective.id != low->object->value || effective.index) return false;
            address = *low;
            address->addend = effective.offset;
        } else if (const auto found =
                       load.uses.front().kind ==
                               machine::RegisterKind::Virtual
                           ? plan_.static_addresses.find(load.uses.front().id)
                           : plan_.static_addresses.end();
                   found != plan_.static_addresses.end()) {
            address = found->second;
            if (const auto* displacement =
                    std::get_if<machine::ImmediateOperand>(
                        &load.operands.back());
                displacement && load.operands.size() == 2) {
                address->addend +=
                    static_cast<std::int64_t>(displacement->value);
            }
        }
    }
    if (!address || !address->object || address->is_function) {
        return false;
    }
    const auto& object = hir_.object(*address->object);
    if (!object.definition || object.weak || object.alias_target ||
        object.weakref_target || object.fixed_address ||
        object.is_thread_local) {
        return false;
    }
    const auto size =
        storage_size(hir_, object.type, subtarget_.target());
    const auto alignment = std::max<std::uint64_t>(
        object.minimum_alignment,
        hir::layout_alignment(hir_, object.type, subtarget_.target())
            .value_or(1));
    const auto access = std::max<std::uint64_t>(
        1U, (load.defs.front().mode.bits + 7U) / 8U);
    return address->addend >= 0 &&
        static_cast<std::uint64_t>(address->addend) % access == 0 &&
        alignment % access == 0 &&
        static_cast<std::uint64_t>(address->addend) + access <= size;
}

// An earlier load has already proved an address accessible. A typed
// member access also names its containing record under the effective-type
// rules. Use that extent only with a matching base, index and record
// placement, and get alignment from the machine load that actually ran.
// Return the displacement between the two reads for the slot price.
std::optional<std::uint64_t> FunctionPlanner::previous_element_load(
    const machine::Function& function, const machine::Block& source,
    const machine::Instruction& load) const {
    if (!load.memory || !displacement_access(load, subtarget_)) return std::nullopt;
    const auto base = load.uses.front();
    const auto assigned = assigned_gpr(function, base);
    if (!assigned || *assigned == "at") return std::nullopt;
    const auto read_base = physical_registers(function, base);
    if (read_base.none()) return std::nullopt;
    const auto& wanted = *load.memory;
    if (!wanted.size || wanted.size * 8 != load.defs.front().mode.bits) return std::nullopt;
    const auto displacement = [](const machine::Instruction& op) {
        if (op.operands.size() == 2) {
            if (const auto* imm = std::get_if<machine::ImmediateOperand>(&op.operands.back()))
                return static_cast<std::int64_t>(imm->value);
        }
        return std::int64_t{0};
    };
    const auto covers = [&](const machine::Instruction& prior) {
        if (!prior.may_load || !prior.memory || !displacement_access(prior, subtarget_) ||
            !single_delay_slot_instruction(function, prior) ||
            !same_physical_assignment(function, prior.uses.front(), base)) return false;
        const auto& seen = *prior.memory;
        if (!seen.size || seen.size * 8 != prior.defs.front().mode.bits ||
            seen.size % wanted.size != 0) return false;
        const auto delta = static_cast<__int128_t>(displacement(load)) - displacement(prior);
        if (delta % wanted.size != 0) return false;
        if (delta >= 0 && delta + wanted.size <= seen.size) return true;
        const auto& x = wanted.address;
        const auto& y = seen.address;
        return wanted.sharing && wanted.sharing == seen.sharing &&
            wanted.sharing->placement && !wanted.sharing->placement->loose &&
            wanted.record_offset && seen.record_offset &&
            x.base == y.base && x.id == y.id && x.index == y.index && x.scale == y.scale &&
            delta == static_cast<__int128_t>(x.offset) - y.offset &&
            delta == static_cast<__int128_t>(*wanted.record_offset) - *seen.record_offset &&
            static_cast<__int128_t>(*wanted.record_offset) + wanted.size <=
                wanted.sharing->placement->size &&
            static_cast<__int128_t>(*seen.record_offset) + seen.size <=
                wanted.sharing->placement->size;
    };
    const auto barrier = [&](const machine::Instruction& op) {
        return op.kind == machine::InstructionKind::Call || op.opcode == Opcode::Machine ||
            op.has_side_effects || op.may_store || op.may_trap || op.patch ||
            op.frame_effect || op.local_program || op.opcode == Opcode::LifetimeStart ||
            op.opcode == Opcode::LifetimeEnd ||
            ((register_units(subtarget_, function, op.defs) |
              register_units(subtarget_, function, op.clobbers)) & read_base).any();
    };
    auto at = &source;
    for (unsigned depth = 0; depth != 4; ++depth) {
        if (at->instructions.empty() || barrier(at->instructions.back())) break;
        const auto& slot = at->instructions.back().delay_slot;
        if (slot && slot->opcode != Opcode::Nop) break;
        for (auto next = at->instructions.rbegin() + 1; next != at->instructions.rend(); ++next) {
            if (barrier(*next)) return std::nullopt;
            if (covers(*next)) {
                const auto delta = static_cast<__int128_t>(displacement(load)) - displacement(*next);
                return static_cast<std::uint64_t>(delta < 0 ? -delta : delta);
            }
            if (!no_output_prefix(function, *next) &&
                !single_delay_slot_instruction(function, *next)) return std::nullopt;
        }
        if (at->predecessors.size() != 1 || at->id == function.entry ||
            labeled_block(function, at->id)) break;
        const auto before = at->predecessors.front();
        if (before == at->id || edge_has_phi_copies(function, before, at->id)) break;
        at = find_block(function, before);
        if (!at) break;
    }
    return std::nullopt;
}


// An operation that a branch's delay slot may run on both edges
// although only one of them would: one instruction that neither
// touches memory, other than a load that cannot fault, nor raises an
// exception, defining one register. A floating copy moves bits without
// arithmetic.
bool FunctionPlanner::speculative_delay_instruction(
    const machine::Function& function,
    const machine::Instruction& candidate, const machine::Block* source,
    std::optional<machine::BlockId> donor, unsigned* bypass_cost) const {
    if (!single_delay_slot_instruction(function, candidate) ||
        candidate.has_side_effects || candidate.may_store ||
        candidate.defs.size() != 1) {
        return false;
    }
    if (candidate.may_load) {
        if (nonfaulting_load(candidate)) return true;
        if (!source || !donor || options_.optimize_for != OptimizationGoal::Speed) return false;
        const bool indexed = candidate.memory && candidate.memory->indexed_faultless &&
            candidate.memory->size == (candidate.defs.front().mode.bits + 7U) / 8U;
        const auto previous = indexed ? std::nullopt : previous_element_load(function, *source, candidate);
        if (!indexed && !previous) return false;
        if (!bypass_cost && !source->sampled_executions().value_or(0)) return true;
        // The donor path saves an issue cycle. The bypass path instead
        // issues an extra memory request: budget its issue and load gap
        // before the usual edge interlock checks price the fill.
        const auto probability = edge_probability(plan_.profile_edges, *source, *donor);
        const auto traffic = 1 + load_gap(subtarget_, candidate, &function);
        if (bypass_cost) *bypass_cost = traffic;
        else if (probability <= (1 - probability) * traffic) return false;
        // A witness in a definitely different line does not cover the
        // new request's cache cost on a path that did not read it.
        if (!previous || probability == 1) return true;
        const auto caches = subtarget_.caches();
        const auto data = std::ranges::find_if(caches, [](const auto& cache) {
            return cache.kind == CacheKind::Data || cache.kind == CacheKind::Unified;
        });
        if (data == caches.end() || !data->line || *previous < data->line) return true;
        if (!bypass_cost) return false;
        // A competing slot lets us price this risk on the bypass edge.
        // Budget one extra line in units of the original access.
        *bypass_cost += static_cast<unsigned>(data->line / candidate.memory->size);
        return true;
    }
    if (candidate.kind == machine::InstructionKind::Copy) return true;
    switch (decode_opcode(candidate.opcode)) {
    case Opcode::MoveGpr:
    case Opcode::MovS:
    case Opcode::MovD:
    case Opcode::Constant:
    case Opcode::GlobalHigh:
    case Opcode::StackAddress:
    case Opcode::GlobalAddress:
    case Opcode::PointerOffset:
    case Opcode::IndexedAddress:
    case Opcode::Reinterpret:
    // A multiply writes only HI and LO, which no block reads before its
    // own multiply writes them. A division would hold the divider far
    // longer on the path that does not need it.
    case Opcode::MulStart:
    case Opcode::MultuStart:
    case Opcode::Neg:
    case Opcode::Not:
    case Opcode::Iszero:
    case Opcode::Add:
    case Opcode::Sub:
    case Opcode::And:
    case Opcode::Or:
    case Opcode::Xor:
    case Opcode::Shl:
    case Opcode::ShrS:
    case Opcode::ShrU:
    case Opcode::Extract: return true;
    default: {
        const auto opcode = decode_opcode(candidate.opcode);
        return order_test(candidate) || (opcode >= Opcode::CmpEq && opcode <= Opcode::CmpUge);
    }
    }
}

// A conditional branch whose delay slot nothing else fills runs the
// first eligible operation of its uniquely entered fallthrough, or
// searches past an ineligible head for a profitable independent donor.
// The result must be dead on the taken edge. At speed goals compare
// the two useful fills, including any transfer the taken slot bypasses.
void FunctionPlanner::plan_fallthrough_delays(const machine::Function& function, SlotPlanning& slots) {
    slots.fallthrough.clear();
    if (!options_.delayed_branch || plan_.live_in.empty()) return;
    // An empty Release 6 slot can disappear with a compact branch.
    const bool extend = options_.schedule_insns2 &&
        options_.optimize_for == OptimizationGoal::Speed && !release6(subtarget_);
    const auto depths = native::loop_depths(function);
    for (const auto& block : function.blocks) {
        if (block.instructions.empty() ||
            plan_.skipped_layout.contains(block.id.value) ||
            plan_.unfilled_slots.contains(block.id.value) ||
            scan_local_slot(function, block) ||
            slots.preceding.contains(block.id.value)) {
            continue;
        }
        const auto& branch = block.instructions.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            branch.condition_predicate == Opcode::Machine ||
            branch.operands.size() < 3) {
            continue;
        }
        const auto* yes =
            std::get_if<machine::BlockOperand>(&branch.operands[1]);
        const auto* no =
            std::get_if<machine::BlockOperand>(&branch.operands[2]);
        const auto next = layout_successor(function, block.id);
        if (!yes || !no || yes->target == no->target || !next ||
            (*next != yes->target && *next != no->target)) {
            continue;
        }
        const auto taken = *next == yes->target ? no->target
                                                : yes->target;
        const auto* fallthrough = find_block(function, *next);
        const bool prologue = function.frame.begins_at(*next);
        if (!fallthrough || fallthrough->predecessors.size() != 1 ||
            fallthrough->id == function.entry ||
            labeled_block(function, fallthrough->id) ||
            (prologue ? !extend || plan_.pinned_frame ||
                            function.frame.program->target_stack_effects
                      : plan_.framed[block.id.value] != plan_.framed[next->value]) ||
            edge_has_phi_copies(function, block.id, *next) ||
            edge_has_phi_copies(function, block.id, taken)) {
            continue;
        }
        const bool exits = depths[taken.value] < depths[block.id.value] &&
            depths[next->value] >= depths[block.id.value];
        constexpr double rare = 0.25;
        const bool rarely_taken = options_.optimize_for == OptimizationGoal::Speed &&
            edge_probability(plan_.profile_edges, block, taken) <= rare;
        const auto edge = slots.edges.find(edge_key(block.id, taken));
        const bool compete = options_.optimize_for == OptimizationGoal::Speed &&
            edge != slots.edges.end() && !edge->second.speculative;
        const bool prefer_fallthrough = rarely_taken || (exits && !move_bridge(function, block.id, taken));
        if (!compete && edge != slots.edges.end() && !prefer_fallthrough) {
            // At size goals try a direct donor before duplicating a
            // word beyond an empty jump. Threading already bypasses
            // that jump, so only the private donor saves a word.
            if (options_.optimize_for == OptimizationGoal::Speed ||
                edge->second.successor == taken || edge->second.elide_original ||
                edge->second.forward) continue;
        }
        std::size_t first = 0;
        const auto& instructions = fallthrough->instructions;
        while (first < instructions.size() &&
               no_output_prefix(function, instructions[first])) {
            ++first;
        }
        const auto own = scan_local_slot(function, *fallthrough);
        const auto given = given_delay_instruction(slots, fallthrough->id);
        auto live_taken = live_on_edge(function, block.id, taken);
        if (prologue) {
            // A return that bypasses the frame also bypasses its restores.
            live_taken.set(29).set(31);
            for (const auto& op : function.frame.program->prologue) {
                if (op.opcode != Opcode::FrameSave) continue;
                for (const auto& transfer : op.frame_effect->transfers) {
                    live_taken |= physical_registers(function, transfer.reg);
                }
            }
            for (const auto& component : function.frame.components) {
                live_taken |= physical_registers(function, component.saved);
            }
        }
        const auto issue = [&](LoadTiming& timing, const machine::Instruction& op) {
            if (no_output_prefix(function, op)) return;
            timing.issue(&op, true);
            if (op.kind == machine::InstructionKind::Call) {
                timing.issue(op.delay_slot.get(), true);
                timing.enter_callee(op);
            }
        };
        std::optional<LoadTiming> at_branch;
        unsigned baseline = 0;
        const auto finish = [&](LoadTiming timing, std::size_t skip) {
            for (std::size_t i = 0; i < instructions.size(); ++i) {
                if (i != skip) issue(timing, instructions[i]);
            }
            return timing.cycles();
        };
        const auto probability = edge_probability(plan_.profile_edges, block, *next);
        // Both encodings pay for the delay word, even when annulled.
        // Only an edge that uses the donor saves its separate issue.
        double best = 0;
        if (compete) {
            const auto& offer = edge->second;
            const bool jump = offer.forward && layout_successor(function, offer.successor) != offer.forward;
            best = -(1 - probability) * (jump ? 2 : 1);
        }
        for (auto index = first; index + 1 < instructions.size();
             ++index) {
            const auto& candidate = instructions[index];
            // An ordinary slot also executes on the edge where the
            // likely form would already have issued useful work. Budget
            // that extra execution, including traffic for a proven load.
            unsigned bypass = compete ? 1 : 0;
            if (!speculative_delay_instruction(function, candidate, &block, *next,
                                                compete ? &bypass : nullptr) ||
                (split_hilo_start(decode_opcode(candidate.opcode)) &&
                 !hilo_writer_fits_slot(function, block.id)) ||
                (physical_registers(function, candidate.defs.front()) & live_taken).any()) {
                continue;
            }
            // A direct fill avoids an annul on the hot path. To reorder
            // that path at the expense of useful taken work, the source
            // must account for at least the same hot fraction of its
            // private successor's samples. Allow small sampling errors.
            if (index != first && compete && !exits) {
                const auto count = block.sampled_executions();
                const auto visits = fallthrough->sampled_executions().value_or(0);
                if (count && static_cast<double>(*count) <
                    (1 - rare) * static_cast<double>(visits)) continue;
                // A load between a producer and its reader is already
                // covering latency. Keep that separation when moving
                // it would also add a speculative memory request.
                if (candidate.may_load && !nonfaulting_load(candidate)) {
                    auto before = index - 1;
                    auto after = index + 1;
                    while (before > first && no_output_prefix(function, instructions[before])) --before;
                    while (after + 1 < instructions.size() &&
                           no_output_prefix(function, instructions[after])) ++after;
                    if ((register_units(subtarget_, function, instructions[before].defs) &
                         register_units(subtarget_, function, instructions[after].uses)).any()) continue;
                }
            }
            const bool existing = !prologue &&
                (index == first || may_lead(function, instructions, first, index)) &&
                profitable_edge_fill(function, block, *next, *fallthrough, index);
            if (!existing &&
                (!extend || index == first || no_output_prefix(function, candidate) ||
                 (register_units(subtarget_, function, candidate.clobbers) & live_taken).any() ||
                 !may_lead(function, instructions, first, index, true))) {
                continue;
            }
            // The operation may already fill the fallthrough block's
            // own slot, one of its successor's, or that of the first
            // call after it.
            if ((own && own->candidate == index) || given == index) {
                continue;
            }
            const auto call = std::find_if(
                instructions.begin() + static_cast<std::ptrdiff_t>(index) + 1,
                instructions.end(), [](const machine::Instruction& value) {
                    return value.kind == machine::InstructionKind::Call;
                });
            if (call != instructions.end() &&
                scan_call_slot(function, *fallthrough,
                                    static_cast<std::size_t>(call - instructions.begin())) ==
                    index) {
                continue;
            }
            if (existing && !compete) {
                slots.fallthrough.insert_or_assign(block.id.value, FallthroughDelay{*next, index});
                break;
            }
            if (!at_branch) {
                at_branch.emplace(subtarget_, function);
                for (const auto& op : block.instructions) issue(*at_branch, op);
                auto empty = *at_branch;
                empty.issue();
                baseline = finish(empty, instructions.size());
            }
            auto filled = *at_branch;
            filled.issue(&candidate, true);
            const auto donor_cycles = finish(filled, index);
            if (donor_cycles > baseline) continue;
            const auto taken_cycles = filled.cycles() - at_branch->cycles() - 1;
            // Price both ordinary and likely offers in useful issues.
            // A direct fill still removes one issue if it exposes a
            // load gap. Require a cycle saving for a deeper search.
            const auto saved = existing ? 1U : baseline - donor_cycles;
            const auto cost = (1 - probability) * (taken_cycles + bypass) - probability * saved;
            if (cost < best || (compete && cost == best && prefer_fallthrough &&
                                !slots.fallthrough.contains(block.id.value))) {
                best = cost;
                slots.fallthrough.insert_or_assign(block.id.value, FallthroughDelay{*next, index});
            }
            // Compare against the normal donor, preserving the scan's
            // preference for a direct fill over reordering the block.
            if (existing) break;
        }
    }
}

// Keeps the fallthrough delays whose block the emitted layout places
// right after the branch, and records what each such block lends.
void FunctionPlanner::settle_fallthrough_delays(const machine::Function& function, SlotPlanning& slots) {
    slots.lent.clear();
    std::vector<machine::BlockId> emitted;
    for (const auto block : function.layout) {
        if (!slots.returned.contains(block.value) &&
            !slots.forwarded.contains(block.value) &&
            !plan_.skipped_layout.contains(block.value)) {
            emitted.push_back(block);
        }
    }
    std::erase_if(slots.fallthrough, [&](const auto& entry) {
        const auto at = std::find(emitted.begin(), emitted.end(),
                                  machine::BlockId{entry.first});
        return at == emitted.end() || at + 1 == emitted.end() ||
            *(at + 1) != entry.second.block;
    });
    for (const auto& [branch, delay] : slots.fallthrough) {
        (void)branch;
        slots.lent.emplace(delay.block.value, delay.instruction);
    }
}

// The cross-block candidate that `block` gives away, if any.
std::optional<std::size_t> FunctionPlanner::given_delay_instruction(
    const SlotPlanning& slots, machine::BlockId block) {
    for (const auto& [target, delay] : slots.preceding) {
        (void)target;
        if (delay.source == block) return delay.instruction;
    }
    return std::nullopt;
}

// The planned delay-slot instruction with its displacement adjusted.
machine::Instruction FunctionPlanner::moved_delay_instruction(
    const machine::Instruction& value, std::int64_t displacement) const {
    auto result = value;
    if (displacement == 0) return result;
    auto* immediate =
        std::get_if<machine::ImmediateOperand>(&result.operands.back());
    const auto base = immediate
        ? static_cast<std::int64_t>(immediate->value) : 0;
    const machine::ImmediateOperand moved{
        static_cast<std::uint64_t>(base + displacement), 0,
        {static_cast<std::uint16_t>(hir_.address_bits)}, true};
    if (immediate) {
        *immediate = moved;
    } else {
        result.operands.emplace_back(moved);
    }
    return result;
}

// A return block needs no code when every edge into it returns
// directly. Planning follows each predecessor's frame state.
void FunctionPlanner::plan_elided_returns(const machine::Function& function, SlotPlanning& slots) {
    slots.returned.clear();
    if (!options_.delayed_branch) return;
    const bool active = plan_.frame_active;
    std::unordered_map<std::uint32_t, unsigned> inlined;
    std::unordered_set<std::uint32_t> returning;
    for (const auto& block : function.blocks) {
        if (block.instructions.empty() ||
            block.instructions.back().kind !=
                machine::InstructionKind::Branch ||
            block.instructions.back().operands.empty()) {
            continue;
        }
        const auto successor = std::get<machine::BlockOperand>(
            block.instructions.back().operands.front()).target;
        plan_.frame_active = plan_.framed[block.id.value];
        if (inlined_return(function, block.id, successor,
                           scan_local_slot(function, block) ||
                               slots.preceding.contains(
                                   block.id.value))) {
            ++inlined[successor.value];
            returning.insert(block.id.value);
        }
    }
    plan_.frame_active = active;
    // Edges that pass through empty blocks or skip forwarded ones reach
    // these blocks without being their predecessors.
    std::unordered_set<std::uint32_t> resumed;
    for (const auto& [key, edge] : slots.edges) {
        if (returning.contains(static_cast<std::uint32_t>(key >> 32))) {
            continue;
        }
        resumed.insert(edge.successor.value);
        if (edge.forward) resumed.insert(edge.forward->value);
    }
    for (const auto& block : function.blocks) {
        const auto found = inlined.find(block.id.value);
        if (found != inlined.end() && block.id != function.entry &&
            !resumed.contains(block.id.value) &&
            found->second == block.predecessors.size() &&
            std::none_of(function.labels.begin(), function.labels.end(),
                         [&](const machine::Function::LocalLabel& label) {
                             return label.block == block.id;
                         })) {
            slots.returned.insert(block.id.value);
        }
    }
}

// A block whose code is one operation that a jump's delay slot can run
// before the jump continues to the block's successor.
std::optional<ForwardedOperation> FunctionPlanner::forwarded_operation(
    const machine::Function& function, const SlotPlanning& slots,
    machine::BlockId id) const {
    const auto* block = find_block(function, id);
    if (!block) return std::nullopt;
    std::size_t index = 0;
    while (index < block->instructions.size() &&
           no_output_prefix(function, block->instructions[index])) {
        ++index;
    }
    if (index + 1 >= block->instructions.size() ||
        block->instructions[index].kind !=
            machine::InstructionKind::Target ||
        split_hilo_start(decode_opcode(block->instructions[index].opcode)) ||
        (!single_delay_slot_instruction(function,
                                        block->instructions[index]) &&
         !slot_store(function, block->instructions[index]))) {
        return std::nullopt;
    }
    const auto target = branch_after(function, *block, index + 1);
    // The successor's own delay slot may keep the operation, but a block
    // that only this one reaches may not have taken it.
    if (!target || slots.preceding.contains(target->value) ||
        given_delay_instruction(slots, id) == index) {
        return std::nullopt;
    }
    return ForwardedOperation{index, *target};
}

// Two tests can share an arm that defines the same edge value. When
// their common join can fill the inner test's taken slot, put the join
// after the shared arm and keep the inner test out of their fallthrough.
bool FunctionPlanner::place_guarded_join_slots(machine::Function& function,
                                                const SlotPlanning& slots) {
    using Kind = machine::InstructionKind;
    if (!options_.reorder_blocks || !options_.delayed_branch || !selects_branch_likely() ||
        options_.optimize_for != OptimizationGoal::Speed) return false;
    struct Placement {
        machine::BlockId test, join;
        std::size_t first, donor;
    };
    std::vector<Placement> placements;
    for (const auto id : function.layout) {
        const auto& test = function.blocks[id.value];
        if (!test.sampled_executions().value_or(0) || test.predecessors.size() != 1 ||
            test.successors.size() != 2 || test.instructions.empty() ||
            id == function.entry || function.frame.begins_at(id) ||
            labeled_block(function, id) || plan_.unfilled_slots.contains(id.value) ||
            slots.preceding.contains(id.value) || slots.fallthrough.contains(id.value) ||
            scan_local_slot(function, test)) continue;
        const auto& branch = test.instructions.back();
        if (branch.kind != Kind::ConditionalBranch || branch.delay_slot ||
            branch.condition_predicate == Opcode::Machine) continue;
        const auto join_id = test.successors[0];
        const auto arm_id = test.successors[1];
        const auto outer_id = test.predecessors.front();
        const auto& outer = function.blocks[outer_id.value];
        if (outer.successors.size() != 2 ||
            std::ranges::find(outer.successors, arm_id) == outer.successors.end() ||
            layout_predecessor(function, id) != arm_id ||
            layout_predecessor(function, arm_id) != outer_id ||
            layout_successor(function, id) != join_id ||
            edge_probability(plan_.profile_edges, test, join_id) < 0.75 ||
            edge_has_phi_copies(function, id, join_id) ||
            edge_has_phi_copies(function, id, arm_id)) continue;
        const auto arm = forwarded_operation(function, slots, arm_id);
        const auto& join = function.blocks[join_id.value];
        if (!arm || arm->target != join_id || function.frame.begins_at(join_id) ||
            plan_.framed[id.value] != plan_.framed[join_id.value]) continue;
        const auto first = std::ranges::find_if_not(join.instructions,
            [&](const auto& op) { return no_output_prefix(function, op); });
        if (first == join.instructions.end()) continue;
        const auto eligible = [&](const auto& op) {
            return slot_store(function, op) || single_delay_slot_instruction(function, op);
        };
        auto candidate = first;
        if (!eligible(*first)) {
            // An independent join store can lead an address expansion.
            candidate = std::find_if_not(first, join.instructions.end(), [&](const auto& op) {
                return op.kind == Kind::Target && !op.may_store && !op.may_load &&
                    !op.may_trap && !op.has_side_effects && !op.frame_effect;
            });
            if (candidate == join.instructions.end() || !slot_store(function, *candidate) ||
                !may_lead(function, join.instructions,
                          static_cast<std::size_t>(first - join.instructions.begin()),
                          static_cast<std::size_t>(candidate - join.instructions.begin()))) continue;
        }
        const auto donor = static_cast<std::size_t>(candidate - join.instructions.begin());
        if (profitable_edge_fill(function, test, join_id, join, donor)) {
            placements.push_back({id, join_id,
                static_cast<std::size_t>(first - join.instructions.begin()), donor});
        }
    }
    for (const auto& [id, join, first, donor] : placements) {
        const auto at = std::ranges::find(function.layout, id);
        const auto end = std::find_if(at + 1, function.layout.end(), [&](machine::BlockId next) {
            return function.blocks[next.value].cold != function.blocks[id.value].cold;
        });
        std::rotate(at, at + 1, end);
        auto& code = function.blocks[join.value].instructions;
        if (first != donor) {
            std::rotate(code.begin() + static_cast<std::ptrdiff_t>(first),
                        code.begin() + static_cast<std::ptrdiff_t>(donor),
                        code.begin() + static_cast<std::ptrdiff_t>(donor + 1));
        }
    }
    if (!placements.empty()) index_layout(function);
    return !placements.empty();
}

// A conditional branch whose fallthrough successor holds one operation
// and then continues to the branch's other successor can execute that
// operation in a branch-likely delay slot and fall through to the other
// successor directly. Such arms leave the emitted layout.
void FunctionPlanner::forward_fallthrough_arms(const machine::Function& function, SlotPlanning& slots) {
    if (!options_.delayed_branch || !selects_branch_likely()) return;
    std::optional<std::vector<std::optional<std::uint32_t>>> loop_headers;
    for (const auto source_id : function.layout) {
        if (plan_.skipped_layout.contains(source_id.value)) continue;
        const auto arm_id = layout_successor(function, source_id);
        const auto* source = find_block(function, source_id);
        const auto* arm = arm_id ? find_block(function, *arm_id) : nullptr;
        if (!source || !arm || source->instructions.empty() ||
            slots.preceding.contains(source->id.value) ||
            plan_.unfilled_slots.contains(source->id.value) ||
            arm->predecessors.size() != 1 ||
            plan_.framed[source->id.value] != plan_.framed[arm->id.value]) {
            continue;
        }
        const auto& branch = source->instructions.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            branch.operands.size() < 3) {
            continue;
        }
        const auto* yes = std::get_if<machine::BlockOperand>(
            &branch.operands[1]);
        const auto* no = std::get_if<machine::BlockOperand>(
            &branch.operands[2]);
        if (!yes || !no || yes->target == no->target ||
            (yes->target != arm->id && no->target != arm->id)) {
            continue;
        }
        const auto other = yes->target == arm->id ? no->target
                                                  : yes->target;
        const auto forwarded = forwarded_operation(function, slots, arm->id);
        if (edge_has_phi_copies(function, source->id, arm->id) ||
            edge_has_phi_copies(function, source->id, other) ||
            !forwarded) {
            continue;
        }
        const bool adjacent = layout_successor(function, arm->id) == other;
        if (adjacent && forwarded->target == other &&
            options_.optimize_for == OptimizationGoal::Speed &&
            likely_slot_gain(native::edge_probability(plan_.profile_edges, source->id.value,
                                                      arm->id.value)) < 0) {
            continue;
        }
        if (!adjacent || forwarded->target != other) {
            // Give a single PHI move on the latch edge to the annulled
            // slot. When the exit is out of line, the transfer planner
            // keeps the true edge taken and gives the exit its own jump.
            if (!options_.reorder_blocks ||
                options_.optimize_for != OptimizationGoal::Speed ||
                yes->target != arm->id ||
                branch.condition_predicate == Opcode::Machine ||
                !move_bridge(function, source->id, arm->id) ||
                (!adjacent && edge_probability(plan_.profile_edges, *source, arm->id) < 0.5)) {
                continue;
            }
            if (!loop_headers) loop_headers = native::innermost_loop_headers(function);
            if ((*loop_headers)[source->id.value] != forwarded->target.value ||
                (*loop_headers)[other.value] == forwarded->target.value) {
                continue;
            }
        }
        skip_layout(function, arm->id, true);
        if (scan_local_slot(function, *source)) {
            skip_layout(function, arm->id, false);
        }
    }
}

// A non-interlocked MIPS I--III core forbids a HI/LO writer in the two
// instructions following MFHI/MFLO.  The branch itself pays one slot, so
// a MulStart moved into the slot of `source`'s branch is safe when at
// least one emitted instruction follows the most recent MFHI/MFLO, which
// MoveFromLo and the operations that read HI or LO last emit.  Only an
// unconditional branch to the next layout block can cross a block
// boundary without emitting a branch and delay slot; walk exactly that
// fallthrough chain.  Every other incoming edge clears the
// two-instruction exclusion window by construction.
bool FunctionPlanner::hilo_writer_fits_slot(const machine::Function& function,
                           machine::BlockId source) const {
    if (subtarget_.has_feature(Feature::HiloInterlocks)) return true;
    const auto reads_hilo_last = [](const machine::Instruction& value) {
        switch (decode_opcode(value.opcode)) {
        case Opcode::MoveFromLo:
        case Opcode::MoveFromHi:
        case Opcode::Mul:
        case Opcode::Mulhs:
        case Opcode::Mulhu:
        case Opcode::Sdiv:
        case Opcode::Udiv:
        case Opcode::Srem:
        case Opcode::Urem:
        case Opcode::Sdivrem:
        case Opcode::Udivrem: return true;
        default: return false;
        }
    };
    std::unordered_set<std::uint32_t> visited;
    auto current = source;
    while (visited.insert(current.value).second) {
        const auto* block = find_block(function, current);
        if (!block ||
            block->instructions.empty()) {
            return true;
        }
        auto end = block->instructions.size();
        if (block->instructions.back().kind !=
            machine::InstructionKind::Target) {
            --end;
        }
        while (end != 0) {
            const auto& value = block->instructions[--end];
            if (no_output_prefix(function, value)) continue;
            if (value.kind != machine::InstructionKind::Target) {
                return true;
            }
            return !reads_hilo_last(value);
        }

        const auto previous_layout = layout_predecessor(function, current);
        if (!previous_layout) return true;
        const auto previous_id = *previous_layout;
        const auto* previous = find_block(function, previous_id);
        if (!previous ||
            previous->instructions.empty()) {
            return true;
        }
        const auto& terminator = previous->instructions.back();
        if (terminator.kind != machine::InstructionKind::Branch ||
            terminator.operands.empty()) {
            return true;
        }
        const auto* target = std::get_if<machine::BlockOperand>(
            &terminator.operands.front());
        if (!target || target->target != current ||
            layout_successor(function, previous_id) != current) {
            return true;
        }
        current = previous_id;
    }
    return false;
}

void FunctionPlanner::plan_successor_delay_slots(const machine::Function& function, SlotPlanning& slots) {
    slots.edges.clear();
    slots.resume.clear();
    slots.forwarded.clear();
    if (!options_.delayed_branch) return;
    // The blocks with an edge to each block.
    std::vector<std::vector<machine::BlockId>> sources(function.blocks.size());
    for (const auto& source : function.blocks) {
        for (const auto successor : source.successors) {
            if (successor.value < sources.size() &&
                (sources[successor.value].empty() ||
                 sources[successor.value].back() != source.id)) {
                sources[successor.value].push_back(source.id);
            }
        }
    }

    const auto hilo_delay_safe = [&](machine::BlockId source) {
        return hilo_writer_fits_slot(function, source);
    };
    const bool cross_section_slots = options_.schedule_insns2 &&
        options_.optimize_for == OptimizationGoal::Speed && !release6(subtarget_) &&
        !subtarget_.has_feature(Feature::FixR5900);
    const auto plan_edge = [&](const machine::Block& source,
                               machine::BlockId target,
                               bool allow_fused_compare,
                               bool prior_branch_clears_hilo = false,
                               std::optional<machine::BlockId>
                                   speculative_against = {},
                               bool inline_copies = false) {
        const bool cross_section_jump = cross_section_slots &&
            source.instructions.back().kind == machine::InstructionKind::Branch;
        // Only an unconditional jump can borrow a word in another
        // section. Its resume label remains in that section.
        if (function.frame.begins_at(target) ||
            (!cross_section_jump && find_block(function, target)->cold != source.cold) ||
            (!inline_copies &&
             layout_successor(function, source.id) == target) ||
            edge_has_phi_copies(function, source.id, target)) {
            return;
        }
        const auto edge_target = target;
        target = threaded_target(function, target);
        if ((inline_copies && target != edge_target) ||
            function.frame.begins_at(target)) {
            return;
        }
        const auto* successor = find_block(function, target);
        if (!successor) return;
        const bool cross_part = successor->cold != source.cold;
        if (cross_part && (!cross_section_jump ||
            plan_.framed[source.id.value] != plan_.framed[target.value])) return;

        // Keep a shared move block after a predecessor that can fall
        // through it. Absorbing its move into this otherwise empty jump
        // first would force that jump to execute on every visit.
        if (source.instructions.back().kind == machine::InstructionKind::Branch &&
            successor->predecessors.size() > 1 && successor->instructions.size() == 2 &&
            successor->instructions.back().kind == machine::InstructionKind::Branch &&
            (successor->instructions.front().opcode == Opcode::MoveGpr ||
             successor->instructions.front().opcode == Opcode::MovS ||
             successor->instructions.front().opcode == Opcode::MovD) &&
            std::ranges::all_of(source.instructions.begin(), source.instructions.end() - 1,
                [&](const auto& op) { return no_output_prefix(function, op); })) return;
        std::optional<std::size_t> candidate_index;
        bool fused_compare = false;
        for (std::size_t index = 0;
             index < successor->instructions.size(); ++index) {
            const auto& candidate = successor->instructions[index];
            if (no_output_prefix(function, candidate)) continue;
            if (cross_part && (candidate.opcode == Opcode::Machine ||
                candidate.frame_effect ||
                std::ranges::any_of(candidate.operands, [](const auto& operand) {
                    return std::holds_alternative<machine::SymbolOperand>(operand) ||
                        std::holds_alternative<machine::LiteralPoolOperand>(operand);
                }))) return;
            // The resume label follows a target operation. A slot that
            // runs only on this edge runs a store where it would run; one
            // that runs on both, an operation whose result the other
            // edge does not read.
            if (speculative_against) {
                if (candidate.kind == machine::InstructionKind::Target &&
                    speculative_delay_instruction(function, candidate, &source, edge_target) &&
                    (!split_hilo_start(decode_opcode(candidate.opcode)) ||
                     hilo_delay_safe(source.id)) &&
                    !(physical_registers(function,
                                         candidate.defs.front()) &
                      live_on_edge(function, source.id,
                                   *speculative_against))
                         .any()) {
                    candidate_index = index;
                }
                break;
            }
            if (candidate.kind == machine::InstructionKind::Target &&
                (single_delay_slot_instruction(function, candidate) ||
                 slot_store(function, candidate) ||
                 (!cross_part && successor_zero_transfer(function, candidate)))) {
                if (split_hilo_start(decode_opcode(candidate.opcode)) &&
                    !prior_branch_clears_hilo &&
                    !hilo_delay_safe(source.id)) {
                    break;
                }
                candidate_index = index;
            } else if (!cross_part && allow_fused_compare &&
                       single_fused_compare_instruction(
                           function, candidate)) {
                candidate_index = index;
                fused_compare = true;
            }
            break;
        }
        if (!candidate_index ||
            !profitable_edge_fill(function, source, edge_target, *successor, *candidate_index, cross_part) ||
            (inline_copies && successor_zero_transfer(
                function, successor->instructions[*candidate_index]))) {
            return;
        }
        // When the operation is all the successor does before branching
        // on, the edge branches straight to that branch's target. The
        // operation may also stay in the successor's own delay slot,
        // but not in one of a block that only the successor reaches.
        std::optional<machine::BlockId> forward;
        if (const auto forwarded = forwarded_operation(function, slots, target);
            !fused_compare && forwarded &&
            forwarded->instruction == *candidate_index) {
            // Cross-section fills retain the destination block's exit
            // plan, including a return that already takes this word.
            if (cross_part) return;
            forward = forwarded->target;
        }
        if (!forward) {
            if (const auto successor_plan =
                    scan_local_slot(function, *successor);
                (successor_plan &&
                 successor_plan->candidate == *candidate_index) ||
                given_delay_instruction(slots, target) == *candidate_index) {
                return;
            }
            if (cross_part) {
                const auto& code = successor->instructions;
                for (auto at = *candidate_index + 1; at < code.size(); ++at) {
                    if (code[at].kind != machine::InstructionKind::Call) continue;
                    if (scan_call_slot(function, *successor, at) == *candidate_index) return;
                    break;
                }
            }
        }

        auto entry = slots.resume.find(target.value);
        if (entry == slots.resume.end()) {
            SuccessorDelayEntry planned{
                target, *candidate_index,
                forward ? 0 : slots.resume_labels++,
                fused_compare, false, forward, target};
            entry = slots.resume
                        .emplace(target.value, std::move(planned))
                        .first;
        }
        auto edge = entry->second;
        edge.edge_target = edge_target;
        edge.speculative = speculative_against.has_value();
        slots.edges.emplace(edge_key(source.id, edge_target),
                                    std::move(edge));
    };
    for (const auto& source : function.blocks) {
        if (source.instructions.empty()) continue;
        const auto& branch = source.instructions.back();
        if (branch.kind == machine::InstructionKind::Branch) {
            if (branch.operands.size() != 1 ||
                scan_local_slot(function, source) ||
                slots.preceding.contains(source.id.value)) {
                continue;
            }
            const auto* target = std::get_if<machine::BlockOperand>(
                &branch.operands.front());
            if (target) plan_edge(source, target->target, true);
            continue;
        }
        if (branch.kind !=
                machine::InstructionKind::ConditionalBranch ||
            branch.condition_predicate == Opcode::Machine ||
            branch.operands.size() < 3) {
            continue;
        }
        const auto* yes = std::get_if<machine::BlockOperand>(
            &branch.operands[1]);
        const auto* no = std::get_if<machine::BlockOperand>(
            &branch.operands[2]);
        if (!yes || !no || yes->target == no->target) {
            continue;
        }
        // Only the secondary jump of a branch whose slot stays empty
        // may run an operation.
        const bool unfilled = plan_.unfilled_slots.contains(source.id.value);
        const bool yes_copies =
            edge_has_phi_copies(function, source.id, yes->target);
        const bool no_copies =
            edge_has_phi_copies(function, source.id, no->target);
        const auto next = layout_successor(function, source.id);
        if (const auto preceding = slots.preceding.find(source.id.value);
            preceding != slots.preceding.end()) {
            if (preceding->second.keeps_exit_slot && next != yes->target && next != no->target)
                plan_edge(source, no->target, true, true);
            continue;
        }
        if (scan_local_slot(function, source) || slots.fallthrough.contains(source.id.value))
            continue;
        // With copies on only the other edge, the emitter branches past
        // those inline copies even when the copy-free target is next.
        // Its sole incoming edge can move the target's first operation
        // into that slot without retaining or duplicating the original.
        if (yes_copies != no_copies &&
            next == (yes_copies ? no->target : yes->target)) {
            const auto target = *next;
            const auto copied = yes_copies ? yes->target : no->target;
            if (!unfilled && selects_branch_likely() &&
                !single_assigned_gpr_phi_copy(function, source.id, copied) &&
                target != function.entry && !labeled_block(function, target) &&
                sources[target.value].size() == 1) {
                plan_edge(source, target, false, false, {}, true);
            }
            continue;
        }
        if (next != yes->target && next != no->target) {
            // Both conditional encodings emit the false edge as a
            // secondary unconditional branch when neither destination
            // is the layout successor. Its otherwise-empty delay slot
            // can execute the false successor's first operation, and a
            // branch-likely slot the true successor's. When one edge
            // has copies, the branch takes the other, whose first
            // operation a branch-likely slot can run.
            if (!yes_copies && !no_copies) {
                plan_edge(source, no->target, true, true);
                if (selects_branch_likely() && !unfilled) {
                    plan_edge(source, yes->target, false);
                }
            } else if (selects_branch_likely() && !unfilled &&
                       yes_copies != no_copies) {
                plan_edge(source, yes_copies ? no->target : yes->target,
                          false);
            }
        } else if (unfilled) {
            continue;
        } else if (selects_branch_likely()) {
            // A branch-likely annuls its delay slot on the fallthrough
            // edge. This makes the first target operation edge-specific
            // without speculative side effects or physical-register
            // liveness assumptions; the fallthrough edge's PHI copies
            // follow the slot.
            const auto taken = next == yes->target ? no->target : yes->target;
            const auto copied = next == yes->target ? no_copies : yes_copies;
            if (copied) continue;
            const auto arm = forwarded_operation(function, slots, taken);
            // A cheap edge value saves one issue cycle in the slot,
            // plus the transfer if its arm would otherwise jump. Loads
            // and loop updates also have scheduling effects priced below.
            unsigned saving = 0;
            if (arm) {
                const auto opcode = function.blocks[taken.value].instructions[arm->instruction].opcode;
                if (opcode == Opcode::Constant || move_bridge(function, source.id, taken)) {
                    saving = layout_successor(function, taken) == arm->target ? 1 : 2;
                }
            }
            if (options_.optimize_for != OptimizationGoal::Speed || saving == 0 ||
                likely_slot_gain(native::edge_probability(plan_.profile_edges,
                    source.id.value, taken.value), saving) >= 0) {
                plan_edge(source, taken, false);
            }
        } else if (!yes_copies && !no_copies && !plan_.live_in.empty()) {
            // Without branch-likely forms, an ordinary branch runs the
            // taken edge's first operation when the fallthrough edge
            // does not read its result.
            const auto taken = next == yes->target ? no->target
                                                   : yes->target;
            plan_edge(source, taken, false, false, *next);
        }
    }

    // When every incoming edge executes the same target instruction in
    // its delay slot, no ordinary entry can reach the original copy.
    // Remove that copy rather than trading one NOP for duplicated code.
    // An edge that skips a forwarded block enters at the original copy.
    std::unordered_set<std::uint32_t> entered;
    for (const auto& [edge, entry] : slots.edges)
        if (entry.forward) entered.insert(entry.forward->value);
    for (auto& [target, entry] : slots.resume) {
        if (entry.fused_compare || entry.successor.value != target || entered.contains(target) ||
            successor_zero_transfer(
                function, function.blocks[target].instructions[entry.instruction]) ||
            entry.successor == function.entry ||
            std::any_of(
                function.labels.begin(), function.labels.end(),
                [&](const machine::Function::LocalLabel& label) {
                    return label.block == entry.successor;
                })) {
            continue;
        }
        bool has_predecessor = false;
        bool every_predecessor_planned = true;
        for (const auto source : sources[entry.successor.value]) {
            has_predecessor = true;
            const auto planned = slots.edges.find(
                edge_key(source, entry.successor));
            if (planned == slots.edges.end() ||
                planned->second.successor != entry.successor ||
                planned->second.instruction != entry.instruction ||
                planned->second.fused_compare != entry.fused_compare) {
                every_predecessor_planned = false;
                break;
            }
        }
        entry.elide_original =
            has_predecessor && every_predecessor_planned;
        // Nothing reaches a forwarded block that every edge skips.
        if (entry.elide_original && entry.forward) {
            slots.forwarded.insert(target);
        }
    }
    // Nor does anything reach an empty block that every edge to it passes.
    const auto passed = [&](machine::BlockId id) {
        return id != function.entry && !labeled_block(function, id) &&
            std::ranges::all_of(sources[id.value], [&](machine::BlockId source) {
                const auto edge = slots.edges.find(edge_key(source, id));
                return edge != slots.edges.end() && edge->second.successor != id;
            });
    };
    for (const auto& [key, entry] : slots.edges)
        if (entry.successor != entry.edge_target && passed(entry.edge_target)) slots.forwarded.insert(entry.edge_target.value);
    for (auto& [source, entry] : slots.edges) {
        (void)source;
        const auto canonical =
            slots.resume.find(entry.successor.value);
        if (canonical != slots.resume.end()) {
            entry.elide_original = canonical->second.elide_original;
        }
    }
}

// The data selector has already expanded the operation. Reuse its
// physical word, including the allocated operands, in the new bundle.
std::shared_ptr<const machine::Instruction> FunctionPlanner::copy_slot_word(
    const machine::Instruction& head) {
    auto slot = std::make_shared<const machine::Instruction>(head);
    if (const auto data = plan_.data.find(&head); data != plan_.data.end())
        plan_.data.emplace(slot.get(), data->second);
    return slot;
}

bool FunctionPlanner::jump_slot_word(const machine::Function& function,
                                     const machine::Instruction& op) {
    using Kind = machine::InstructionKind;
    if (op.patch || op.frame_effect || op.delay_slot || op.local_program ||
        (op.defs.size() == 1 && formed_value(function, op.defs.front())) ||
        op.opcode == Opcode::Machine || hilo_access(function, op)) return false;
    const auto uses_at = [&](const auto& regs) {
        return register_units(subtarget_, function, regs).test(1);
    };
    if (uses_at(op.defs) || uses_at(op.uses)) return false;
    // Do not duplicate a high relocation without its matching low
    // half or take a pool reference into another section.
    if (std::ranges::any_of(op.operands, [](const auto& operand) {
            return std::holds_alternative<machine::SymbolOperand>(operand) ||
                std::holds_alternative<machine::LiteralPoolOperand>(operand);
        })) return false;
    // These split integer operations already name one hardware word.
    if (op.opcode == Opcode::Lui || op.opcode == Opcode::Ori) return true;
    const auto data = plan_.data.find(&op);
    if (data == plan_.data.end() || data->second.size() != 1) return false;
    const auto& word = data->second.front();
    if (uses_at(word.defs) || uses_at(word.uses)) return false;
    if (op.kind == Kind::Copy) {
        return word.opcode == Opcode::DataMove || word.opcode == Opcode::DataMovS ||
            word.opcode == Opcode::DataMovD;
    }
    return op.kind == Kind::Target &&
        (single_delay_slot_instruction(function, op) || slot_store(function, op) ||
         op.opcode == Opcode::Store || op.opcode == Opcode::Fstore);
}

void FunctionPlanner::fill_direct_call_slots(const machine::Function& function, BlockTransfers& layout) {
    using Kind = machine::InstructionKind;
    // A bare JAL clobbers just the link register before the slot.
    // A donor can pass the save of that register, never replace it.
    if (plan_.pinned_frame) return;
    for (const auto id : layout.emitted_blocks) {
        auto& plan = layout.blocks[id.value];
        const auto& code = function.blocks[id.value].instructions;
        for (auto& [index, call] : plan.calls) {
            if (call.size() != 1 || call.front().opcode != Opcode::LateJal ||
                (call.front().delay_slot->opcode != Opcode::Nop &&
                 call.front().delay_slot->opcode != Opcode::LateNop) ||
                code[index].tail_transfer || !code[index].live_across_call.empty()) continue;
            for (auto i = index; i-- != 0;) {
                const auto& op = code[i];
                if (no_output_prefix(function, op)) continue;
                if (plan.moved.contains(i) || (plan.resume && plan.resume->instruction == i) ||
                    op.patch || plan.programs.contains(i)) break;
                const auto data = plan_.data.find(&op);
                if (data == plan_.data.end() || data->second.size() != 1) break;
                if (movable_frame_save(op) && op.frame_effect->transfers.size() == 1) {
                    const auto saved = op.frame_effect->transfers.front().reg.id;
                    if (saved == 31) continue;
                    if (saved < 16 || saved > 23) break;
                } else {
                    const auto writes = register_units(subtarget_, function, op.defs);
                    const auto regs = writes | register_units(subtarget_, function, op.uses);
                    if (regs.test(1) || regs.test(31) || writes.test(29)) break;
                    if (op.kind == Kind::Copy && jump_slot_word(function, op)) {
                        if ((writes & register_units(subtarget_, function, code[index].clobbers)).any() ||
                            !std::ranges::any_of(function.callee_saved_registers,
                                [&](auto r) { return r.value < 32 && writes.test(r.value); })) break;
                    } else if (op.opcode != Opcode::AddLo) break;
                }
                call.front().delay_slot = copy_slot_word(op);
                plan.moved.emplace(i, InstructionPosition{id, index});
                break;
            }
        }
    }
}

// Once scheduling and local bundles are fixed, the visible head may be a
// copy, a selected stack access or even the successor's own transfer.
void FunctionPlanner::fill_jump_slots(machine::Function& function, BlockTransfers& layout) {
    using Kind = machine::InstructionKind;
    if (!options_.delayed_branch || !options_.register_allocation ||
        options_.optimize_for != OptimizationGoal::Speed || release6(subtarget_) ||
        subtarget_.has_feature(Feature::FixR5900) || plan_.opaque_forms ||
        hir_.function(function.source).naked) return;

    const auto empty = [](const machine::Instruction& op) {
        return !op.delay_slot || op.delay_slot->opcode == Opcode::Nop;
    };
    const auto first_word = [&](const machine::Block& block, const BlockPlan& plan) {
        std::size_t i = 0;
        for (; i + 1 < block.instructions.size(); ++i) {
            const auto& op = block.instructions[i];
            if (plan.moved.contains(i) || no_output_prefix(function, op) ||
                in_frame_region(op, machine::FrameRegion::Epilogue)) continue;
            if (op.kind == Kind::Copy && !op.patch && !plan.programs.contains(i) &&
                plan_.data.contains(&op) && plan_.data.at(&op).empty()) continue;
            break;
        }
        return i;
    };

    fill_direct_call_slots(function, layout);

    // A shared exit is emitted once per part. Fallthroughs and exits
    // with an occupied slot still enter before the first restore.
    const auto restore = [&](machine::Instruction& jump, FrameExit& exit) {
        if (plan_.pinned_frame || exit.restores.empty() ||
            !subtarget_.has_feature(Feature::LoadInterlocks)) return false;
        const auto& first = exit.restores.front();
        if (first.opcode != Opcode::FrameRestore || first.frame_effect->transfers.size() != 1 ||
            first.frame_effect->transfers.front().reg.id >= 32 || first.patch ||
            !plan_.data.contains(&first) || plan_.data.at(&first).size() != 1) return false;
        if (!exit.first_restore) {
            exit.first_restore = copy_slot_word(first);
            exit.resume_name = local_label(function);
        }
        std::get<machine::SymbolOperand>(jump.operands.front()).name = exit.resume_name;
        jump.delay_slot = exit.first_restore;
        return true;
    };
    std::array<bool, 2> needs_head{};
    for (const auto id : layout.emitted_blocks) {
        auto& from = layout.blocks[id.value];
        const auto& block = function.blocks[id.value];
        if (from.return_route == ReturnRoute::SharedFallthrough ||
            (from.return_route == ReturnRoute::SharedJump &&
             (!empty(block.instructions.back()) ||
              !restore(*from.exit_word, *layout.shared_epilogues[block.cold]))))
            needs_head[block.cold] = true;
    }
    for (std::size_t i = 0; i < needs_head.size(); ++i) {
        if (auto& exit = layout.shared_epilogues[i]) exit->elide_first = !needs_head[i];
    }

    const auto can_enter = [&](machine::BlockId id, machine::BlockId to) {
        // Empty blocks can disappear after allocation. If both arms now
        // reach the same block, a slot on just one arm cannot account for
        // the whole edge when deciding whether to drop the original word.
        const auto& branch = function.blocks[id.value].instructions.back();
        if (branch.kind == Kind::ConditionalBranch &&
            std::get<machine::BlockOperand>(branch.operands[1]).target ==
                std::get<machine::BlockOperand>(branch.operands[2]).target) return false;
        const auto& target = layout.block(to);
        return to != id && to != function.entry && !function.frame.begins_at(to) &&
            plan_.framed[to.value] == (plan_.framed[id.value] && !function.frame.ends_at(id)) &&
            !function.blocks[to.value].instructions.empty() && !target.forwarded_or_returned &&
            !target.advance_slot_before &&
            !(target.resume && target.resume->elide_original);
    };
    std::vector<machine::BlockId> resumed;
    const auto prepare_resume = [&](machine::BlockId to, BlockPlan& target, std::size_t first) {
        if (!target.resume) {
            target.resume = SuccessorDelayEntry{to, first, plan_.next_label++, false, false, {}, to};
            target.resume_name = resume_label(function, *target.resume);
            resumed.push_back(to);
        }
    };
    for (const auto id : layout.emitted_blocks) {
        auto& from = layout.blocks[id.value];
        if (!from.edge_jump || from.edge_jump->successor_slot || from.returns_on_edge) continue;
        const auto& source = function.blocks[id.value];
        const auto& branch = source.instructions.back();
        const bool secondary = branch.kind == Kind::ConditionalBranch;
        if (!secondary && !empty(branch)) continue;
        auto& jump = *from.edge_jump;
        auto to = std::get<machine::BlockOperand>(branch.operands[secondary ? 2 : 0]).target;
        for (std::size_t steps = 0; steps < function.blocks.size(); ++steps) {
            if (!can_enter(id, to)) break;
            const auto& block = function.blocks[to.value];
            auto& target = layout.blocks[to.value];
            const auto first = first_word(block, target);
            const auto& head = block.instructions[first];
            if (first + 1 < block.instructions.size()) {
                if (target.programs.contains(first) || target.conditions.contains(first) ||
                    !jump_slot_word(function, head) ||
                    (target.resume && target.resume->instruction != first)) break;
                prepare_resume(to, target, first);
                jump.transfer = select_layout_jump(function, id, to, &*target.resume);
                jump.transfer.delay_slot = copy_slot_word(head);
                jump.successor_slot = true;
                jump.probe_successor = to;
                if (!steps) from.edges.push_back(*target.resume);
                if (!secondary) from.branch_slot = BranchSlot::Successor;
                break;
            }
            // A transfer with its own slot is already a complete two-word
            // replacement. Never separate that slot from its destination.
            if (!target.before_exit.empty() || target.returns_on_edge ||
                !block.probes.empty() || target.resume) break;
            const machine::Instruction* transfer = nullptr;
            auto slot = head.delay_slot;
            if (head.kind == Kind::Branch && target.edge_jump) {
                const auto& outgoing = *target.edge_jump;
                if (outgoing.successor_slot &&
                    (!head.delay_slot || target.branch_slot != BranchSlot::Ordinary)) {
                    transfer = &outgoing.transfer;
                    slot = transfer->delay_slot;
                } else {
                    transfer = &outgoing.ordinary;
                    if (empty(head)) {
                        const auto next = std::get<machine::BlockOperand>(head.operands.front()).target;
                        if (next == to || next == id) break;
                        to = next;
                        auto direct = select_layout_jump(function, id, to);
                        direct.delay_slot = jump.transfer.delay_slot;
                        jump.transfer = std::move(direct);
                        if (!secondary) from.branch_slot = BranchSlot::Successor;
                        continue;
                    }
                }
            } else if (head.kind == Kind::Return && target.exit_word &&
                       (target.return_route == ReturnRoute::Direct ||
                        target.return_route == ReturnRoute::SharedJump)) {
                transfer = &*target.exit_word;
                if (transfer->delay_slot) slot = transfer->delay_slot;
            } else if (head.kind == Kind::Return &&
                       (target.return_route == ReturnRoute::InlineFrame ||
                        target.return_route == ReturnRoute::SharedFallthrough)) {
                auto& exit = target.return_route == ReturnRoute::InlineFrame
                    ? *target.epilogue : *layout.shared_epilogues[block.cold];
                auto direct = select_layout_jump(function, id, to);
                if (!restore(direct, exit)) break;
                jump.transfer = std::move(direct);
                jump.successor_slot = true;
                jump.probe_successor = to;
                if (!secondary) from.branch_slot = BranchSlot::Successor;
                break;
            }
            if (!transfer || source.cold != block.cold ||
                (slot && slot->opcode != Opcode::Nop && slot->opcode != Opcode::FrameRestore &&
                 !jump_slot_word(function, *slot))) break;
            if (!slot) slot = jump.transfer.delay_slot;
            jump.transfer = *transfer;
            jump.transfer.delay_slot = std::move(slot);
            jump.successor_slot = true;
            if (!secondary) from.branch_slot = BranchSlot::Successor;
            break;
        }
    }
    // The taken edge of a likely branch is the same case. Keep the
    // current branch direction and leave assigned and PHI slots alone.
    for (const auto id : layout.emitted_blocks) {
        if (!selects_branch_likely()) break;
        auto& from = layout.blocks[id.value];
        if (!from.primary || from.primary->successor_slot || !from.taken_edge ||
            from.phi_slot || from.primary->copy_stub || plan_.unfilled_slots.contains(id.value) ||
            from.primary->word.condition_predicate == Opcode::Machine) continue;
        auto& source = function.blocks[id.value];
        auto& branch = source.instructions.back();
        if (!branch.delay_slot || !empty(branch)) continue;
        const auto to = *from.taken_edge;
        auto& destination = std::get<machine::SymbolOperand>(from.primary->word.operands.front());
        if (!can_enter(id, to) || destination.name != block_label(function, to) ||
            edge_has_phi_copies(function, id, to)) continue;
        const auto& block = function.blocks[to.value];
        auto& target = layout.blocks[to.value];
        const auto first = first_word(block, target);
        const auto& head = block.instructions[first];
        if (first + 1 == block.instructions.size() || target.programs.contains(first) ||
            target.conditions.contains(first) || !jump_slot_word(function, head) ||
            (target.resume && target.resume->instruction != first) ||
            (head.kind != Kind::Copy && head.opcode != Opcode::Lui &&
             head.opcode != Opcode::Store && head.opcode != Opcode::Fstore)) continue;
        prepare_resume(to, target, first);
        destination.name = target.resume_name;
        branch.delay_slot = copy_slot_word(head);
        if (from.condition_branch) from.condition_branch->delay_slot = branch.delay_slot;
        from.primary->likely = true;
        from.primary->successor_slot = true;
        from.primary->probe_successor = to;
        from.branch_slot = BranchSlot::Successor;
        from.edges.push_back(*target.resume);
    }
    std::unordered_set<std::uint32_t> entered;
    for (const auto& block : layout.blocks)
        for (const auto& edge : block.edges)
            if (edge.forward) entered.insert(edge.forward->value);
    for (const auto id : resumed) {
        auto& resume = *layout.blocks[id.value].resume;
        const auto& incoming = function.blocks[id.value].predecessors;
        resume.elide_original = !incoming.empty() && !labeled_block(function, id) && !entered.contains(id.value) &&
            std::ranges::all_of(incoming, [&](auto source) {
                const auto* edge = layout.edge(source, id);
                return edge && edge->successor == id && edge->instruction == resume.instruction;
            });
    }
}

ExitSlot FunctionPlanner::plan_exit_slot(
    const machine::Function& function, const BlockPlan& block,
    const machine::Instruction& transfer) {
    const auto* occupant = block.branch_slot == BranchSlot::Ordinary
        ? transfer.delay_slot.get() : nullptr;
    ExitSlot slot{occupant, occupant && !block.slot_source};
    // Keep the bundle intact when the branch alone cannot separate a
    // tentative slot writer from the most recent MFHI or MFLO.
    if (!slot.fixed && occupant && split_hilo_start(decode_opcode(occupant->opcode)) &&
        plan_.hazards.hilo_spacing() > 1) {
        emit_delay_slot(function, *occupant);
        slot.occupant = nullptr;
    }
    return slot;
}

// Both successors execute the same head load. Its address is evaluated
// before any branch-specific effect, so the common read can run in an
// ordinary slot without speculating an access.
std::optional<std::pair<InstructionPosition, InstructionPosition>>
FunctionPlanner::common_successor_loads(const machine::Function& function,
                                        const machine::Block& source) const {
    using Kind = machine::InstructionKind;
    if (source.successors.size() != 2 || source.successors[0] == source.successors[1])
        return std::nullopt;
    const auto head = [&](machine::BlockId id) -> std::optional<InstructionPosition> {
        if (id == source.id || id == function.entry || labeled_block(function, id) ||
            function.frame.begins_at(id) ||
            edge_has_phi_copies(function, source.id, id) ||
            plan_.framed[id.value] != plan_.framed[source.id.value]) return std::nullopt;
        const auto& arm = function.blocks[id.value];
        if (arm.predecessors != std::vector{source.id} || arm.cold != source.cold)
            return std::nullopt;
        const auto first = std::ranges::find_if_not(arm.instructions,
            [&](const auto& op) { return no_output_prefix(function, op); });
        if (std::any_of(arm.instructions.begin(), first, [](const auto& op) {
                return op.has_side_effects || op.may_load || op.may_store || op.frame_effect ||
                    op.opcode == Opcode::LifetimeStart || op.opcode == Opcode::LifetimeEnd;
            })) return std::nullopt;
        if (first == arm.instructions.end() || first->kind != Kind::Target ||
            !first->may_load || first->may_store || !first->memory || first->may_trap ||
            first->has_side_effects || first->frame_effect || !first->clobbers.empty() ||
            first->defs.size() != 1 || !single_delay_slot_instruction(function, *first))
            return std::nullopt;
        return InstructionPosition{id, static_cast<std::size_t>(first - arm.instructions.begin())};
    };
    const auto x = head(source.successors[0]);
    const auto y = head(source.successors[1]);
    if (!x || !y) return std::nullopt;
    const auto& left = function.blocks[x->block.value].instructions[x->index];
    const auto& right = function.blocks[y->block.value].instructions[y->index];
    if (left.opcode != right.opcode || left.memory->address != right.memory->address ||
        left.memory->size != right.memory->size ||
        left.defs.front().mode != right.defs.front().mode ||
        !same_physical_assignment(function, left.defs.front(), right.defs.front()) ||
        left.operands.size() != right.operands.size()) return std::nullopt;
    for (std::size_t index = 0; index < left.operands.size(); ++index) {
        const auto& a = left.operands[index];
        const auto& b = right.operands[index];
        if (a == b) continue;
        const auto* ar = std::get_if<machine::RegisterOperand>(&a);
        const auto* br = std::get_if<machine::RegisterOperand>(&b);
        if (!ar || !br || !same_physical_assignment(function, ar->value, br->value))
            return std::nullopt;
    }
    return std::pair{*x, *y};
}


// Keep both result identities after allocation. The second path's copy
// is silent: both results already have the same physical assignment.
bool FunctionPlanner::fill_common_successor_load(machine::Function& function,
                                                 machine::Block& source,
                                                 const SlotPlanning& slots) {
    const auto heads = common_successor_loads(function, source);
    if (!heads || trapping_branch(source.instructions.back())) return false;
    const auto [x, y] = *heads;
    for (const auto at : {x, y}) {
        const auto& arm = function.blocks[at.block.value];
        if (slots.preceding.contains(at.block.value) ||
            given_delay_instruction(slots, at.block) == at.index ||
            !profitable_edge_fill(function, source, at.block, arm, at.index)) return false;
        if (const auto local = scan_local_slot(function, arm);
            local && local->candidate == at.index) return false;
        for (auto index = at.index + 1; index < arm.instructions.size(); ++index) {
            if (arm.instructions[index].kind != machine::InstructionKind::Call) continue;
            if (scan_call_slot(function, arm, index) == at.index) return false;
            break;
        }
    }
    auto& left = function.blocks[x.block.value].instructions;
    auto& right = function.blocks[y.block.value].instructions;
    auto load = left[x.index];
    auto copy = [&](const machine::Instruction& previous) {
        machine::Instruction alias;
        alias.kind = machine::InstructionKind::Copy;
        alias.location = previous.location;
        alias.inline_site = previous.inline_site;
        alias.defs = previous.defs;
        alias.uses = load.defs;
        return alias;
    };
    auto trial = source;
    trial.instructions.insert(trial.instructions.end() - 1, load);
    // Price the slot with the original head instructions gone. Use
    // silent copies for this trial so other instruction addresses stay.
    auto other = right[y.index];
    left[x.index] = copy(load);
    right[y.index] = copy(other);
    const auto local = scan_local_slot(function, trial);
    if (!local || local->candidate != trial.instructions.size() - 2) {
        left[x.index] = std::move(load);
        right[y.index] = std::move(other);
        return false;
    }
    left.erase(left.begin() + static_cast<std::ptrdiff_t>(x.index));
    if (load.defs == other.defs)
        right.erase(right.begin() + static_cast<std::ptrdiff_t>(y.index));
    source.instructions.insert(source.instructions.end() - 1, std::move(load));
    return true;
}

bool FunctionPlanner::fill_common_successor_loads(machine::Function& function,
                                                  const SlotPlanning& slots) {
    if (!options_.delayed_branch || release6(subtarget_) ||
        options_.optimize_for != OptimizationGoal::Speed || plan_.live_in.empty()) return false;
    for (const auto id : function.layout) {
        auto& source = function.blocks[id.value];
        if (source.successors.size() != 2 || source.instructions.empty() ||
            plan_.unfilled_slots.contains(id.value) || slots.preceding.contains(id.value) ||
            slots.fallthrough.contains(id.value) || scan_local_slot(function, source)) continue;
        const auto& branch = source.instructions.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch || branch.delay_slot ||
            branch.condition_predicate == Opcode::Machine) continue;
        // Removing the two heads changes the donor positions. Replan
        // before inspecting any more edges.
        if (fill_common_successor_load(function, source, slots)) return true;
    }
    return false;
}

// A rare arm and the direct edge both execute the head of their join.
// Put that word in the ordinary slot when its operands survive the arm.
bool FunctionPlanner::fill_common_branch_slots(machine::Function& function,
                                               const SlotPlanning& slots) {
    using Kind = machine::InstructionKind;
    if (!selects_branch_likely() || !options_.delayed_branch ||
        options_.optimize_for != OptimizationGoal::Speed || plan_.live_in.empty()) return false;
    bool changed = false;
    for (const auto id : function.layout) {
        auto& source = function.blocks[id.value];
        if (source.successors.size() != 2 || source.instructions.empty() ||
            plan_.unfilled_slots.contains(id.value) || slots.preceding.contains(id.value) ||
            slots.fallthrough.contains(id.value) || scan_local_slot(function, source)) continue;
        auto& code = source.instructions;
        const auto& branch = code.back();
        if (branch.kind != Kind::ConditionalBranch || branch.delay_slot ||
            branch.condition_predicate == Opcode::Machine) continue;
        const auto yes = source.successors[0];
        const auto no = source.successors[1];
        const auto rare = edge_probability(plan_.profile_edges, source, yes) <= 0.25 ? yes : no;
        const auto common = rare == yes ? no : yes;
        if (edge_probability(plan_.profile_edges, source, rare) > 0.25 ||
            rare == common || rare == id || common == id) continue;

        const auto& arm = function.blocks[rare.value];
        auto& join = function.blocks[common.value];
        if (arm.successors != std::vector{common} || arm.predecessors != std::vector{id} ||
            arm.instructions.empty() || arm.instructions.back().kind != Kind::Branch ||
            arm.instructions.back().delay_slot || join.predecessors.size() != 2 ||
            std::ranges::find(join.predecessors, id) == join.predecessors.end() ||
            std::ranges::find(join.predecessors, rare) == join.predecessors.end() ||
            common == function.entry || labeled_block(function, rare) ||
            labeled_block(function, common) || function.frame.begins_at(rare) ||
            function.frame.begins_at(common) || source.cold != arm.cold ||
            source.cold != join.cold ||
            plan_.framed[id.value] != plan_.framed[rare.value] ||
            plan_.framed[id.value] != plan_.framed[common.value] ||
            edge_has_phi_copies(function, id, rare) ||
            edge_has_phi_copies(function, id, common) ||
            edge_has_phi_copies(function, rare, common)) continue;

        const auto first = std::ranges::find_if_not(join.instructions,
            [&](const auto& op) { return no_output_prefix(function, op); });
        if (first == join.instructions.end() || first->kind != Kind::Target ||
            !speculative_delay_instruction(function, *first) || first->may_load ||
            first->may_trap || first->frame_effect || hilo_access(function, *first) ||
            !first->clobbers.empty() || !assigned_gpr(function, first->defs.front())) continue;
        const auto reads = register_units(subtarget_, function, first->uses);
        const auto writes = register_units(subtarget_, function, first->defs);
        const bool temporary = names_temporary(function, *first);
        if (std::ranges::any_of(arm.instructions, [&](const auto& op) {
                return op.kind == Kind::Call || op.opcode == Opcode::Machine || op.frame_effect ||
                    (temporary && may_take_temporaries(function, op)) ||
                    (register_units(subtarget_, function, op.uses) & writes).any() ||
                    (register_units(subtarget_, function, op.defs) & (reads | writes)).any() ||
                    (register_units(subtarget_, function, op.clobbers) & (reads | writes)).any();
            })) continue;

        code.insert(code.end() - 1, *first);
        const auto local = scan_local_slot(function, source);
        if (!local || local->candidate != code.size() - 2) {
            code.erase(code.end() - 2);
            continue;
        }
        join.instructions.erase(first);
        changed = true;
    }
    return changed;
}

// Fill a load's last waiting cycle with an arm's first integer word.
bool FunctionPlanner::fill_branch_load_gaps(machine::Function& function,
                                           const SlotPlanning& slots) {
    using Kind = machine::InstructionKind;
    if (!options_.schedule_insns2 || options_.optimize_for != OptimizationGoal::Speed ||
        pic_ != PicModel::None || plan_.live_in.empty()) {
        return false;
    }
    bool changed = false;
    for (const auto id : function.layout) {
        auto& source = function.blocks[id.value];
        if (source.successors.size() != 2 || source.instructions.empty()) continue;
        auto& code = source.instructions;
        const auto& branch = code.back();
        if (branch.kind != Kind::ConditionalBranch || branch.delay_slot ||
            floating_predicate(decode_opcode(branch.condition_predicate))) {
            continue;
        }
        const auto gap = branch_load_gap(subtarget_, function, code);
        if (!gap || gap->spare != -1) continue;
        const auto& load = code[gap->load];
        if (load.defs.size() != 1) continue;
        auto point = code.end() - 1;
        if (std::ranges::find(branch.uses, load.defs.front()) == branch.uses.end()) {
            if (point == code.begin() || !order_test(point[-1]) ||
                point[-1].defs.size() != 1 ||
                std::ranges::find(branch.uses, point[-1].defs.front()) == branch.uses.end() ||
                std::ranges::find(point[-1].uses, load.defs.front()) == point[-1].uses.end()) {
                continue;
            }
            --point;
        }
        PhysicalSet test;
        for (auto reg : branch.uses) test |= physical_registers(function, reg);
        for (auto reg : point->uses) test |= physical_registers(function, reg);
        for (auto reg : point->defs) test |= physical_registers(function, reg);
        auto pending = physical_registers(function, load.defs.front());
        for (auto reg : point->defs) pending |= physical_registers(function, reg);
        if (const auto local = scan_local_slot(function, source)) {
            for (auto reg : code[local->candidate].defs) pending |= physical_registers(function, reg);
        }
        if (const auto preceding = slots.preceding.find(id.value); preceding != slots.preceding.end()) {
            const auto& donor = function.blocks[preceding->second.source.value]
                                    .instructions[preceding->second.instruction];
            for (auto reg : donor.defs) pending |= physical_registers(function, reg);
        }
        for (const auto arm_id : source.successors) {
            auto& arm = function.blocks[arm_id.value];
            if (arm_id == id || arm_id == function.entry ||
                arm.predecessors.size() != 1 || arm.cold != source.cold ||
                plan_.framed[id.value] != plan_.framed[arm_id.value] ||
                slots.forwarded.contains(arm_id.value) || labeled_block(function, arm_id) ||
                edge_has_phi_copies(function, id, arm_id)) {
                continue;
            }
            const auto first = std::ranges::find_if_not(arm.instructions,
                [&](const auto& op) { return no_output_prefix(function, op); });
            if (first == arm.instructions.end() || first->kind != Kind::Target ||
                first->may_load || first->frame_effect || first->defs.size() != 1 ||
                !assigned_gpr(function, first->defs.front()) ||
                hilo_access(function, *first) ||
                !speculative_delay_instruction(function, *first)) continue;
            const auto index = static_cast<std::size_t>(first - arm.instructions.begin());
            if (slots.lent.contains(arm_id.value) ||
                (slots.resume.contains(arm_id.value) && slots.resume.at(arm_id.value).instruction == index) ||
                given_delay_instruction(slots, arm_id) == index) continue;
            const auto local = scan_local_slot(function, arm);
            if (local && local->candidate == index) continue;

            auto written = physical_registers(function, first->defs.front());
            for (auto clobber : first->clobbers) written |= physical_registers(function, clobber);
            const auto other = source.successors[source.successors.front() == arm_id ? 1 : 0];
            if ((written & (test | live_on_edge(function, id, other))).any() ||
                std::ranges::any_of(first->uses, [&](auto operand) {
                    return (physical_registers(function, operand) & pending).any();
                })) continue;

            code.insert(point, std::move(*first));
            arm.instructions.erase(first);
            changed = true;
            break;
        }
    }
    return changed;
}

BlockTransfers FunctionPlanner::plan_function(
    machine::Function& function, bool speculate) {
    // Before the body, entry homes run outside any shrink-wrapped frame.
    const auto active = std::exchange(plan_.frame_active, !function.frame.prologue_block);
    SlotPlanning slots;
    plan_.traps_in_place = trap_order(options_, hir_.function(function.source));
    // Blocks that every edge skips leave the emitted layout, which changes
    // their neighbors' plans; replan until the skipped blocks are exactly
    // the forwarded ones, or else keep every block in the layout.
    plan_.skipped_layout.clear();
    index_layout(function);
    plan_.profile_edges = native::estimated_edge_probabilities(function);
    plan_.duplicated_epilogues = price_epilogue_copies(function, plan_.framed);
    lead_branch_targets(function);
    plan_.sibling_stores.clear();
    for (const auto& block : function.blocks) {
        bool sibling = false;
        for (std::size_t i = block.instructions.size(); i-- > 0;) {
            const auto& value = block.instructions[i];
            if (value.kind == machine::InstructionKind::Call) {
                sibling = value.fixed_arguments && value.tail_transfer;
            } else if (sibling && value.opcode == Opcode::OutgoingStore) {
                plan_.sibling_stores.insert(&value);
            }
        }
    }
    compute_physical_liveness(function);
    // Jump targets that the skipped blocks leave without a fallthrough
    // predecessor move after the block that jumps to them; then plan again.
    for (unsigned placement = 0;; ++placement) {
        for (unsigned round = 0;; ++round) {
            plan_cross_block_delays(function, slots);
            if (round < 3) forward_fallthrough_arms(function, slots);
            slots.fallthrough.clear();
            plan_successor_delay_slots(function, slots);
            plan_fallthrough_delays(function, slots);
            if (!slots.fallthrough.empty()) {
                plan_successor_delay_slots(function, slots);
            }
            if (slots.forwarded == plan_.skipped_layout ||
                (round >= 3 && plan_.skipped_layout.empty())) {
                break;
            }
            if (round >= 3) plan_.skipped_layout.clear();
            else plan_.skipped_layout = slots.forwarded;
            index_layout(function);
        }
        if (placement >= 2 ||
            (!place_guarded_join_slots(function, slots) && !place_jump_targets(function, slots))) break;
    }
    plan_elided_returns(function, slots);
    settle_fallthrough_delays(function, slots);
    if (speculate && (fill_common_branch_slots(function, slots) ||
                      fill_branch_load_gaps(function, slots) ||
                      fill_common_successor_loads(function, slots))) {
        plan_.frame_active = active;
        return plan_function(function, false);
    }
    BlockTransfers layout;
    layout.blocks.resize(function.blocks.size());
    layout.resume_labels = slots.resume_labels;
    for (const auto& [key, edge] : slots.edges) {
        layout.blocks[key >> 32].edges.push_back(edge);
    }
    for (const auto& [block, resume] : slots.resume) {
        layout.blocks[block].resume = resume;
    }
    for (const auto& block : function.blocks) {
        auto& planned = layout.blocks[block.id.value];
        planned.forwarded_or_returned = slots.returned.contains(block.id.value) ||
            slots.forwarded.contains(block.id.value);
        planned.filled_from_neighbor = slots.preceding.contains(block.id.value) ||
            slots.fallthrough.contains(block.id.value);
        planned.phi_forward = forwarded_operation(function, slots, block.id);
    }
    for (const auto id : function.layout) {
        const auto* block = find_block(function, id);
        if (block && block->reachable && !slots.returned.contains(id.value) &&
            !slots.forwarded.contains(id.value) && !plan_.skipped_layout.contains(id.value)) {
            layout.emitted_blocks.push_back(id);
        }
    }
    plan_block_slots(function, slots, layout);
    plan_.frame_active = active;
    if (fill_prologue_slot(function, layout)) {
        for (const auto& position : layout.bindings) {
            function.blocks[position.block.value].instructions[position.index].delay_slot.reset();
        }
        return plan_function(function, false);
    }
    return layout;
}

// A fixed one-save prologue can use its stack adjustment to cover the
// load feeding its branch. Try it only once the branch is known to have
// an empty slot, and only for a single-word load independent of the frame.
bool FunctionPlanner::fill_prologue_slot(machine::Function& function,
                                         const BlockTransfers& layout) const {
    if (!options_.schedule_insns2 || !options_.delayed_branch || release6(subtarget_) ||
        options_.optimize_for != OptimizationGoal::Speed || !function.frame.program ||
        function.frame.program->prologue.size() != 2) return false;
    const auto head = function.frame.prologue_block.value_or(function.entry);
    auto& code = function.blocks[head.value].instructions;
    if (code.size() < 4 || layout.block(head).branch_slot != BranchSlot::Ordinary ||
        !code.back().delay_slot || code.back().delay_slot->opcode != Opcode::Nop ||
        plan_.unfilled_slots.contains(head.value) || trapping_branch(code.back())) return false;
    const auto adjust = std::find_if_not(code.begin(), code.end(), phi_instruction);
    if (adjust == code.end() || adjust->opcode != Opcode::FrameAdjust ||
        !is_frame_entry(*adjust)) return false;
    const auto gap = branch_load_gap(subtarget_, function, code);
    if (!gap || gap->spare != 0) return false;
    const auto load = code.begin() + static_cast<std::ptrdiff_t>(gap->load);
    if (load <= adjust || !load->may_load || load->has_side_effects || load->patch ||
        !displacement_access(*load, subtarget_)) return false;
    const auto silent = [&](const auto& op) { return frame_schedule_silent(function, op); };
    if (!std::all_of(adjust + 1, load, silent)) return false;
    const auto save = std::find_if_not(load + 1, code.end() - 1, silent);
    if (save == code.end() - 1 || !movable_frame_save(*save) ||
        !std::all_of(save + 1, code.end() - 1, silent)) return false;
    const auto base = assigned_gpr(function, load->uses.front());
    const auto result = assigned_gpr(function, load->defs.front());
    const auto saved = gpr_name({save->frame_effect->transfers.front().reg.id});
    if (!base || *base == "sp" || !result || *result == "sp" || *result == saved) return false;
    adjust->frame_effect->region = machine::FrameRegion::Prologue;
    std::rotate(adjust, adjust + 1, load + 1);
    return true;
}

void FunctionPlanner::plan_block_slots(machine::Function& function,
                                       const SlotPlanning& slots,
                                       BlockTransfers& layout) {
    struct Binding {
        InstructionPosition transfer;
        machine::Instruction occupant;
    };
    std::vector<Binding> bindings;
    const auto bind_nop = [&](InstructionPosition transfer, const machine::Instruction& value) {
        machine::Instruction nop;
        nop.opcode = Opcode::Nop;
        nop.location = value.location;
        nop.inline_site = value.inline_site;
        bindings.push_back({transfer, std::move(nop)});
    };
    // All searches read the original donor stream. Publish the bundles
    // together, after resolving conflicts with the settled CFG choices.
    for (const auto id : layout.emitted_blocks) {
        const auto& block = *find_block(function, id);
        const auto& code = block.instructions;
        if (code.empty()) continue;
        auto& planned = layout.blocks[id.value];
        plan_.frame_active = plan_.framed[id.value];
        // A registry jump such as `$::_jr` takes the last independent
        // instruction before it in place of the NOP in its slot.
        for (std::size_t index = 0; index < code.size() && options_.delayed_branch && !plan_.opaque_forms; ++index) {
            const auto& transfer = code[index];
            if (decode_opcode(transfer.opcode) != Opcode::Machine || transfer.delay_slot) continue;
            const auto& form = machine_form(transfer);
            const auto* slot = std::get_if<machine::ImmediateOperand>(&transfer.operands.back());
            if (!form.delay_slot || !slot || slot->value != static_cast<std::uint64_t>(Opcode::LateNop) ||
                (form.control != InstructionControlEffect::UnconditionalBranch &&
                 form.control != InstructionControlEffect::RawReturn)) continue;
            std::vector<const machine::Instruction*> before;
            for (std::size_t i = 0; i < index; ++i) before.push_back(&code[i]);
            const auto found = scan_delay_candidates(function, before, index, transfer, id);
            if (!found || planned.moved.contains(found->first)) continue;
            // A predecessor can already have executed this prefix in
            // its delay slot. Moving it across the resume label would
            // run it twice and remove the position that owns the label.
            if (planned.resume && found->first <= planned.resume->instruction) continue;
            bindings.push_back({{id, index}, moved_delay_instruction(code[found->first], found->second)});
            planned.moved.emplace(found->first, InstructionPosition{id, index});
        }

        auto local = scan_local_slot(function, block);
        const auto preceding = slots.preceding.find(id.value);
        const auto fallthrough = slots.fallthrough.find(id.value);
        if (!local && !planned.filled_from_neighbor && planned.edges.empty()) {
            local = scan_local_slot(function, block, true);
        }
        const InstructionPosition exit{id, code.size() - 1};
        const auto& terminator = code.back();
        bool straightforward_conditional = false;
        using Kind = machine::InstructionKind;
        if (terminator.condition_predicate == Opcode::Machine) continue;
        if (terminator.kind == Kind::ConditionalBranch) {
            const auto yes = std::get<machine::BlockOperand>(terminator.operands[1]).target;
            const auto no = std::get<machine::BlockOperand>(terminator.operands[2]).target;
            const bool yes_copies = edge_has_phi_copies(function, id, yes);
            const bool no_copies = edge_has_phi_copies(function, id, no);
            straightforward_conditional = !yes_copies && !no_copies;
            const auto next = layout_successor(function, id);
            if (yes_copies != no_copies) {
                planned.taken_edge = yes_copies ? no : yes;
            } else if (next == yes) planned.taken_edge = no;
            else if (next == no || !yes_copies) planned.taken_edge = yes;

            if (!terminator.delay_slot && options_.delayed_branch &&
                !plan_.unfilled_slots.contains(id.value) && !straightforward_conditional) {
                planned.inspect_likely_phi = selects_branch_likely();
                if ((next == yes && !yes_copies) || (next == no && !no_copies)) {
                    const auto from = next == no ? yes : no;
                    if (const auto copy = single_assigned_gpr_phi_copy(function, id, from);
                        copy && (planned.inspect_likely_phi ||
                            !live_on_edge(function, id, *next).test(copy->target.id))) {
                        machine::Instruction move;
                        move.kind = Kind::Copy;
                        move.defs = {copy->target};
                        move.uses = {copy->source};
                        move.location = terminator.location;
                        move.inline_site = terminator.inline_site;
                        planned.phi_slot =
                            std::make_shared<const machine::Instruction>(std::move(move));
                    }
                }
            }
        }
        // The final local scan may use split materializations in a slot
        // that the CFG plan leaves empty. In particular, a taken-edge
        // donor cannot displace the ordinary slot, and a resume entry
        // cannot reach the moved instruction twice.
        if (!local && !planned.filled_from_neighbor && planned.edges.empty() &&
            !planned.resume && !planned.phi_slot &&
            !given_delay_instruction(slots, id) && !slots.lent.contains(id.value)) {
            local = scan_local_slot(function, block, false, true, true);
        }
        const auto bind_exit = [&](InstructionPosition source, std::int64_t displacement = 0) {
            const auto& candidate = find_block(function, source.block)->instructions[source.index];
            bindings.push_back({exit, moved_delay_instruction(candidate, displacement)});
            planned.slot_source = source;
        };
        if (local) {
            bind_exit({id, local->candidate}, local->displacement);
            planned.moved.emplace(local->candidate, exit);
        } else if (preceding != slots.preceding.end()) {
            const auto& donor = preceding->second;
            bind_exit({donor.source, donor.instruction}, donor.displacement);
        } else if (fallthrough != slots.fallthrough.end()) {
            const auto& donor = fallthrough->second;
            bind_exit({donor.block, donor.instruction});
        }
        if (planned.phi_slot && !planned.slot_source) {
            bindings.push_back({exit, *planned.phi_slot});
            planned.branch_slot = BranchSlot::Phi;
        }
        if (planned.branch_slot != BranchSlot::Phi && !terminator.delay_slot && !planned.slot_source && planned.taken_edge) {
            if (const auto* edge = layout.edge(id, *planned.taken_edge);
                edge && !edge->fused_compare) {
                const auto& donor = find_block(function, edge->successor)
                                        ->instructions[edge->instruction];
                bindings.push_back({exit, donor});
                planned.branch_slot = BranchSlot::Successor;
            } else if (!edge && straightforward_conditional) {
                bind_nop(exit, terminator);
            }
        } else if (terminator.kind == Kind::Branch &&
                   !terminator.delay_slot && !planned.slot_source) {
            const auto target = std::get<machine::BlockOperand>(terminator.operands.front()).target;
            if (layout_successor(function, id) != target &&
                !edge_has_phi_copies(function, id, target) &&
                !inlined_return(function, id, target, false)) {
                if (const auto* edge = layout.edge(id, target)) {
                    if (!edge->fused_compare) {
                        bindings.push_back({exit, find_block(function, edge->successor)
                                                      ->instructions[edge->instruction]});
                        planned.branch_slot = BranchSlot::Successor;
                    }
                } else {
                    bind_nop(exit, terminator);
                }
            }
        } else if (!terminator.delay_slot && !planned.slot_source &&
                   terminator.kind == Kind::Return &&
                   !duplicate_epilogue(function, id) && return_transfers(function, id)) {
            bind_nop(exit, terminator);
        }
        if (const auto given = given_delay_instruction(slots, id)) {
            std::optional<InstructionPosition> consumer;
            for (const auto& [target, delay] : slots.preceding) {
                if (delay.source != id) continue;
                const auto* destination = find_block(function, {target});
                if (destination && !destination->instructions.empty()) {
                    consumer = InstructionPosition{{target}, destination->instructions.size() - 1};
                }
            }
            planned.moved.emplace(*given, consumer);
        }
        if (const auto lent = slots.lent.find(id.value); lent != slots.lent.end()) {
            planned.moved.insert_or_assign(lent->second, std::nullopt);
        }
        for (std::size_t index = 0; index < code.size(); ++index) {
            if (code[index].kind != machine::InstructionKind::Call) continue;
            const auto candidate = scan_call_slot(function, block, index);
            const InstructionPosition transfer{id, index};
            if (candidate && !planned.moved.contains(*candidate) &&
                (!planned.resume || planned.resume->instruction != *candidate)) {
                bindings.push_back({transfer, code[*candidate]});
                planned.moved.emplace(*candidate, transfer);
            } else if (code[index].fixed_arguments && !code[index].delay_slot) {
                const bool tail = code[index].tail_transfer;
                if (!tail || direct_return()) bind_nop(transfer, code[index]);
            }
        }
        if (terminator.kind == Kind::ConditionalBranch &&
            floating_predicate(decode_opcode(terminator.condition_predicate))) {
            planned.before_exit.push_back(select_float_condition(subtarget_, terminator));
            auto branch = read_float_condition(terminator, planned.before_exit.front());
            if (const auto scheduled = schedule_exit_producer(
                    function, block, planned, planned.before_exit.front(), branch)) {
                planned.before_exit.push_back(
                    moved_delay_instruction(code[scheduled->first], scheduled->second));
                planned.moved.emplace(scheduled->first, exit);
            }
            planned.condition_branch = std::move(branch);
        }
    }
    for (auto& [position, occupant] : bindings) {
        auto& transfer = function.blocks[position.block.value].instructions[position.index];
        transfer.delay_slot = std::make_shared<const machine::Instruction>(std::move(occupant));
        layout.bindings.push_back(position);
    }
    for (const auto id : layout.emitted_blocks) {
        if (auto& branch = layout.blocks[id.value].condition_branch)
            branch->delay_slot = function.blocks[id.value].instructions.back().delay_slot;
    }
}

// An annulled copy from a single-entry bridge can build the literal itself.
// Drop the earlier word only if the copy is the sole read of its definition
// and nothing past it reads the register: an edge into a PHI that shares the
// register of its value has no copy to name the definition.
void FunctionPlanner::fold_likely_slot_constants(machine::Function& function,
                                                  BlockTransfers& layout) const {
    if (!options_.delayed_branch || !selects_branch_likely()) return;
    using Kind = machine::InstructionKind;
    std::vector<unsigned> reads(function.virtual_register_classes.size());
    std::vector<unsigned> definitions(reads.size());
    const auto count = [](const auto& registers, auto& counts) {
        for (const auto reg : registers)
            if (reg.kind == machine::RegisterKind::Virtual) ++counts[reg.id];
    };
    for (const auto& block : function.blocks) {
        for (const auto& op : block.instructions) {
            count(op.uses, reads);
            count(op.defs, definitions);
            // Successor slots duplicate their originals in this view. Count
            // slots from other sources as well, conservatively.
            if (op.delay_slot && (&op != &block.instructions.back() ||
                layout.block(block.id).branch_slot != BranchSlot::Successor)) {
                count(op.delay_slot->uses, reads);
                count(op.delay_slot->defs, definitions);
            }
        }
    }
    for (const auto id : layout.emitted_blocks) {
        auto& plan = layout.blocks[id.value];
        if (!plan.primary || !plan.primary->likely || !plan.primary->successor_slot ||
            plan.branch_slot != BranchSlot::Successor || !plan.taken_edge) continue;
        const auto* edge = layout.edge(id, *plan.taken_edge);
        if (!edge || !edge->forward || !edge->elide_original ||
            function.blocks[edge->successor.value].predecessors.size() != 1) continue;
        auto& code = function.blocks[id.value].instructions;
        auto& exit = code.back();
        if (!exit.delay_slot || plan.condition_branch) continue;
        const auto& copy = *exit.delay_slot;
        if ((copy.kind != Kind::Copy && copy.opcode != Opcode::MoveGpr) ||
            copy.uses.size() != 1 || copy.defs.size() != 1) continue;
        const auto source = copy.uses.front();
        const auto destination = copy.defs.front();
        if (source.kind != machine::RegisterKind::Virtual || reads[source.id] != 1 ||
            definitions[source.id] != 1 || source.mode != destination.mode ||
            !assigned_gpr(function, source) || !assigned_gpr(function, destination)) continue;
        const auto color = register_units(subtarget_, function, source);
        const auto touches_color = [&](const auto& regs) {
            return (register_units(subtarget_, function, regs) & color).any();
        };
        const auto live = [&](machine::BlockId from, machine::BlockId to) {
            return (live_on_edge(function, from, to) & color).any();
        };
        if (live(edge->successor, *edge->forward) ||
            std::ranges::any_of(function.blocks[id.value].successors, [&](auto to) {
                return to != *plan.taken_edge && live(id, to);
            })) continue;
        if (touches_color(exit.uses) || touches_color(plan.primary->word.uses) ||
            std::ranges::any_of(plan.before_exit, [&](const auto& op) {
                return touches_color(op.uses) || touches_color(op.defs) || touches_color(op.clobbers);
            })) continue;
        for (std::size_t index = code.size() - 1; index-- != 0;) {
            const auto& op = code[index];
            // An incoming slot can already contain the literal. Its resume
            // label is emitted at the original instruction's position.
            if ((plan.resume && plan.resume->instruction == index) ||
                plan.moved.contains(index) || op.delay_slot || op.kind == Kind::Call ||
                touches_color(op.uses) || touches_color(op.clobbers)) break;
            if (!touches_color(op.defs)) continue;
            if (op.opcode == Opcode::Constant && op.defs.size() == 1 &&
                op.defs.front() == source && !op.frame_effect &&
                single_delay_slot_instruction(function, op)) {
                auto literal = copy;
                literal.kind = Kind::Target;
                literal.opcode = Opcode::Constant;
                literal.uses.clear();
                literal.operands = op.operands;
                exit.delay_slot = std::make_shared<const machine::Instruction>(std::move(literal));
                plan.moved.emplace(index, InstructionPosition{id, code.size() - 1});
            }
            break;
        }
    }
}

// A branch around a straight-line arm executes the join on either edge.
// Advancing its occupied slot pays for a load-use gap only if a join word
// can replace it without taking a word from another transfer.
void FunctionPlanner::exchange_branch_slots(machine::Function& function, BlockTransfers& layout) const {
    if (!options_.schedule_insns2 || !options_.register_allocation || !options_.delayed_branch ||
        options_.optimize_for != OptimizationGoal::Speed || release6(subtarget_) ||
        subtarget_.has_feature(Feature::FixR5900) ||
        pic_ != PicModel::None || plan_.live_in.empty()) return;
    const auto integer = [&](const machine::Instruction& op) {
        return !op.may_load && !op.may_trap && !op.frame_effect && op.clobbers.empty() &&
            speculative_delay_instruction(function, op) && assigned_gpr(function, op.defs.front()) &&
            std::ranges::all_of(op.uses, [&](auto reg) { return assigned_gpr(function, reg).has_value(); });
    };
    const auto units = [&](const auto& regs) { return register_units(subtarget_, function, regs); };
    const auto crosses = [&](const machine::Instruction& moved, const machine::Instruction& past) {
        const auto defs = units(past.defs) | units(past.clobbers);
        return (units(moved.uses) & defs).none() &&
            (units(moved.defs) & (defs | units(past.uses))).none();
    };
    const auto plain_entry = [&](const machine::Block& block) {
        const auto& bound = layout.block(block.id);
        return block.id != function.entry && !function.frame.begins_at(block.id) &&
            !labeled_block(function, block.id) && !bound.resume && !bound.phi_forward;
    };
    for (std::size_t b = 0; b + 2 < layout.emitted_blocks.size(); ++b) {
        const auto id = layout.emitted_blocks[b];
        auto& plan = layout.blocks[id.value];
        if (!plan.slot_source || plan.branch_slot != BranchSlot::Ordinary || !plan.primary ||
            plan.primary->likely || plan.condition_branch || plan.phi_slot || plan.resume ||
            plan.primary->word.condition_predicate == Opcode::Machine) continue;
        auto& code = function.blocks[id.value].instructions;
        auto& branch = code.back();
        const auto* old = branch.delay_slot.get();
        if (!old || !integer(*old) || !crosses(*old, branch)) continue;

        // A fallthrough load can leave its first reader at the head of
        // a join. Advance the already unconditional slot to cover that
        // delay, then speculate the next private word in its place.
        if (!subtarget_.has_feature(Feature::LoadInterlocks)) {
            const auto& arm = function.blocks[layout.emitted_blocks[b + 1].value];
            if (!b || !plan.fallthrough || plan.edge_jump || !plan.taken_edge ||
                plan.slot_source->block != arm.id || !plain_entry(arm) ||
                arm.predecessors.size() != 1 || !plan.before_exit.empty() ||
                !std::all_of(code.begin(), code.end() - 1, [&](const auto& op) {
                    return no_output_prefix(function, op) && !op.frame_effect;
                })) continue;
            const auto& pred = function.blocks[layout.emitted_blocks[b - 1].value];
            if (pred.instructions.size() < 2 || !layout.block(pred.id).fallthrough ||
                pred.successors.size() != 1 || pred.successors.front() != id) continue;
            const auto& load = pred.instructions[pred.instructions.size() - 2];
            if (!load.may_load || (units(load.defs) & units(branch.uses)).none() ||
                (units(load.defs) & units(old->uses)).any()) continue;
            const auto& words = arm.instructions;
            const auto first = std::ranges::find_if_not(words,
                [&](const auto& op) { return no_output_prefix(function, op); });
            if (first == words.end() || first - words.begin() !=
                static_cast<std::ptrdiff_t>(plan.slot_source->index)) continue;
            const auto next = plan.slot_source->index + 1;
            auto& donor = layout.blocks[arm.id.value];
            if (next >= words.size() || donor.moved.contains(next) || !integer(words[next]) ||
                (units(words[next].defs) & live_on_edge(function, id, *plan.taken_edge)).any()) continue;
            plan.advance_slot_before = code.size() - 1;
            plan.before_exit.push_back(*old);
            branch.delay_slot = std::make_shared<const machine::Instruction>(words[next]);
            donor.moved.emplace(next, std::nullopt);
            continue;
        }

        // The allocated condition can include an XOR and a comparison word.
        auto reader = code.size() - 1;
        auto prev = reader;
        while (prev && reader + 3 >= code.size()) {
            const auto& op = code[--prev];
            if (plan.moved.contains(prev) || no_output_prefix(function, op)) continue;
            if (op.may_load) break;
            const auto opcode = decode_opcode(op.opcode);
            if ((!order_test(op) && opcode != Opcode::XorWord) ||
                !crosses(*old, op) || (units(op.defs) & units(code[reader].uses)).none()) break;
            reader = prev;
        }
        const auto& load = code[prev];
        if (prev == reader || plan.moved.contains(prev) || !load.may_load ||
            !single_delay_slot_instruction(function, load) ||
            !load_gap(subtarget_, load, &function) || (units(load.defs) & units(code[reader].uses)).none() ||
            (units(load.defs) & units(old->uses)).any()) continue;

        const auto& arm = function.blocks[layout.emitted_blocks[b + 1].value];
        const auto& join = function.blocks[layout.emitted_blocks[b + 2].value];
        const auto& arm_plan = layout.block(arm.id);
        if (plan.taken_edge != join.id || !plain_entry(arm) || !plain_entry(join) ||
            arm.predecessors.size() != 1 || arm.predecessors.front() != id ||
            arm.successors.size() != 1 || arm.successors.front() != join.id || join.predecessors.size() != 2 ||
            !arm_plan.fallthrough || arm_plan.slot_source || !plan.fallthrough || plan.edge_jump ||
            edge_has_phi_copies(function, id, join.id) || edge_has_phi_copies(function, id, arm.id) ||
            edge_has_phi_copies(function, arm.id, join.id)) continue;
        auto donor = join.id;
        if (const auto next = falls_into_successor(function, layout, donor)) {
            const auto& target = function.blocks[next->value];
            if (target.predecessors.size() != 1 || !plain_entry(target) || layout.block(donor).slot_source) continue;
            donor = *next;
        }
        const auto& words = function.blocks[donor.value].instructions;
        auto& donor_plan = layout.blocks[donor.value];
        const auto first = std::ranges::find_if_not(words,
            [&](const auto& op) { return no_output_prefix(function, op); });
        if (first == words.end() || !integer(*first)) continue;
        const auto index = static_cast<std::size_t>(first - words.begin());
        if (donor_plan.moved.contains(index)) continue;
        bool safe = true;
        for (std::size_t i = 0; i + 1 < arm.instructions.size(); ++i) {
            const auto& op = arm.instructions[i];
            if (plan.slot_source->block == arm.id && plan.slot_source->index == i) continue;
            if (!op.frame_effect && no_output_prefix(function, op)) continue;
            if (arm_plan.moved.contains(i) || (!integer(op) && !slot_store(function, op)) || !crosses(*first, op)) {
                safe = false;
                break;
            }
        }
        if (!safe) continue;
        plan.advance_slot_before = reader;
        plan.before_exit.push_back(*old);
        branch.delay_slot = std::make_shared<const machine::Instruction>(*first);
        donor_plan.moved.emplace(index, std::nullopt);
        const auto origin = *plan.slot_source;
        if (origin.block == id) plan.moved.at(origin.index) = InstructionPosition{id, reader};
    }
}

void FunctionPlanner::schedule_bound_transfers(machine::Function& function,
                                                const BlockTransfers& layout,
                                               const BoundScheduler& scheduler) {
    if (hir_.function(function.source).naked) return;
    BoundSchedule plan;
    plan.pinned.resize(function.blocks.size());
    const auto omitted = [&](machine::BlockId id, std::size_t index) {
        const auto& block = layout.block(id);
        return block.moved.contains(index) ||
            (block.resume && block.resume->elide_original &&
             !block.resume->fused_compare && !block.resume->forward &&
             block.resume->instruction == index);
    };
    for (const auto& block : function.blocks) {
        const auto& bound = layout.block(block.id);
        auto& pinned = plan.pinned[block.id.value];
        pinned.resize(block.instructions.size(), bound.forwarded_or_returned);
        for (std::size_t i = 0; i < pinned.size(); ++i) {
            pinned[i] = pinned[i] || omitted(block.id, i) ||
                plan_.sibling_stores.contains(&block.instructions[i]);
        }
        if (bound.resume) pinned[bound.resume->instruction] = true;
        if (bound.phi_forward) pinned[bound.phi_forward->instruction] = true;
    }

    struct Exit {
        const machine::Instruction* slot{};
        LoadReader reader;
        bool issues_slot{};
    };
    std::vector<std::vector<Exit>> exits(function.blocks.size());
    for (const auto id : layout.emitted_blocks) {
        const auto& block = function.blocks[id.value];
        if (block.instructions.empty()) continue;
        const auto& branch = block.instructions.back();
        const auto& bound = layout.block(id);
        if (bound.slot_source) {
            const auto [source, index] = *bound.slot_source;
            plan.pinned[source.value][index] = true;
        }
        for (const auto to : block.successors) {
            const auto* edge = layout.edge(id, to);
            auto target = to;
            auto predecessor = id;
            std::size_t first = 0;
            if (edge) {
                plan.pinned[edge->successor.value][edge->instruction] = true;
                target = edge->forward.value_or(edge->successor);
                predecessor = edge->forward ? edge->successor : id;
                if (!edge->forward) first = edge->instruction + 1;
            }
            const auto& code = function.blocks[target.value];
            auto consumer = code.instructions.size();
            const auto reads = edge_entry_reads(subtarget_, function, predecessor, code, {},
                [&](auto i) { return omitted(target, i); }, first, &consumer);
            // Keep the observed entry instruction stable when its block is
            // subsequently scheduled. Other entries may start before it.
            if (consumer < code.instructions.size())
                plan.pinned[target.value][consumer] = true;
            const auto probability = edge_probability(plan_.profile_edges, block, to);
            const auto* slot = branch.delay_slot.get();
            bool issues_slot = true;
            if (bound.branch_slot == BranchSlot::Successor && bound.taken_edge &&
                to != *bound.taken_edge) {
                const auto* taken = layout.edge(id, *bound.taken_edge);
                issues_slot = taken && taken->speculative;
            } else if (edge && (!slot || edge->fused_compare)) {
                slot = &function.blocks[edge->successor.value].instructions[edge->instruction];
            }
            const bool falls_through = branch.kind == machine::InstructionKind::Branch &&
                !slot && !edge && layout_successor(function, id) == to &&
                !edge_has_phi_copies(function, id, to);
            exits[id.value].push_back({slot, {reads, probability}, issues_slot && !falls_through});
        }
    }

    plan.cost = [&](const machine::Block& block, std::size_t begin,
                    std::span<const std::size_t> order) {
        LoadTiming timing(subtarget_, function);
        const auto& bound = layout.block(block.id);
        const auto& path_exits = exits[block.id.value];
        const auto& code = block.instructions;
        // A call ends a scheduling region and clears all pending loads.
        // Both orders therefore pay the same cost before the preceding
        // call and after the following call. Keep the full sum for
        // weighted exits, including its floating-point rounding.
        std::size_t first = 0;
        if (path_exits.size() <= 1) {
            for (auto at = begin; at-- > 0;) {
                if (code[at].kind == machine::InstructionKind::Call &&
                    !omitted(block.id, at) && !no_output_prefix(function, code[at])) {
                    first = at + 1;
                    break;
                }
            }
        }
        for (std::size_t i = first; i < code.size(); ++i) {
            const auto origin = i >= begin && i - begin < order.size() ?
                begin + order[i - begin] : i;
            const auto& value = code[origin];
            if (omitted(block.id, origin) || no_output_prefix(function, value)) continue;
            const bool at_exit = i + 1 == code.size() && !path_exits.empty();
            if (at_exit && value.kind == machine::InstructionKind::Branch &&
                !path_exits.front().issues_slot) break;
            if (at_exit && bound.condition_branch) {
                for (const auto& prefix : bound.before_exit) timing.issue(&prefix);
                timing.issue(&*bound.condition_branch);
            } else {
                timing.issue(&value);
            }
            if (value.kind == machine::InstructionKind::Call) {
                timing.issue(value.delay_slot.get());
                timing.enter_callee(value);
                if (path_exits.size() <= 1 && i >= begin) return static_cast<double>(timing.cycles());
            }
        }
        if (path_exits.empty()) return static_cast<double>(timing.cycles());
        double total = 0;
        for (const auto& exit : path_exits) {
            auto path = timing;
            if (exit.issues_slot) path.issue(exit.slot);
            total += exit.reader.probability * (path.cycles() + path.wait(exit.reader.reads));
        }
        return total;
    };
    scheduler(function, plan);
}

} // namespace cross::mips::detail
