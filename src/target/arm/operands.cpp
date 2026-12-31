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
    std::vector<Instruction*> defs;
    std::vector<unsigned> uses;
    const Encoding encoding;
    const bool extend, fields, dsp;

    Instruction* source(Register r) const {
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
            auto* bits = source(i.uses[1 - n]);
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
                if (shift && shift->opcode == Op::Lsl && immediate(*shift) == start) {
                    x = shift->uses[0];
                } else if (masked && uses[i.uses[1 - n].id] == 1) {
                    // A field in its place moves down where BFI reads it.
                    auto down = start;
                    if (shift && shift->opcode == Op::Lsr && immediate(*shift).value_or(32) + start < 32) {
                        down += *immediate(*shift);
                        x = shift->uses[0];
                    }
                    replace(*bits, Op::Lsr, x);
                    bits->operands.push_back(immediate_operand(down));
                    x = i.uses[1 - n];
                } else continue;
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
    struct Field {
        Register from;
        unsigned start, width;
        bool sign;
    };
    // The bits that an extension or an extract with no other reader keeps.
    std::optional<Field> field(Register r) const {
        const auto* i = source(r);
        if (!i || uses[r.id] != 1) return {};
        const bool sign = i->opcode == Op::Sxtb || i->opcode == Op::Sxth || i->opcode == Op::Sbfx;
        const bool byte = i->opcode == Op::Sxtb || i->opcode == Op::Uxtb, half = i->opcode == Op::Sxth || i->opcode == Op::Uxth;
        if (!byte && !half && i->opcode != Op::Sbfx && i->opcode != Op::Ubfx) return {};
        const auto at = [&](unsigned n) {
            return static_cast<unsigned>(std::get<machine::ImmediateOperand>(i->operands[n]).value);
        };
        const unsigned start = i->operands.size() > 1 ? at(1) : 0, width = byte ? 8 : half ? 16 : at(2);
        return start + width <= 32 ? std::optional(Field{i->uses[0], start, width, sign}) : std::nullopt;
    }
    // The width that an extension or an extending load gave a value.
    std::optional<std::pair<unsigned, bool>> extent(Register r) const {
        const auto* i = source(r);
        if (!i) return {};
        for (const bool sign : {false, true})
            for (unsigned bytes : {1U, 2U})
                if (i->opcode == access(true, bytes, sign) ||
                    i->opcode == (sign ? (bytes == 1 ? Op::Sxtb : Op::Sxth) : bytes == 1 ? Op::Uxtb : Op::Uxth))
                    return std::pair{8 * bytes, sign};
        return {};
    }
    bool extract(Instruction& i) const {
        if (!extend || i.uses.empty()) return false;
        const auto* src = source(i.uses[0]);
        const auto m = mask(i);
        unsigned width, start = 0;
        bool sign = i.opcode == Op::Asr || i.opcode == Op::Sxtb || i.opcode == Op::Sxth, shift = false;
        const bool extension = m || i.opcode == Op::Sxtb || i.opcode == Op::Sxth;
        if (extension) {
            if (m && (!*m || (*m & (*m + 1)))) return false;
            width = m ? static_cast<unsigned>(std::countr_one(*m)) : i.opcode == Op::Sxtb ? 8 : 16;
            if (src && (src->opcode == Op::Lsr || src->opcode == Op::Asr) && immediate(*src))
                start = *immediate(*src);
            if (start >= 32 || width > 32 - start) return false;
        } else if ((i.opcode == Op::Lsr || sign) && immediate(i) && src && src->opcode == Op::Lsl &&
                   immediate(*src) && *immediate(i) >= *immediate(*src) && *immediate(i) < 32) {
            width = 32 - *immediate(i);
            start = *immediate(i) - *immediate(*src);
        } else if ((i.opcode == Op::Lsr || sign) && immediate(i) && *immediate(i) && *immediate(i) < 32 &&
                   field(i.uses[0])) {
            shift = true;
            start = *immediate(i);
            width = 32 - start;
        } else return false;
        auto x = !shift && (start || i.opcode == Op::Lsr || i.opcode == Op::Asr) ? src->uses[0] : i.uses[0];
        const auto named = [&] {
            return sign ? (width == 8 ? Op::Sxtb : Op::Sxth) : (width == 8 ? Op::Uxtb : Op::Uxth);
        };
        const auto copy = [&] {
            i.kind = machine::InstructionKind::Copy;
            i.opcode = {};
            i.uses.resize(1);
            i.operands.clear();
            return true;
        };
        if ((width == 8 || width == 16) && !start && src &&
            (src->opcode == access(true, width / 8, sign) || src->opcode == named() || src->opcode == Op::Boolean))
            return copy();
        // Part of a field, or its upper bits and what extends them.
        const auto inner = field(x);
        const bool within = inner && start + width <= inner->width;
        if (inner && uses[i.uses[0].id] == 1 && start < inner->width && (within || sign || !inner->sign)) {
            if (!within) {
                width = inner->width - start;
                sign = inner->sign;
            }
            start += inner->start;
            x = inner->from;
        } else if (shift) {
            return false;
        } else if (const auto from = extension && start ? extent(x) : std::nullopt;
                   from && (from->second ? sign && src->opcode == Op::Asr && from->first <= start + width
                                         : from->first <= start + width - sign)) {
            // The shift of an extended value is one itself.
            return copy();
        }
        if ((width == 8 || width == 16) && start % 8 == 0) {
            const auto op = named();
            if (i.opcode == op && !start && x == i.uses[0]) return false;
            replace(i, op, x);
            if (start) i.operands.push_back(immediate_operand(start));
        } else if (!start && m && i.uses.size() == 1 && *m >> width == 0) {
            if (x == i.uses[0]) return false;
            i.uses[0] = x;
            i.operands[0] = register_operand(x);
        } else {
            if (!fields) return false;
            replace(i, sign ? Op::Sbfx : Op::Ubfx, x);
            i.operands.push_back(immediate_operand(start));
            i.operands.push_back(immediate_operand(width));
        }
        return true;
    }
    bool add_extended(Instruction& i) const {
        if (!dsp || i.opcode != Op::Add || i.uses.size() != 2) return false;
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

    // VMLA and VMLS round the product before accumulating it, even
    // on VFPv4. VNMLS subtracts the accumulator from the product.
    bool accumulate(Instruction& i, bool speed) const {
        if (i.opcode != Op::Vadd && i.opcode != Op::Vsub) return false;
        for (unsigned n : {1U, 0U}) {
            if (!speed && !n && i.opcode == Op::Vsub) break;
            const auto x = i.uses[n];
            const auto* mul = source(x);
            if (!mul || mul->opcode != Op::Vmul || uses[x.id] != 1) continue;
            const auto acc = i.uses[1 - n];
            i.opcode = i.opcode == Op::Vadd ? Op::Vmla : n ? Op::Vmls : Op::Vnmls;
            i.uses = {acc, mul->uses[0], mul->uses[1]};
            i.operands = {register_operand(acc), mul->operands[0], mul->operands[1]};
            i.ties = {{0, 0}};
            return true;
        }
        return false;
    }

    // Byte and halfword stores discard the high bits themselves. A
    // rotated extension also selects a lane and must be retained.
    bool narrow_store(Instruction& i) const {
        if (i.opcode != Op::Strb && i.opcode != Op::Strh) return false;
        const auto* src = source(i.uses[0]);
        if (!src || uses[i.uses[0].id] != 1 || src->operands.size() != 1 ||
            src->uses.size() != 1 || !virt(src->uses[0])) return false;
        if (src->opcode != Op::Uxth && src->opcode != Op::Sxth &&
            (i.opcode != Op::Strb || (src->opcode != Op::Uxtb && src->opcode != Op::Sxtb))) return false;
        i.uses[0] = src->uses[0];
        i.operands[0] = register_operand(i.uses[0]);
        return true;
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
          extend(cpu.has_feature("v6")), fields(Encoding::v7(cpu)), dsp(Encoding::dsp(cpu)) {
        for (const auto& b : f.blocks) for (const auto& i : b.instructions)
            for (auto r : i.uses) if (virt(r)) ++uses[r.id];
    }
    bool run(machine::Block& b, bool speed, bool products) {
        bool changed = false;
        // Match both masks before changing either to an extraction.
        for (auto& i : b.instructions) {
            if (i.defs.size() == 1 && virt(i.defs[0])) defs[i.defs[0].id] = &i;
            if (i.kind == machine::InstructionKind::Target && insert(i)) changed = true;
        }
        for (auto& i : b.instructions) {
            if (i.kind != machine::InstructionKind::Target) continue;
            if ((products && accumulate(i, speed)) || (speed && narrow_store(i)) ||
                extract(i) || add_extended(i) || data(i)) changed = true;
        }
        if (b.instructions.size() >= 2 && b.instructions.back().kind == machine::InstructionKind::ConditionalBranch &&
            std::get<machine::ImmediateOperand>(b.instructions.back().operands[0]).value <= Ne)
            changed |= equality(b.instructions[b.instructions.size() - 2]);
        for (const auto& i : b.instructions)
            if (i.defs.size() == 1 && virt(i.defs[0])) defs[i.defs[0].id] = nullptr;
        return changed;
    }
};

// Describe the register restrictions once, both before coloring and
// when choosing the flag effect of the final physical instruction.
enum class Tie { None, Left, Either, Multiply };
struct Narrow {
    Op flags = Op::None;
    Tie tie = Tie::None;
};

std::optional<Narrow> narrow(const Instruction& i) {
    const auto op = opcode(i.opcode);
    const auto imm = immediate(i);
    const auto count = i.operands.size();
    if (op >= Op::Ldr && op <= Op::Strh) {
        const unsigned base = i.may_store ? 1 : 0;
        if (count == base + 1 && std::holds_alternative<machine::StackSlotOperand>(i.operands[base]))
            return Narrow{};
        if (count != base + 2) return {};
        if (!imm) return Narrow{}; // Unscaled register index.
        if (op == Op::Ldrsh || op == Op::Ldrsb) return {};
        const unsigned bytes = op == Op::Ldr || op == Op::Str ? 4 : op == Op::Ldrh || op == Op::Strh ? 2 : 1;
        if (*imm % bytes == 0 && *imm < 32 * bytes) return Narrow{};
        return {};
    }
    switch (op) {
    case Op::Select: case Op::Boolean: case Op::Literal: case Op::Rev: case Op::Rev16:
        return Narrow{};
    case Op::Uxtb: case Op::Uxth: case Op::Sxtb: case Op::Sxth:
        if (count == 1) return Narrow{};
        break;
    case Op::Cmp:
        if (count == 2 && imm && *imm < 256) return Narrow{};
        break;
    case Op::Tst: case Op::Cmn:
        if (count == 2 && !imm) return Narrow{};
        break;
    case Op::Mov: case Op::Movs:
        if (count == 1 && imm && *imm < 256) return Narrow{Op::Movs};
        if (count == 3 && imm && std::get<machine::ImmediateOperand>(i.operands[1]).value != static_cast<unsigned>(Op::Ror))
            return Narrow{Op::Movs};
        break;
    case Op::Mvn:
        if (count == 1 && !imm) return Narrow{Op::Mvns};
        break;
    case Op::Rsb: case Op::Rsbs:
        if (count == 2 && imm == 0) return Narrow{Op::Rsbs};
        break;
    case Op::Add: case Op::Adds: case Op::Sub: case Op::Subs:
        if (count == 2 && (!imm || *imm < 256))
            return Narrow{op == Op::Add || op == Op::Adds ? Op::Adds : Op::Subs,
                          imm && *imm >= 8 ? Tie::Left : Tie::None};
        break;
    case Op::Lsl: case Op::Lsr: case Op::Asr:
        return Narrow{op == Op::Lsl ? Op::Lsls : op == Op::Lsr ? Op::Lsrs : Op::Asrs, imm ? Tie::None : Tie::Left};
    default:
        if (count != 2 || imm) break;
        switch (op) {
        case Op::Adc: return Narrow{Op::Adcs, Tie::Either};
        case Op::Sbc: return Narrow{Op::Sbcs, Tie::Left};
        case Op::Ror: return Narrow{Op::Rors, Tie::Left};
        case Op::And: case Op::Ands: return Narrow{Op::Ands, Tie::Either};
        case Op::Orr: case Op::Orrs: return Narrow{Op::Orrs, Tie::Either};
        case Op::Eor: case Op::Eors: return Narrow{Op::Eors, Tie::Either};
        case Op::Bic: return Narrow{Op::Bics, Tie::Left};
        case Op::Mul: return Narrow{Op::Muls, Tie::Multiply};
        default: break;
        }
    }
    return {};
}

bool low_operands(const Instruction& i) {
    const auto low = [](Register r) { return virt(r) || r.id < 8 || r.id == apsr; };
    return std::ranges::all_of(i.defs, low) && std::ranges::all_of(i.uses, low);
}

void shorten(Instruction& i, bool live) {
    auto form = narrow(i);
    if (!form || form->flags == Op::None || i.defs.empty()) return;
    const auto dest = i.defs.front();
    const auto exchange = [&] {
        std::swap(i.operands[0], i.operands[1]);
        std::swap(i.uses[0], i.uses[1]);
    };
    // The high-register ADD preserves flags even outside IT.
    if (i.opcode == Op::Add && !immediate(i)) {
        if (i.uses[0] == dest) return;
        if (i.uses[1] == dest) {
            exchange();
            return;
        }
    }
    if (form->tie != Tie::None) {
        const unsigned at = form->tie == Tie::Multiply ? 1 : 0;
        if (i.uses[at] != dest) {
            if (form->tie == Tie::Left || i.uses[1 - at] != dest) return;
            exchange();
        }
    }
    if (live || predicate_condition(i) || !low_operands(i) || i.opcode == form->flags) return;
    i.opcode = form->flags;
    i.defs.push_back(hard(apsr));
}

} // namespace

std::optional<Op> flag_setting(const Instruction& i, Encoding encoding) {
    const auto imm = i.operands.size() == 2 ? immediate(i) : std::nullopt;
    switch (opcode(i.opcode)) {
    // ADDW and SUBW have no flag-setting form.
    case Op::Add: return !imm || encoding.modified(*imm) ? std::optional{Op::Adds} : std::nullopt;
    case Op::Sub: return !imm || encoding.modified(*imm) ? std::optional{Op::Subs} : std::nullopt;
    case Op::Rsb: return Op::Rsbs;
    case Op::Adc: return Op::Adcs;
    case Op::Sbc: return Op::Sbcs;
    case Op::And: return Op::Ands;
    case Op::Orr: return Op::Orrs;
    case Op::Eor: return Op::Eors;
    case Op::Bic: return Op::Bics;
    case Op::Mov: return Op::Movs;
    case Op::Mvn: return Op::Mvns;
    case Op::Lsl: return Op::Lsls;
    case Op::Lsr: return Op::Lsrs;
    case Op::Asr: return Op::Asrs;
    case Op::Ror: return Op::Rors;
    default: return std::nullopt;
    }
}

void prefer_narrow(native::AllocationPolicy& policy, const machine::Function& f, OptimizationGoal goal) {
    std::vector<unsigned> bytes(f.virtual_registers.size());
    const bool compact = goal == OptimizationGoal::Size || goal == OptimizationGoal::MinimumSize;
    for (const auto& b : f.blocks) {
        bool live = false;
        for (auto it = b.instructions.rbegin(); it != b.instructions.rend(); ++it) {
            const auto& i = *it;
            const auto form = narrow(i);
            const bool keep = live && std::ranges::find(i.defs, hard(apsr)) == i.defs.end();
            live = keep || std::ranges::find(i.uses, hard(apsr)) != i.uses.end();
            if (!form || !low_operands(i)) continue;
            if (compact) {
                // The short form must not destroy a live carry. A
                // register MOV under IT already admits high registers.
                if ((keep && form->flags != Op::None) || i.opcode == Op::Select) continue;
                if (i.opcode == Op::Literal && immediate(i).value_or(UINT32_MAX) <= 65535) continue;
            }
            const auto charge = compact && i.opcode == Op::Boolean ? 4U : 2U;
            for (auto r : i.defs) if (virt(r)) bytes[r.id] += charge;
            for (auto r : i.uses) if (virt(r)) bytes[r.id] += charge;
        }
    }
    policy.encoding_cost = [compact, bytes = std::move(bytes)](std::uint32_t id, native::RegisterCandidate color) {
        if (color.first < 8 || color.first >= pc) return 0U;
        // Spill rewriting introduces fresh ranges after this scan.
        // Their SP-relative word transfer can also lose a halfword.
        return id < bytes.size() ? bytes[id] : compact ? 2U : 0U;
    };
    policy.preferred_uses = [compact, cursor = std::move(policy.preferred_uses)](const Instruction& i) -> std::vector<std::size_t> {
        if (compact && i.opcode == Op::Select) return {0, 1};
        if (i.opcode == Op::Vmla || i.opcode == Op::Vmls) return {0};
        if (auto form = narrow(i); form && form->tie != Tie::None && low_operands(i)) {
            if (form->tie == Tie::Left) return {0};
            return {0, 1};
        }
        return cursor(i);
    };
    if (!compact) return;
    policy.copy_move_bytes = [&f](std::uint32_t id) {
        return id < f.virtual_register_classes.size() &&
               f.virtual_register_classes[id] == machine::VirtualRegisterClass::Integer ? 2U : 0U;
    };
    policy.save_cost = [](const native::DenseSet& saves, std::uint16_t unit) {
        if (unit >= pc) return 1U;
        // A new list needs PUSH and POP. Later saves only cost bytes
        // when a high register forces both lists to grow.
        bool any = false;
        for (unsigned r = 4; r < sp; ++r) {
            if (!saves.contains(r)) continue;
            if (r >= 8) return 0U;
            any = true;
        }
        return (any ? 0U : 4U) + (unit >= 8 && unit != lr ? 4U : 0U);
    };
}

void narrow_words(machine::Function& f) {
    // Predication can carry flags through a fallthrough block boundary.
    // Walk the final layout, ignoring zero-width debug records. A
    // conditional definition still needs the old flags on its other path.
    bool live = false;
    for (auto at = f.layout.rbegin(); at != f.layout.rend(); ++at) {
        auto& code = f.blocks[at->value].instructions;
        for (auto it = code.rbegin(); it != code.rend(); ++it) {
            auto& i = *it;
            if (!facts().emits_word(i)) continue;
            shorten(i, live);
            if (std::ranges::find(i.defs, hard(apsr)) != i.defs.end()) live = false;
            if (std::ranges::find(i.uses, hard(apsr)) != i.uses.end()) live = true;
        }
    }
}

bool fold_operands(machine::Function& f, const Subtarget& cpu, bool speed, bool products) {
    Operands forms(f, cpu);
    bool changed = false;
    for (auto& block : f.blocks) changed |= forms.run(block, speed, products);
    return changed;
}

} // namespace cross::arm
