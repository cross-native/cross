// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "target/arm/machine.hpp"

#include <algorithm>
#include <bit>

namespace cross::arm {
namespace {

using machine::Instruction;
using machine::Register;
using native::immediate_operand;
using native::register_operand;

bool virt(Register r) { return r.kind == machine::RegisterKind::Virtual; }

std::optional<unsigned> immediate(const Instruction& i) {
    if (i.operands.empty()) return {};
    if (const auto* n = std::get_if<machine::ImmediateOperand>(&i.operands.back()))
        return static_cast<unsigned>(n->value);
    return {};
}

class Operands {
    std::vector<const Instruction*> defs;
    std::vector<unsigned> uses;
    const Encoding encoding;
    const bool extend, fields;

    const Instruction* source(Register r) const {
        return virt(r) ? defs[r.id] : nullptr;
    }
    std::optional<unsigned> constant(Register r) const {
        const auto* i = source(r);
        if (!i || !i->uses.empty()) return {};
        if (i->opcode == Op::Mov || i->opcode == Op::Literal) return immediate(*i);
        if (i->opcode == Op::Mvn) return ~*immediate(*i);
        return {};
    }
    // An AND with a low-bit mask may have become BIC or a zero extension.
    std::optional<unsigned> mask(const Instruction& i) const {
        if (i.opcode == Op::Uxtb) return 255;
        if (i.opcode == Op::Uxth) return 65535;
        if (i.opcode == Op::Bic && i.uses.size() == 1) return ~*immediate(i);
        if (i.opcode != Op::And) return {};
        return i.uses.size() == 1 ? immediate(i) : constant(i.uses[1]);
    }
    static void replace(Instruction& i, Op op, Register x) {
        i.opcode = op;
        i.operands = {register_operand(x)};
        i.uses = {x};
    }
    bool insert(Instruction& i) const {
        if (!fields || i.opcode != Op::Orr || i.uses.size() != 2) return false;
        for (unsigned n : {0U, 1U}) {
            const auto* clear = source(i.uses[n]);
            const auto* bits = source(i.uses[1 - n]);
            if (!clear || !bits) continue;
            const auto kept = mask(*clear);
            if (!kept || *kept == ~0U) continue;
            const auto start = static_cast<unsigned>(std::countr_zero(~*kept));
            const unsigned low = ~*kept >> start;
            if ((low & (low + 1)) != 0) continue;
            // The mask on the new bits can be on either side of the shift.
            auto x = i.uses[1 - n];
            const bool masked = mask(*bits) == ~*kept;
            if (masked) x = bits->uses[0];
            if (start) {
                const auto* shift = source(x);
                if (!shift || shift->opcode != Op::Lsl || immediate(*shift) != start) continue;
                x = shift->uses[0];
            }
            if (!masked && (low << start) != (~0U << start)) {
                const auto* part = source(x);
                if (!part || mask(*part) != low) continue;
                x = part->uses[0];
            }
            const auto base = clear->uses[0];
            i.opcode = Op::Bfi;
            i.uses = {base, x};
            const auto width = static_cast<unsigned>(std::popcount(low));
            i.operands = {register_operand(x), immediate_operand(start), immediate_operand(width)};
            // The preserved bits may come from a narrower register view.
            i.allocation_operands.push_back({{0, 0}, machine::AllocationOperand::Kind::Prefer, {}});
            return true;
        }
        return false;
    }
    bool extract(Instruction& i) const {
        if (!extend || i.uses.empty()) return false;
        const auto* src = source(i.uses[0]);
        const auto m = mask(i);
        unsigned width, start = 0;
        const bool sign = i.opcode == Op::Asr || i.opcode == Op::Sxtb || i.opcode == Op::Sxth;
        if (m || i.opcode == Op::Sxtb || i.opcode == Op::Sxth) {
            if (m && (!*m || (*m & (*m + 1)))) return false;
            width = m ? static_cast<unsigned>(std::countr_one(*m)) : i.opcode == Op::Sxtb ? 8 : 16;
            if (src && (src->opcode == Op::Lsr || src->opcode == Op::Asr) && immediate(*src))
                start = *immediate(*src);
            if (start >= 32 || width > 32 - start) return false;
        } else if ((i.opcode == Op::Lsr || sign) && immediate(i) && src && src->opcode == Op::Lsl &&
                   immediate(*src) && *immediate(i) >= *immediate(*src) && *immediate(i) < 32) {
            width = 32 - *immediate(i);
            start = *immediate(i) - *immediate(*src);
        } else return false;
        const auto x = start || i.opcode == Op::Lsr || i.opcode == Op::Asr ? src->uses[0] : i.uses[0];
        if ((width == 8 || width == 16) && start % 8 == 0) {
            const auto op = sign ? (width == 8 ? Op::Sxtb : Op::Sxth) : (width == 8 ? Op::Uxtb : Op::Uxth);
            const auto load = access(true, width / 8, sign);
            if (!start && src && (src->opcode == load || src->opcode == op || src->opcode == Op::Boolean)) {
                i.kind = machine::InstructionKind::Copy;
                i.opcode = {};
                i.uses = {x};
                i.operands.clear();
                return true;
            }
            if (i.opcode == op && !start) return false;
            replace(i, op, x);
            if (start) i.operands.push_back(immediate_operand(start));
        } else {
            if (!fields || (!start && m && i.uses.size() == 1)) return false;
            replace(i, sign ? Op::Sbfx : Op::Ubfx, x);
            i.operands.push_back(immediate_operand(start));
            i.operands.push_back(immediate_operand(width));
        }
        return true;
    }
    bool add_extended(Instruction& i) const {
        if (!extend || i.opcode != Op::Add || i.uses.size() != 2) return false;
        for (unsigned n : {0U, 1U}) {
            const auto* src = source(i.uses[n]);
            if (!src || (src->opcode != Op::Uxtb && src->opcode != Op::Uxth)) continue;
            const auto a = i.uses[1 - n];
            i.opcode = src->opcode == Op::Uxtb ? Op::Uxtab : Op::Uxtah;
            i.uses = {a, src->uses[0]};
            i.operands = src->operands;
            i.operands.insert(i.operands.begin(), register_operand(a));
            return true;
        }
        return false;
    }

    bool equality(Instruction& i) const {
        const bool zero = (i.opcode == Op::Cmp && immediate(i) == 0) ||
                          (i.opcode == Op::Tst && i.uses[0] == i.uses[1]);
        if (!zero) return false;
        const auto x = i.uses[0];
        const auto* bits = source(x);
        if (!bits || bits->opcode != Op::Eor || x.mode.bits != 32 || uses[x.id] != i.uses.size()) return false;
        i.opcode = Op::Teq;
        i.operands = bits->operands;
        i.uses = bits->uses;
        return true;
    }

    bool data(Instruction& i) const {
        const auto op = opcode(i.opcode);
        const bool unary = op == Op::Mvn || op == Op::Mov;
        const bool commute = op == Op::Add || op == Op::Adds || op == Op::Adc ||
                             op == Op::And || op == Op::Orr || op == Op::Eor || op == Op::Teq ||
                             op == Op::Cmn || op == Op::Tst;
        const auto reverse = op == Op::Sub ? Op::Rsb : op == Op::Rsb ? Op::Sub :
                             op == Op::Subs ? Op::Rsbs : op == Op::Sbc && encoding.reverse_carry() ? Op::Rsc : Op::None;
        if (!unary && !commute && reverse == Op::None && op != Op::Bic && op != Op::Cmp && op != Op::CmpEq)
            return false;
        if (i.operands.size() != (unary ? 1U : 2U)) return false;
        if (op == Op::Sub && i.uses.size() == 2) {
            if (auto n = constant(i.uses[0]); n && encoding.modified(*n)) {
                replace(i, Op::Rsb, i.uses[1]);
                i.operands.push_back(immediate_operand(*n));
                return true;
            }
        }
        if (immediate(i)) return false;
        // Operand2 alone can be shifted. Try the right side first, then
        // exchange the inputs, reversing subtraction including its carry.
        const unsigned last = commute || reverse != Op::None ? 1 : 0;
        for (unsigned side = 0; side <= last; ++side) {
            const unsigned n = unary ? 0U : 1 - side;
            const auto x = i.uses[n];
            const auto* s = source(x);
            if (!s || uses[x.id] != 1) continue;
            if (op == Op::And && s->opcode == Op::Mvn && !s->uses.empty()) {
                const auto a = i.uses[1 - n];
                i.opcode = Op::Bic;
                i.uses = s->uses;
                i.uses.insert(i.uses.begin(), a);
                i.operands = s->operands;
                i.operands.insert(i.operands.begin(), register_operand(a));
                return true;
            }
            const auto shift = opcode(s->opcode);
            if (shift < Op::Lsl || shift > Op::Ror || !encoding.shift_operand(s->uses.size() == 2)) continue;
            if (side) {
                if (reverse != Op::None) i.opcode = reverse;
                std::swap(i.uses[0], i.uses[1]);
                std::swap(i.operands[0], i.operands[1]);
            }
            const unsigned at = unary ? 0U : 1U;
            i.uses[at] = s->uses[0];
            if (s->uses.size() == 2) i.uses.insert(i.uses.begin() + at + 1, s->uses[1]);
            i.operands[at] = s->operands[0];
            i.operands.push_back(immediate_operand(static_cast<unsigned>(shift)));
            i.operands.push_back(s->operands[1]);
            return true;
        }
        return false;
    }

public:
    Operands(const machine::Function& f, const Subtarget& cpu)
        : defs(f.virtual_registers.size()), uses(defs.size()), encoding(cpu),
          extend(cpu.has_feature("v6")), fields(cpu.has_feature("v7-a")) {
        for (const auto& b : f.blocks) for (const auto& i : b.instructions)
            for (auto r : i.uses) if (virt(r)) ++uses[r.id];
    }
    bool run(machine::Block& b) {
        bool changed = false;
        // Match both masks before changing either to an extraction.
        for (auto& i : b.instructions) {
            if (i.defs.size() == 1 && virt(i.defs[0])) defs[i.defs[0].id] = &i;
            if (i.kind == machine::InstructionKind::Target && insert(i)) changed = true;
        }
        for (auto& i : b.instructions) {
            if (i.kind != machine::InstructionKind::Target) continue;
            if (extract(i) || add_extended(i) || data(i)) changed = true;
        }
        if (b.instructions.size() >= 2 && b.instructions.back().kind == machine::InstructionKind::ConditionalBranch &&
            std::get<machine::ImmediateOperand>(b.instructions.back().operands[0]).value <= Ne)
            changed |= equality(b.instructions[b.instructions.size() - 2]);
        for (const auto& i : b.instructions)
            if (i.defs.size() == 1 && virt(i.defs[0])) defs[i.defs[0].id] = nullptr;
        return changed;
    }
};

} // namespace

bool fold_operands(machine::Function& f, const Subtarget& cpu) {
    Operands forms(f, cpu);
    bool changed = false;
    for (auto& block : f.blocks) changed |= forms.run(block);
    return changed;
}

} // namespace cross::arm
