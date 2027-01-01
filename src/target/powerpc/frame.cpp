// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/frame.hpp"

#include "backend/native/preservation.hpp"
#include "target/powerpc/machine.hpp"

#include <algorithm>

namespace cross::powerpc {
namespace {

using machine::FrameOperation;
using machine::StackSlotKind;

constexpr unsigned align_up(unsigned n, unsigned alignment) { return (n + alignment - 1) & -alignment; }

constexpr unsigned unavailable = 32;

bool needs_fp(const machine::Function& function) {
    return function.frame.dynamic_stack || function.frame.cfa_anchor_register ||
           std::ranges::any_of(function.stack_slots, [](const auto& slot) {
               return !slot.elided && slot.alignment > 16;
           });
}

} // namespace

bool plan_frame_registers(machine::Function& function, native::RegisterFile& file, Diagnostics& diagnostics) {
    // The address temporary is used throughout the body. The other
    // temporary carries LR and large adjustments only at entry and exit.
    const bool anchor = needs_fp(function);
    auto clobbered = file.reserved;
    auto body = file.reserved;
    auto boundary = file.reserved;
    machine::for_each_instruction(function, [&](const auto& i) {
        if (anchor) for (const auto reg : i.clobbers) clobbered.insert(reg.id);
        for (const auto* regs : {&i.uses, &i.defs}) for (const auto reg : *regs) {
            if (reg.kind != machine::RegisterKind::Physical) continue;
            body.insert(reg.id);
            if (i.kind == machine::InstructionKind::Return || i.tail_transfer || i.must_tail)
                boundary.insert(reg.id);
        }
    });
    // A fixed input is live before the frame pointer is established.
    // A fixed output can overwrite it before SP has been restored.
    if (anchor) {
        unsigned base = frame_pointer;
        while (base >= 14 && (body.contains(base) || clobbered.contains(base))) --base;
        if (base < 14) {
            diagnostics.error(function.location, "no stable PowerPC frame pointer for this interface");
            return false;
        }
        if (base != frame_pointer) function.frame.cfa_anchor_register = machine::PhysicalRegisterId{base};
        for (auto* set : {&file.reserved, &body, &boundary}) set->insert(base);
    }
    if (body.contains(0) || body.contains(11) || body.contains(12)) {
        const auto phi = [](const auto& i) { return i.opcode == Opcode::Phi; };
        const auto live = native::unit_liveness(function, file.units.size(), phi);
        live.blocks[live.index(function.entry)].in.each([&](auto id) { boundary.insert(id); });
    }
    auto& temps = function.expansion_registers.emplace();
    // The volatile registers first. r0 reads as zero in an address.
    const auto pick = [](const native::DenseSet& busy) {
        for (unsigned n = 0; n < 28; ++n)
            if (const unsigned reg = n < 10 ? 12 - n : 41 - n; !busy.contains(reg)) return reg;
        return unavailable;
    };
    temps[0].value = pick(body);
    boundary.insert(temps[0].value);
    temps[1].value = boundary.contains(0) ? pick(boundary) : 0;
    return true;
}

unsigned slot_base(const machine::Function& function, const machine::StackSlot& slot) {
    return function.frame.has_frame_pointer && slot.kind != StackSlotKind::OutgoingArgument
        ? frame_base(function) : stack_pointer;
}

bool finalize_frame(SelectedFunction& selected, const hir::Function& entity, const AbiEntry& abi,
                    const native::CallPreservation& own, unsigned scalar_saves,
                    Diagnostics& diagnostics, bool& needs_scratch) {
    const bool reserved_scratch = needs_scratch;
    needs_scratch = false;
    if (entity.naked) {
        auto& function = selected.function;
        bool valid = !function.frame.dynamic_stack &&
            std::ranges::all_of(function.stack_slots, [](const auto& slot) { return slot.elided; });
        if (!valid)
            diagnostics.error(entity.location, "PowerPC naked function requires a stack slot or a spill");
        const bool memory = std::ranges::find(entity.clobbers, "memory") != entity.clobbers.end();
        machine::for_each_instruction(function, [&](const auto& instruction) {
            const auto undeclared = [&](const auto& registers) {
                return std::ranges::any_of(registers, [&](auto reg) {
                    return reg.kind == machine::RegisterKind::Physical &&
                           !native::naked_writable(entity, selected.result_registers, reg.id, target_facts());
                });
            };
            if ((!memory && instruction.may_store) || undeclared(instruction.defs) ||
                undeclared(instruction.clobbers)) {
                diagnostics.error(instruction.location, "PowerPC naked function writes an undeclared resource");
                valid = false;
            }
        });
        function.frame.has_frame_pointer = false;
        function.frame.finalized = true;
        auto& program = function.frame.program.emplace();
        program.stack_pointer = hard(stack_pointer);
        program.entry_alignment = program.body_alignment = abi.stack_alignment;
        return valid;
    }
    auto& f = selected.function;
    auto& frame = f.frame;
    frame.has_frame_pointer = needs_fp(f);
    bool link = false;
    machine::for_each_instruction(f, [&](const auto& i) {
        if (i.opcode == Opcode::GotBase ||
            (i.kind == machine::InstructionKind::Call && !i.must_tail && !i.tail_transfer)) link = true;
    });
    if (abi.no_caller) link = false;
    const auto address = frame_scratch(f);
    const auto data = (*f.expansion_registers)[1].value;
    const auto sp = hard(stack_pointer);
    const auto fp = hard(frame_base(f));
    auto& program = frame.program.emplace();
    program.stack_pointer = sp;
    program.entry_alignment = program.body_alignment = abi.stack_alignment;
    std::vector<machine::StackSlotId> order;
    std::vector<machine::Register> saves, paired;
    unsigned outgoing = link || frame.dynamic_stack ? abi.argument_stack_base : 0;
    for (auto& slot : f.stack_slots) {
        if (slot.elided || slot.kind == StackSlotKind::IncomingArgument) continue;
        if (slot.kind == StackSlotKind::CalleeSave) {
            const auto reg = *slot.saved_register;
            if (reg.mode.bits == pair_bits && abi.interrupt_return == InterruptReturn::Rfi) {
                paired.push_back(reg);
                continue;
            }
            if (reg.mode.bits == pair_bits) {
                diagnostics.error(f.location, "PowerPC cannot save a full paired-single register across a call");
                return false;
            }
            if (reg.id < 64 && !(frame.has_frame_pointer && reg.id == fp.id)) saves.push_back(reg);
        } else if (slot.kind == StackSlotKind::OutgoingArgument) {
            slot.frame_offset = 0;
            outgoing = std::max(outgoing, slot.size);
        } else {
            order.push_back(slot.id);
            // No register is wider than a double.
            if (slot.kind == StackSlotKind::Spill) slot.alignment = std::min(slot.alignment, 8U);
            program.body_alignment = std::max(program.body_alignment, slot.alignment);
        }
    }
    if (frame.has_frame_pointer && !abi.no_caller) saves.push_back(fp);
    // stmw and lmw run through r31 in ascending address order.
    std::ranges::sort(saves, std::greater{}, &machine::Register::id);
    if (!order.empty() || !saves.empty()) outgoing = std::max(outgoing, abi.argument_stack_base);
    // A custom convention can preserve the frame temporaries themselves.
    // Put their saves within direct reach, before any use and after the
    // last restore that needs them.
    std::vector<std::pair<machine::Register, unsigned>> early;
    const auto protect = [&](unsigned reg) {
        if (reg == unavailable || !own.preserved_bits[reg]) return;
        std::erase(saves, hard(reg));
        outgoing = align_up(outgoing, 4);
        early.emplace_back(hard(reg), outgoing);
        outgoing += 4;
    };
    if (link) protect(data);
    if (reserved_scratch) protect(address);
    // Paired transfers have only a signed twelve-bit displacement.
    for (auto reg : paired) {
        outgoing = align_up(outgoing, 16);
        if (outgoing > 2032) {
            diagnostics.error(f.location, "paired interrupt save exceeds frame displacement");
            return false;
        }
        early.emplace_back(reg, outgoing);
        outgoing += 16;
    }
    const auto locals = machine::place_frame_slots(f, order, outgoing);
    frame.local_size = locals;
    const bool chain = abi.back_chain.has_value();
    if (chain && (!fits(*abi.back_chain) || abi.back_chain == abi.link_word)) {
        diagnostics.error(f.location, "PowerPC back chain needs a distinct word within signed 16-bit reach");
        return false;
    }
    unsigned top = link && !abi.link_word ? 4 : 0;
    std::vector<unsigned> depths;
    for (const auto reg : saves) {
        const auto bytes = reg.mode.bits / 8U;
        top = align_up(top, bytes) + bytes;
        depths.push_back(top);
    }
    if (static_cast<std::uint64_t>(top) + locals + program.body_alignment + 16 > INT32_MAX) {
        diagnostics.error(f.location, "the PowerPC frame exceeds the signed 32-bit offset range");
        return false;
    }
    // Above the ABI alignment the fixed slots use the next aligned address
    // above the frame pointer. Leave room for that gap below the saves.
    const auto padding = program.body_alignment - program.entry_alignment;
    const auto size = align_up(locals + top + padding, std::max(16U, program.entry_alignment));
    if (link && abi.link_word && *abi.link_word > INT32_MAX - size) {
        diagnostics.error(f.location, "PowerPC link word exceeds the signed 32-bit offset range");
        return false;
    }
    const bool large = !fits(size);
    // Adjusting a large frame precedes even the first save. With a
    // back chain, the caller's link word can hold the temporary until
    // the new stack pointer makes the original one available again.
    const bool borrow = large && (data == unavailable || own.preserved_bits[data]);
    if (borrow && chain && (!abi.link_word || !fits(*abi.link_word))) {
        diagnostics.error(f.location, "PowerPC stack adjustment needs a reachable link word");
        return false;
    }
    if ((link && data == unavailable) ||
        std::ranges::any_of(early, [](const auto& save) { return !fits(save.second); })) {
        diagnostics.error(f.location, "no free PowerPC frame temporary for this interface");
        return false;
    }
    program.target_stack_effects = padding != 0;
    program.stack_size = size;
    for (const auto& [slot, offset] : selected.incoming_arguments)
        f.stack_slots[slot.value].frame_offset = static_cast<std::int32_t>(size + offset);
    const auto instruction = [&](machine::FrameEffect effect, Opcode opcode = Opcode::Frame) {
        return machine::frame_instruction(machine_opcode(opcode), std::move(effect), f.location);
    };
    const auto adjust = [&](int delta) {
        machine::FrameEffect effect;
        effect.base = sp;
        effect.operation = FrameOperation::AdjustStack;
        effect.stack_delta = delta;
        auto i = instruction(effect, chain && delta < 0 ? Opcode::FrameChain : Opcode::Frame);
        if (!fits(delta)) {
            if (borrow && chain && delta < 0) {
                i.clobbers.push_back(hard(address));
                i.opcode = Opcode::FrameChainBorrow;
            } else if (!borrow) i.clobbers.push_back(hard(data));
        }
        return i;
    };
    const auto copy = [&](machine::Register to, machine::Register from) {
        machine::FrameEffect effect;
        effect.base = from;
        effect.destination = to;
        effect.operation = FrameOperation::CopyBase;
        return instruction(effect);
    };
    const auto resize = [&](auto& code, int delta) {
        // Split an adjustment that has no scratch into signed low parts
        // and a multiple of 65536, each with its own frame effect.
        if (borrow && !(chain && delta < 0)) {
            while (delta % 65536) {
                const auto step = std::clamp(delta % 65536, -32768, 32752);
                code.push_back(adjust(step));
                delta -= step;
            }
        }
        if (delta) code.push_back(adjust(delta));
    };
    resize(program.prologue, -static_cast<int>(size));
    if (frame.has_frame_pointer) program.epilogue.push_back(copy(sp, fp));
    const auto saved_slot = [&](machine::Register reg, unsigned offset) {
        auto it = std::ranges::find_if(f.stack_slots, [&](const auto& s) { return s.saved_register == reg; });
        if (it == f.stack_slots.end()) {
            machine::StackSlot slot;
            slot.id = {static_cast<unsigned>(f.stack_slots.size())};
            slot.name = "$save." + register_name(reg.id);
            slot.kind = StackSlotKind::CalleeSave;
            slot.saved_register = reg;
            slot.size = slot.alignment = reg.mode.bits / 8;
            slot.location = f.location;
            f.stack_slots.push_back(std::move(slot));
            it = f.stack_slots.end() - 1;
        }
        it->frame_offset = static_cast<std::int32_t>(offset);
        if (abi.link_word && reg.id == link_register) program.caller_link_slot = it->id;
        return it->id;
    };
    const auto save = [&](machine::Register reg, unsigned offset, unsigned count = 1) {
        machine::FrameEffect effect;
        effect.base = sp;
        for (unsigned n = 0; n < count; ++n) {
            const auto at = offset + 4 * n;
            const auto r = count == 1 ? reg : hard(reg.id + n);
            effect.transfers.push_back({r, static_cast<std::int32_t>(at), saved_slot(r, at)});
        }
        const auto transfer = [&](FrameOperation operation) {
            effect.operation = operation;
            auto i = instruction(effect);
            if (reg.id == link_register) i.clobbers.push_back(hard(data));
            if (!fits(offset)) i.clobbers.push_back(hard(address));
            return i;
        };
        // Both multiple transfers serialize execution on the 750. Scalar
        // saves let the first instructions issue while stores complete.
        // Limit each sequence to one instruction line and one high half.
        if (count > 1 && count <= scalar_saves && fits(offset + 4 * (count - 1))) {
            const auto registers = std::move(effect.transfers);
            for (const auto& item : registers) {
                effect.transfers = {item};
                program.prologue.push_back(transfer(FrameOperation::Save));
                program.epilogue.push_back(transfer(FrameOperation::Restore));
            }
        } else {
            program.prologue.push_back(transfer(FrameOperation::Save));
            program.epilogue.push_back(transfer(FrameOperation::Restore));
        }
    };
    for (const auto& [reg, offset] : early) save(reg, offset);
    if (link) save(hard(link_register), abi.link_word ? size + *abi.link_word : size - 4);
    for (std::size_t i = 0; i < saves.size(); ++i) {
        unsigned run = 1;
        if (saves[i].id == 31) {
            while (i + run < saves.size() && saves[i + run].id == 31 - run) ++run;
        }
        // Keep short sequences independently issuable at speed goals.
        if (run < (scalar_saves ? 4U : 3U)) run = 1;
        i += run - 1;
        save(saves[i], size - depths[i], run);
    }
    if (frame.has_frame_pointer) program.prologue.push_back(copy(fp, sp));
    const auto first = program.epilogue.begin() + (frame.has_frame_pointer ? 1 : 0);
    std::rotate(first, first + static_cast<std::ptrdiff_t>(early.size()), program.epilogue.end());
    resize(program.epilogue, static_cast<int>(size));
    frame.finalized = true;
    needs_scratch = large || padding || (link && abi.link_word && !fits(size + *abi.link_word));
    machine::for_each_instruction(f, [&](const auto& i) {
        for (const auto& operand : i.operands) {
            if (const auto* at = std::get_if<machine::StackSlotOperand>(&operand)) {
                auto offset = static_cast<std::int64_t>(*f.stack_slots[at->slot.value].frame_offset) + at->offset;
                const bool reload = i.kind == machine::InstructionKind::Copy && i.may_load &&
                                    i.defs.front().mode.bits == pair_bits;
                if (!fits(reload ? Opcode::PsqL : decode_opcode(i.opcode), offset)) needs_scratch = true;
            }
        }
    });
    if (needs_scratch && address == unavailable) {
        diagnostics.error(f.location, "no free PowerPC frame address register for this interface");
        return false;
    }
    return true;
}

} // namespace cross::powerpc
