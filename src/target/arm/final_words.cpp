// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/machine.hpp"

#include "backend/native/word_selection.hpp"

#include <algorithm>

namespace cross::arm {
namespace {

using native::register_operand;
using native::immediate_operand;
using machine::Instruction;
using machine::Register;
machine::Operand imm(std::int64_t n) { return immediate_operand(static_cast<std::uint64_t>(n), true); }

class Words final : public native::WordSelector {
public:
    Words(machine::Function& f, bool debug, Diagnostics& diagnostics) : WordSelector(f, facts(), debug, diagnostics) {}
    unsigned next_label{};

private:
    void add(Register to, Register base, std::int64_t delta) {
        const auto amount = static_cast<unsigned>(delta < 0 ? -delta : delta);
        if (!amount && to != base) word(Op::Mov, {to}, {base}, {register_operand(base)});
        for (unsigned shift = 0; shift < 32; shift += 8) {
            auto part = amount & (255U << shift);
            if (!part) continue;
            word(delta < 0 ? Op::Sub : Op::Add, {to}, {base}, {register_operand(base), imm(part)});
            base = to;
        }
    }
    void frame_access(Instruction& i) {
        const auto index = i.may_store ? 1U : 0U;
        const auto* at = std::get_if<machine::StackSlotOperand>(&i.operands[index]);
        if (!at) return;
        using Kind = machine::StackSlotKind;
        const auto& slot = function_.stack_slots[at->slot.value];
        auto base = hard(function_.frame.has_frame_pointer && slot.kind != Kind::OutgoingArgument ? fp : sp);
        auto offset = static_cast<std::int64_t>(*slot.frame_offset) + at->offset;
        const auto& program = *function_.frame.program;
        if (program.target_stack_effects && slot.kind != Kind::IncomingArgument && slot.kind != Kind::OutgoingArgument) {
            const auto mask = program.body_alignment - 1;
            add(hard(ip), base, mask);
            base = hard(ip);
            for (unsigned shift = 0; shift < 32; shift += 8) {
                if (auto part = mask & (255U << shift))
                    word(Op::Bic, {base}, {base}, {register_operand(base), imm(part)});
            }
        }
        if (i.opcode == Op::StackAddress) {
            debug_anchor();
            add(i.defs[0], base, offset);
            keep_ = false;
            return;
        }
        if (!fits(opcode(i.opcode), offset)) {
            add(hard(ip), base, offset);
            base = hard(ip);
            offset = 0;
        }
        i.uses.push_back(base);
        i.operands[index] = register_operand(base);
        i.operands.push_back(imm(offset));
    }
    void copy(Instruction& i) override {
        i.kind = machine::InstructionKind::Target;
        if (i.defs.empty() || i.uses.empty()) {
            const bool load = !i.defs.empty();
            const auto data = load ? i.defs.front() : i.uses.front();
            i.opcode = floating(data.id) ? (load ? Op::Vldr : Op::Vstr) : access(load, (data.mode.bits + 7U) / 8);
            if (!load) i.operands.insert(i.operands.begin(), register_operand(data));
            frame_access(i);
        } else if (i.defs.front().id == i.uses.front().id) {
            debug_anchor();
            keep_ = false;
        } else {
            i.opcode = floating(i.defs.front().id) != floating(i.uses.front().id) ? Op::Vmov :
                       floating(i.defs.front().id) ? Op::Vcopy : Op::Mov;
            i.operands = {register_operand(i.uses.front())};
        }
    }
    void branch(Instruction& i, bool inverted) override {
        i.opcode = Op::Bcc;
        if (inverted) std::get<machine::ImmediateOperand>(i.operands[0]).value ^= 1;
    }
    void trap(Instruction& i) override { i.opcode = Op::Trap; }
    void reclaim_arguments(std::uint64_t n) override { add(hard(sp), hard(sp), -static_cast<std::int64_t>(n)); }
    void release_arguments(std::uint64_t n) override { add(hard(sp), hard(sp), static_cast<std::int64_t>(n)); }

    // At iteration k the partial remainder has at most k bits. The next
    // dividend bit therefore shifts in without overflow, including k=31.
    void divide(const Instruction& i) {
        const auto q = i.defs[0], r = i.defs[1], count = i.defs[2], d = i.uses[1], flags = hard(apsr);
        const auto label = imm(next_label++);
        const auto reg = register_operand;
        if (q != i.uses[0]) word(Op::Mov, {q}, {i.uses[0]}, {i.operands[0]});
        word(Op::Mov, {r}, {}, {imm(0)});
        word(Op::Mov, {count}, {}, {imm(32)});
        word(Op::Label, {}, {}, {label});
        word(Op::Adds, {q, flags}, {q}, {reg(q), reg(q)});
        word(Op::Adc, {r}, {r, flags}, {reg(r), reg(r)});
        word(Op::Cmp, {flags}, {r, d}, {reg(r), reg(d)});
        word(Op::SubCs, {r}, {r, d, flags}, {reg(r), reg(d)});
        word(Op::Adc, {q}, {q, flags}, {reg(q), imm(0)});
        word(Op::Subs, {count, flags}, {count}, {reg(count), imm(1)});
        word(Op::Bcc, {}, {flags}, {imm(Ne), label});
    }
    void select_target(Instruction& i) override {
        switch (opcode(i.opcode)) {
        case Op::Boolean: case Op::Select: {
            debug_anchor();
            const auto to = i.defs.front();
            const auto test = std::get<machine::ImmediateOperand>(i.operands.back()).value;
            for (unsigned n : {0U, 1U}) {
                if (i.opcode == Op::Boolean)
                    word(Op::MovCc, {to}, {hard(apsr), to}, {imm(1 - n), immediate_operand(test ^ n)});
                else if (i.uses[n].id != to.id)
                    word(floating(to.id) ? Op::Vselect : Op::MovCc, {to}, {hard(apsr), to, i.uses[n]}, {i.operands[n], immediate_operand(test ^ n)});
            }
            keep_ = false;
            return;
        }
        case Op::Divide: debug_anchor(); divide(i); keep_ = false; return;
        case Op::ReadSp: case Op::StackSave:
            i.opcode = Op::Mov;
            i.uses = {hard(sp)};
            i.operands = {register_operand(hard(sp))};
            return;
        case Op::StackRestore:
            i.opcode = Op::Mov;
            i.defs = {hard(sp)};
            return;
        case Op::Allocate: diagnostics_.error(i.location, "ARM dynamic stack space is unsupported"); return;
        case Op::Builtin:
            for (auto tie : i.ties) {
                const auto dst = i.defs[tie.definition], src = i.uses[tie.use];
                if (dst.id != src.id) word(Op::Mov, {dst}, {src}, {register_operand(src)});
            }
            return;
        default:
            if (memory(opcode(i.opcode)) || i.opcode == Op::StackAddress) frame_access(i);
        }
    }
};

// PC points two words ahead. Each use bounds where the first word of
// its pool may go, taking the entry's position within that pool into account.
void place_literals(machine::Function& f, unsigned label, bool blx) {
    std::vector<machine::Block*> blocks(f.blocks.size());
    for (auto& block : f.blocks) blocks[block.id.value] = &block;
    std::int64_t here = 0, deadline = INT64_MAX;
    struct Entry { machine::Operand value; unsigned id; };
    std::vector<Entry> pool;
    for (auto id : f.layout) {
        auto& block = *blocks[id.value];
        std::vector<Instruction> words;
        words.reserve(block.instructions.size());
        for (auto& i : block.instructions) {
            const auto insert = [&](Op op, std::initializer_list<machine::Operand> operands) -> Instruction& {
                auto& w = words.emplace_back();
                w.opcode = op;
                w.operands = operands;
                w.location = i.location;
                w.debug_continuation = true;
                return w;
            };
            const bool call = i.opcode == Op::Blx && !blx;
            const int width = call ? 8 : facts().emits_word(i) ? 4 : 0;
            const bool last = id == f.layout.back() && &i == &block.instructions.back();
            if (!pool.empty() && (here + width + 4 > deadline || last)) {
                const auto resume = imm(label++);
                insert(Op::B, {resume});
                here += 4;
                for (const auto& e : pool) {
                    insert(Op::PoolWord, {imm(e.id), e.value});
                    here += 4;
                }
                insert(Op::Label, {resume});
                pool.clear();
                deadline = INT64_MAX;
            }
            if (i.opcode == Op::Literal) {
                auto at = std::ranges::find(pool, i.operands[0], &Entry::value);
                if (at == pool.end()) {
                    pool.push_back({i.operands[0], label++});
                    at = pool.end() - 1;
                }
                deadline = std::min(deadline, here + 8 + 4095 - 4 * (at - pool.begin()));
                i.operands = {imm(at->id)};
            }
            if (call) {
                auto& set = insert(Op::Mov, {register_operand(hard(pc))});
                set.defs = {hard(lr)};
                set.uses = {hard(pc)};
            }
            words.push_back(std::move(i));
            here += width;
        }
        block.instructions.swap(words);
    }
}

} // namespace

void final_words(machine::Function& f, const Subtarget& cpu, bool debug, Diagnostics& diagnostics) {
    Words words(f, debug, diagnostics);
    words.run();
    place_literals(f, words.next_label, cpu.has_feature("v5te"));
}

} // namespace cross::arm
