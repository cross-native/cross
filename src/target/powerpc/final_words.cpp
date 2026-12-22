// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/powerpc/final_words.hpp"

#include "backend/native/word_selection.hpp"
#include "target/powerpc/frame.hpp"

namespace cross::powerpc {
namespace {

using native::register_operand;
machine::Operand imm(std::int64_t n) { return native::immediate_operand(static_cast<std::uint64_t>(n), true); }

class Words final : public native::WordSelector {
public:
    using WordSelector::WordSelector;

private:
    void materialize(Register to, std::int32_t value) {
        if (fits(value)) {
            word(Opcode::Li, {to}, {}, {imm(value)});
        } else {
            word(Opcode::Lis, {to}, {}, {imm(value >> 16)});
            if (value & 65535)
                word(Opcode::Ori, {to}, {to}, {register_operand(to), imm(value & 65535)});
        }
    }

    void frame_access(Instruction& i) {
        const auto* at = std::get_if<machine::StackSlotOperand>(&i.operands.back());
        if (!at) return;
        const auto& slot = function_.stack_slots[at->slot.value];
        auto base = hard(slot_base(function_, slot));
        auto offset = static_cast<std::int64_t>(*slot.frame_offset) + at->offset;
        if (!fits(offset)) {
            const auto scratch = hard(frame_scratch);
            word(Opcode::Addis, {scratch}, {base},
                 {register_operand(base), imm(static_cast<std::int16_t>((offset + 32768) >> 16))});
            offset = static_cast<std::int16_t>(offset);
            base = scratch;
        }
        i.uses.push_back(base);
        i.operands.back() = register_operand(base);
        i.operands.push_back(imm(offset));
    }

    void copy(Instruction& i) override {
        i.kind = machine::InstructionKind::Target;
        if (i.defs.empty() || i.uses.empty()) {
            const bool load = !i.defs.empty();
            const auto value = load ? i.defs.front() : i.uses.front();
            i.opcode = access(load, floating(value.id), (value.mode.bits + 7) / 8);
            if (!load) i.operands.insert(i.operands.begin(), register_operand(value));
            frame_access(i);
            return;
        }
        const auto to = i.defs.front(), from = i.uses.front();
        if (to.id == from.id) {
            debug_anchor();
            keep_ = false;
            return;
        }
        i.opcode = from.id == link_register ? Opcode::Mflr : floating(to.id) ? Opcode::Fmr : Opcode::Mr;
        i.operands = {register_operand(from)};
    }

    void branch(Instruction& i, bool inverted) override {
        i.opcode = Opcode::Bc;
        if (inverted) std::get<machine::ImmediateOperand>(i.operands[0]).value ^= 4;
    }
    void trap(Instruction& i) override { i.opcode = Opcode::Trap; }
    void adjust(std::int64_t delta) {
        const auto sp = hard(stack_pointer);
        while (delta) {
            const auto step = std::clamp<std::int64_t>(delta, -32768, 32752);
            word(Opcode::Addi, {sp}, {sp}, {register_operand(sp), imm(step)});
            delta -= step;
        }
    }
    void reclaim_arguments(std::uint64_t bytes) override { adjust(-static_cast<std::int64_t>(bytes)); }
    void release_arguments(std::uint64_t bytes) override { adjust(static_cast<std::int64_t>(bytes)); }

    void select_target(Instruction& i) override {
        const auto op = decode_opcode(i.opcode);
        switch (op) {
        case Opcode::MovImmediate:
            debug_anchor();
            materialize(i.defs[0], static_cast<std::int32_t>(std::get<machine::ImmediateOperand>(i.operands[0]).value));
            keep_ = false;
            return;
        case Opcode::StackAddress:
            i.opcode = Opcode::Addi;
            frame_access(i);
            return;
        case Opcode::ReadStackPointer:
            i.opcode = Opcode::Mr;
            i.uses = {hard(stack_pointer)};
            i.operands = {register_operand(i.uses.front())};
            return;
        case Opcode::Builtin:
        case Opcode::PatchLoad:
        case Opcode::StackRestore:
        case Opcode::StackAllocate:
        case Opcode::StackSave:
            diagnostics_.error(i.location, "unsupported PowerPC instruction: " + std::string(opcode_name(i.opcode)));
            return;
        default:
            if (memory(op)) frame_access(i);
        }
    }
};

} // namespace

void select_final_words(machine::Function& function, bool debug, Diagnostics& diagnostics) {
    Words(function, target_facts(), debug, diagnostics).run();
}

} // namespace cross::powerpc
