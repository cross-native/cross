// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/machine.hpp"
#include "backend/native/shared_endings.hpp"
#include "model/unwind.hpp"

#include "backend/native/register_allocation.hpp"

#include <algorithm>

namespace cross::arm {

// A VFP transfer reaches only 255 words. Place the slots with the
// most such accesses per byte first. Keep the original layout if
// alignment holes grow the frame or the new order saves no addresses.
static void place_vfp_slots(machine::Function& f, const std::vector<machine::StackSlotId>& locals,
                            unsigned outgoing) {
    const auto wide = [&](const machine::Instruction& i) {
        if (i.opcode == Op::Vldr || i.opcode == Op::Vstr) return true;
        if (i.kind != machine::InstructionKind::Copy || (!i.may_load && !i.may_store)) return false;
        const auto& data = i.may_load ? i.defs : i.uses;
        if (data.empty()) return false;
        const auto r = data.front();
        return r.kind == machine::RegisterKind::Physical ? floating(r.id) :
            f.virtual_register_classes[r.id] == machine::VirtualRegisterClass::Floating;
    };
    std::vector<std::uint64_t> demand(f.stack_slots.size());
    std::vector<machine::StackSlotOperand> accesses;
    machine::for_each_instruction(f, [&](const auto& i) {
        if (!wide(i)) return;
        for (const auto& op : i.operands) {
            const auto* at = std::get_if<machine::StackSlotOperand>(&op);
            if (!at) continue;
            const auto& slot = f.stack_slots[at->slot.value];
            if (slot.kind == machine::StackSlotKind::IncomingArgument || slot.elided) continue;
            accesses.push_back(*at);
            ++demand[at->slot.value];
        }
    });
    const auto distant = [&] {
        return std::ranges::count_if(accesses, [&](const auto& at) {
            return *f.stack_slots[at.slot.value].frame_offset + at.offset > 1020;
        });
    };
    const auto before = distant();
    if (!before) return;
    auto order = locals;
    std::stable_sort(order.begin(), order.end(), [&](auto x, auto y) {
        return demand[x.value] * f.stack_slots[y.value].size >
               demand[y.value] * f.stack_slots[x.value].size;
    });
    const auto size = machine::place_frame_slots(f, order, outgoing);
    if (size <= f.frame.local_size && distant() < before) f.frame.local_size = size;
    else f.frame.local_size = machine::place_frame_slots(f, locals, outgoing);
}

bool frame(native::FunctionLowering& lowering) {
    using Kind = machine::StackSlotKind;
    using F = machine::FrameOperation;
    auto& f = lowering.selected.function;
    auto& frame = f.frame;
    frame.has_frame_pointer = frame.dynamic_stack || frame.cfa_anchor_register;
    auto& program = frame.program.emplace();
    program.stack_pointer = hard(sp);
    program.entry_alignment = program.body_alignment = lowering.abi.stack_alignment;
    const auto error = [&](std::string_view reason) {
        lowering.diagnostics.error(f.location, std::string(reason));
        return false;
    };
    if (lowering.entity.naked) {
        if (frame.dynamic_stack || std::ranges::any_of(f.stack_slots, [](const auto& s) { return !s.elided; }))
            return error("ARM naked function requires a stack slot or spill");
        frame.finalized = true;
        return true;
    }
    const auto goal = lowering.options.optimize_for;
    const Encoding state(lowering.subtarget);
    const bool t16 = state.t16;
    const bool thumb_size = state.thumb && lowering.options.peephole2 &&
        (goal == OptimizationGoal::Size || goal == OptimizationGoal::MinimumSize);
    const bool compact = t16 && thumb_size;
    // PUSH also takes the link. POP into PC interworks from ARMv5T
    // onwards, immediately before an ordinary return. Before that a
    // free argument register carries the address to the link.
    bool push_link = t16 && lowering.options.peephole2;
    const bool interrupt = lowering.abi.interrupt_return != InterruptReturn::Ordinary;
    if (interrupt && t16) return error("an exception return requires ARM or Thumb-2 state");
    bool link = false;
    unsigned results = 0;
    machine::for_each_instruction(f, [&](const auto& i) {
        if (push_link && i.kind == machine::InstructionKind::Return)
            for (auto r : i.uses) if (r.id < 4) results = std::max(results, r.id + 1);
        if (i.must_tail || i.tail_transfer ||
            (i.kind == machine::InstructionKind::Return && !i.operands.empty())) push_link = false;
        if (i.opcode == Op::TlsDescriptor ||
            (i.kind == machine::InstructionKind::Call && !i.must_tail && !i.tail_transfer)) link = true;
    });
    const auto reserved = [&](unsigned r) {
        return register_reserved(lowering.subtarget.target(), lowering.options, lowering.abi, name(hard(r)));
    };
    const bool pop_link = push_link && (state.blx || lowering.subtarget.has_feature("v6-m"));
    if (push_link && !pop_link) push_link = results < 4 && !reserved(3) && !lowering.own.preserved_bits[3];
    // Only a callee can tell that the stack is not aligned to more than
    // a word.
    const bool leaf = t16 && lowering.options.peephole2 && !link && !interrupt && !frame.has_frame_pointer;
    const auto save = [&](unsigned id) {
        if (lowering.abi.no_caller) return;
        if (std::ranges::none_of(f.stack_slots, [&](const auto& s) { return s.saved_register == hard(id); }))
            native::add_callee_save(f, hard(id), "$save." + name(hard(id)));
    };
    if (t16) {
        // A pre-v6 flag-preserving copy needs a high temporary. If
        // IP is fixed, keep the return address safe on the stack.
        if (!state.low_move && reserved(ip) && !reserved(lr))
            machine::for_each_instruction(f, [&](const auto& i) {
                if (std::ranges::find(i.uses, hard(apsr)) != i.uses.end()) link = true;
            });
        // A small leaf with only low saves and no frame references
        // cannot need a veneer, a high save or an address temporary.
        bool temp = link || frame.has_frame_pointer;
        unsigned count = 0;
        machine::for_each_instruction(f, [&](const auto& i) {
            temp |= i.kind == machine::InstructionKind::Call || i.kind == machine::InstructionKind::IndirectBranch;
            if (i.kind != machine::InstructionKind::ImplicitDef) ++count;
        });
        for (const auto& s : f.stack_slots)
            temp |= !s.elided && (!s.saved_register || s.saved_register->id >= 8);
        if (temp || count > 32) {
            const auto scratch = thumb_scratch(lowering.subtarget, lowering.options);
            if (reserved(scratch))
                return error("Thumb-1 frame requires a free register among r4 to r7");
            save(scratch);
        }
    }
    // EHABI restores VFP double registers, and a core can hold the next
    // reader of a D whose halves were loaded apart. Make each touched pair whole.
    if ((lowering.options.unwind_records && lowering.options.unwind_records->format == UnwindFormat::Ehabi) ||
        !Encoding::single_only(lowering.subtarget)) {
        std::uint64_t mask = 0;
        for (const auto& slot : f.stack_slots)
            if (slot.saved_register && floating(slot.saved_register->id))
                mask |= 3ULL << ((slot.saved_register->id - 16) & ~1U);
        for (unsigned i = 0; i < 64; ++i) if (mask & (1ULL << i)) save(i + 16);
    }
    if (link && !interrupt) save(lr);
    if (frame.has_frame_pointer) save(fp);
    const auto register_home = [](const machine::StackSlot& slot) {
        return slot.name == "$variadic.home" || slot.name == "$record.home";
    };
    // An odd number of core saves needs one padding word. Include
    // another preserved register in the push and pop. Prefer the
    // link when an interworking pop into PC can replace the return.
    if (!interrupt && !frame.has_frame_pointer && program.entry_alignment == 8 &&
        (thumb_size || (lowering.options.peephole2 && (t16 || lowering.subtarget.has_feature("v5te"))))) {
        unsigned words = 0;
        for (const auto& slot : f.stack_slots) {
            if (slot.elided || (slot.kind == Kind::IncomingArgument && !register_home(slot))) continue;
            if (slot.kind != Kind::CalleeSave) {
                words = 0;
                break;
            }
            ++words;
        }
        if (leaf) {
            if (words && compact && pop_link && !reserved(lr)) save(lr);
        } else if (words % 2) {
            if (!link && ((!t16 && !thumb_size) || ((!t16 || pop_link) && !reserved(lr)))) save(lr);
            else for (unsigned r = 4; r < (t16 || thumb_size ? 8U : 12U); ++r) {
                if (reserved(r) || lowering.own.preserved_bits[r] < 32 ||
                    std::ranges::find(f.callee_saved_registers, machine::PhysicalRegisterId{r}) !=
                        f.callee_saved_registers.end()) continue;
                save(r);
                break;
            }
        }
    }
    std::vector<machine::StackSlotId> locals;
    std::vector<machine::StackSlot*> saves;
    machine::StackSlot* home = nullptr;
    unsigned outgoing = 0;
    for (auto& s : f.stack_slots) {
        if (s.elided) continue;
        if (s.kind == Kind::IncomingArgument) {
            if (register_home(s)) home = &s;
            continue;
        }
        if (s.kind == Kind::CalleeSave) {
            if (s.saved_register->id >= pc && !floating(s.saved_register->id)) return error("unsupported ARM callee save");
            saves.push_back(&s);
        } else if (s.kind == Kind::OutgoingArgument) {
            outgoing = s.size;
            s.frame_offset = 0;
        } else {
            locals.push_back(s.id);
            program.body_alignment = std::max(program.body_alignment, s.alignment);
        }
    }
    if (t16) {
        // Place spills before over-aligned objects. Their reloads may
        // separate a flag producer from its reader and must not perform
        // a flag-setting stack realignment.
        std::vector<machine::StackSlotId> spills;
        std::erase_if(locals, [&](auto id) {
            if (f.stack_slots[id.value].kind != Kind::Spill) return false;
            spills.push_back(id);
            return true;
        });
        outgoing = machine::place_frame_slots(f, spills, outgoing);
    }
    frame.local_size = machine::place_frame_slots(f, locals, outgoing);
    if (!t16 && lowering.options.peephole2 && frame.local_size > 1024 && outgoing < 1024 &&
        (goal == OptimizationGoal::Size || goal == OptimizationGoal::MinimumSize))
        place_vfp_slots(f, locals, outgoing);
    // A large local array can put every spill beyond even the word
    // displacement range. Give spills the short offsets first, keeping
    // colour sharing and the original order within each group.
    const unsigned reach = thumb_size ? 1020 : 4095;
    if (!t16 && frame.local_size > reach + 1) {
        const auto spill = [&](auto id) { return f.stack_slots[id.value].kind == Kind::Spill; };
        if (std::ranges::any_of(locals, [&](auto id) {
                return spill(id) && *f.stack_slots[id.value].frame_offset > static_cast<int>(reach);
            })) {
            std::stable_partition(locals.begin(), locals.end(), spill);
            frame.local_size = machine::place_frame_slots(f, locals, outgoing);
        }
    }
    const auto padding = program.body_alignment - program.entry_alignment;
    program.target_stack_effects = padding != 0;
    const auto total = static_cast<std::uint64_t>(frame.local_size) + padding + 4 * saves.size() +
                       (home ? home->size : 0);
    const bool common = !home && !padding && !frame.has_frame_pointer && !saves.empty() &&
        frame.local_size && total <= 128 && native::merge_frames(lowering.options);
    if (leaf && !common && std::ranges::all_of(f.stack_slots, [](const auto& s) { return s.elided || s.alignment <= 4; }))
        program.body_alignment = 4;
    const auto quantum = common ? std::max(16U, program.entry_alignment) : std::min(program.entry_alignment, program.body_alignment);
    const auto size = (total + quantum - 1) & ~std::uint64_t(quantum - 1);
    if (size > INT32_MAX) return error("ARM frame exceeds the signed offset range");
    program.stack_size = static_cast<unsigned>(size);
    for (auto [id, offset] : lowering.selected.incoming_arguments)
        f.stack_slots[id.value].frame_offset = static_cast<std::int32_t>(size + offset);
    auto below = program.stack_size;
    const auto pair = [&](machine::FrameEffect enter, machine::FrameEffect leave) {
        program.prologue.push_back(machine::frame_instruction(Op::Frame, std::move(enter), f.location));
        program.epilogue.push_back(machine::frame_instruction(Op::Frame, std::move(leave), f.location));
    };
    // The saved argument registers immediately precede the first
    // stacked argument, above the return address and all callee saves.
    if (home) {
        below -= home->size;
        home->frame_offset = static_cast<int>(below);
        machine::FrameEffect reserve;
        reserve.base = hard(sp);
        reserve.operation = F::AdjustStack;
        reserve.stack_delta = -static_cast<int>(home->size);
        auto release = reserve;
        release.stack_delta = -reserve.stack_delta;
        pair(reserve, release);
    }
    // The link stands behind the low registers in Thumb-1. The high ones
    // pass through those, which are free between their own save and restore.
    const bool low_link = push_link && !home;
    std::ranges::sort(saves, {}, [&](auto* slot) {
        const auto id = slot->saved_register->id;
        return low_link && id == lr ? 15U : 2 * id;
    });
    std::vector<machine::Register> passed;
    if (t16 && lowering.options.peephole2)
        for (const auto* slot : saves) if (slot->saved_register->id < 8) passed.push_back(*slot->saved_register);
    const auto same_list = [&](std::size_t begin, std::size_t end) {
        const auto id = saves[end]->saved_register->id, last = saves[end - 1]->saved_register->id;
        if (!t16 || id < 8) return true;
        return id == lr ? low_link && last < 8 : last >= 8 && last != lr && end - begin < passed.size();
    };
    for (std::size_t begin = 0, end; begin < saves.size(); begin = end) {
        // Core lists use a mask. VFP pushes a consecutive range.
        const bool vfp = floating(saves[begin]->saved_register->id);
        end = begin + 1;
        while (end < saves.size() && same_list(begin, end) && floating(saves[end]->saved_register->id) == vfp &&
               (!vfp || (end - begin < 32 && saves[end]->saved_register->id ==
                                             saves[end - 1]->saved_register->id + 1))) ++end;
        machine::FrameEffect push;
        push.base = hard(sp);
        push.operation = F::Save;
        push.update = machine::FrameUpdate::BeforeMemory;
        push.stack_delta = -static_cast<int>(4 * (end - begin));
        below -= static_cast<unsigned>(4 * (end - begin));
        int offset = 0;
        for (auto* slot : std::span(saves).subspan(begin, end - begin)) {
            slot->frame_offset = static_cast<int>(below) + offset;
            push.transfers.push_back({*slot->saved_register, offset, slot->id});
            offset += 4;
        }
        // Pushing disposable low registers can reserve a small local
        // area. The matching POP clobbers them with the local contents.
        // Keep only the actual saves in the unwind and debug records.
        unsigned extra = 0;
        if (pop_link && !begin && end == saves.size() && !home && !frame.has_frame_pointer &&
            saves.front()->saved_register->id >= 4 && saves.back()->saved_register->id == lr &&
            below && below <= (compact ? 4 * (4 - results) : results < 4 ? 4U : 0U)) {
            extra = below / 4;
            for (unsigned r = 4 - extra; r < 4; ++r)
                if (lowering.own.preserved_bits[r] ||
                    register_reserved(lowering.subtarget.target(), lowering.options, lowering.abi, name(hard(r))))
                    extra = 0;
            if (extra) {
                for (auto& transfer : push.transfers) transfer.offset += static_cast<int>(below);
                push.stack_delta -= static_cast<int>(below);
                below = 0;
            }
        }
        auto pop = push;
        pop.operation = F::Restore;
        pop.update = machine::FrameUpdate::AfterMemory;
        pop.stack_delta = -push.stack_delta;
        const bool carried = low_link && !pop_link && end - begin > 1 && saves[end - 1]->saved_register->id == lr;
        if (carried) {
            // The low registers return first, and the link by itself.
            auto link_pop = pop;
            link_pop.stack_delta = 4;
            link_pop.transfers = {{hard(lr), 0, saves[end - 1]->id}};
            program.epilogue.push_back(machine::frame_instruction(Op::Frame, std::move(link_pop), f.location));
            program.epilogue.back().clobbers.push_back(hard(3));
            pop.stack_delta -= 4;
            pop.transfers.pop_back();
        }
        pair(push, pop);
        for (unsigned r = 4 - extra; r < 4; ++r)
            program.epilogue.back().clobbers.push_back(hard(r));
        if (!passed.empty() && saves[begin]->saved_register->id >= 8 && saves[begin]->saved_register->id != lr)
            for (auto* i : {&program.prologue.back(), &program.epilogue.back()})
                i->clobbers.assign(passed.begin(), passed.begin() + static_cast<std::ptrdiff_t>(end - begin));
    }
    // Each update is one encodable instruction with its own CFA change.
    const auto adjust_stack = [&](unsigned step) {
        machine::FrameEffect adjust;
        adjust.base = hard(sp);
        adjust.operation = F::AdjustStack;
        adjust.stack_delta = -static_cast<int>(step);
        auto release = adjust;
        release.stack_delta = -adjust.stack_delta;
        pair(adjust, release);
    };
    if (compact && below > 4 * 508) {
        // Form the adjustment in the saved low scratch. Only the
        // final ADD changes SP, so the CFA still changes in one step.
        adjust_stack(below);
        const auto temp = hard(thumb_scratch(lowering.subtarget, lowering.options));
        for (auto* i : {&program.prologue.back(), &program.epilogue.back()})
            i->clobbers = {temp, hard(apsr)};
    } else if (t16) {
        while (below) {
            const auto step = std::min(508U, below);
            adjust_stack(step);
            below -= step;
        }
    } else if (thumb_size && below && state.immediate(Op::Sub, below)) {
        adjust_stack(below);
    } else for (unsigned shift = 0; shift < 32; shift += 8) {
        if (const auto step = below & (255U << shift)) adjust_stack(step);
    }
    if (frame.has_frame_pointer) {
        machine::FrameEffect set;
        set.operation = F::CopyBase;
        set.base = hard(sp);
        set.destination = hard(fp);
        auto restore = set;
        restore.base = hard(fp);
        restore.destination = hard(sp);
        pair(set, restore);
    }
    std::ranges::reverse(program.epilogue);
    frame.finalized = true;
    return true;
}

} // namespace cross::arm
