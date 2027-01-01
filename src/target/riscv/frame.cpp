// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/riscv/machine.hpp"

#include "backend/native/preservation.hpp"
#include "backend/native/register_allocation.hpp"
#include "backend/native/word_selection.hpp"

#include <algorithm>
#include <bit>

namespace cross::riscv {
namespace {

using native::hard_register;
using native::register_operand;
using Kind = machine::StackSlotKind;
using F = machine::FrameOperation;

unsigned aligned(unsigned n, unsigned a) { return (n + a - 1) & -a; }

bool frame(native::FunctionLowering& lowering, bool& scratch) {
    auto& selected = lowering.selected;
    auto& f = selected.function;
    auto& layout = f.frame;
    const auto bits = lowering.module.address_bits;
    const auto stack = hard_register(sp, bits);
    auto& p = layout.program.emplace();
    p.stack_pointer = stack;
    p.entry_alignment = p.body_alignment = lowering.abi.stack_alignment;
    layout.has_frame_pointer = layout.dynamic_stack || layout.cfa_anchor_register;
    const auto error = [&](std::string_view reason) {
        lowering.diagnostics.error(f.location, std::string(reason));
        return false;
    };
    if (lowering.entity.naked) {
        if (layout.dynamic_stack || std::ranges::any_of(f.stack_slots, [](const auto& s) { return !s.elided; }))
            return error("RISC-V naked function requires a stack slot or spill");
        const auto& entity = lowering.entity;
        const bool memory = std::ranges::find(entity.clobbers, "memory") != entity.clobbers.end();
        // The call that enters the function overwrites ra in any case.
        const auto undeclared = [&](auto reg) {
            return reg.kind == machine::RegisterKind::Physical && reg.id != ra &&
                   !native::naked_writable(entity, selected.result_registers, reg.id, facts(bits));
        };
        // TAIL forms the address of a distant function in t1.
        const auto t1 = hard_register(6, bits);
        if (!undeclared(t1)) for (auto& block : f.blocks) {
            auto& jump = block.instructions.back();
            if (jump.kind == machine::InstructionKind::IndirectBranch &&
                std::holds_alternative<machine::SymbolOperand>(jump.operands.front()) &&
                std::ranges::find(jump.uses, t1.id, &machine::Register::id) == jump.uses.end())
                jump.clobbers.push_back(t1);
        }
        machine::for_each_instruction(f, [&](const auto& i) {
            if ((!memory && i.may_store) || std::ranges::any_of(i.defs, undeclared) ||
                std::ranges::any_of(i.clobbers, undeclared))
                lowering.diagnostics.error(i.location, "RISC-V naked function writes an undeclared resource");
        });
        layout.finalized = true;
        return true;
    }
    bool link = false;
    machine::for_each_instruction(f, [&](const auto& i) {
        if (i.kind == machine::InstructionKind::Call && !i.must_tail && !i.tail_transfer) link = true;
    });
    const auto save = [&](unsigned id) {
        const auto reg = hard_register(id, bits);
        if (std::ranges::none_of(f.stack_slots, [&](const auto& s) { return s.saved_register == reg; }))
            native::add_callee_save(f, reg, "$save." + reg_name(id));
    };
    if (link && !lowering.abi.no_caller && (lowering.abi.interrupt.empty() || !f.expansion_registers)) save(ra);
    if (layout.has_frame_pointer && !lowering.abi.no_caller) save(base(f));
    unsigned outgoing = 0;
    machine::StackSlot* home = nullptr;
    std::vector<machine::StackSlotId> locals;
    std::vector<machine::StackSlot*> saves;
    for (auto& s : f.stack_slots) {
        if (s.elided) continue;
        if (s.kind == Kind::IncomingArgument) {
            if (s.name == "$variadic.home") home = &s;
        } else if (s.kind == Kind::OutgoingArgument) {
            s.frame_offset = 0;
            outgoing = s.size;
        } else if (s.kind == Kind::CalleeSave) {
            saves.push_back(&s);
        } else {
            locals.push_back(s.id);
            p.body_alignment = std::max(p.body_alignment, s.alignment);
        }
    }
    // A large array can push every spill beyond a signed 12-bit
    // displacement. Keep scalar homes in reach of the stack pointer.
    if (lowering.options.register_allocation &&
        std::ranges::any_of(locals, [&](auto id) { return f.stack_slots[id.value].size >= 2048; })) {
        std::stable_partition(locals.begin(), locals.end(), [&](auto id) {
            const auto& slot = f.stack_slots[id.value];
            return slot.kind == Kind::Spill || slot.size <= 16;
        });
    }
    layout.local_size = machine::place_frame_slots(f, locals, outgoing);
    const auto pad = p.body_alignment - p.entry_alignment;
    // Lay out the saved views below the integer variadic home. FLEN
    // can differ from both XLEN and the width preserved by the ABI.
    const auto goal = lowering.options.optimize_for;
    bool push = (goal == OptimizationGoal::Size || goal == OptimizationGoal::MinimumSize) &&
        lowering.abi.interrupt.empty() && lowering.subtarget.has_feature("zcmp") && !home && !pad && !layout.has_frame_pointer &&
        p.entry_alignment == 16 && !saves.empty() && saves.size() != 12 && saves.size() <= 13;
    if (push) {
        // The register list is ra followed by a prefix of s0-s11.
        // The encoding for s10 includes s11 as well.
        std::ranges::sort(saves, {}, [](auto slot) { return slot->saved_register->id; });
        for (unsigned n = 0; n < saves.size(); ++n) {
            const unsigned id = n == 0 ? ra : n < 3 ? 7 + n : 15 + n;
            if (saves[n]->saved_register->id != id) push = false;
        }
    }
    unsigned saved = home ? home->size : 0;
    for (auto* slot : saves) {
        saved = aligned(saved + slot->size, slot->alignment);
        slot->frame_offset = -static_cast<int>(saved);
    }
    const auto total = std::uint64_t(layout.local_size) + pad + saved;
    if (total + p.entry_alignment > INT32_MAX) return error("RISC-V frame exceeds signed 32-bit offsets");
    const auto size = aligned(static_cast<unsigned>(total), p.entry_alignment);
    p.target_stack_effects = pad != 0;
    p.stack_size = size;
    for (const auto [slot, offset] : selected.incoming_arguments)
        f.stack_slots[slot.value].frame_offset = static_cast<int>(size + offset);
    unsigned top = size;
    if (home) home->frame_offset = static_cast<int>(top -= home->size);
    scratch = pad || !fits(size);
    machine::for_each_instruction(f, [&](const auto& i) {
        for (const auto& arg : i.operands) if (auto at = std::get_if<machine::StackSlotOperand>(&arg)) {
            const auto& slot = f.stack_slots[at->slot.value];
            if (slot.frame_offset && !fits(std::int64_t(*slot.frame_offset) + at->offset)) scratch = true;
        }
    });
    const auto pair = [&](machine::FrameEffect enter, machine::FrameEffect leave, bool temp = false) {
        const auto append = [&](auto& list, machine::FrameEffect effect) {
            auto& i = list.emplace_back(machine::frame_instruction(Opcode::Frame, std::move(effect), f.location));
            if (temp && f.expansion_registers) i.clobbers = {hard_register(f.expansion_registers->front().value, bits)};
        };
        append(p.prologue, std::move(enter));
        append(p.epilogue, std::move(leave));
    };
    if (push && size <= aligned(saved, 16) + 48) {
        machine::FrameEffect e;
        e.base = stack;
        e.operation = F::Save;
        e.update = machine::FrameUpdate::BeforeMemory;
        e.stack_delta = -static_cast<int>(size);
        for (auto* slot : saves) {
            const auto offset = static_cast<int>(size) + *slot->frame_offset;
            slot->frame_offset = offset;
            e.transfers.push_back({*slot->saved_register, offset, slot->id});
        }
        auto exit = e;
        exit.operation = F::Restore;
        exit.update = machine::FrameUpdate::AfterMemory;
        exit.stack_delta = static_cast<int>(size);
        pair(e, exit);
        layout.finalized = true;
        return true;
    }
    if (size) {
        machine::FrameEffect e;
        e.base = stack;
        e.operation = F::AdjustStack;
        e.stack_delta = -static_cast<int>(size);
        auto exit = e;
        exit.stack_delta = static_cast<int>(size);
        pair(e, exit, !fits(size));
    }
    for (auto* slot : saves) {
        const auto offset = static_cast<int>(size) + *slot->frame_offset;
        slot->frame_offset = offset;
        machine::FrameEffect e;
        e.base = stack;
        e.operation = F::Save;
        e.transfers.push_back({*slot->saved_register, offset, slot->id});
        auto exit = e;
        exit.operation = F::Restore;
        pair(e, exit, !fits(offset));
    }
    if (layout.has_frame_pointer) {
        machine::FrameEffect e;
        e.operation = F::CopyBase;
        e.base = stack;
        e.destination = hard_register(base(f), bits);
        auto exit = e;
        exit.base = *e.destination;
        exit.destination = stack;
        pair(e, exit);
    }
    std::ranges::reverse(p.epilogue);
    layout.finalized = true;
    return true;
}

machine::Operand imm(std::int64_t n) { return native::immediate_operand(static_cast<std::uint64_t>(n), true); }

class Words final : public native::WordSelector {
public:
    using WordSelector::WordSelector;

private:
    Register hard(unsigned id) const { return hard_register(id, facts_.word_bits); }
    void frame_access(Instruction& i) {
        const auto index = i.may_store ? 1U : 0U;
        auto* at = std::get_if<machine::StackSlotOperand>(&i.operands[index]);
        if (!at) return;
        const auto& slot = function_.stack_slots[at->slot.value];
        auto r = hard(slot_base(function_, slot));
        auto offset = std::int64_t(*slot.frame_offset) + at->offset;
        const auto& p = *function_.frame.program;
        const bool round = p.target_stack_effects && slot.kind != Kind::IncomingArgument &&
                           slot.kind != Kind::OutgoingArgument;
        if (!fits(offset) || round) {
            const auto tmp = hard(function_.expansion_registers->front().value);
            const auto bias = round ? p.body_alignment - 1 : 0;
            const auto high = round ? (offset & ~std::int64_t(bias)) + bias : frame_bias(offset);
            if (fits(high)) word(Opcode::Addi, {tmp}, {r}, {register_operand(r), imm(high)});
            else {
                word(Opcode::Constant, {tmp}, {}, {imm(high)});
                word(Opcode::Add, {tmp}, {r, tmp}, {register_operand(r), register_operand(tmp)});
            }
            if (round) {
                const auto shift = std::countr_zero(p.body_alignment);
                word(Opcode::Srli, {tmp}, {tmp}, {register_operand(tmp), imm(shift)});
                word(Opcode::Slli, {tmp}, {tmp}, {register_operand(tmp), imm(shift)});
                offset -= offset & -std::int64_t(p.body_alignment);
                if (!fits(offset)) {
                    diagnostics_.error(i.location, "RISC-V over-aligned slot offset exceeds 12 bits");
                }
            } else offset -= high;
            r = tmp;
        }
        i.uses.push_back(r);
        i.operands[index] = register_operand(r);
        i.operands.insert(i.operands.begin() + index + 1, imm(offset));
    }
    void copy(Instruction& i) override {
        i.kind = machine::InstructionKind::Target;
        if (i.defs.empty() || i.uses.empty()) {
            const bool load = !i.defs.empty();
            const auto r = load ? i.defs.front() : i.uses.front();
            i.opcode = r.id >= 32 ? fp_access(load, r.mode.bits / 8) : access(load, (r.mode.bits + 7) / 8);
            if (!load) i.operands.insert(i.operands.begin(), register_operand(r));
            frame_access(i);
        } else if (i.defs.front().id == i.uses.front().id) {
            debug_anchor();
            keep_ = false;
        } else if (i.defs.front().id >= 32) {
            i.opcode = i.defs.front().mode.bits == 32 ? Opcode::FmvS : Opcode::FmvD;
            i.operands = {register_operand(i.uses.front())};
        } else {
            i.opcode = Opcode::Addi;
            i.operands = {register_operand(i.uses.front()), imm(0)};
        }
    }
    void trap(Instruction& i) override { i.opcode = Opcode::Trap; }
    void branch(Instruction& i, bool invert) override {
        i.opcode = Opcode::Branch;
        if (invert) std::get<machine::ImmediateOperand>(i.operands[0]).value ^= 1;
    }
    void adjust(std::int64_t delta) {
        const auto r = hard(sp);
        while (delta) {
            const auto step = std::clamp<std::int64_t>(delta, -2048, 2032);
            word(Opcode::Addi, {r}, {r}, {register_operand(r), imm(step)});
            delta -= step;
        }
    }
    void reclaim_arguments(std::uint64_t n) override { adjust(-static_cast<std::int64_t>(n)); }
    void release_arguments(std::uint64_t n) override { adjust(static_cast<std::int64_t>(n)); }

    void select_target(Instruction& i) override {
        const auto op = decode(i.opcode);
        if (op == Opcode::StackAddress) {
            i.opcode = Opcode::Addi;
            frame_access(i);
        } else if (op == Opcode::ReadStackPointer || op == Opcode::StackSave) {
            i.opcode = Opcode::Addi;
            i.uses = {hard(sp)};
            i.operands = {register_operand(hard(sp)), imm(0)};
        } else if (op == Opcode::StackRestore) {
            i.opcode = Opcode::Addi;
            i.defs = {hard(sp)};
            i.operands.push_back(imm(0));
        } else if (memory(op)) frame_access(i);
    }
};

} // namespace

bool plan_frame(native::FunctionLowering& lowering, bool& scratch) {
    return frame(lowering, scratch);
}

void final_words(machine::Function& f, const native::TargetFacts& facts, bool debug, Diagnostics& d) {
    Words(f, facts, debug, d).run();
    for (auto& block : f.blocks) {
        auto& code = block.instructions;
        for (std::size_t n = 1; n < code.size(); ++n) {
            auto& pop = code[n - 1];
            if (code[n].opcode == Opcode::Ret && pop.frame_effect &&
                pop.frame_effect->update == machine::FrameUpdate::AfterMemory) {
                pop.opcode = Opcode::PopRet;
                code[n].opcode = Opcode::None;
            }
        }
    }
}

} // namespace cross::riscv
