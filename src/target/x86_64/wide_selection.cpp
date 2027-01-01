// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/final_words.hpp"
#include "target/x86_64/floating_forms.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/simd_selection.hpp"

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <utility>

namespace cross::x86_64 {

void SimdSelection::wide_form(Op opcode, std::initializer_list<Operand> sources,
               std::optional<Operand> destination, bool destructive) {
    auto& inst = form(opcode, sources, destination, destructive);
    if (destructive && destination && std::holds_alternative<machine::StackSlotOperand>(*destination))
        inst.may_load = true;
    switch (opcode) {
    case Op::SimdMovb: case Op::SimdMovw: case Op::SimdMovl: case Op::SimdMovq:
    case Op::SimdMovabsq: case Op::SimdMovzbq: case Op::SimdMovzwl:
    case Op::SimdMovslq:
    case Op::ScalarNotb: case Op::ScalarNotw: case Op::ScalarNotl: case Op::SimdNotq:
        return;
    case Op::SimdSeta: case Op::SimdSetae: case Op::SimdSetb: case Op::SimdSetbe:
    case Op::SimdSetge: case Op::SimdSetl: case Op::SimdSetg: case Op::SimdSete: case Op::SimdSetne:
        inst.uses.push_back(flags());
        return;
    case Op::SimdMulq:
        inst.uses.push_back(gpr("rax", 64));
        inst.defs = {gpr("rax", 64), gpr("rdx", 64)};
        break;
    case Op::SimdAdcq: case Op::SimdSbbq: case Op::SimdRclq: case Op::SimdDecl:
    case Op::ScalarDecb: case Op::ScalarDecw: case Op::ScalarDecq:
    case Op::ScalarIncb: case Op::ScalarIncw: case Op::ScalarIncl: case Op::ScalarIncq:
        inst.uses.push_back(flags());
        break;
    default:
        break;
    }
    inst.defs.push_back(flags());
}

void SimdSelection::load_halves(Reg value, Reg low, Reg high, bool defined) {
    auto& low_load = form(Op::SimdMovq, {slot(value, 64)}, r(low));
    if (defined) low_load.uses.push_back(value);
    auto& high_load = form(Op::SimdMovq, {slot(value, 64, 8)}, r(high));
    if (defined) high_load.uses.push_back(value);
}

void SimdSelection::store_halves(Reg value, Reg low, Reg high) {
    form(Op::SimdMovq, {r(low)}, slot(value, 64));
    form(Op::SimdMovq, {r(high)}, slot(value, 64, 8));
}

SimdSelection::Reg SimdSelection::st(unsigned position) const {
    return Reg::physical_register({find_register_view("st0")->storage_id + position}, {80});
}

void SimdSelection::x87_push(Op opcode, machine::StackSlotOperand cell, unsigned depth) {
    auto& load = form(opcode, {cell}, r(st(0)));
    // x87 loads and stores have implicit stack operands.
    load.operands.pop_back();
    for (unsigned position = 0; position < depth; ++position) {
        load.uses.push_back(st(position));
        load.defs.push_back(st(position + 1));
    }
    load.may_trap = value_.may_trap;
}

void SimdSelection::x87_pop(Op opcode, unsigned depth) {
    auto& inst = form(opcode, {r(st(0)), r(st(1))});
    inst.defs = {st(0)};
    for (unsigned position = 2; position < depth; ++position) {
        inst.uses.push_back(st(position));
        inst.defs.push_back(st(position - 1));
    }
    inst.clobbers = {st(depth - 1)};
    inst.may_trap = value_.may_trap;
}

void SimdSelection::x87_store(Op opcode, machine::StackSlotOperand cell) {
    auto& store = form(opcode, {}, cell);
    store.uses = store.clobbers = {st(0)};
    store.may_trap = value_.may_trap;
}

void SimdSelection::flush_x87_result(machine::StackSlotId underflow) {
    const auto target = value_.defs.front();
    const auto bits = target.mode.bits;
    const auto done = new_label();
    if (bits == 80) {
        wide_form(Op::SimdTestw, {imm(0x7fff), slot(target, 16, 8)});
        branch(Op::FlagsNe, done);
        wide_form(Op::SimdCmpq, {imm(0), slot(target, 64)});
        branch(Op::FlagsEq, done);
    } else {
        // FSTP can defer an unmasked exception until the next waiting
        // x87 instruction. Observe it before inspecting the result.
        if (value_.may_trap) step(Op::SimdFwait).has_side_effects = true;
        const auto high = slot(target, 32, bits == 64 ? 4 : 0);
        const auto nonzero = new_label();
        wide_form(Op::SimdTestl, {imm(bits == 64 ? 0x7ff00000 : 0x7f800000), high});
        branch(Op::FlagsNe, done);
        wide_form(Op::SimdTestl, {imm(0x7fffffff), high});
        if (bits == 64) {
            branch(Op::FlagsNe, nonzero);
            wide_form(Op::SimdCmpl, {imm(0), slot(target, 32)});
        }
        branch(Op::FlagsEq, done);
        if (bits == 64) place_label(nonzero);
    }

    // Flushing an exact denormal must also raise underflow and inexact.
    // Square the smallest *normal* f80 to raise both without consuming
    // a denormal operand. The pop waits for an enabled exception.
    form(Op::SimdMovq, {imm(0)}, machine::StackSlotOperand{underflow, 0, mode(64)});
    form(Op::SimdMovl, {imm(0x00018000)}, machine::StackSlotOperand{underflow, 6, mode(32)});
    x87_push(Op::SimdFldt, {underflow, 0, mode(80)}, 0);
    const auto top = x87_top();
    auto& square = form(Op::SimdFmul, {r(top)}, r(top), true);
    square.may_trap = value_.may_trap;
    square.has_side_effects = value_.has_side_effects;
    auto& discard = form(Op::SimdFstp, {r(top)});
    discard.clobbers = {top};
    discard.may_trap = value_.may_trap;
    discard.has_side_effects = value_.has_side_effects;

    if (bits == 80) {
        form(Op::SimdMovq, {imm(0)}, slot(target, 64));
    } else {
        if (bits == 64) form(Op::SimdMovl, {imm(0)}, slot(target, 32));
        wide_form(Op::SimdAndl, {imm(0x80000000)}, slot(target, 32, bits == 64 ? 4 : 0), true);
    }
    place_label(done);
}

void SimdSelection::integer_to_extended(Reg source, Reg target, bool signed_value) {
    const auto cell = slot(target, 64);
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    const auto r10 = gpr("r10", 64);
    if (options_.register_allocation && function_.labels.empty() && signed_value &&
        (source.mode.bits == 32 || source.mode.bits == 64)) {
        const auto bits = source.mode.bits;
        const auto opcode = bits == 32 ? Op::SimdFildl : Op::SimdFildq;
        if (!color(source) && !rematerialized_immediate(function_, source)) {
            x87_push(opcode, slot(source, bits), 0);
            code_.back().uses.push_back(source);
        } else {
            load_integer(source, rax);
            form(integer_move(bits), {r(view(rax, bits))}, slot(target, bits));
            x87_push(opcode, slot(target, bits), 0);
        }
        x87_store(Op::SimdFstpt, slot(target, 80));
        return;
    }
    const auto power_of_two_64 = [&](unsigned depth) {
        form(Op::SimdMovabsq, {imm(std::uint64_t{1} << 63, true)}, r(r10));
        form(Op::SimdMovq, {r(r10)}, cell);
        form(Op::SimdMovw, {imm(16447)}, slot(target, 16, 8));
        x87_push(Op::SimdFldt, slot(target, 80), depth);
    };
    const auto load_half = [&](Reg reg, bool signed_half, unsigned depth) {
        form(Op::SimdMovq, {r(reg)}, cell);
        x87_push(Op::SimdFildq, cell, depth);
        if (signed_half) return;
        const auto done = new_label();
        wide_form(Op::SimdTestq, {r(reg), r(reg)});
        branch(Op::FlagsNotSign, done);
        power_of_two_64(depth + 1);
        x87_pop(Op::SimdFaddp, depth + 2);
        place_label(done);
    };
    if (source.mode.bits == 128) {
        load_halves(source, rax, rdx);
        load_half(rdx, signed_value, 0);
        power_of_two_64(1);
        x87_pop(Op::SimdFmulp, 2);
        load_half(rax, false, 1);
        x87_pop(Op::SimdFaddp, 2);
    } else {
        load_integer(source, rax);
        const auto bits = source.mode.bits;
        if (bits < 64) {
            const auto op = bits == 8 ? (signed_value ? Op::SimdMovsbq : Op::SimdMovzbq)
                : bits == 16 ? (signed_value ? Op::SimdMovswq : Op::SimdMovzwq)
                : signed_value ? Op::SimdMovslq : Op::SimdMovl;
            const auto output = bits == 32 && !signed_value ? view(rax, 32) : rax;
            form(op, {r(view(rax, bits))}, r(output));
        }
        load_half(rax, signed_value || bits < 64, 0);
    }
    x87_store(Op::SimdFstpt, slot(target, 80));
}

bool SimdSelection::wide_control() {
    if (value_.patch || value_.uses.empty()) return false;
    const auto left = value_.uses.front();
    const auto opcode = value_.opcode;
    if (opcode == Op::PairUdiv || opcode == Op::PairUrem || opcode == Op::PairUdivrem ||
        (left.mode.bits == 128 && (opcode == Op::Sdivrem || opcode == Op::Udivrem))) {
        wide_divide(left, value_.uses[1]);
        return true;
    }
    if (value_.defs.size() != 1) return false;
    const auto target = value_.defs.front();
    if (left.mode.bits == 128) {
        switch (decode_opcode(opcode)) {
        case Op::CmpSlt: case Op::CmpSle: case Op::CmpSgt: case Op::CmpSge:
        case Op::CmpUlt: case Op::CmpUle: case Op::CmpUgt: case Op::CmpUge:
            wide_compare();
            return true;
        case Op::Shl: case Op::ShrS: case Op::ShrU:
            wide_shift(left, value_.uses[1], target);
            return true;
        case Op::ShlImm: case Op::ShrSImm: case Op::ShrUImm:
            wide_immediate_shift(left, target);
            return true;
        case Op::Sdiv: case Op::Udiv: case Op::Srem: case Op::Urem:
            wide_divide(left, value_.uses[1]);
            return true;
        default:
            break;
        }
    }
    if (opcode == Op::Fextend || opcode == Op::Ftruncate) {
        if (left.mode.bits == 80 || target.mode.bits == 80) {
            x87_push(left.mode.bits == 32 ? Op::SimdFlds :
                     left.mode.bits == 64 ? Op::SimdFldl : Op::SimdFldt,
                     slot(left, left.mode.bits), 0);
            code_.back().uses.push_back(left);
            x87_store(target.mode.bits == 32 ? Op::SimdFstps :
                      target.mode.bits == 64 ? Op::SimdFstpl : Op::SimdFstpt,
                      slot(target, target.mode.bits));
            return true;
        }
    }
    if ((opcode == Op::Sitofp || opcode == Op::Uitofp) && target.mode.bits == 80) {
        integer_to_extended(left, target, opcode == Op::Sitofp);
        return true;
    }
    if (opcode == Op::Fptosi || opcode == Op::Fptoui) {
        if (target.mode.bits == 128 && left.mode.bits < 128) {
            // Retain the staging format used by the scalar-to-wide-int
            // path. The temporary lives in the integer result's home.
            if (left.mode.bits == 80) stage_extended_integer(left, target);
            else stage_ieee_integer(left, target);
            finish_staged_integer(target);
            return true;
        }
        if (left.mode.bits == 80) {
            extended_to_integer();
            return true;
        }
    }
    if (opcode == Op::Fcopysign && left.mode.bits == 80) {
        const auto st0 = x87_top();
        x87_push(Op::SimdFldt, slot(left, 80), 0);
        code_.back().uses.push_back(left);
        auto& absolute = form(Op::SimdFabs, {});
        absolute.uses = absolute.defs = {st0};
        const auto positive = new_label();
        wide_form(Op::SimdTestb, {imm(128), slot(value_.uses[1], 8, 9)});
        code_.back().uses.push_back(value_.uses[1]);
        branch(Op::FlagsEq, positive);
        auto& negate = form(Op::SimdFchs, {});
        negate.uses = negate.defs = {st0};
        place_label(positive);
        auto& pop = form(Op::SimdFstpt, {}, slot(target, 80));
        pop.uses = pop.clobbers = {st0};
        return true;
    }
    return false;
}

void SimdSelection::wide_compare() {
    const auto opcode = value_.opcode;
    const bool signed_compare = opcode == Op::CmpSlt || opcode == Op::CmpSle ||
                                opcode == Op::CmpSgt || opcode == Op::CmpSge;
    const bool swapped = opcode == Op::CmpSgt || opcode == Op::CmpSle ||
                         opcode == Op::CmpUgt || opcode == Op::CmpUle;
    const bool equal = opcode == Op::CmpSle || opcode == Op::CmpSge ||
                       opcode == Op::CmpUle || opcode == Op::CmpUge;
    const auto left = value_.uses[swapped ? 1 : 0];
    const auto right = value_.uses[swapped ? 0 : 1];
    const auto low = gpr("rax", 64);
    const auto high = gpr("rdx", 64);
    load_halves(left, low, high);
    wide_form(Op::SimdCmpq, {slot(right, 64), r(low)});
    code_.back().uses.push_back(right);
    wide_form(Op::SimdSbbq, {slot(right, 64, 8)}, r(high), true);
    code_.back().uses.push_back(right);
    const auto condition = signed_compare ? (equal ? Op::SimdSetge : Op::SimdSetl)
                                          : (equal ? Op::SimdSetae : Op::SimdSetb);
    wide_form(condition, {}, r(view(low, 8)));
    store_integer(value_.defs.front(), low);
}

void SimdSelection::wide_immediate_shift(Reg source, Reg target) {
    const auto low = gpr("rax", 64);
    const auto high = gpr("rdx", 64);
    const auto count =
        std::get<machine::ImmediateOperand>(value_.operands[1]).value & 127U;
    const auto shift = count & 63U;
    const bool left = value_.opcode == Op::ShlImm;
    const bool arithmetic = value_.opcode == Op::ShrSImm;
    const auto single = left ? Op::SimdShlq
                             : arithmetic ? Op::SimdSarq : Op::SimdShrq;
    if (count < 64) {
        load_halves(source, low, high);
        if (shift != 0) {
            wide_form(left ? Op::SimdShldq : Op::SimdShrdq,
                      {imm(shift), r(left ? low : high)}, r(left ? high : low), true);
            wide_form(single, {imm(shift)}, r(left ? low : high), true);
        }
    } else {
        const auto kept = left ? high : low;
        const auto fill = left ? low : high;
        form(Op::SimdMovq, {slot(source, 64, left ? 0 : 8)}, r(kept))
            .uses.push_back(source);
        if (arithmetic)
            form(Op::SimdMovq, {r(kept)}, r(fill));
        if (shift != 0) wide_form(single, {imm(shift)}, r(kept), true);
        if (arithmetic)
            wide_form(Op::SimdSarq, {imm(63)}, r(fill), true);
        else {
            zero(Op::SimdXorl, view(fill, 32), false);
            code_.back().defs.push_back(flags());
        }
    }
    store_halves(target, low, high);
}

void SimdSelection::shift_words(bool left, bool arithmetic) {
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    const auto cl = gpr("rcx", 8);
    const auto large = new_label();
    const auto done = new_label();
    wide_form(Op::SimdTestb, {imm(64), r(cl)});
    branch(Op::FlagsNe, large);
    if (left) {
        wide_form(Op::SimdShldq, {r(cl), r(rax)}, r(rdx), true);
        wide_form(Op::SimdShlq, {r(cl)}, r(rax), true);
    } else {
        wide_form(Op::SimdShrdq, {r(cl), r(rdx)}, r(rax), true);
        wide_form(arithmetic ? Op::SimdSarq : Op::SimdShrq, {r(cl)}, r(rdx), true);
    }
    jump(done);
    place_label(large);
    if (left) {
        wide_form(Op::SimdMovq, {r(rax)}, r(rdx));
        wide_form(Op::SimdShlq, {r(cl)}, r(rdx), true);
        wide_form(Op::SimdXorq, {r(rax)}, r(rax), true);
    } else {
        wide_form(Op::SimdMovq, {r(rdx)}, r(rax));
        wide_form(arithmetic ? Op::SimdSarq : Op::SimdShrq, {r(cl)}, r(rax), true);
        if (arithmetic) {
            wide_form(Op::SimdSarq, {imm(63)}, r(rdx), true);
        } else {
            wide_form(Op::SimdXorq, {r(rdx)}, r(rdx), true);
        }
    }
    place_label(done);
}

void SimdSelection::wide_shift(machine::Register left,
                machine::Register right,
                machine::Register target) {
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    const auto rcx = gpr("rcx", 64);
    load_halves(left, rax, rdx);
    // Only the low seven bits of a wide count affect the result.
    if (right.mode.bits == 128)
        form(Op::SimdMovq, {slot(right, 64)}, r(rcx)).uses.push_back(right);
    else
        load_integer(right, rcx);
    shift_words(value_.opcode == Op::Shl, value_.opcode == Op::ShrS);
    store_halves(target, rax, rdx);
}

void SimdSelection::negate_when_negative(Reg low, Reg high, Operand sign,
                          std::optional<Operand> other) {
    if (other) {
        const auto work = gpr("rcx", 64);
        if (const auto* input = std::get_if<machine::RegisterOperand>(&sign))
            move(Op::SimdMovq, input->value, work);
        else form(Op::SimdMovq, {sign}, r(work));
        wide_form(Op::SimdXorq, {*other}, r(work), true);
    } else if (std::holds_alternative<machine::RegisterOperand>(sign)) {
        wide_form(Op::SimdTestq, {sign, sign});
    } else {
        wide_form(Op::SimdCmpq, {imm(0), sign});
    }
    const auto positive = new_label();
    branch(Op::FlagsNotSign, positive);
    wide_form(Op::SimdNegq, {}, r(low), true);
    wide_form(Op::SimdAdcq, {imm(0)}, r(high), true);
    wide_form(Op::SimdNegq, {}, r(high), true);
    place_label(positive);
}

void SimdSelection::wide_divide(machine::Register left, machine::Register right) {
    const bool paired = value_.opcode == Op::PairUdiv || value_.opcode == Op::PairUrem ||
                        value_.opcode == Op::PairUdivrem;
    const bool both = value_.opcode == Op::Udivrem || value_.opcode == Op::Sdivrem ||
                      value_.opcode == Op::PairUdivrem;
    const bool quotient = both || value_.opcode == Op::Udiv || value_.opcode == Op::Sdiv ||
                          value_.opcode == Op::PairUdiv;
    const bool remainder = both || !quotient;
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    const auto ecx = gpr("rcx", 32);
    const auto r8 = gpr("r8", 64);
    const auto r9 = gpr("r9", 64);
    const auto r10 = gpr("r10", 64);
    const auto r11 = gpr("r11", 64);
    // Restoring long division is intentionally inline: Cross cannot
    // manufacture __udivti3/__divti3 or another hidden runtime symbol.
    if (!paired) {
        load_halves(left, r8, r9);
        load_halves(right, r10, r11);
    }
    const bool signed_operation =
        value_.opcode == Opcode::Sdiv || value_.opcode == Opcode::Srem ||
        value_.opcode == Opcode::Sdivrem;
    if (signed_operation) {
        negate_when_negative(r8, r9, r(r9));
        negate_when_negative(r10, r11, r(r11));
    }
    // Each shift consumes one numerator bit and vacates its low bit.
    // Accumulate the quotient there; a remainder needs no quotient bits.
    const bool word_divide = selects_digit_division(subtarget_, options_);
    std::optional<unsigned> divided;
    zero_word(rdx);
    if (word_divide) {
        divided = new_label();
        const auto wide = new_label();
        form(Op::SimdMovq, {r(r9)}, r(rax));
        const bool single_word = paired && value_.uses.size() == 3;
        if (!single_word) {
            wide_form(Op::SimdTestq, {r(r11), r(r11)});
            branch(Op::FlagsNe, wide);
        }

        // Divide high:low by a single word. The first remainder is
        // strictly below the divisor, so the second quotient fits RAX.
        const auto divide = [&] {
            auto& inst = form(Op::SimdDivq, {r(r10)});
            inst.uses.insert(inst.uses.end(), {rax, rdx});
            inst.defs = {rax, rdx};
            inst.ties = {{0, 1}, {1, 2}};
            inst.clobbers = {flags()};
            inst.may_trap = true;
        };
        divide();
        if (quotient) form(Op::SimdMovq, {r(rax)}, r(r9));
        form(Op::SimdMovq, {r(r8)}, r(rax));
        divide();
        if (quotient) form(Op::SimdMovq, {r(rax)}, r(r8));
        if (remainder) {
            form(Op::SimdMovq, {r(rdx)}, r(rax));
            zero_word(rdx);
        }
        if (single_word) return;
        jump(*divided);
        place_label(wide);
        // A two-word divisor exceeds the first numerator word. Start
        // with that word as remainder and consume only the low 64 bits.
        zero_word(r9);
    } else {
        zero_word(rax);
    }
    wide_form(Op::SimdMovl, {imm(word_divide ? 64 : 128)}, r(ecx));
    const auto loop = new_label();
    const auto no_subtract = new_label();
    place_label(loop);
    wide_form(Op::SimdShlq, {imm(1)}, r(r8), true);
    if (!word_divide) wide_form(Op::SimdRclq, {imm(1)}, r(r9), true);
    wide_form(Op::SimdRclq, {imm(1)}, r(rax), true);
    wide_form(Op::SimdRclq, {imm(1)}, r(rdx), true);
    wide_form(Op::SimdCmpq, {r(r11), r(rdx)});
    branch(Op::FlagsUlt, no_subtract);
    const auto subtract = new_label();
    branch(Op::FlagsUgt, subtract);
    wide_form(Op::SimdCmpq, {r(r10), r(rax)});
    branch(Op::FlagsUlt, no_subtract);
    place_label(subtract);
    wide_form(Op::SimdSubq, {r(r10)}, r(rax), true);
    wide_form(Op::SimdSbbq, {r(r11)}, r(rdx), true);
    if (quotient) wide_form(Op::SimdOrq, {imm(1)}, r(r8), true);
    place_label(no_subtract);
    wide_form(Op::SimdDecl, {}, r(ecx), true);
    branch(Op::FlagsNe, loop);
    if (divided) place_label(*divided);
    if (signed_operation) {
        if (quotient) {
            const auto left_sign = slot(left, 64, 8);
            const auto right_sign = slot(right, 64, 8);
            negate_when_negative(r8, r9, left_sign, right_sign);
        }
        if (remainder) negate_when_negative(rax, rdx, slot(left, 64, 8));
    }
    if (!paired) {
        if (quotient) store_halves(value_.defs.front(), r8, r9);
        if (remainder) store_halves(value_.defs.back(), rax, rdx);
    }
}

void SimdSelection::stage_ieee_integer(machine::Register source, machine::Register target) {
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    const auto edx = gpr("rdx", 32);
    const auto rcx = gpr("rcx", 64);
    const auto ecx = gpr("rcx", 32);
    const auto r8 = gpr("r8", 64);
    const auto r8d = gpr("r8", 32);
    const auto r9 = gpr("r9", 64);
    const auto r11 = gpr("r11", 64);
    const unsigned source_bits = source.mode.bits;
    const unsigned fraction_bits = source_bits == 32 ? 23U : 52U;
    const unsigned exponent_max = source_bits == 32 ? 255U : 2047U;
    const int bias = source_bits == 32 ? 127 : 1023;
    const auto subnormal = new_label();
    const auto normalize = new_label();
    const auto finite = new_label();
    const auto infinity = new_label();
    const auto nan = new_label();
    const auto zero = new_label();
    const auto done = new_label();

    load_float(source, xmm(0, source_bits));
    form(source_bits == 32 ? Op::SimdMovd : Op::SimdMovq,
         {r(xmm(0, source_bits))}, r(gpr("rax", source_bits)));
    wide_form(Op::SimdMovq, {r(rax)}, r(rdx));
    wide_form(source_bits == 32 ? Op::SimdShrl : Op::SimdShrq,
              {imm(source_bits - 1U)}, r(view(rdx, source_bits)), true);
    if (source_bits == 32) wide_form(Op::SimdMovl, {r(edx)}, r(edx));
    wide_form(Op::SimdShlq, {imm(63)}, r(rdx), true);
    wide_form(Op::SimdMovq, {r(rdx)}, r(r11));
    wide_form(Op::SimdMovq, {r(rax)}, r(rcx));
    wide_form(Op::SimdShrq, {imm(fraction_bits)}, r(rcx), true);
    wide_form(Op::SimdAndl, {imm(exponent_max)}, r(ecx), true);
    wide_form(Op::SimdMovq, {r(rax)}, r(r8));
    if (source_bits == 32) {
        wide_form(Op::SimdAndl, {imm(8388607)}, r(r8d), true);
    } else {
        wide_form(Op::SimdMovabsq, {imm(4503599627370495)}, r(r9));
        wide_form(Op::SimdAndq, {r(r9)}, r(r8), true);
    }
    wide_form(Op::SimdCmpl, {imm(exponent_max), r(ecx)});
    branch(Op::FlagsNe, finite);
    wide_form(Op::SimdTestq, {r(r8), r(r8)});
    branch(Op::FlagsNe, nan);
    jump(infinity);
    place_label(finite);
    wide_form(Op::SimdTestl, {r(ecx), r(ecx)});
    branch(Op::FlagsEq, subnormal);
    wide_form(Op::SimdBtsq, {imm(fraction_bits)}, r(r8), true);
    wide_form(Op::SimdSubl, {imm(static_cast<unsigned>(bias))}, r(ecx), true);
    jump(normalize);
    place_label(subnormal);
    wide_form(Op::SimdTestq, {r(r8), r(r8)});
    branch(Op::FlagsEq, zero);
    wide_form(Op::SimdMovl, {imm(static_cast<std::uint64_t>(1 - bias), true)}, r(ecx));
    const auto subnormal_loop =
        new_label();
    place_label(subnormal_loop);
    wide_form(Op::SimdBtq, {imm(fraction_bits), r(r8)});
    branch(Op::FlagsUlt, normalize);
    wide_form(Op::SimdShlq, {imm(1)}, r(r8), true);
    wide_form(Op::SimdDecl, {}, r(ecx), true);
    jump(subnormal_loop);
    place_label(normalize);
    wide_form(Op::SimdBtrq, {imm(fraction_bits)}, r(r8), true);
    if (source_bits == 32) {
        wide_form(Op::SimdXorq, {r(rax)}, r(rax), true);
        wide_form(Op::SimdMovq, {r(r8)}, r(rdx));
        wide_form(Op::SimdShlq, {imm(25)}, r(rdx), true);
    } else {
        wide_form(Op::SimdMovq, {r(r8)}, r(rax));
        wide_form(Op::SimdMovq, {r(r8)}, r(rdx));
        wide_form(Op::SimdShlq, {imm(60)}, r(rax), true);
        wide_form(Op::SimdShrq, {imm(4)}, r(rdx), true);
    }
    wide_form(Op::SimdAddl, {imm(16383)}, r(ecx), true);
    wide_form(Op::SimdShlq, {imm(48)}, r(rcx), true);
    wide_form(Op::SimdOrq, {r(rcx)}, r(rdx), true);
    wide_form(Op::SimdOrq, {r(r11)}, r(rdx), true);
    store_halves(target, rax, rdx);
    jump(done);
    place_label(infinity);
    wide_form(Op::SimdXorq, {r(rax)}, r(rax), true);
    wide_form(Op::SimdMovabsq, {imm(9223090561878065152)}, r(rdx));
    wide_form(Op::SimdOrq, {r(r11)}, r(rdx), true);
    store_halves(target, rax, rdx);
    jump(done);
    // A NaN keeps its payload, quieted.
    place_label(nan);
    wide_form(Op::SimdBtsq, {imm(fraction_bits - 1U)}, r(r8), true);
    wide_form(Op::SimdMovl, {imm(16384)}, r(ecx));
    jump(normalize);
    place_label(zero);
    wide_form(Op::SimdXorq, {r(rax)}, r(rax), true);
    wide_form(Op::SimdMovq, {r(r11)}, r(rdx));
    store_halves(target, rax, rdx);
    place_label(done);
}

void SimdSelection::stage_extended_integer(machine::Register source, machine::Register target) {
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    const auto rcx = gpr("rcx", 64);
    const auto ecx = gpr("rcx", 32);
    const auto r8 = gpr("r8", 64);
    const auto r11 = gpr("r11", 64);
    const auto r11d = gpr("r11", 32);
    const auto subnormal = new_label();
    const auto normalize = new_label();
    const auto finite = new_label();
    const auto infinity = new_label();
    const auto nan = new_label();
    const auto zero = new_label();
    const auto done = new_label();
    wide_form(Op::SimdMovq, {slot(source, 64)}, r(r8));
    wide_form(Op::SimdMovzwl, {slot(source, 16, 8)}, r(ecx));
    wide_form(Op::SimdMovl, {r(ecx)}, r(r11d));
    wide_form(Op::SimdShrl, {imm(15)}, r(r11d), true);
    wide_form(Op::SimdShlq, {imm(63)}, r(r11), true);
    wide_form(Op::SimdAndl, {imm(32767)}, r(ecx), true);
    wide_form(Op::SimdCmpl, {imm(32767), r(ecx)});
    branch(Op::FlagsNe, finite);
    wide_form(Op::SimdMovabsq, {imm(std::uint64_t{1} << 63, true)}, r(rax));
    wide_form(Op::SimdCmpq, {r(rax), r(r8)});
    branch(Op::FlagsNe, nan);
    jump(infinity);
    place_label(finite);
    wide_form(Op::SimdTestl, {r(ecx), r(ecx)});
    branch(Op::FlagsEq, subnormal);
    wide_form(Op::SimdSubl, {imm(16383)}, r(ecx), true);
    jump(normalize);
    place_label(subnormal);
    wide_form(Op::SimdTestq, {r(r8), r(r8)});
    branch(Op::FlagsEq, zero);
    wide_form(Op::SimdMovl, {imm(std::uint64_t(-16382), true)}, r(ecx));
    const auto loop = new_label();
    place_label(loop);
    wide_form(Op::SimdBtq, {imm(63), r(r8)});
    branch(Op::FlagsUlt, normalize);
    wide_form(Op::SimdShlq, {imm(1)}, r(r8), true);
    wide_form(Op::SimdDecl, {}, r(ecx), true);
    jump(loop);
    place_label(normalize);
    wide_form(Op::SimdBtrq, {imm(63)}, r(r8), true);
    wide_form(Op::SimdMovq, {r(r8)}, r(rax));
    wide_form(Op::SimdMovq, {r(r8)}, r(rdx));
    wide_form(Op::SimdShlq, {imm(49)}, r(rax), true);
    wide_form(Op::SimdShrq, {imm(15)}, r(rdx), true);
    wide_form(Op::SimdAddl, {imm(16383)}, r(ecx), true);
    wide_form(Op::SimdShlq, {imm(48)}, r(rcx), true);
    wide_form(Op::SimdOrq, {r(rcx)}, r(rdx), true);
    wide_form(Op::SimdOrq, {r(r11)}, r(rdx), true);
    store_halves(target, rax, rdx);
    jump(done);
    place_label(infinity);
    wide_form(Op::SimdXorq, {r(rax)}, r(rax), true);
    wide_form(Op::SimdMovabsq, {imm(9223090561878065152)}, r(rdx));
    wide_form(Op::SimdOrq, {r(r11)}, r(rdx), true);
    store_halves(target, rax, rdx);
    jump(done);
    // A NaN keeps its payload, quieted.
    place_label(nan);
    wide_form(Op::SimdBtsq, {imm(62)}, r(r8), true);
    wide_form(Op::SimdMovl, {imm(16384)}, r(ecx));
    jump(normalize);
    place_label(zero);
    wide_form(Op::SimdXorq, {r(rax)}, r(rax), true);
    wide_form(Op::SimdMovq, {r(r11)}, r(rdx));
    store_halves(target, rax, rdx);
    place_label(done);
}

void SimdSelection::extended_to_integer() {
    const auto rax = gpr("rax", 64);
    const auto edx = gpr("rdx", 32);
    const auto ecx = gpr("rcx", 32);
    const auto cl = gpr("rcx", 8);
    const auto r10d = gpr("r10", 32);
    const auto r10w = gpr("r10", 16);
    const auto source = value_.uses.front();
    const auto target = value_.defs.front();
    const auto zero = new_label();
    const auto magnitude = new_label();
    const auto done = new_label();
    wide_form(Op::SimdMovq, {slot(source, 64)}, r(rax));
    wide_form(Op::SimdMovzwl, {slot(source, 16, 8)}, r(r10d));
    wide_form(Op::SimdMovl, {r(r10d)}, r(edx));
    wide_form(Op::SimdAndl, {imm(32767)}, r(edx), true);
    wide_form(Op::SimdSubl, {imm(16383)}, r(edx), true);
    wide_form(Op::SimdCmpl, {imm(0), r(edx)});
    branch(Op::FlagsSlt, zero);
    wide_form(Op::SimdCmpl, {imm(63), r(edx)});
    branch(Op::FlagsSle, magnitude);
    place_label(zero);
    wide_form(Op::SimdXorq, {r(rax)}, r(rax), true);
    jump(done);
    place_label(magnitude);
    wide_form(Op::SimdMovl, {imm(63)}, r(ecx));
    wide_form(Op::SimdSubl, {r(edx)}, r(ecx), true);
    wide_form(Op::SimdShrq, {r(cl)}, r(rax), true);
    if (value_.opcode == Opcode::Fptosi) {
        wide_form(Op::SimdTestw, {imm(32768), r(r10w)});
        const auto positive = new_label();
        branch(Op::FlagsEq, positive);
        wide_form(Op::SimdNegq, {}, r(rax), true);
        place_label(positive);
    }
    place_label(done);
    store_integer(target, rax);
}

void SimdSelection::finish_staged_integer(machine::Register source) {
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    const auto ecx = gpr("rcx", 32);
    const auto cl = gpr("rcx", 8);
    const auto r8 = gpr("r8", 64);
    const auto r10 = gpr("r10", 64);
    const auto r11 = gpr("r11", 64);
    const auto r11d = gpr("r11", 32);
    const auto target = value_.defs.front();
    const auto zero = new_label();
    const auto shift_right = new_label();
    const auto right_small = new_label();
    const auto apply_sign = new_label();
    const auto positive = new_label();
    const auto done = new_label();
    load_halves(source, rax, rdx, source != target);
    wide_form(Op::SimdMovq, {r(rdx)}, r(r10));
    wide_form(Op::SimdMovq, {r(rdx)}, r(r11));
    wide_form(Op::SimdShrq, {imm(48)}, r(r11), true);
    wide_form(Op::SimdAndl, {imm(32767)}, r(r11d), true);
    wide_form(Op::SimdSubl, {imm(16383)}, r(r11d), true);
    wide_form(Op::SimdCmpl, {imm(0), r(r11d)});
    branch(Op::FlagsSlt, zero);
    wide_form(Op::SimdCmpl, {imm(127), r(r11d)});
    branch(Op::FlagsSgt, zero);
    wide_form(Op::SimdMovabsq, {imm(281474976710655)}, r(r8));
    wide_form(Op::SimdAndq, {r(r8)}, r(rdx), true);
    wide_form(Op::SimdBtsq, {imm(48)}, r(rdx), true);
    wide_form(Op::SimdCmpl, {imm(112), r(r11d)});
    branch(Op::FlagsSle, shift_right);
    wide_form(Op::SimdMovl, {r(r11d)}, r(ecx));
    wide_form(Op::SimdSubl, {imm(112)}, r(ecx), true);
    wide_form(Op::SimdShldq, {r(cl), r(rax)}, r(rdx), true);
    wide_form(Op::SimdShlq, {r(cl)}, r(rax), true);
    jump(apply_sign);
    place_label(shift_right);
    wide_form(Op::SimdMovl, {imm(112)}, r(ecx));
    wide_form(Op::SimdSubl, {r(r11d)}, r(ecx), true);
    wide_form(Op::SimdCmpl, {imm(64), r(ecx)});
    branch(Op::FlagsSlt, right_small);
    wide_form(Op::SimdSubl, {imm(64)}, r(ecx), true);
    wide_form(Op::SimdMovq, {r(rdx)}, r(rax));
    wide_form(Op::SimdShrq, {r(cl)}, r(rax), true);
    wide_form(Op::SimdXorq, {r(rdx)}, r(rdx), true);
    jump(apply_sign);
    place_label(right_small);
    wide_form(Op::SimdShrdq, {r(cl), r(rdx)}, r(rax), true);
    wide_form(Op::SimdShrq, {r(cl)}, r(rdx), true);
    jump(apply_sign);
    place_label(zero);
    wide_form(Op::SimdXorq, {r(rax)}, r(rax), true);
    wide_form(Op::SimdXorq, {r(rdx)}, r(rdx), true);
    place_label(apply_sign);
    if (value_.opcode == Opcode::Fptosi) {
        wide_form(Op::SimdTestq, {r(r10), r(r10)});
        branch(Op::FlagsNotSign, positive);
        wide_form(Op::SimdNotq, {}, r(rax), true);
        wide_form(Op::SimdNotq, {}, r(rdx), true);
        wide_form(Op::SimdAddq, {imm(1)}, r(rax), true);
        wide_form(Op::SimdAdcq, {imm(0)}, r(rdx), true);
        place_label(positive);
    }
    store_halves(target, rax, rdx);
    place_label(done);
}

bool SimdSelection::wide_integer_form(const machine::Instruction& inst) {
    if (inst.patch || inst.uses.empty() || inst.uses.front().mode.bits != 128) return false;
    const auto op = inst.opcode;
    return op == Op::Add || op == Op::Sub || op == Op::And || op == Op::Or ||
           op == Op::Xor || op == Op::Mul || op == Op::Neg || op == Op::Not ||
           op == Op::CmpEq || op == Op::CmpNe || op == Op::Iszero;
}

void SimdSelection::wide_integer() {
    const auto target = value_.defs.front();
    const auto op = value_.opcode;
    const auto low = gpr("rax", 64);
    const auto high = gpr("rdx", 64);
    const auto low_rhs = gpr("r10", 64);
    const auto high_rhs = gpr("r11", 64);
    const auto low_product = gpr("r9", 64);
    const auto high_product = gpr("r8", 64);
    const auto al = view(low, 8);
    const auto load = [&](Reg value, Reg first, Reg second) {
        form(Op::SimdMovq, {slot(value, 64)}, r(first)).uses.push_back(value);
        form(Op::SimdMovq, {slot(value, 64, 8)}, r(second)).uses.push_back(value);
    };
    const auto arithmetic = [&](Op opcode, Operand from, Reg to, bool carry = false) {
        auto& inst = form(opcode, {std::move(from)}, r(to), true);
        inst.defs.push_back(flags());
        if (carry) inst.uses.push_back(flags());
    };
    const auto unary = [&](Op opcode, Reg to, bool writes_flags) {
        auto& inst = form(opcode, {}, r(to), true);
        if (writes_flags) inst.defs.push_back(flags());
    };
    load(value_.uses[0], low, high);
    if (value_.uses.size() == 2) load(value_.uses[1], low_rhs, high_rhs);
    if (op == Op::Iszero || op == Op::CmpEq || op == Op::CmpNe) {
        if (op != Op::Iszero) {
            arithmetic(Op::SimdXorq, r(low_rhs), low);
            arithmetic(Op::SimdXorq, r(high_rhs), high);
        }
        arithmetic(Op::SimdOrq, r(high), low);
        form(op == Op::CmpNe ? Op::SimdSetne : Op::SimdSete, {}, r(al)).uses.push_back(flags());
        store_integer(target, al);
        return;
    }
    if (op == Op::Add || op == Op::Sub) {
        arithmetic(op == Op::Add ? Op::SimdAddq : Op::SimdSubq, r(low_rhs), low);
        arithmetic(op == Op::Add ? Op::SimdAdcq : Op::SimdSbbq, r(high_rhs), high, true);
    } else if (op == Op::Mul) {
        move(Op::SimdMovq, low, low_product);
        move(Op::SimdMovq, high, high_product);
        auto& multiply = form(Op::SimdMulq, {r(low_rhs)});
        multiply.uses.push_back(low);
        multiply.defs = {low, high, flags()};
        arithmetic(Op::SimdImulq, r(high_rhs), low_product);
        arithmetic(Op::SimdImulq, r(low_rhs), high_product);
        arithmetic(Op::SimdAddq, r(low_product), high);
        arithmetic(Op::SimdAddq, r(high_product), high);
    } else if (op == Op::Not) {
        unary(Op::SimdNotq, low, false);
        unary(Op::SimdNotq, high, false);
    } else if (op == Op::Neg) {
        unary(Op::SimdNegq, low, true);
        arithmetic(Op::SimdAdcq, imm(0), high, true);
        unary(Op::SimdNegq, high, true);
    } else {
        const auto opcode = op == Op::And ? Op::SimdAndq : op == Op::Or ? Op::SimdOrq : Op::SimdXorq;
        arithmetic(opcode, r(low_rhs), low);
        arithmetic(opcode, r(high_rhs), high);
    }
    form(Op::SimdMovq, {r(low)}, slot(target, 64));
    form(Op::SimdMovq, {r(high)}, slot(target, 64, 8));
}

bool SimdSelection::x87_form(const machine::Instruction& inst) {
    if (inst.uses.empty() || inst.uses.front().mode.bits != 80) return false;
    const auto op = inst.opcode;
    return (has_property(op, OpcodeProperty::Comparison) && has_property(op, OpcodeProperty::Floating)) ||
           op == Op::Fiszero || op == Op::Fsqrt || op == Op::Fabs ||
           op == Op::Fmin || op == Op::Fmax;
}

void SimdSelection::x87() {
    const auto op = value_.opcode;
    const auto target = value_.defs.front();
    const auto st0 = x87_top();
    const auto st1 = Reg::physical_register({find_register_view("st1")->storage_id}, {80});
    const auto input = value_.uses.front();
    const auto push = [&](Reg value, bool second) {
        append_location_move(code_, value_, Op::X87SlotLoad, slot(value, 80), r(st0));
        auto& load = code_.back();
        load.uses.push_back(value);
        if (second) {
            load.uses.push_back(st0);
            load.defs.push_back(st1);
        }
    };
    const auto pop = [&](bool second) {
        auto& discard = form(Op::SimdFstp, {r(st0)});
        if (second) {
            discard.uses.push_back(st1);
            discard.defs.push_back(st0);
            discard.clobbers.push_back(st1);
        } else {
            discard.clobbers.push_back(st0);
        }
    };
    if (op == Op::Fmin || op == Op::Fmax) {
        push(value_.uses[1], false);
        push(input, true);
        form(Op::SimdFucomi, {r(st0), r(st0)}).defs = {flags()};
        const auto conditional_move = [&](Op condition) {
            form(condition, {r(st1)}, r(st0), true).uses.push_back(flags());
        };
        conditional_move(Op::SimdFcmovu);
        if (op == Op::Fmax) {
            auto& exchange = form(Op::SimdFxch, {r(st1)});
            exchange.uses.push_back(st0);
            exchange.defs = {st0, st1};
        }
        form(Op::SimdFucomi, {r(st1), r(st0)}).defs = {flags()};
        conditional_move(op == Op::Fmin ? Op::SimdFcmovnbe : Op::SimdFcmovbe);
        auto& select_second = form(Op::SimdFstp, {r(st1)});
        select_second.uses.push_back(st0);
        select_second.defs = {st0};
        select_second.clobbers = {st1};
        append_location_move(code_, value_, Op::X87SlotStore, r(st0), slot(target, 80));
        return;
    }
    if (op == Op::Fsqrt || op == Op::Fabs) {
        push(input, false);
        auto& arithmetic = step(op == Op::Fsqrt ? Op::SimdFsqrt : Op::SimdFabs);
        arithmetic.uses = {st0};
        arithmetic.defs = {st0};
        arithmetic.ties = {{0, 0}};
        arithmetic.may_trap = value_.may_trap;
        append_location_move(code_, value_, Op::X87SlotStore, r(st0), slot(target, 80));
        return;
    }
    if (op == Op::Fiszero) {
        push(input, false);
        auto& zero = step(Op::SimdFldz);
        zero.uses = {st0};
        zero.defs = {st0, st1};
    } else {
        const auto right = value_.uses[1];
        push(right, false);
        push(input, true);
    }
    const bool unequal = op == Op::FcmpNe;
    const bool quiet = op == Op::FcmpEq || unequal || op == Op::Fiszero;
    auto& compare = form(quiet ? Op::SimdFucomip : Op::SimdFcomip, {r(st1), r(st0)});
    compare.defs = {flags(), st0};
    compare.clobbers = {st1};
    compare.may_trap = true;
    pop(false);
    const auto condition = unequal ? Op::SimdSetne :
        op == Op::FcmpLt ? Op::SimdSetb : op == Op::FcmpLe ? Op::SimdSetbe :
        op == Op::FcmpGt ? Op::SimdSeta : op == Op::FcmpGe ? Op::SimdSetae : Op::SimdSete;
    const auto result = gpr("rax", 8);
    form(condition, {}, r(result)).uses.push_back(flags());
    if (op != Op::FcmpGt && op != Op::FcmpGe) {
        const auto parity = gpr("rdx", 8);
        form(unequal ? Op::SimdSetp : Op::SimdSetnp, {}, r(parity)).uses.push_back(flags());
        form(unequal ? Op::SimdOrb : Op::SimdAndb, {r(parity)}, r(result), true).clobbers = {flags()};
    }
    store_integer(target, result);
}

} // namespace cross::x86_64
