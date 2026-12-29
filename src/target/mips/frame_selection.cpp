// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/function_plan.hpp"
#include "target/tail_transport.hpp"

#include "backend/native/machine_transform.hpp"
#include "backend/native/shrink_wrap.hpp"
#include "middle/shrink_wrap.hpp"
#include "middle/mir_share.hpp"

namespace cross::mips::detail {

std::uint32_t align_up(std::uint32_t value, std::uint32_t alignment) {
    return (value + alignment - 1U) & ~(alignment - 1U);
}

void FunctionPlanner::prepare_tail_returns(machine::Function& function) {
    if (!options_.optimize_sibling_calls || hir_.function(function.source).naked) return;
    // A copy of an epilogue with more than the return address outweighs the
    // jump to the shared one.
    if (options_.optimize_for != OptimizationGoal::Speed && !function.callee_saved_registers.empty()) return;
    plan_.dynamic_stack = has_dynamic_stack(function);
    plan_.active_signature = classify_entity(
        hir_.function(function.source), function.location, {}, true);
    if (!plan_.active_signature) return;
    (void)native::duplicate_tail_returns(function, phi_instruction,
        [&](auto left, auto right) {
            return same_physical_assignment(function, left, right);
        },
        [&](const auto& code, std::size_t index) {
            return can_emit_tail_call(function, code[index], code[index + 1]);
        });
    plan_.active_signature.reset();
}

bool FunctionPlanner::explicit_unwind() const {
    return options_.unwind_tables || options_.asynchronous_unwind_tables ||
           options_.unwind_model != UnwindModel::None;
}

static bool saves_expansion_register(const machine::Function& function) {
    return function.expansion_registers &&
        std::ranges::any_of(function.callee_saved_registers, [&](auto saved) {
            return std::ranges::find(*function.expansion_registers, saved) !=
                function.expansion_registers->end();
        });
}

bool FunctionPlanner::pinned_frame(const machine::Function& function) const {
    return function.frame.program &&
        (function.frame.program->target_stack_effects || explicit_unwind() ||
         saves_expansion_register(function) ||
         !std::in_range<std::int16_t>(function.frame.program->stack_size));
}

// Argument transfers get their physical base in select_boundary_locations,
// after placement. Tail sharing may put a stack argument in a predecessor
// of its call, so the call alone cannot pin the outgoing area. A call that
// becomes a jump needs no frame.
std::vector<bool> FunctionPlanner::frame_uses(machine::Function& function) {
    std::vector<machine::Instruction*> tails;
    for (auto& block : function.blocks) {
        for (std::size_t at = 0; at + 1 < block.instructions.size(); ++at) {
            auto& call = block.instructions[at];
            if (call.kind == machine::InstructionKind::Call && !call.tail_transfer &&
                can_emit_tail_call(function, call, block.instructions[at + 1])) tails.push_back(&call);
        }
    }
    for (auto* call : tails) call->tail_transfer = true;
    auto needs = machine::frame_blocks(function, phi_instruction, true);
    for (auto* call : tails) call->tail_transfer = false;
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            if (value.opcode == Opcode::OutgoingStore || value.opcode == Opcode::OutgoingLoad ||
                value.opcode == Opcode::IncomingLoad || value.opcode == Opcode::IncomingStore ||
                value.opcode == Opcode::IncomingAddress) {
                needs[block.id.value] = true;
            }
        }
    }
    return needs;
}

void FunctionPlanner::prepare_frame(machine::Function& function) {
    if (explicit_unwind()) return;
    // Only fixed frames participate in shrink-wrapping and frame motion.
    if (has_dynamic_stack(function) || frame_realignment(function) ||
        saves_expansion_register(function) ||
        hir_.function(function.source).naked) {
        return;
    }
    plan_.dynamic_stack = false;
    index_layout(function);
    index_spill_homes(function);
    plan_.active_signature = classify_entity(
        hir_.function(function.source), function.location, {}, true);
    if (!plan_.active_signature) return;
    if (!finalize_frame(function)) return;
    // Wide frame operations issue multiple words. Keep them in the
    // boundary program, where no scheduler can take one for a delay slot.
    if (!std::in_range<std::int16_t>(plan_.frame_size)) return;
    select_frame_program(function);
    if (can_shrink_wrap(function)) {
        function.frame.prologue_block = machine::place_prologue(
            function, frame_uses(function));
        if (options_.shrink_wrap_separate) wrap_components(function);
    } else if (can_separate_saves(function)) {
        wrap_components(function, true);
    }
}

bool FunctionPlanner::lower_frame(machine::Function& function) {
    prepare_tail_returns(function);
    prepare_frame(function);
    if (function.frame.program && options_.combine_addresses && options_.fold_frame_offsets)
        native::fold_frame_offsets(function, Opcode::StackAddress, Opcode::Add, Opcode::Sub, phi_instruction,
            [](const machine::StackSlot& slot, std::int32_t, std::int32_t offset) {
                return std::in_range<std::int16_t>(std::int64_t{*slot.frame_offset} + offset);
            });
    partition_function(function);
    if (!function.frame.program) return false;
    if (!function.frame.regional() && options_.delayed_branch &&
        short_epilogue(function) && function.frame.components.empty()) {
        const auto framed = machine::framed_blocks(function);
        const auto& epilogue = function.frame.program->epilogue;
        const auto jump_words = release6(subtarget_) ? 1U : 2U;
        const bool likely = selects_branch_likely();
        (void)native::duplicate_layout_returns(function, jump_words,
            [&](const machine::Block& head, const machine::Block& tail) -> std::optional<unsigned> {
                if (head.instructions.back().condition_predicate == Opcode::Machine ||
                    framed[head.id.value] != framed[tail.id.value]) return {};
                // Without an annulled slot, an edge copy on the other
                // arm needs its own fallthrough block. Its jump stays.
                const auto other = head.successors.front() == tail.id
                    ? head.successors.back() : head.successors.front();
                if (!likely && edge_has_phi_copies(function, head.id, other)) return {};
                // Compact BC and JRC each occupy one word on Release 6.
                if (!framed[tail.id.value] || epilogue.empty()) return jump_words;
                // Only speed layouts inline a repeated framed exit. A
                // single adjustment fits in the return's delay slot.
                if (options_.optimize_for != OptimizationGoal::Speed) return {};
                return 2 + epilogue.size() - (epilogue.back().opcode == Opcode::FrameAdjust);
            });
    }
    materialize_frame(function);
    plan_.active_signature.reset();
    return true;
}

void FunctionPlanner::select_final_frames_and_calls(machine::Function& function) {
    const bool naked = hir_.function(function.source).naked;
    plan_.frame_active = true;
    plan_.dynamic_stack = has_dynamic_stack(function);
    index_layout(function);
    index_spill_homes(function);
    plan_.active_signature = classify_entity(hir_.function(function.source), function.location, {}, true);
    if (!plan_.active_signature) return;
    if (!naked && !function.frame.program) {
        if (!finalize_frame(function)) return;
        select_frame_program(function, true);
        // The fixed part of a dynamic frame has a stable base throughout
        // the body. Its saves carry their own unwind records.
        if (plan_.dynamic_stack && !explicit_unwind() && !plan_.realignment &&
            !saves_expansion_register(function) &&
            std::in_range<std::int16_t>(plan_.frame_size) && can_separate_saves(function))
            wrap_components(function, true);
    }
    if (!naked && plan_.dynamic_stack) select_dynamic_frames(function);
    select_calls(function);
    select_boundary_locations(function);
    if (function.frame.program) select_entry_unwind(function);
    plan_.active_signature.reset();
}

// Block entry and exit sequences preserve the ABI work that still
// expands at those boundaries. Only saves after entry setup and a
// restore on a local return path take part in instruction motion.
void FunctionPlanner::materialize_frame(machine::Function& function) {
    using namespace machine;
    const auto& program = *function.frame.program;
    if (program.prologue.empty() && program.epilogue.empty()) return;
    const auto head = function.frame.prologue_block.value_or(function.entry);
    const auto framed = framed_blocks(function);
    const auto* head_block = find_block(function, head);
    const auto& entity = hir_.function(function.source);
    const bool safe = !frame_motion_barrier(function);
    const bool movable = options_.schedule_insns2 && pic_ == PicModel::None &&
        (function.frame.prologue_block ||
         (head_block->predecessors.empty() && !function.layout.empty() &&
          function.layout.front() == head &&
          !binds_variadic_state(entity))) && safe;
    auto pinned = program.prologue.size();
    if (movable) {
        while (pinned != 0 && program.prologue[pinned - 1].may_store) --pinned;
    }
    std::array<unsigned, 2> returns{};
    for (const auto& block : function.blocks) {
        if (block.reachable && framed[block.id.value] &&
            !block.instructions.empty() &&
            block.instructions.back().kind == InstructionKind::Return)
            ++returns[block.cold];
    }
    const bool can_schedule_reload = options_.schedule_insns2 && safe &&
        !program.epilogue.empty() && program.epilogue.front().may_load &&
        program.epilogue.front().frame_effect->base.id == 29 &&
        program.epilogue.front().defs.front().id == 31;
    const bool duplicate_short = short_epilogue(function);
    const auto copies = price_epilogue_copies(function, framed);
    if (can_schedule_reload) index_layout(function);
    for (auto& block : function.blocks) {
        if (!block.reachable) continue;
        auto& code = block.instructions;
        if (block.id == head || function.frame.begins_at(block.id)) {
            const auto first = std::find_if_not(code.begin(), code.end(), phi_instruction);
            auto placed = code.insert(first, program.prologue.begin(),
                                      program.prologue.end());
            for (std::size_t index = 0; index < program.prologue.size(); ++index) {
                auto& effect = *placed++->frame_effect;
                if (index >= pinned) effect.region = FrameRegion::Prologue;
                else if (function.frame.prologue_block)
                    effect.region = FrameRegion::PinnedPrologue;
                else effect.region = FrameRegion::Entry;
            }
        }
        if (function.frame.ends_at(block.id)) {
            auto placed = code.insert(code.end() - 1, program.epilogue.begin(), program.epilogue.end());
            for (std::size_t i = 0; i < program.epilogue.size(); ++i)
                placed++->frame_effect->region = FrameRegion::BodyRestore;
            continue;
        }
        if (!framed[block.id.value] || code.empty() ||
            code.back().kind != InstructionKind::Return) continue;
        bool reload = false;
        if (can_schedule_reload && code.size() >= 2 &&
            (copies[block.id.value] ||
             (returns[block.cold] == 1 && last_in_layout(function, block.id))) &&
            !can_emit_tail_call(function, code[code.size() - 2], code.back())) {
            const auto body = std::find_if_not(
                code.rbegin() + 1, code.rend(), [&](const auto& value) {
                    return frame_schedule_silent(function, value);
                });
            if (body != code.rend() && independent_of_ra_reload(function, *body)) {
                // A non-fallthrough predecessor may run a target
                // operation from the start of this block in its slot.
                const auto first = std::find_if_not(code.begin(), body.base() - 1,
                    [&](const auto& value) {
                        return phi_instruction(value) || frame_schedule_silent(function, value);
                    });
                reload = body->kind != InstructionKind::Target || body->frame_effect ||
                    first != body.base() - 1 ||
                    std::ranges::all_of(block.predecessors, [&](auto id) {
                        return find_block(function, id)->cold != block.cold ||
                            layout_successor(function, id) == block.id;
                    });
            }
        }
        auto placed = code.insert(code.end() - 1, program.epilogue.begin(),
                                  program.epilogue.end());
        for (std::size_t index = 0; index < program.epilogue.size(); ++index) {
            auto& effect = *placed++->frame_effect;
            effect.region = index == 0 && reload ? FrameRegion::SchedulableRestore
                                                 : FrameRegion::Epilogue;
        }
    }

    // A link-only epilogue reached by jumps can reload in each incoming
    // block. Every edge must have a frame and a real instruction to cover
    // the load even when its jump falls through.
    if (!can_schedule_reload || !duplicate_short ||
        options_.optimize_for != OptimizationGoal::Speed ||
        program.epilogue.size() != 2 ||
        program.epilogue.back().opcode != Opcode::FrameAdjust ||
        load_latency(subtarget_, program.epilogue.front(), &function) != 2) {
        return;
    }
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        if (!block.reachable || !framed[block.id.value] || block.id == head ||
            block.predecessors.empty() || labeled_block(function, block.id) ||
            code.size() < 3 || code.back().kind != InstructionKind::Return ||
            !in_frame_region(code[code.size() - 3], FrameRegion::Epilogue) ||
            !std::all_of(code.begin(), code.end() - 3, [&](const auto& op) {
                return !phi_instruction(op) && frame_schedule_silent(function, op);
            })) {
            continue;
        }

        std::vector<std::pair<BlockId, std::size_t>> donors;
        for (const auto id : block.predecessors) {
            auto& pred = function.blocks[id.value];
            if (!pred.reachable) continue;
            const auto& incoming = pred.instructions;
            if (!framed[id.value] || pred.cold != block.cold ||
                incoming.size() < 2 || pred.successors.size() != 1 ||
                incoming.back().kind != InstructionKind::Branch ||
                incoming.back().delay_slot) {
                break;
            }
            const auto last = std::find_if_not(incoming.rbegin() + 1,
                incoming.rend(), [&](const auto& op) {
                    return frame_schedule_silent(function, op);
                });
            if (last == incoming.rend() ||
                !independent_of_ra_reload(function, *last)) {
                break;
            }
            // A conditional predecessor can absorb a one-word arm into
            // its branch-likely slot. Adding the restore would keep the arm
            // and its jump in the emitted layout.
            if (selects_branch_likely() &&
                std::all_of(incoming.begin(), last.base() - 1, [&](const auto& op) {
                    return frame_schedule_silent(function, op);
                }) &&
                std::ranges::any_of(pred.predecessors, [&](auto parent) {
                    const auto& parent_code = function.blocks[parent.value].instructions;
                    return !parent_code.empty() && parent_code.back().kind == InstructionKind::ConditionalBranch;
                })) {
                break;
            }
            donors.emplace_back(id, static_cast<std::size_t>(
                last.base() - 1 - incoming.begin()));
        }
        const auto reachable = std::ranges::count_if(block.predecessors,
            [&](auto id) { return function.blocks[id.value].reachable; });
        if (donors.empty() || std::ssize(donors) != reachable) {
            continue;
        }

        auto reload = std::move(code[code.size() - 3]);
        reload.frame_effect->region = FrameRegion::BodyRestore;
        code.back().delay_slot =
            std::make_shared<const machine::Instruction>(std::move(code[code.size() - 2]));
        code.erase(code.end() - 3, code.end() - 1);
        for (const auto& [id, index] : donors) {
            auto& incoming = function.blocks[id.value].instructions;
            reload.location = incoming[index].location;
            reload.inline_site = incoming[index].inline_site;
            incoming.insert(incoming.begin() + static_cast<std::ptrdiff_t>(index),
                            reload);
        }
    }
}

// Symbol addresses default to the sym32 model: `lui`/`%lo` yields a
// sign-extended 32-bit address, which is complete for 32-bit ABIs and
// covers the low 2 GB plus KSEG0/KSEG1 under n64.  The large code model
// materializes every 64-bit address from all four relocation halves.
bool FunctionPlanner::large_code_model() const {
    return wide_addresses_ && options_.code_model == CodeModel::Large;
}

// A direct call or tail jump names only the caller's 256 MB region;
// the large code model and -mlong-calls go through a register.
bool FunctionPlanner::far_calls() const {
    return large_code_model() || resolved_bool(options_, "m.long-calls");
}

// Whether an abicalls call to a symbol reaches it through the GOT and
// $t9: every such call of PIC code, and calls of -mno-shared code to
// functions the group does not define, or defines weak.
bool FunctionPlanner::got_call(const machine::Instruction& call) const {
    if (pic_ == PicModel::None ||
        !std::holds_alternative<machine::SymbolOperand>(call.operands.front())) {
        return false;
    }
    if (pic_ == PicModel::Pic || !call.direct_callee) return true;
    const auto& callee = hir_.function(*call.direct_callee);
    return (!callee.definition && !mir::shared_operation(callee)) || callee.weak || callee.weakref_target;
}

// Whether a call may change $gp: the callee's ABI may, also through its
// pic_call_clobbers. A single-return naked callee keeps it.
bool FunctionPlanner::call_clobbers_gp(const machine::Instruction& call) const {
    if (call.direct_callee) {
        const auto& callee = hir_.function(*call.direct_callee);
        if (callee.naked && !callee.returns_twice()) return false;
    }
    const auto site = classify_call_site(hir_, subtarget_, options_, call);
    return !site || abi_clobbers(*site->first, "gp", true);
}

// Whether emitting `value` reads $gp, the GOT pointer.
bool FunctionPlanner::reads_gp(const machine::Function& function, const machine::Instruction& value) const {
    if (value.kind == machine::InstructionKind::Call) return got_call(value);
    if (value.kind != machine::InstructionKind::Target || value.operands.empty()) {
        return false;
    }
    switch (decode_opcode(value.opcode)) {
    case Opcode::LoadGot:
    case Opcode::LoadGotPage:
    case Opcode::LoadGotDisp:
    case Opcode::LoadGotTpRel:
        return true;
    case Opcode::GlobalAddress:
    case Opcode::GlobalLoadSigned:
    case Opcode::GlobalLoadUnsigned:
    case Opcode::FglobalLoad:
    case Opcode::GlobalLoadZeroWord:
    case Opcode::GlobalStore:
    case Opcode::FglobalStore:
    case Opcode::AggregateLoad:
    case Opcode::AggregateStore: {
        const auto* symbol = std::get_if<machine::SymbolOperand>(&value.operands.front());
        if (!symbol) return false;
        if (const auto* object = thread_local_object(hir_, *symbol)) {
            return initial_exec(pic_, options_, *object);
        }
        return got_symbol(pic_, hir_, *symbol) &&
            (!pcrel_object(subtarget_, options_, hir_, *symbol) ||
             decode_opcode(value.opcode) == Opcode::AggregateLoad ||
             decode_opcode(value.opcode) == Opcode::AggregateStore);
    }
    case Opcode::LabelAddress:
    case Opcode::Patch:
        return pic_ == PicModel::Pic;
    case Opcode::Constant:
    case Opcode::Fconstant:
        return pic_ == PicModel::Pic && options_.code_model != CodeModel::Tiny &&
            loads_literal(function, value);
    default:
        return false;
    }
}

// Finds where a function reads $gp and the calls after which it
// reloads $gp: those that may change it and that a read follows on
// some path before another such call.
void FunctionPlanner::analyze_gp(const machine::Function& function) {
    plan_.gp_setup = plan_.gp_after_prologue = plan_.gp_used = false;
    plan_.gp_reloads.clear();
    plan_.got_base = {28};
    if (pic_ == PicModel::None) return;
    std::unordered_map<std::uint32_t, bool> live_in;
    bool got_live_after_call = false;
    const auto scan = [&](const machine::Block& block, bool record) {
        bool live = false;
        for (const auto successor : block.successors) live = live || live_in[successor.value];
        for (auto item = block.instructions.rbegin(); item != block.instructions.rend();
             ++item) {
            if (item->kind == machine::InstructionKind::Call) {
                if (live && record) got_live_after_call = true;
                if (call_clobbers_gp(*item)) {
                    if (live && record) plan_.gp_reloads.insert(&*item);
                    live = false;
                }
            }
            if (reads_gp(function, *item)) {
                live = true;
                if (record) plan_.gp_setup = true;
            }
        }
        return live;
    };
    for (bool changed = true; changed;) {
        changed = false;
        for (auto block = function.blocks.rbegin(); block != function.blocks.rend(); ++block) {
            const bool live = scan(*block, false);
            auto& known = live_in[block->id.value];
            if (live && !known) {
                known = true;
                changed = true;
            }
        }
    }
    for (const auto& block : function.blocks) scan(block, true);
    if (function.needs_branch_base) {
        plan_.gp_setup = true;
        for (const auto& block : function.blocks) for (const auto& item : block.instructions) {
            if (item.kind == machine::InstructionKind::Call && call_clobbers_gp(item))
                plan_.gp_reloads.insert(&item);
        }
    }
    // A function whose ABI preserves $gp saves the incoming value first.
    plan_.gp_after_prologue = plan_.gp_setup && plan_.active_signature &&
                         !abi_clobbers(*plan_.active_signature->abi, "gp", true);
    if (plan_.gp_after_prologue && !got_live_after_call && use_t9_got_base(function)) {
        plan_.got_base = {25};
        plan_.gp_after_prologue = false;
    }
}

// The incoming function address in $t9 can become the GOT base until a
// call replaces it, if allocation and the register interface leave it free.
bool FunctionPlanner::use_t9_got_base(const machine::Function& function) const {
    const machine::PhysicalRegisterId t9{25};
    const auto& signature = *plan_.active_signature;
    if (!wide_addresses_ || function.needs_branch_base || !function.jump_tables.empty() ||
        hir_.function(function.source).naked ||
        !abi_clobbers(*signature.abi, "t9", true) ||
        layout_uses_register(signature.layout, "t9") ||
        std::ranges::any_of(options_.data_bases, [](const auto& base) { return base.base == "t9"; }) ||
        std::ranges::find(function.virtual_register_assignments, t9) != function.virtual_register_assignments.end())
        return false;
    for (std::uint32_t id = 0; id < function.virtual_register_homes.size(); ++id)
        if (machine::home_register(function, id) == t9) return false;
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            if (value.kind == machine::InstructionKind::Call) {
                if (got_call(value)) return false;
                continue;
            }
            if (decode_opcode(value.opcode) == Opcode::Machine) return false;
            for (const auto* registers : {&value.uses, &value.defs, &value.clobbers}) {
                if (std::ranges::any_of(*registers, [t9](const auto& reg) {
                        return reg.kind == machine::RegisterKind::Physical && reg.id == t9.value;
                    })) return false;
            }
        }
    }
    return true;
}

// The frame homes of $gp: the incoming value, which the prologue saves
// and the epilogue restores, and the function's own, which it reloads
// after calls.
void FunctionPlanner::prepare_gp_frame(machine::Function& function) {
    if (plan_.gp_after_prologue && !function.frame.elide_incoming_saves) {
        const machine::PhysicalRegisterId gp{28};
        if (std::find(function.callee_saved_registers.begin(),
                      function.callee_saved_registers.end(),
                      gp) == function.callee_saved_registers.end()) {
            function.callee_saved_registers.push_back(gp);
        }
        if (!named_slot(function, "$callee.save.gp")) {
            machine::StackSlot save;
            save.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
            save.kind = machine::StackSlotKind::CalleeSave;
            save.size = subtarget_.has_feature(Feature::Mips3) ? 8U : 4U;
            save.saved_register = machine::Register::physical_register(
                gp, machine::IntegerMode{static_cast<std::uint16_t>(save.size * 8U)});
            save.alignment = save.size;
            save.location = function.location;
            save.name = "$callee.save.gp";
            function.stack_slots.push_back(std::move(save));
        }
    }
    if (!plan_.gp_reloads.empty() && !named_slot(function, "$gp.home")) {
        machine::StackSlot home;
        home.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        home.kind = machine::StackSlotKind::Spill;
        home.size = address_bytes();
        home.alignment = home.size;
        home.location = function.location;
        home.name = "$gp.home";
        function.stack_slots.push_back(std::move(home));
    }
}

machine::FrameAddressOperand FunctionPlanner::call_frame_address(
    const machine::Function& function, std::string_view name) const {
    auto address = function.frame.program->addresses->local;
    const auto* slot = named_slot(function, name);
    if (!slot || !slot->frame_offset) {
        diagnostics_.error(function.location, name == "$gp.home"
            ? "internal error: MIPS $gp has no frame home"
            : "missing MIPS dynamic call stack home");
    } else {
        address.offset += *slot->frame_offset;
    }
    return address;
}

void FunctionPlanner::append_control_frame_access(
    std::vector<machine::Instruction>& code, machine::Register data,
    machine::FrameAddressOperand address, bool load) {
    using enum Opcode;
    if (!std::in_range<std::int16_t>(address.offset)) {
        const auto at = control_register("at");
        append_stack_immediate(code, at, static_cast<std::uint64_t>(address.offset));
        code.push_back(control_word(wide_addresses_ ? LateDaddu : LateAddu,
                                    {at}, {address.base, at}));
        address = {at, 0};
    }
    if (load) {
        code.push_back(control_word(wide_addresses_ ? LateLd : LateLw,
                                    {data}, {address.base}, address));
    } else {
        code.push_back(control_word(wide_addresses_ ? LateSd : LateSw,
                                    {}, {data, address.base}, address));
    }
}

void FunctionPlanner::select_gp_entry(machine::Function& function) {
    if (!plan_.gp_setup || !function.frame.program) return;
    using enum MipsRelocation;
    using enum Opcode;
    const auto gp = control_register(gpr_name(plan_.got_base));
    const auto t9 = control_register("t9");
    auto& frame = *function.frame.program;
    auto& setup = plan_.gp_after_prologue ? frame.after_prologue : frame.before_prologue;
    if (pic_ == PicModel::Executable || !wide_addresses_) {
        machine::SymbolOperand base;
        base.name = pic_ == PicModel::Executable ? "__gnu_local_gp" : "_gp_disp";
        setup.push_back(control_word(LateLui, {gp}, {}, relocated(base, Hi)));
        setup.push_back(control_word(LateAddiu, {gp}, {gp}, relocated(base, Lo)));
        if (pic_ != PicModel::Executable)
            setup.push_back(control_word(LateAddu, {gp}, {gp, t9}));
    } else {
        machine::SymbolOperand base;
        base.name = function.symbol;
        const auto high = gp == t9 ? control_register("at") : gp;
        setup.push_back(control_word(LateLui, {high}, {}, relocated(base, GpRelNegHi)));
        setup.push_back(control_word(LateDaddu, {gp}, {high, t9}));
        setup.push_back(control_word(LateDaddiu, {gp}, {gp}, relocated(base, GpRelNegLo)));
    }
    if (!plan_.gp_reloads.empty()) {
        const auto address = call_frame_address(function, "$gp.home");
        append_control_frame_access(frame.after_prologue, gp, address, false);
    }
}

std::uint32_t FunctionPlanner::address_bytes() const {
    return (hir_.address_bits + 7U) / 8U;
}

// Shrink-wrap placement keeps frame storage inside the framed region.
void FunctionPlanner::require_frame() const {
    if (!plan_.frame_active) {
        diagnostics_.error(
            plan_.function_location,
            "MIPS code outside a shrink-wrapped frame uses frame storage");
    }
}

// Returns before a shrink-wrapped prologue, or from a frameless
// function, jump back directly instead of through the epilogue.
bool FunctionPlanner::direct_return() const { return plan_.frame_size == 0 || !plan_.frame_active; }

std::string_view FunctionPlanner::frame_base() const {
    require_frame();
    return gpr_name({plan_.local_frame_base});
}

// Records the first home slot of each virtual register (spill_slot);
// the emitter adds slots but no homes.
void FunctionPlanner::index_spill_homes(const machine::Function& function) {
    plan_.spill_homes.assign(function.virtual_registers.size(), std::nullopt);
    for (std::size_t slot = function.stack_slots.size(); slot-- > 0;) {
        const auto& owner = function.stack_slots[slot].spill_for;
        if (owner && owner->value < plan_.spill_homes.size()) {
            plan_.spill_homes[owner->value] = slot;
        }
    }
}

const machine::StackSlot* FunctionPlanner::spill_slot(
    const machine::Function& function,
    machine::Register value) const {
    if (value.kind != machine::RegisterKind::Virtual ||
        value.id >= plan_.spill_homes.size() || !plan_.spill_homes[value.id]) {
        return nullptr;
    }
    return &function.stack_slots[*plan_.spill_homes[value.id]];
}

const machine::StackSlot* FunctionPlanner::named_slot(
    const machine::Function& function,
    std::string_view name) const {
    const auto found = std::find_if(
        function.stack_slots.begin(), function.stack_slots.end(),
        [&](const machine::StackSlot& slot) { return slot.name == name; });
    return found == function.stack_slots.end() ? nullptr : &*found;
}

std::int32_t FunctionPlanner::slot_offset(const machine::Function& function,
                         machine::StackSlotId slot,
                         SourceLocation location) {
    if (slot.value >= function.stack_slots.size() ||
        !function.stack_slots[slot.value].frame_offset) {
        diagnostics_.error(location,
                           "MIPS frame references an unassigned stack slot");
        return 0;
    }
    return *function.stack_slots[slot.value].frame_offset;
}

// A definition's interface (`definition`) names the parameter its ABI
// cannot place; a call names the argument.
std::optional<ActiveSignature> FunctionPlanner::classify_entity(
    const hir::Function& entity, SourceLocation location,
    std::span<const hir::TypeId> actual_types,
    bool definition) {
    const auto* abi = managed_abi_model(hir_, entity, subtarget_, options_);
    auto signature =
        *hir::call_signature(hir_, entity.id, std::nullopt);
    // A call to a naked function uses its register interface, which a
    // naked body reaches through its bound registers instead.
    if (entity.naked && abi && !definition) {
        auto layout =
            naked_signature_layout(hir_, subtarget_, *abi, signature, actual_types);
        if (!layout) {
            diagnostics_.error(location,
                               "MIPS naked function has an interface "
                               "outside registers that hold its values");
            return std::nullopt;
        }
        return ActiveSignature{abi, std::move(*layout)};
    }
    if (entity.naked) {
        signature.result_location.reset();
        for (auto& p : signature.parameters) p.physical_location.reset();
    }
    auto active = classify_interface(signature, abi, location, actual_types,
                                     definition);
    if (active) apply_dynamic_plan(hir_, entity, active->layout);
    return active;
}

std::optional<ActiveSignature>
FunctionPlanner::classify_call(const machine::Instruction& call) {
    if (call.direct_callee) {
        return classify_entity(hir_.function(*call.direct_callee),
                               call.location, call.call_argument_types);
    }
    const auto signature =
        hir::call_signature(hir_, std::nullopt, call.call_signature);
    if (!signature) {
        diagnostics_.error(call.location,
                           "MIPS call has no typed interface");
        return std::nullopt;
    }
    return classify_interface(*signature, abi_model(signature->abi),
                              call.location, call.call_argument_types);
}

std::optional<ActiveSignature>
FunctionPlanner::classify_interface(const hir::FunctionSignature& entity,
                   const AbiEntry* abi, SourceLocation location,
                   std::span<const hir::TypeId> actual_types,
                   bool definition) {
    if (!abi) {
        diagnostics_.error(location,
                           "MIPS function has no registered ABI model");
        return std::nullopt;
    }
    auto classified = classify_signature_layout(hir_, subtarget_, entity,
                                                *abi, actual_types);
    if (!classified) {
        // The first value no rule of the entry places, as x86-64 names it.
        std::string value = "the result";
        auto type = entity.result_type;
        const auto index = classified.error_value;
        if (!classified.error_in_results) {
            type = index < actual_types.size()
                       ? actual_types[index]
                       : entity.parameters[index].type;
            if (definition && index < entity.parameters.size()) {
                location = entity.parameters[index].location;
                value = "parameter '" + entity.parameters[index].name + "'";
            } else {
                value = "argument " + std::to_string(index + 1);
            }
        }
        // Frame layout and emission classify a call again.
        if (unplaceable_.insert({location.file, location.offset}).second) {
            diagnostics_.error(location, "ABI '" + abi->canonical_name +
                                             "' cannot place " + value +
                                             " of type '" +
                                             hir::type_name(hir_, type) +
                                             "'");
        }
        return std::nullopt;
    }
    return ActiveSignature{abi, std::move(classified.layout)};
}

// The bytes directly below the incoming arguments that a negative
// variadic_home_base reserves for a definition's unnamed home slots.
std::uint32_t FunctionPlanner::variadic_home_reserve(
    const machine::Function& function) const {
    if (!plan_.active_signature ||
        !binds_variadic_kind(hir_.function(function.source),
                             *plan_.active_signature->abi,
                             AbiVariadicStateKind::CursorAddress)) {
        return 0;
    }
    const auto& abi = *plan_.active_signature->abi;
    const auto* bank = abi_bank(abi, abi.variadic_home_bank);
    if (!bank || abi.variadic_home_base >= 0) return 0;
    const auto first =
        abi.variadic_home_base +
        static_cast<std::int64_t>(abi_cursor_count(
            plan_.active_signature->layout.call.named_cursors, bank->cursor)) *
            abi.variadic_home_stride;
    return first < 0 ? static_cast<std::uint32_t>(-first) : 0U;
}

void FunctionPlanner::select_frame_program(machine::Function& function, bool pinned) {
    using namespace machine;
    const IntegerMode address_mode{static_cast<std::uint16_t>(address_bytes() * 8U)};
    const auto sp = Register::physical_register({29}, address_mode);
    const auto fp = Register::physical_register({30}, address_mode);
    const auto ra = Register::physical_register({31}, address_mode);
    FrameProgram program;
    program.stack_pointer = sp;
    program.stack_size = plan_.frame_size;
    program.entry_alignment = function.frame.stack_alignment;
    program.body_alignment = plan_.realignment ? plan_.realignment : program.entry_alignment;
    program.target_stack_effects = plan_.dynamic_stack || plan_.realignment != 0;
    const bool static_outgoing = function.frame.realign_outgoing_arguments;
    const bool locals_in_fp = function.frame.has_frame_pointer &&
        !(static_outgoing && function.frame.cfa_anchor_register == machine::PhysicalRegisterId{30});
    const auto base = locals_in_fp ? fp : sp;
    const auto fixed = !plan_.realignment ? base : plan_.anchor.empty() ? sp
        : Register::physical_register(*function.frame.cfa_anchor_register, address_mode);
    const auto return_address = plan_.saves_ra
        ? FrameAddressOperand{fixed, static_cast<std::int32_t>(plan_.saved_ra_offset)}
        : FrameAddressOperand{ra, 0};
    program.addresses = FrameAddresses{
        {base, 0}, return_address,
        0, plan_.frame_size, plan_.dynamic_stack, fixed};
    const auto add_slot = [&](Register reg, std::uint32_t offset, std::string name) {
        StackSlot slot;
        slot.id = {static_cast<std::uint32_t>(function.stack_slots.size())};
        slot.kind = StackSlotKind::CalleeSave;
        slot.size = reg.mode.bits / 8U;
        slot.alignment = slot.size;
        slot.frame_offset = static_cast<std::int32_t>(offset);
        slot.saved_register = reg;
        slot.location = function.location;
        slot.name = std::move(name);
        function.stack_slots.push_back(std::move(slot));
    };
    const auto saved_fp = Register::physical_register(
        {30}, {static_cast<std::uint16_t>(plan_.saved_fp_bytes * 8U)});
    const auto saved_anchor = Register::physical_register(
        {fixed.id}, {static_cast<std::uint16_t>(
            subtarget_.has_feature(Feature::Mips3) ? 64 : 32)});
    if (plan_.saves_fp) add_slot(saved_fp, plan_.saved_fp_offset, "$frame.fp");
    if (plan_.saves_ra) add_slot(ra, plan_.saved_ra_offset, "$frame.ra");
    if (!plan_.anchor.empty()) add_slot(saved_anchor, plan_.saved_anchor_offset, "$frame.anchor");

    const auto adjustment = [&](std::int32_t delta) {
        FrameEffect effect;
        effect.operation = FrameOperation::AdjustStack;
        effect.base = sp;
        effect.stack_delta = delta;
        return frame_instruction(Opcode::FrameAdjust, std::move(effect), function.location);
    };
    const auto copy = [&](Register destination, Register source) {
        FrameEffect effect;
        effect.operation = FrameOperation::CopyBase;
        effect.base = source;
        effect.destination = destination;
        return frame_instruction(Opcode::FrameCopy, std::move(effect), function.location);
    };
    const auto transfer = [&](Register reg, Register origin, bool load) {
        const auto slot = std::find_if(function.stack_slots.begin(), function.stack_slots.end(),
            [&](const StackSlot& item) { return item.saved_register == reg; });
        FrameEffect effect;
        effect.operation = load ? FrameOperation::Restore : FrameOperation::Save;
        effect.base = origin;
        if (slot == function.stack_slots.end() || !slot->frame_offset) {
            diagnostics_.error(function.location, "MIPS frame register has no typed save slot");
        } else {
            effect.transfers.push_back({reg, *slot->frame_offset, slot->id});
        }
        auto word = frame_instruction(load ? Opcode::FrameRestore : Opcode::FrameSave,
                                      std::move(effect), function.location);
        if (pinned && reg.id != 29 && slot != function.stack_slots.end() && slot->frame_offset) {
            // An o32 unwinder reads one word even if the private ABI
            // preserves the whole GPR. Point it at the low word. In
            // particular, the caller may use this register as its CFA.
            const bool low_word = !options_.unwind_records && address_bytes() == 4 &&
                reg.id < fpr_physical_base && reg.mode.bits == 64 &&
                subtarget_.target().data_layout.byte_order == ByteOrder::Big;
            const auto offset = static_cast<std::int64_t>(*slot->frame_offset) - plan_.frame_size;
            word.frame_unwind.push_back({
                load ? FrameUnwindKind::Restore : FrameUnwindKind::Offset, reg.id,
                load ? 0 : offset + (low_word ? 4 : 0)});
        }
        return word;
    };
    const auto saved = [&](PhysicalRegisterId reg) {
        return std::find_if(function.stack_slots.begin(), function.stack_slots.end(),
            [&](const StackSlot& item) {
                return item.saved_register && item.saved_register->id == reg.value;
            });
    };
    auto& entry = program.prologue;
    if (plan_.frame_size != 0) {
        entry.push_back(adjustment(-static_cast<std::int32_t>(plan_.frame_size)));
        if (pinned) entry.back().frame_unwind.push_back({FrameUnwindKind::CfaOffset, 0, plan_.frame_size});
    }
    // With range records a partial save mask must still describe a
    // contiguous run. Grow the run from its lowest address, before FP
    // takes over, and unwind it in reverse after SP has been restored.
    const bool ordered = options_.unwind_records && options_.unwind_records->ranges &&
                         options_.unwind_records->stride;
    std::vector<Register> sequence;
    for (const auto reg : function.callee_saved_registers) {
        const auto slot = saved(reg);
        if (slot != function.stack_slots.end()) sequence.push_back(*slot->saved_register);
        else if (pinned)
            diagnostics_.error(function.location, "MIPS allocated callee-save register has no frame home");
    }
    if (ordered) {
        if (plan_.saves_ra) sequence.push_back(ra);
        if (plan_.saves_fp) sequence.push_back(saved_fp);
        std::ranges::sort(sequence, {}, [&](Register reg) { return saved({reg.id})->frame_offset; });
        for (const auto reg : sequence) entry.push_back(transfer(reg, sp, false));
    } else {
        if (plan_.saves_ra) entry.push_back(transfer(ra, sp, false));
        if (plan_.saves_fp) entry.push_back(transfer(saved_fp, sp, false));
    }
    if (!plan_.anchor.empty()) {
        entry.push_back(transfer(saved_anchor, sp, false));
        entry.push_back(copy(fixed, sp));
        entry.back().frame_unwind.push_back({FrameUnwindKind::CfaRegister, fixed.id});
    }
    if (plan_.realignment) {
        const auto at = Register::physical_register({1}, address_mode);
        const auto zero = Register::physical_register({0}, address_mode);
        entry.push_back(control_word(address_adjustment(), {base}, {sp},
                                     control_immediate(plan_.realignment - 1U)));
        entry.push_back(control_word(Opcode::LateAddiu, {at}, {zero},
                                     control_immediate(-static_cast<std::int64_t>(plan_.realignment))));
        entry.push_back(control_word(Opcode::LateAnd, {base}, {base, at}));
        if (static_outgoing && locals_in_fp) entry.push_back(copy(sp, fp));
    } else if (function.frame.has_frame_pointer) {
        entry.push_back(copy(fp, sp));
        if (pinned) entry.back().frame_unwind.push_back({FrameUnwindKind::CfaRegister, fp.id});
    }
    if (!ordered) {
        for (const auto reg : sequence) entry.push_back(transfer(reg, fixed, false));
    }
    if (!function.frame.elide_incoming_saves) {
        auto& exit = program.epilogue;
        const bool moves_sp = !plan_.anchor.empty() ||
            (function.frame.has_frame_pointer && !plan_.realignment);
        // Reload RA early when it already has an SP-relative address.
        const bool early_ra = !ordered && plan_.saves_ra && !moves_sp;
        if (early_ra) exit.push_back(transfer(ra, sp, true));
        const auto restore = [&](Register origin) {
            for (auto it = sequence.rbegin(); it != sequence.rend(); ++it)
                exit.push_back(transfer(*it, origin, true));
        };
        if (!ordered) restore(fixed);
        if (moves_sp) {
            exit.push_back(copy(sp, fixed));
            if (pinned) exit.back().frame_unwind.push_back({FrameUnwindKind::CfaRegister, sp.id});
        }
        if (ordered) restore(sp);
        else {
            if (plan_.saves_ra && !early_ra) exit.push_back(transfer(ra, sp, true));
            if (plan_.saves_fp) exit.push_back(transfer(saved_fp, sp, true));
        }
        if (!plan_.anchor.empty()) exit.push_back(transfer(saved_anchor, sp, true));
        if (plan_.frame_size != 0) {
            exit.push_back(adjustment(static_cast<std::int32_t>(plan_.frame_size)));
            if (pinned) exit.back().frame_unwind.push_back({FrameUnwindKind::CfaOffset, 0, 0});
        }
    }
    function.frame.program = std::move(program);
}

// Saves of preserved registers that blocks need on some paths only move
// Keep the frame pointer, return address, and $gp in the frame program.
// One doubleword save of an even FPR covers its odd half, unless that has a
// save of its own.
void FunctionPlanner::wrap_components(machine::Function& function, bool call_clobbers_only) {
    const bool size = options_.optimize_for == OptimizationGoal::Size ||
        options_.optimize_for == OptimizationGoal::MinimumSize;
    const bool pairs = subtarget_.has_feature(Feature::Mips2) &&
        !subtarget_.has_feature(Feature::Fp64) &&
        !subtarget_.has_feature(Feature::SingleFloat);
    const auto saved = [&](machine::PhysicalRegisterId reg) {
        return std::ranges::find(function.callee_saved_registers, reg) != function.callee_saved_registers.end();
    };
    native::ComponentRules rules;
    rules.call_clobbers_only = call_clobbers_only;
    rules.separable = [&](machine::PhysicalRegisterId reg) {
        return reg.value != 28 && reg.value != 29 && reg.value != 31 &&
            !(reg.value == 30 && function.frame.has_frame_pointer) &&
            !(function.frame.cfa_anchor_register &&
              function.frame.cfa_anchor_register->value == reg.value) && saved(reg);
    };
    rules.covers = [&](machine::PhysicalRegisterId reg) {
        const auto any = [](std::uint32_t id) {
            return machine::Register::physical_register({id}, {1});
        };
        std::vector<machine::FrameRegisterView> result{{any(reg.value)}};
        if (reg.value < fpr_physical_base) return result;
        const bool odd = (reg.value - fpr_physical_base) % 2U != 0;
        if (pairs && !odd && !saved({reg.value + 1U})) {
            // A narrow write kills only its own half. A doubleword
            // reference to the even register reaches both halves.
            result.push_back({any(reg.value + 1U), 2});
            result.push_back({machine::Register::physical_register({reg.value}, {33}), 2});
        } else if (odd && !subtarget_.has_feature(Feature::Fp64) &&
                   !subtarget_.has_feature(Feature::SingleFloat)) {
            // A doubleword in the even register below reaches this one.
            result.push_back({machine::Register::physical_register({reg.value - 1U}, {33})});
        }
        return result;
    };
    rules.kept_bits = [&](machine::PhysicalRegisterId reg) -> std::uint16_t {
        return reg.value >= fpr_physical_base
            ? 0 : kept_register_bits(hir_, subtarget_, options_, function, reg);
    };
    rules.is_phi = phi_instruction;
    // A call that becomes a jump has no place for restores after it.
    std::unordered_set<const machine::Instruction*> tails;
    for (const auto& block : function.blocks)
        for (std::size_t at = 0; at + 1 < block.instructions.size(); ++at)
            if (const auto& call = block.instructions[at]; call.kind == machine::InstructionKind::Call &&
                can_emit_tail_call(function, call, block.instructions[at + 1])) tails.insert(&call);
    rules.is_tail = [&](const machine::Instruction& call) { return tails.contains(&call); };
    (void)native::wrap_components_separately(function, size, rules);
    if (call_clobbers_only) return;
    rules.is_tail = {};
    // Moving an adjustment out of a return delay slot can cost a word
    // even when there is still only one copy of the epilogue.
    if (size && !release6(subtarget_)) return;
    if (pic_ == PicModel::None)
        (void)native::wrap_frame_regions(function, frame_uses(function), size, rules);
}

bool FunctionPlanner::can_separate_saves(const machine::Function& function) const {
    const auto& entity = hir_.function(function.source);
    return options_.shrink_wrap && options_.shrink_wrap_separate &&
        options_.optimize_for == OptimizationGoal::Speed && !function.calls_returns_twice &&
        !returns_twice_or_interrupt(entity) && !binds_variadic_state(entity) &&
        !function.frame.elide_incoming_saves && !function.callee_saved_registers.empty() &&
        std::ranges::none_of(function.labels, [&](const auto& label) {
            return hir_.labels.at(label.label.value).is_global;
        });
}

// Shrink-wrapping moves only the fixed frame program. Entry work that
// uses the frame (incoming homes and stack pieces, output pointers,
// indirect or stack results) keeps it at function entry, as do externally
// visible labels.
bool FunctionPlanner::can_shrink_wrap(const machine::Function& function) const {
    const auto& entity = hir_.function(function.source);
    if (!options_.shrink_wrap || !plan_.active_signature ||
        function.frame.elide_incoming_saves || plan_.gp_after_prologue ||
        function.frame.program->prologue.empty() ||
        returns_twice_or_interrupt(entity) ||
        binds_variadic_state(entity) ||
        std::any_of(entity.parameters.begin(), entity.parameters.end(),
                    [](const hir::Parameter& parameter) {
                        return parameter.mode != ParameterMode::In;
                    }) ||
        std::any_of(function.labels.begin(), function.labels.end(),
                    [&](const machine::Function::LocalLabel& label) {
                        return hir_.labels.at(label.label.value).is_global;
                    }) ||
        std::any_of(function.stack_slots.begin(),
                    function.stack_slots.end(),
                    [](const machine::StackSlot& slot) {
                        return !slot.elided &&
                               slot.kind ==
                                   machine::StackSlotKind::IncomingArgument;
                    })) {
        return false;
    }
    return register_interface(plan_.active_signature->layout);
}

// The register that holds `value`, or its home register.
std::optional<std::uint32_t> FunctionPlanner::storage_id(
    const machine::Function& function, machine::Register value) {
    if (value.kind == machine::RegisterKind::Physical) return value.id;
    if (value.kind != machine::RegisterKind::Virtual) return std::nullopt;
    const auto storage = machine::storage_register(function, value.id);
    return storage ? std::optional<std::uint32_t>{storage->value} : std::nullopt;
}

// A frame that skips the saves of a function that never returns loses
// the incoming values of the preserved registers it overwrites, and so
// does a planned function, which saves only the frame pointer. Recorded
// without debug information too: shared endings compare the lost values.
void FunctionPlanner::select_entry_unwind(machine::Function& function) {
    const bool planned = hir_.function(function.source).dynamic_registers.has_value();
    if ((!function.frame.elide_incoming_saves && !planned) || !plan_.active_signature) return;
    const auto& clobbers = plan_.active_signature->abi->call_clobbers;
    std::vector<std::uint32_t> overwritten;
    auto& program = *function.frame.program;
    const auto add = [&](std::uint32_t id) {
        const auto name = id < fpr_physical_base ? gpr_name({id}) : fpr_name({id});
        if (!name.empty() && id != 0 && id != 29 && id != 31 &&
            std::find(clobbers.begin(), clobbers.end(), name) == clobbers.end() &&
            std::find(function.callee_saved_registers.begin(),
                      function.callee_saved_registers.end(),
                      machine::PhysicalRegisterId{id}) ==
                function.callee_saved_registers.end() &&
            std::ranges::none_of(program.prologue, [&](const auto& word) {
                const auto& effect = word.frame_effect;
                return effect && effect->operation == machine::FrameOperation::Save &&
                    std::ranges::any_of(effect->transfers,
                        [&](const auto& transfer) { return transfer.reg.id == id; });
            }) &&
            std::find(overwritten.begin(), overwritten.end(), id) == overwritten.end())
            overwritten.push_back(id);
    };
    for (const auto& assignment : function.virtual_register_assignments)
        if (assignment) add(assignment->value);
    for (std::uint32_t id = 0; id < function.virtual_register_homes.size(); ++id)
        if (const auto home = machine::home_register(function, id)) add(home->value);
    machine::for_each_instruction(function, [&](const machine::Instruction& value) {
        for (const auto reg : value.defs)
            if (reg.kind == machine::RegisterKind::Physical) add(reg.id);
        // A callee under another ABI may change more than this one does.
        for (const auto reg : value.clobbers)
            if (reg.kind == machine::RegisterKind::Physical) add(reg.id);
    });
    if (function.frame.has_frame_pointer) add(30);
    std::sort(overwritten.begin(), overwritten.end());
    for (const auto reg : overwritten) {
        program.entry_unwind.push_back({machine::FrameUnwindKind::Undefined, reg});
    }
}

// Doubles transferred between FPRs and word-sized ABI carriers.
bool FunctionPlanner::doubleword_transfer(machine::Register value) const {
    return value.mode.bits > 32 && value.mode.bits <= 64 &&
           !subtarget_.has_feature(Feature::Mips3);
}

std::uint32_t FunctionPlanner::outgoing_size(const machine::Function& function) {
    std::uint32_t size{};
    for (const auto& block : function.blocks) {
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            const auto& value = block.instructions[index];
            if (value.kind != machine::InstructionKind::Call) continue;
            if (index + 1 < block.instructions.size() &&
                can_emit_tail_call(function, value, block.instructions[index + 1])) continue;
            auto classified = classify_call(value);
            if (!classified) continue;
            if (classified->layout.call.outgoing_area_size >
                std::numeric_limits<std::uint32_t>::max()) {
                diagnostics_.error(value.location,
                                   "MIPS outgoing call frame is too large");
                continue;
            }
            size = std::max(
                size, static_cast<std::uint32_t>(
                          classified->layout.call.outgoing_area_size));
        }
    }
    return size;
}

bool FunctionPlanner::finalize_frame(machine::Function& function) {
    auto offset = outgoing_size(function);
    function.frame.outgoing_argument_size = offset;
    if (has_dynamic_stack(function)) offset = 0;
    // A realigned frame rounds $fp up to the largest alignment for locals
    // and, with a statically aligned outgoing area, copies it to $sp.
    // The original frame bottom addresses incoming arguments and saves.
    plan_.realignment = frame_realignment(function);
    if (plan_.realignment > 32768U) {
        diagnostics_.error(function.location,
                           "MIPS frame alignment exceeds 32768 bytes");
        return false;
    }
    plan_.anchor = {};
    if (plan_.realignment && (has_dynamic_stack(function) ||
                              function.frame.realign_outgoing_arguments)) {
        if (options_.unwind_records) {
            diagnostics_.error(function.location, "unwind records cannot describe the anchored CFA of a realigned MIPS frame");
            return false;
        }
        if (!function.frame.cfa_anchor_register) {
            diagnostics_.error(function.location,
                               "MIPS realigned dynamic frame has no anchor");
            return false;
        }
        plan_.anchor = gpr_name(*function.frame.cfa_anchor_register);
    }
    const auto paths = machine::save_paths(function);
    bool has_call = false;
    bool needs_link = false;
    for (const auto& block : function.blocks) {
        for (std::size_t index = 0;
             index < block.instructions.size(); ++index) {
            const auto& instruction = block.instructions[index];
            if (instruction.kind != machine::InstructionKind::Call) {
                continue;
            }
            const bool tail = index + 1 < block.instructions.size() &&
                              can_emit_tail_call(
                                  function, instruction,
                                  block.instructions[index + 1]);
            has_call = has_call || !tail;
            needs_link |= !tail && paths.contains(block.id);
        }
    }
    analyze_gp(function);
    prepare_gp_frame(function);
    std::optional<native::SaveOrder> save_order;
    if (options_.unwind_records && options_.unwind_records->stride) {
        save_order.emplace(*options_.unwind_records, [](std::string_view name) -> std::optional<unsigned> {
            if (const auto reg = physical_register_id(name)) return reg->value;
            return {};
        });
    }
    const auto ordered = [&](unsigned reg) { return save_order && save_order->listed(reg); };
    const auto ordered_slot = [&](const machine::StackSlot& slot) {
        return slot.saved_register && ordered(slot.saved_register->id);
    };
    const auto realigned_save = [&](const machine::StackSlot& slot) {
        return plan_.realignment && slot.name.starts_with("$callee.save.");
    };
    std::vector<machine::StackSlotId> order;
    for (const auto& slot : function.stack_slots) {
        if (!slot.elided && !realigned_save(slot) && !ordered_slot(slot)) order.push_back(slot.id);
    }
    offset = machine::place_frame_slots(function, order, offset);
    if (plan_.realignment) {
        offset += plan_.realignment - function.frame.stack_alignment;
        for (auto& slot : function.stack_slots) {
            if (slot.elided || !realigned_save(slot) || ordered_slot(slot)) continue;
            offset = align_up(offset, slot.alignment);
            slot.frame_offset = static_cast<std::int32_t>(offset);
            offset += slot.size;
        }
    }
    bool incoming_stack = false;
    if (plan_.active_signature) {
        for (const auto& assignment :
             plan_.active_signature->layout.call.arguments) {
            incoming_stack = incoming_stack || std::any_of(
                assignment.pieces.begin(), assignment.pieces.end(),
                [](const ValuePiece& piece) {
                    return piece.location.kind == LocationKind::Stack;
                });
        }
    }
    plan_.has_call = has_call;
    const auto home = variadic_home_reserve(function);
    if (!has_dynamic_stack(function) && offset == 0 && !has_call && !incoming_stack &&
        function.callee_saved_registers.empty() && home == 0) {
        plan_.saved_fp_offset = 0;
        plan_.saved_ra_offset = 0;
        plan_.saves_fp = false;
        plan_.saves_ra = false;
        plan_.frame_size = 0;
        function.frame.has_frame_pointer = false;
        function.frame.local_size = 0;
        function.frame.finalized = true;
        return true;
    }
    const bool static_outgoing = function.frame.realign_outgoing_arguments;
    const bool anchor_is_fp = static_outgoing &&
        function.frame.cfa_anchor_register == machine::PhysicalRegisterId{30};
    function.frame.has_frame_pointer = has_dynamic_stack(function) ||
        (plan_.realignment && !static_outgoing) || anchor_is_fp || !options_.omit_frame_pointer;
    // $fp and $ra carry addresses, so their homes are as wide as the
    // ABI's address model: one word under o32/EABI, a doubleword under
    // n64. The home of $fp also keeps all the bits that the ABI
    // preserves of the caller's $fp, which may hold a value: a
    // doubleword under x64 with 32-bit addresses.
    const auto pointer_bytes = address_bytes();
    plan_.saved_fp_bytes = std::max(pointer_bytes,
        preserved_integer_bits(*abi_model(function.abi),
                               subtarget_.integer_register_bits()) / 8U);
    offset = align_up(offset, pointer_bytes);
    plan_.saves_fp = function.frame.has_frame_pointer && !anchor_is_fp &&
                !function.frame.elide_incoming_saves;
    if (plan_.saves_fp && !ordered(30)) {
        offset = align_up(offset, plan_.saved_fp_bytes);
        plan_.saved_fp_offset = offset;
        offset += plan_.saved_fp_bytes;
    } else {
        plan_.saved_fp_offset = 0;
    }
    plan_.saves_ra = needs_link && !function.frame.elide_incoming_saves;
    if (plan_.saves_ra && !ordered(31)) {
        plan_.saved_ra_offset = offset;
        offset += pointer_bytes;
    } else {
        plan_.saved_ra_offset = 0;
    }
    // The anchor is preserved like a callee-saved register.
    const auto anchor_bytes = subtarget_.has_feature(Feature::Mips3) ? 8U : 4U;
    if (!plan_.anchor.empty()) {
        offset = align_up(offset, anchor_bytes);
        plan_.saved_anchor_offset = offset;
        offset += anchor_bytes;
    }
    // The model can interleave the dedicated FP and RA slots with
    // allocator saves. Keep the group outside the local slot packer.
    if (save_order) {
        struct Home {
            unsigned reg, bytes;
            machine::StackSlot* slot{};
            std::uint32_t* fixed{};
        };
        std::vector<Home> homes;
        for (auto& slot : function.stack_slots) {
            if (!slot.elided && ordered_slot(slot))
                homes.push_back({slot.saved_register->id, slot.size, &slot});
        }
        if (plan_.saves_fp && ordered(30)) homes.push_back({30, plan_.saved_fp_bytes, {}, &plan_.saved_fp_offset});
        if (plan_.saves_ra && ordered(31)) homes.push_back({31, pointer_bytes, {}, &plan_.saved_ra_offset});
        std::ranges::sort(homes, {}, [&](const Home& item) { return save_order->rank(item.reg); });
        const auto stride = static_cast<std::uint64_t>(std::abs(options_.unwind_records->stride));
        std::uint64_t next = offset;
        // Align the widest transfer first. The first slot may be a
        // word, followed by a doubleword at a larger alignment.
        if (!homes.empty()) {
            const auto widest = std::ranges::max_element(homes, {}, &Home::bytes);
            const auto distance = static_cast<std::uint64_t>(widest - homes.begin()) * stride;
            const auto mask = std::uint64_t{widest->bytes - 1};
            next = ((next + distance + mask) & ~mask) - distance;
        }
        for (const auto& item : homes) {
            if (next < offset || next % item.bytes || next + item.bytes > INT32_MAX) {
                diagnostics_.error(function.location, "MIPS saves cannot satisfy unwind save_stride");
                return false;
            }
            if (item.slot) item.slot->frame_offset = static_cast<std::int32_t>(next);
            else *item.fixed = static_cast<std::uint32_t>(next);
            offset = static_cast<std::uint32_t>(next + item.bytes);
            next += stride;
        }
    }
    // A callee variadic home area ends at the incoming arguments.
    const auto alignment = function.frame.stack_alignment;
    auto frame_size = (std::uint64_t{offset} + home + alignment - 1) &
                      ~(std::uint64_t{alignment} - 1);
    if (plan_.saves_ra && !home && !save_order && !plan_.realignment &&
        !function.frame.has_frame_pointer && frame_size <= 128 && native::merge_frames(options_)) {
        // Pack the save area down from its caller's SP, independent of
        // holes among locals. Keep the original placement if it fits better.
        const auto rounded = (frame_size + 15) & ~std::uint64_t{15};
        auto next = static_cast<std::uint32_t>(rounded - pointer_bytes);
        std::vector<machine::StackSlot*> saves;
        std::uint32_t lower = function.frame.outgoing_argument_size;
        for (auto& s : function.stack_slots) {
            if (s.elided || !s.frame_offset) continue;
            if (s.saved_register && !s.frame_color && s.kind == machine::StackSlotKind::CalleeSave)
                saves.push_back(&s);
            else
                lower = std::max(lower, static_cast<std::uint32_t>(*s.frame_offset) + s.size);
        }
        std::ranges::sort(saves, {}, [](auto s) { return s->saved_register->id; });
        std::vector<std::int32_t> places;
        for (const auto* s : saves) {
            if (s->size > next) break;
            next = (next - s->size) & ~(s->alignment - 1U);
            places.push_back(static_cast<std::int32_t>(next));
        }
        if (next >= lower && places.size() == saves.size()) {
            frame_size = rounded;
            plan_.saved_ra_offset = static_cast<std::uint32_t>(rounded - pointer_bytes);
            for (std::size_t i = 0; i < saves.size(); ++i) saves[i]->frame_offset = places[i];
        }
    }
    if (!std::in_range<std::int32_t>(frame_size)) {
        diagnostics_.error(function.location, "MIPS fixed frame exceeds the 32-bit frame-offset range");
        return false;
    }
    plan_.frame_size = static_cast<std::uint32_t>(frame_size);
    function.frame.local_size = plan_.frame_size;
    function.frame.finalized = true;
    return true;
}

std::string_view FunctionPlanner::mandatory_tail_failure(
    const machine::Function& function, const machine::Instruction& call,
    const machine::Instruction& result) {
    if (!plan_.active_signature) return "the caller ABI could not be classified";
    const auto& caller = hir_.function(function.source);
    if (binds_variadic_state(caller)) return "the caller's variadic state addresses its frame";
    const auto signature = classify_call(call);
    const auto callee = hir::call_signature(hir_, call.direct_callee, call.call_signature);
    if (!signature || !callee) return "the callee ABI could not be classified";
    const auto& own = *plan_.active_signature;
    // The jump passes the caller's incoming stack, aligned as the caller
    // assumes at entry, to a callee that assumes its own entry alignment.
    auto incoming = own.layout.call;
    incoming.outgoing_area_alignment = function.frame.stack_alignment;
    auto outgoing = signature->layout.call;
    outgoing.outgoing_area_alignment = interface_stack_alignment(
        signature->layout, *signature->abi,
        call.direct_callee ? abi_model(hir_.function(*call.direct_callee).abi) : signature->abi);
    if (const auto failure = tail_stack_failure(*own.abi, incoming, 0,
                                               *signature->abi, outgoing, 0);
        !failure.empty()) return failure;

    const auto same_register = [](std::string_view a, std::string_view b) {
        return physical_register_id(a) == physical_register_id(b);
    };
    if (caller.result_type != callee->result_type ||
        !compatible_tail_results(own.layout.results, signature->layout.results, same_register,
            [](const auto& a, const auto& b) {
                if (!same_tail_location(a.location, b.location, [](auto x, auto y) {
                    return physical_register_id(x) == physical_register_id(y);
                }) || a.value_bit_offset != b.value_bit_offset || a.value_bits != b.value_bits)
                    return false;
                return (a.carrier_bits == b.carrier_bits && a.extension == b.extension && a.promotion == b.promotion) ||
                    (a.location.kind == LocationKind::Register && gpr_id(a.location.reg) &&
                     a.extension == AbiExtensionKind::None && a.promotion == AbiExtensionKind::None);
            }))
        return "caller and callee result locations are incompatible";
    if (result.kind != machine::InstructionKind::Return)
        return "the call result requires work before returning";

    const bool custom = managed_fully_custom(hir_, caller);
    const auto writable = custom ? manual_writes(subtarget_, hir_, caller) : std::bitset<64>{};
    const auto name_of = [](unsigned id) {
        return id < fpr_physical_base ? gpr_name({id}) : fpr_name({id});
    };
    const auto contains = [&](const auto& names, unsigned id) {
        return std::ranges::any_of(names, [&](const auto& name) {
            return physical_register_id(name) == machine::PhysicalRegisterId{id};
        });
    };
    const auto caller_signature = hir::call_signature(hir_, caller.id, std::nullopt);
    const auto endpoints = hir::manual_interface(caller)
        ? classify_signature_layout(hir_, subtarget_, *caller_signature, *own.abi)
        : ManagedSignatureClassification{};
    const auto changes = [&](unsigned id) {
        if (call.noreturn_call) return true;
        if (custom) return writable.test(id);
        if ((caller.dynamic_registers && !planned_preserves(caller, name_of(id), function)) ||
            abi_clobbers(*own.abi, name_of(id), false) || contains(caller.clobbers, id)) return true;
        const auto outputs = [&](const auto& pieces) {
            return std::ranges::any_of(pieces, [&](const auto& piece) {
                return !piece.indirect_value_bits && piece.location.kind == LocationKind::Register &&
                       physical_register_id(piece.location.reg) == machine::PhysicalRegisterId{id};
            });
        };
        return std::ranges::any_of(own.layout.results, [&](const auto& assignment) {
            return outputs(assignment.pieces) ||
                   physical_register_id(assignment.indirect_result_reg) == machine::PhysicalRegisterId{id};
        }) || std::ranges::any_of(endpoints.layout.manual_outputs, [&](const auto& output) {
            return output && outputs(std::span(&*output, 1));
        });
    };
    const bool custom_callee = call.direct_callee && managed_fully_custom(hir_, hir_.function(*call.direct_callee));
    const auto callee_writes = custom_callee
        ? manual_writes(subtarget_, hir_, hir_.function(*call.direct_callee)) : std::bitset<64>{};
    for (const auto& reg : call.clobbers) {
        if (reg.kind != machine::RegisterKind::Physical || changes(reg.id)) continue;
        // Register allocation can attach scratch clobbers belonging to
        // the call setup. The epilogue can restore those; an input the
        // callee consumes or an output it writes must survive the jump.
        if (custom_callee && !callee_writes.test(reg.id) &&
            !layout_uses_register(signature->layout, name_of(reg.id))) continue;
        return "the callee clobber contract exceeds the caller contract";
    }
    for (const auto& argument : signature->layout.call.arguments) {
        for (const auto* pieces : {&argument.pieces, &argument.shadows}) for (const auto& piece : *pieces) {
            if (piece.location.kind != LocationKind::Register) continue;
            const auto id = physical_register_id(piece.location.reg);
            if (id && changes(id->value) && std::ranges::find(function.callee_saved_registers, *id) !=
                                            function.callee_saved_registers.end())
                return "a tail argument endpoint conflicts with caller restoration";
        }
    }
    const auto bits = subtarget_.has_feature(Feature::Mips3) ? 64U : 32U;
    for (const auto& view : call.call_preserved_views) {
        const auto promised = (custom || caller.dynamic_registers)
            ? bits : kept_register_bits(hir_, subtarget_, options_, function, {view.id});
        if (view.id != 29 && !changes(view.id) &&
            !(caller.dynamic_registers && !keeps_whole(caller, name_of(view.id), hir_.address_bits == 32)) &&
            view.mode.bits < promised)
            return "the callee preserves fewer register bits than the caller";
    }
    if ((!call.direct_callee || got_call(call)) &&
        (!changes(25) || std::ranges::find(function.callee_saved_registers, machine::PhysicalRegisterId{25}) !=
                         function.callee_saved_registers.end()))
        return "the target register conflicts with caller preservation or restoration";
    if (!call.direct_callee && !call.fixed_arguments)
        return "the indirect target was not placed before frame release";
    if (result.result_extension != machine::ExtensionKind::None)
        return "the returned value requires extension after the call";
    return {};
}

bool FunctionPlanner::can_emit_tail_call(const machine::Function& function,
                        const machine::Instruction& call,
                        const machine::Instruction& result) {
    if (call.must_tail) return mandatory_tail_failure(function, call, result).empty();
    if (plan_.dynamic_stack || function.frame.realign_outgoing_arguments ||
        !options_.optimize_sibling_calls || call.may_access_frame ||
        !plan_.active_signature ||
        !call.direct_callee || call.operands.empty() ||
        call.kind != machine::InstructionKind::Call ||
        result.kind != machine::InstructionKind::Return) {
        return false;
    }
    const auto& caller = hir_.function(function.source);
    const auto& callee = hir_.function(*call.direct_callee);
    // Variadic state may address this frame or the incoming argument
    // area, which a sibling callee may reuse.
    if (callee.variadic || binds_variadic_state(caller) ||
        std::any_of(caller.parameters.begin(), caller.parameters.end(),
                    [](const hir::Parameter& parameter) {
                        return parameter.mode != ParameterMode::In;
                    }) ||
        std::any_of(callee.parameters.begin(), callee.parameters.end(),
                    [](const hir::Parameter& parameter) {
                        return parameter.mode != ParameterMode::In;
                    })) {
        return false;
    }
    const auto permits_clobber = [&](const std::vector<std::string>& names,
                                     std::uint32_t physical) {
        return std::any_of(
            names.begin(), names.end(), [&](const std::string& name) {
                const auto id = physical_register_id(name);
                return id && id->value == physical;
            });
    };
    const bool custom = managed_fully_custom(hir_, caller);
    const auto writable = custom ? manual_writes(subtarget_, hir_, caller) : std::bitset<64>{};
    const auto caller_changes = [&](std::uint32_t physical) {
        if (custom) return writable.test(physical);
        const auto name = physical < fpr_physical_base
            ? gpr_name({physical}) : fpr_name({physical});
        if (caller.dynamic_registers) {
            if (physical >= fpr_physical_base && !subtarget_.has_feature(Feature::Fp64) &&
                !subtarget_.has_feature(Feature::SingleFloat))
                return !planned_preserves(caller, fpr_name({physical & ~1U}), function);
            return !planned_preserves(caller, name, function);
        }
        return abi_clobbers(*plan_.active_signature->abi, name, false) ||
               permits_clobber(caller.clobbers, physical);
    };
    for (const auto& clobber : call.clobbers) {
        if (clobber.kind != machine::RegisterKind::Physical) continue;
        if (!caller_changes(clobber.id)) return false;
    }
    // Nor may a callee that keeps a register only in part, as an o32
    // callee keeps words, leave in place of a caller that keeps more.
    const unsigned register_bits = subtarget_.has_feature(Feature::Mips3) ? 64U : 32U;
    for (const auto& view : call.call_preserved_views) {
        // A planned caller may pass through this call's narrow view
        // unless it promised the whole register.
        if (view.id == 29 || caller_changes(view.id) ||
            (caller.dynamic_registers &&
             !keeps_whole(caller, gpr_name({view.id}), hir_.address_bits == 32))) {
            continue;
        }
        const auto promised = (caller.dynamic_registers || custom) ? register_bits
            : kept_register_bits(hir_, subtarget_, options_, function, {view.id});
        if (view.mode.bits < promised) return false;
    }
    auto signature = classify_entity(
        callee, call.location, call.call_argument_types);
    if (!signature) return false;
    // A private transport changes register assignments, but the
    // registered ABI and any actual stack pieces determine the entry
    // alignment, just as for a mandatory tail transfer.
    // At size goals keep the same limit as prepare_tail_returns:
    // each new jump can duplicate all the callee-saved reloads.
    const bool routine = mir::shared_operation(callee) &&
        (options_.optimize_for == OptimizationGoal::Speed || function.callee_saved_registers.empty());
    const auto incoming = routine ? function.frame.stack_alignment
                                  : plan_.active_signature->layout.call.outgoing_area_alignment;
    const auto alignment = routine
        ? interface_stack_alignment(signature->layout, *signature->abi, abi_model(callee.abi))
        : signature->layout.call.outgoing_area_alignment;
    if (signature->layout.call.used_stack_size >
            plan_.active_signature->layout.call.used_stack_size ||
        signature->abi->return_address_bytes != plan_.active_signature->abi->return_address_bytes ||
        incoming % alignment != 0)
        return false;
    // A sibling may write its scalar stack arguments into our incoming
    // area before releasing the frame. Record copies can still read
    // that area, and indirect arguments can point into this frame.
    const bool stack_arguments = std::any_of(
        signature->layout.call.arguments.begin(), signature->layout.call.arguments.end(),
        [](const ArgumentAssignment& argument) { return argument.stack_size != 0; });
    // Fixed arguments have already been placed by the boundary selector.
    // The late call does not need a scratch GPR to shuffle their pieces.
    const bool fixed_tail = call.must_tail && call.fixed_arguments;
    const auto staging = staging_gpr(function, 0);
    if (stack_arguments &&
        (signature->layout.call.outgoing_area_size > 32767 ||
         signature->abi->return_address_bytes != 0 ||
         !call.call_memory_alignments.empty() ||
         (!fixed_tail && (!caller_changes(staging.value) ||
          std::any_of(call.uses.begin(), call.uses.end(), [&](machine::Register use) {
              return storage_id(function, use) == staging.value;
          }))) ||
         std::any_of(options_.data_bases.begin(), options_.data_bases.end(),
                     [&](const DataBaseOptions& base) {
                         return gpr_id(base.base) == staging;
                     }))) return false;
    for (std::size_t index = 0; index < signature->layout.call.arguments.size(); ++index) {
        const auto& assignment = signature->layout.call.arguments[index];
        if (assignment.indirect) return false;
        if (assignment.stack_size != 0 && !call.fixed_arguments) {
            const auto operands = machine::call_argument_operands(call, index);
            if (is_aggregate(hir_, call.call_argument_types[index]) ||
                operands.count != 1 ||
                !std::holds_alternative<machine::RegisterOperand>(call.operands[operands.first])) {
                return false;
            }
        }
        for (const auto& piece : assignment.pieces) {
            if (piece.location.kind != LocationKind::Register) continue;
            const auto physical = physical_register_id(piece.location.reg);
            if (physical && std::find(
                    function.callee_saved_registers.begin(),
                    function.callee_saved_registers.end(), *physical) !=
                                  function.callee_saved_registers.end()) {
                return false;
            }
        }
    }

    // A caller without a result drops the callee's, whose registers it may
    // change like those of any other call.
    if (is_void(hir_, caller.result_type)) {
        return result.uses.empty() &&
            std::ranges::all_of(call.defs, [&](machine::Register def) {
                const auto physical = storage_id(function, def);
                return physical && caller_changes(*physical);
            }) &&
            std::ranges::none_of(signature->layout.results, [](const auto& assignment) {
                return assignment.indirect || assignment.stack_size != 0;
            });
    }
    if (is_void(hir_, callee.result_type)) return false;
    // The return reads the call's result, or the result register a
    // copy left it in.
    const auto& result_type = hir_.type(caller.result_type);
    const bool wide_tail = call.must_tail && result_type.kind == hir::Type::Kind::Builtin &&
        (result_type.builtin == BuiltinType::I128 || result_type.builtin == BuiltinType::U128);
    if (caller.result_type != callee.result_type ||
        result.result_extension != machine::ExtensionKind::None ||
        (call.defs.empty() && !wide_tail && !call.forwards_result) ||
        call.defs.size() != result.uses.size() ||
        !std::equal(call.defs.begin(), call.defs.end(), result.uses.begin(),
            [&](auto left, auto right) { return same_physical_assignment(function, left, right); }) ||
        plan_.active_signature->layout.results.size() != 1 ||
        signature->layout.results.size() != 1) {
        return false;
    }
    const auto& caller_result =
        plan_.active_signature->layout.results.front();
    const auto& callee_result = signature->layout.results.front();
    if (call.forwards_result && caller_result.indirect && callee_result.indirect) {
        return call.fixed_arguments && std::ranges::all_of(callee_result.pieces, [&](const ValuePiece& piece) {
            const auto reg = piece.location.kind == LocationKind::Register
                ? physical_register_id(piece.location.reg) : std::nullopt;
            return reg && std::ranges::find(function.callee_saved_registers, *reg) ==
                function.callee_saved_registers.end();
        });
    }
    if (caller_result.indirect || callee_result.indirect ||
        (!wide_tail && (caller_result.stack_size != 0 || callee_result.stack_size != 0)) ||
        caller_result.pieces.size() != callee_result.pieces.size()) {
        return false;
    }
    if (routine && register_bits == 32) {
        // The fixed ABI can specify an extension for a wider ISA.
        // With full words in GPRs there are no extra bits to define.
        const auto full_word = [](const ValuePiece& piece) {
            return piece.location.kind == LocationKind::Register &&
                   gpr_id(piece.location.reg) && piece.value_bits == 32 && piece.carrier_bits == 32;
        };
        if (std::ranges::equal(caller_result.pieces, callee_result.pieces,
                [&](const ValuePiece& a, const ValuePiece& b) {
                    return full_word(a) && full_word(b) && a.location.reg == b.location.reg &&
                           a.value_bit_offset == b.value_bit_offset;
                })) return true;
    }
    return compatible_result_pieces(caller_result.pieces, callee_result.pieces);
}

void FunctionPlanner::append_jump_address(std::vector<machine::Instruction>& code, machine::Register reg,
                         const machine::SymbolOperand& destination, bool got) const {
    using enum Opcode;
    using enum MipsRelocation;
    const auto field = [&](Opcode op, std::vector<machine::Register> inputs, MipsRelocation relocation) {
        code.push_back(control_word(op, {reg}, std::move(inputs), relocated(destination, relocation)));
    };
    if (got) {
        field(wide_addresses_ ? LateLd : LateLw, {control_register(gpr_name(plan_.got_base))},
              wide_addresses_ ? GotPage : Got);
        field(address_adjustment(), {reg}, wide_addresses_ ? GotOfst : Lo);
        return;
    }
    field(LateLui, {}, large_code_model() ? Highest : Hi);
    if (large_code_model()) {
        for (auto half : {Higher, Hi}) {
            field(LateDaddiu, {reg}, half);
            code.push_back(control_word(LateDsll, {reg}, {reg}, control_immediate(16)));
        }
    }
    field(address_adjustment(), {reg}, Lo);
}

void FunctionPlanner::select_calls(machine::Function& function) {
    using namespace machine;
    using enum Opcode;
    using enum MipsRelocation;
    analyze_gp(function);
    select_gp_entry(function);
    const auto at = control_register("at"), t9 = control_register("t9");
    const auto gp = control_register("gp"), sp = control_register("sp");
    const auto ra = control_register("ra");
    const auto load = wide_addresses_ ? LateLd : LateLw;
    const auto framed = framed_blocks(function);
    for (auto& block : function.blocks) {
        if (!block.reachable) continue;
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            auto& call = block.instructions[index];
            if (call.kind != InstructionKind::Call) continue;
            const auto result = after_call(block, index);
            if (call.must_tail) {
                const auto failure = result < block.instructions.size()
                    ? mandatory_tail_failure(function, call, block.instructions[result])
                    : std::string_view("the call result requires work before returning");
                if (!failure.empty()) {
                    diagnostics_.error(call.location, "MIPS cannot satisfy musttail: " + std::string(failure));
                    continue;
                }
                call.tail_transfer = true;
            } else {
                call.tail_transfer = result < block.instructions.size() &&
                    can_emit_tail_call(function, call, block.instructions[result]);
            }
            const bool tail = call.tail_transfer;
            auto signature = classify_call(call);
            if (!signature) continue;
            const auto& arguments = signature->layout.call.arguments;
            if (arguments.size() != call.call_argument_types.size() ||
                std::any_of(arguments.begin(), arguments.end(), [&](const auto& assignment) {
                    const auto operands = call_argument_operands(
                        call, static_cast<std::size_t>(&assignment - arguments.data()));
                    return operands.count != 1 && operands.count != assignment.pieces.size();
                })) {
                diagnostics_.error(call.location, "MIPS call operands disagree with ABI layout");
                continue;
            }
            const auto* symbol = std::get_if<SymbolOperand>(&call.operands.front());
            const auto* reg = std::get_if<RegisterOperand>(&call.operands.front());
            if (!symbol && !reg) continue;
            const bool through_t9 = reg ? pic_ != PicModel::None : got_call(call);
            if (through_t9 && layout_uses_register(signature->layout, "t9")) {
                diagnostics_.error(call.location,
                    "the call passes a value in $t9, which an -mabicalls "
                    "call takes for the callee's address");
                continue;
            }
            std::vector<machine::Instruction> code;
            auto emit = [&](Opcode op, std::vector<Register> defs = {},
                            std::vector<Register> uses = {}, std::optional<Operand> field = {}) {
                code.push_back(control_word(op, std::move(defs), std::move(uses), std::move(field)));
            };
            if (through_t9 && symbol) {
                const auto* entity = call.direct_callee ? &hir_.function(*call.direct_callee) : nullptr;
                if (pic_ == PicModel::Pic && entity && (entity->definition || mir::shared_operation(*entity)) &&
                    entity->linkage != Linkage::Global && !entity->weak && !entity->weakref_target) {
                    append_jump_address(code, t9, *symbol, true);
                } else {
                    emit(load, {t9}, {gp}, relocated(*symbol, Call16));
                }
            }

            auto epilogue = block_epilogue(block);
            if (pinned_frame(function))
                epilogue = std::span{std::as_const(function.frame.program->epilogue)};
            std::shared_ptr<const machine::Instruction> release;
            const bool wide_frame = !std::in_range<std::int16_t>(function.frame.local_size);
            if (tail && function.frame.local_size != 0 && framed[block.id.value]) {
                // A wide release needs its own packet before the transfer.
                if (!wide_frame) {
                    if (!epilogue.empty() && epilogue.back().opcode == FrameAdjust) {
                        release = std::make_shared<const machine::Instruction>(epilogue.back());
                        epilogue = epilogue.first(epilogue.size() - 1);
                    } else {
                        release = std::make_shared<const machine::Instruction>(
                            control_word(address_adjustment(), {sp}, {sp},
                                         control_immediate(function.frame.local_size)));
                    }
                }
                code.insert(code.end(), epilogue.begin(), epilogue.end());
            }
            const std::vector<Register> link = tail ? std::vector<Register>{} : std::vector{ra};
            if (reg) {
                const auto target = control_register(gpr_operand(function, reg->value));
                if (through_t9 && target != t9) emit(LateMove, {t9}, {target});
                emit(tail ? LateJr : LateJalr, link, {through_t9 ? t9 : target});
            } else if (through_t9) {
                if (tail) emit(LateJr, link, {t9});
                else emit(LateJalr, link, {t9}, *symbol);
            } else if (far_calls()) {
                append_jump_address(code, at, *symbol, false);
                emit(tail ? LateJr : LateJalr, link, {at});
            } else {
                const auto op = pic_ == PicModel::None
                    ? (tail ? LateJ : LateJal) : (tail ? LateJPic0 : LateJalPic0);
                emit(op, link, {}, relocated(*symbol, Jump26));
            }
            code.back().delay_slot = std::move(release);
            if (!tail && plan_.gp_reloads.contains(&call)) {
                const auto address = call_frame_address(function, "$gp.home");
                append_control_frame_access(code, gp, address, true);
            }
            if (!tail && plan_.dynamic_stack && !call.deferred_frame_restore) {
                const auto address = call_frame_address(function, "$dynamic.call.sp");
                append_control_frame_access(code, sp, address, true);
            }
            call.local_program = std::make_shared<const std::vector<machine::Instruction>>(std::move(code));
        }
    }
}

void FunctionPlanner::select_boundary_locations(machine::Function& function) const {
    using namespace machine;
    const auto sp = control_register("sp");
    const auto fixed = function.frame.program ? *function.frame.program->addresses->fixed_save_base : sp;
    const auto framed = framed_blocks(function);
    for (auto& block : function.blocks) {
        const bool active = framed[block.id.value] && function.frame.local_size != 0;
        bool sibling = false;
        bool mandatory = false;
        for (auto it = block.instructions.rbegin(); it != block.instructions.rend(); ++it) {
            auto& value = *it;
            if (value.kind == InstructionKind::Call) {
                sibling = value.fixed_arguments && value.tail_transfer;
                mandatory = sibling && value.must_tail;
                continue;
            }
            auto base = sp;
            std::uint64_t extra = 0;
            switch (decode_opcode(value.opcode)) {
            case Opcode::IncomingAddress:
            case Opcode::IncomingLoad:
                base = fixed;
                extra = function.frame.local_size;
                break;
            case Opcode::IncomingStore:
                base = active ? fixed : sp;
                extra = plan_.active_signature->abi->return_address_bytes;
                [[fallthrough]];
            case Opcode::OutgoingStore:
                if (mandatory && value.opcode == Opcode::OutgoingStore) {
                    if (active && !plan_.anchor.empty()) base = fixed;
                    extra = plan_.active_signature->abi->return_address_bytes;
                }
                if (active && (sibling || value.opcode == Opcode::IncomingStore))
                    extra += function.frame.local_size;
                break;
            case Opcode::OutgoingLoad:
                break;
            default:
                continue;
            }
            const auto& logical = std::get<ImmediateOperand>(value.operands.back());
            const auto displacement = logical.value + extra;
            value.operands.emplace_back(RegisterOperand{base});
            value.operands.emplace_back(ImmediateOperand{displacement, 0, base.mode});
        }
    }
}

// The aligned lower stack address is in T0. Each iteration keeps SP
// pointing at allocated storage and touches the page just acquired.
void FunctionPlanner::select_stack_probe(const machine::Function& function,
                                         std::vector<machine::Instruction>& code, unsigned first_label) {
    using namespace machine;
    using enum Opcode;
    const auto sp = control_register("sp");
    const auto at = control_register("at");
    const auto zero = control_register("zero");
    const auto t0 = Register::physical_register(staging_gpr(function, 0), sp.mode);
    const auto t1 = Register::physical_register(staging_gpr(function, 1), sp.mode);
    const auto loop = first_label, finish = loop + 1, done = loop + 2;
    append_control_branch(code, LateBeq, done, {sp, t0});
    code.push_back(control_word(LateLabel, {}, {}, BlockOperand{{loop}}));
    code.push_back(control_word(wide_addresses_ ? LateDsubu : LateSubu, {t1}, {sp, t0}));
    code.push_back(control_word(LateSltiu, {at}, {t1}, control_immediate(4096)));
    append_control_branch(code, LateBne, finish, {at, zero});
    code.push_back(control_word(address_adjustment(), {sp}, {sp}, control_immediate(-4096)));
    code.push_back(control_word(LateSw, {}, {zero, sp}, FrameAddressOperand{sp, 0}));
    append_control_branch(code, LateB, loop);
    code.push_back(control_word(LateLabel, {}, {}, BlockOperand{{finish}}));
    code.push_back(control_word(LateMove, {sp}, {t0}));
    code.push_back(control_word(LateSw, {}, {zero, sp}, FrameAddressOperand{sp, 0}));
    code.push_back(control_word(LateLabel, {}, {}, BlockOperand{{done}}));
}

void FunctionPlanner::append_control_branch(std::vector<machine::Instruction>& code,
                                  Opcode opcode, unsigned label,
                                  std::vector<machine::Register> inputs) {
    auto branch = control_word(opcode, {}, std::move(inputs), machine::BlockOperand{{label}});
    branch.delay_slot = std::make_shared<const machine::Instruction>(control_word(Opcode::LateNop));
    code.push_back(std::move(branch));
}

void FunctionPlanner::append_stack_immediate(std::vector<machine::Instruction>& code,
                                   machine::Register dst, std::uint64_t value) {
    auto& word = code.emplace_back();
    word.opcode = Opcode::StackImmediate;
    word.defs = {dst};
    word.operands.emplace_back(machine::ImmediateOperand{value, 0, dst.mode});
}

void FunctionPlanner::append_stack_copy(std::vector<machine::Instruction>& code,
                              machine::Register to, machine::Register from) {
    machine::Instruction copy;
    copy.kind = machine::InstructionKind::Copy;
    copy.defs = {to};
    copy.uses = {from};
    code.push_back(std::move(copy));
}

std::vector<machine::Instruction> FunctionPlanner::select_dynamic_stack(
    const machine::Function& function, const machine::Instruction& value) {
    using namespace machine;
    using enum Opcode;
    std::vector<machine::Instruction> code;
    const auto sp = control_register("sp");
    const auto at = control_register("at");
    const auto zero = control_register("zero");
    const auto t0 = Register::physical_register(staging_gpr(function, 0), sp.mode);
    const auto t1 = Register::physical_register(staging_gpr(function, 1), sp.mode);
    const auto t2 = Register::physical_register(staging_gpr(function, 2), sp.mode);
    if (value.opcode == StackSave) {
        append_stack_copy(code, value.defs.front(), sp);
        return code;
    }
    append_stack_copy(code, t0, value.uses.front());
    if (value.opcode == StackRestore) {
        code.push_back(control_word(LateMove, {sp}, {t0}));
        return code;
    }

    const auto& element = std::get<ImmediateOperand>(value.operands[value.operands.size() - 2]);
    const auto& requested = std::get<ImmediateOperand>(value.operands.back());
    const auto alignment = std::max<std::uint64_t>(requested.value, function.frame.stack_alignment);
    constexpr unsigned invalid = 0, done = 1, probe = 2;
    const auto normalize = [&](Register reg, unsigned bits, bool sign) {
        auto input = reg;
        input.mode = {static_cast<std::uint16_t>(bits)};
        code.push_back(control_word(sign ? Sext : Zext, {reg}, {input}));
    };
    normalize(t0, value.uses.front().mode.bits, element.is_signed);
    append_control_branch(code, LateBeq, invalid, {t0, zero});
    if (element.is_signed) append_control_branch(code, LateBltz, invalid, {t0});
    normalize(t0, hir_.address_bits, false);
    append_stack_immediate(code, t1, element.value);
    if (release6(subtarget_)) {
        code.push_back(control_word(wide_addresses_ ? LateDmuhu : LateMuhu, {t2}, {t0, t1}));
        append_control_branch(code, LateBne, invalid, {t2, zero});
        code.push_back(control_word(wide_addresses_ ? LateDmulu : LateMulu, {t1}, {t0, t1}));
    } else {
        const auto hi = Register::physical_register({hi_storage.value}, sp.mode);
        const auto lo = Register::physical_register({lo_storage.value}, sp.mode);
        code.push_back(control_word(wide_addresses_ ? LateDmultu : LateMultu, {hi, lo}, {t0, t1}));
        code.push_back(control_word(LateMfhi, {t1}, {hi}));
        append_control_branch(code, LateBne, invalid, {t1, zero});
        code.push_back(control_word(LateMflo, {t1}, {lo}));
    }
    normalize(t1, hir_.address_bits, false);
    code.push_back(control_word(LateMove, {t2}, {sp}));
    normalize(t2, hir_.address_bits, false);
    code.push_back(control_word(LateSltu, {at}, {t2, t1}));
    append_control_branch(code, LateBne, invalid, {at, zero});
    code.push_back(control_word(wide_addresses_ ? LateDsubu : LateSubu, {t0}, {sp, t1}));
    append_stack_immediate(code, t1, -alignment);
    code.push_back(control_word(LateAnd, {t0}, {t0, t1}));
    select_stack_probe(function, code, probe);
    append_stack_copy(code, value.defs.front(), sp);
    append_control_branch(code, LateB, done);
    code.push_back(control_word(LateLabel, {}, {}, BlockOperand{{invalid}}));
    code.push_back(control_word(LateBreak));
    code.push_back(control_word(LateLabel, {}, {}, BlockOperand{{done}}));
    return code;
}

void FunctionPlanner::select_dynamic_frames(machine::Function& function) {
    using namespace machine;
    const auto sp = control_register("sp");
    const auto t0 = Register::physical_register(staging_gpr(function, 0), sp.mode);
    const auto t1 = Register::physical_register(staging_gpr(function, 1), sp.mode);
    const auto* mark = named_slot(function, "$dynamic.call.sp");
    for (auto& block : function.blocks) {
        for (auto& word : block.instructions) {
            std::vector<machine::Instruction> code;
            switch (decode_opcode(word.opcode)) {
            case Opcode::StackSave:
            case Opcode::StackAllocate:
            case Opcode::StackRestore:
                code = select_dynamic_stack(function, word);
                break;
            case Opcode::OutgoingFrame:
            case Opcode::CloseOutgoingFrame: {
                if (!mark || !mark->frame_offset) {
                    diagnostics_.error(word.location, "missing MIPS dynamic call stack home");
                    continue;
                }
                auto address = function.frame.program->addresses->local;
                address.offset += *mark->frame_offset;
                if (word.opcode == Opcode::CloseOutgoingFrame) {
                    append_control_frame_access(code, sp, address, true);
                    break;
                }
                const auto size = std::get<ImmediateOperand>(word.operands[0]).value;
                const auto alignment = std::get<ImmediateOperand>(word.operands[1]).value;
                if (!std::in_range<std::int32_t>(size) || alignment > 32768) {
                    diagnostics_.error(word.location, "MIPS dynamic outgoing call frame is too large");
                    continue;
                }
                append_control_frame_access(code, sp, address, false);
                const auto delta = -static_cast<std::int64_t>(size);
                // StackAllocate keeps the incoming stack alignment.
                // If subtracting the argument size preserves the required
                // alignment, the size alone bounds the distance to probe.
                if (size <= 4096 && alignment <= function.frame.stack_alignment &&
                    size % alignment == 0) {
                    if (size) {
                        code.push_back(control_word(address_adjustment(), {sp}, {sp}, control_immediate(delta)));
                        code.push_back(control_word(Opcode::LateSw, {}, {control_register("zero"), sp},
                                                    FrameAddressOperand{sp, 0}));
                    }
                    break;
                }
                const bool one_page = size + alignment - 1 <= 4096;
                auto unaligned = t0;
                if (one_page && !size) {
                    unaligned = sp;
                } else if (std::in_range<std::int16_t>(delta)) {
                    code.push_back(control_word(address_adjustment(), {t0}, {sp},
                                                control_immediate(delta)));
                } else {
                    append_stack_immediate(code, t0, static_cast<std::uint64_t>(delta));
                    code.push_back(control_word(wide_addresses_ ? Opcode::LateDaddu : Opcode::LateAddu,
                                                {t0}, {sp, t0}));
                }
                append_stack_immediate(code, t1, -alignment);
                const auto aligned = one_page && size ? sp : t0;
                code.push_back(control_word(Opcode::LateAnd, {aligned}, {unaligned, t1}));
                if (one_page) {
                    // An aligned outgoing area this small crosses at most
                    // one page. Touch its bottom if SP actually moved.
                    const auto zero = control_register("zero");
                    if (!size) {
                        append_control_branch(code, Opcode::LateBeq, 0, {sp, t0});
                        code.push_back(control_word(Opcode::LateMove, {sp}, {t0}));
                    }
                    code.push_back(control_word(Opcode::LateSw, {}, {zero, sp}, FrameAddressOperand{sp, 0}));
                    if (!size)
                        code.push_back(control_word(Opcode::LateLabel, {}, {}, BlockOperand{{0}}));
                } else {
                    select_stack_probe(function, code, 0);
                }
                break;
            }
            default: continue;
            }
            word.local_program = std::make_shared<const std::vector<machine::Instruction>>(std::move(code));
        }
    }
}

bool FunctionPlanner::frame_motion_barrier(const machine::Function& function) const {
    return std::ranges::any_of(function.blocks, [&](const auto& block) {
        return std::ranges::any_of(block.instructions, [&](const auto& value) {
            if (decode_opcode(value.opcode) != Opcode::Machine) return false;
            const auto& form = machine_form(value);
            const auto physical = [](std::string_view name) {
                return physical_register_id(name).has_value();
            };
            return !form.hazard_uses.empty() || !form.hazard_writes.empty() ||
                std::ranges::any_of(form.implicit_reads, physical) ||
                std::ranges::any_of(form.implicit_writes, physical);
        });
    });
}

bool FunctionPlanner::independent_of_ra_reload(
    const machine::Function& function,
    const machine::Instruction& value) const {
    if (value.frame_effect) {
        const auto& effect = *value.frame_effect;
        return effect.operation == machine::FrameOperation::Restore &&
            effect.base.id == 29 &&
            std::none_of(effect.transfers.begin(), effect.transfers.end(),
                         [](const auto& transfer) {
                             return transfer.reg.id == 29 || transfer.reg.id == 31;
                         });
    }
    if (value.patch ||
        (value.has_side_effects && !slot_store(function, value)) ||
        (!single_delay_slot_instruction(function, value) &&
         !slot_store(function, value) &&
         !(value.may_load && load_latency(subtarget_, value) != 0 &&
           value.defs.size() == 1 &&
           (assigned_gpr(function, value.defs.front()) ||
            assigned_fpr(function, value.defs.front()))))) {
        return false;
    }
    const auto touches_ra = [&](machine::Register reg) {
        const auto assigned = assigned_gpr(function, reg);
        return assigned && *assigned == "ra";
    };
    const auto changes_frame = [&](machine::Register reg) {
        const auto assigned = assigned_gpr(function, reg);
        return assigned && (*assigned == "ra" || *assigned == "sp");
    };
    return std::none_of(value.uses.begin(), value.uses.end(), touches_ra) &&
        std::none_of(value.defs.begin(), value.defs.end(), changes_frame) &&
        std::none_of(value.clobbers.begin(), value.clobbers.end(), changes_frame);
}

} // namespace cross::mips::detail
