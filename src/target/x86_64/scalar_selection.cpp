// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "middle/mir_permutation.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/bit_operations.hpp"
#include "target/x86_64/final_words.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/simd_selection.hpp"
#include "target/x86_64/x87_stack.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

namespace cross::x86_64 {

void SimdSelection::place_label(unsigned label) {
    auto& inst = step(Op::LateLabel);
    inst.operands = {imm(label)};
    inst.has_side_effects = true;
}

void SimdSelection::branch(Op condition, unsigned label) {
    auto& inst = step(Op::LateJump);
    inst.operands = {imm(label)};
    inst.condition_predicate = condition;
    if (condition != Op::None) inst.uses = {flags()};
    inst.has_side_effects = true;
}

void SimdSelection::select_floating_constant() {
    const auto condition = value_.uses.front();
    const auto target = value_.defs.front();
    const auto truth = std::get<machine::ImmediateOperand>(value_.operands[1]).value;
    const auto falsity = std::get<machine::ImmediateOperand>(value_.operands[2]).value;
    const auto choice = static_cast<DoubleConstantSelect>(
        std::get<machine::ImmediateOperand>(value_.operands[3]).value);
    const auto acc = gpr("rax", 64);
    const auto other = gpr("rdx", 64);
    const auto output = color(target).value_or(xmm(0, target.mode.bits));
    if (choice == DoubleConstantSelect::Indexed) {
        // The masked integer is either zero or one table stride.
        const auto index = color(condition).value_or(other);
        if (!color(condition)) load_integer(condition, index);
        const auto base = index.id == acc.id ? other : acc;
        const bool single = target.mode.bits == 32;
        const auto pair = single
            ? scalar_literal({(truth << 32) | static_cast<std::uint32_t>(falsity), 0, machine::i64})
            : machine::LiteralPoolOperand{{falsity, truth, machine::i128}, {}, 0,
                                           machine::LiteralPoolKind::Vector};
        form(Op::ScalarLeaqLabel, {pair}, r(base));
        auto& access = step(single ? Op::ScalarIndexedMovss : Op::ScalarIndexedMovsd);
        access.defs = {output};
        access.operands = {r(output)};
        append_address(access, base, index,
                       std::get<machine::ImmediateOperand>(value_.operands[4]).value, {0, 0, machine::i64});
        access.may_load = true;
        store_float(target, output);
        return;
    }
    const auto load = [&](std::uint64_t bits, Reg destination) {
        if (bits <= std::numeric_limits<std::uint32_t>::max()) {
            form(Op::SimdMovl, {imm(bits)}, r(view(destination, 32)));
        } else if (std::in_range<std::int32_t>(static_cast<std::int64_t>(bits))) {
            form(Op::SimdMovq, {imm(bits, true)}, r(destination));
        } else {
            form(Op::SimdMovabsq, {imm(bits)}, r(destination));
        }
    };
    if (choice == DoubleConstantSelect::ConditionalMove) {
        const auto input = view(color(condition).value_or(acc), 8);
        if (!color(condition)) load_integer(condition, acc);
        wide_form(Op::SimdTestb, {r(input), r(input)});
        load(falsity, acc);
        load(truth, other);
        form(Op::ScalarCmovneq, {r(other)}, r(acc), true).uses.push_back(flags());
    } else {
        const auto mask = double_select_mask(truth ^ falsity);
        const auto input = color(condition);
        const Operand source = input ? Operand{r(view(*input, 8))}
                                     : Operand{slot(condition, 8)};
        auto& extend = form(Op::FrameMovzbl, {source}, r(view(acc, 32)));
        if (!input) extend.uses.push_back(condition);
        if (mask.bits != 1) {
            const bool dword = mask.bits <= std::numeric_limits<std::uint32_t>::max();
            const auto work = view(acc, dword ? 32 : 64);
            wide_form(dword ? Op::ScalarNegl : Op::SimdNegq, {}, r(work), true);
            wide_form(dword ? Op::SimdAndl : Op::SimdAndq,
                      {imm(mask.bits, !dword)}, r(work), true);
        }
        if (mask.shift != 0)
            wide_form(Op::SimdShlq, {imm(mask.shift)}, r(acc), true);
        if (falsity != 0) {
            load(falsity, other);
            wide_form(Op::SimdXorq, {r(other)}, r(acc), true);
        }
    }
    form(avx() ? Op::ScalarVmovq : Op::SimdMovq, {r(acc)}, r(output));
    store_float(target, output);
}

void SimdSelection::scalar_constant() {
    const auto literal = std::get<machine::ImmediateOperand>(value_.operands.front());
    const auto target = value_.defs.front();
    const auto bits = target.mode.bits;
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    if (bits == 128) {
        form(Op::SimdMovabsq, {imm(literal.value)}, r(rax));
        form(Op::SimdMovabsq, {imm(literal.high)}, r(rdx));
        store_halves(target, rax, rdx);
        return;
    }
    if (bits == 80) {
        if (options_.register_allocation && function_.labels.empty() &&
            ((!literal.value && !literal.high) ||
             (literal.value == (std::uint64_t{1} << 63) && literal.high == 0x3fff))) {
            step(literal.value ? Op::SimdFld1 : Op::SimdFldz).defs = {st(0)};
            x87_store(Op::SimdFstpt, slot(target, 80));
            return;
        }
        if (options_.register_allocation && function_.labels.empty() && double_literal_pool(options_)) {
            const auto entry = x87_literal(literal);
            const auto load = entry.mode.bits == 32 ? Op::SimdFlds :
                              entry.mode.bits == 64 ? Op::SimdFldl : Op::SimdFldt;
            form(load, {entry.mode.bits == 128
                ? machine::LiteralPoolOperand{entry, {}, 0, machine::LiteralPoolKind::Vector}
                : scalar_literal(entry)}).defs = {st(0)};
            x87_store(Op::SimdFstpt, slot(target, 80));
            return;
        }
        form(Op::SimdMovabsq, {imm(literal.value)}, r(rax));
        form(Op::SimdMovq, {r(rax)}, slot(target, 64));
        form(Op::SimdMovl, {imm(static_cast<std::uint16_t>(literal.high))}, r(view(rax, 32)));
        form(Op::SimdMovw, {r(view(rax, 16))}, slot(target, 16, 8));
        return;
    }
    if (value_.opcode == Op::Fconstant) {
        const auto resident = color(target);
        const bool cached = rematerialized_immediate(function_, target) != nullptr;
        if (cached && !resident) return;
        const auto dest = resident.value_or(xmm(0, bits));
        const bool single = bits == 32;
        const bool vex = cached && avx();
        const bool size = options_.optimize_for == OptimizationGoal::Size ||
                          options_.optimize_for == OptimizationGoal::MinimumSize;
        if (literal.value == 0) {
            zero(single ? (vex ? Op::SimdVxorps : Op::SimdXorps)
                        : (vex ? Op::SimdVxorpd : Op::SimdXorpd), dest, vex);
        } else if ((constrained_ || cached || size) && options_.code_model != CodeModel::Medium &&
                   options_.code_model != CodeModel::Large) {
            form(single ? Op::SimdLiteralLoadSs : Op::SimdLiteralLoadSd,
                 {scalar_literal(literal)}, r(dest));
        } else {
            const auto work = view(rax, bits);
            form(single ? Op::SimdMovl : Op::SimdMovabsq, {imm(literal.value)}, r(work));
            form(single ? Op::SimdMovd : Op::SimdMovq, {r(work)}, r(dest));
        }
        store_float(target, dest);
        return;
    }
    const auto dest = color(target).value_or(view(rax, bits));
    const auto signed_value = static_cast<std::int64_t>(literal.value);
    if (constrained_ && bits == 64) {
        form(Op::SimdMovabsq, {imm(literal.value)}, r(dest));
    } else if (literal.value == 0 && !constrained_) {
        zero(Op::SimdXorl, view(dest, 32), false);
        code_.back().defs.push_back(flags());
    } else if (bits == 64 && literal.value <= std::numeric_limits<std::uint32_t>::max()) {
        form(Op::SimdMovl, {imm(literal.value)}, r(view(dest, 32)));
    } else if (bits == 64 && std::in_range<std::int32_t>(signed_value)) {
        form(Op::SimdMovq, {imm(literal.value, true)}, r(dest));
    } else {
        const auto mask = bits == 64 ? std::numeric_limits<std::uint64_t>::max()
                                     : (std::uint64_t{1} << bits) - 1;
        form(bits == 64 ? Op::SimdMovabsq : integer_move(bits),
             {imm(literal.value & mask)}, r(dest));
    }
    store_integer(target, dest);
}

void SimdSelection::bit_operation(Diagnostics& diagnostics) {
    const auto source = value_.uses.front();
    const auto target = value_.defs.front();
    const auto bits = source.mode.bits;
    const auto dest = view(color(target).value_or(gpr("rax", bits)), bits);
    const auto input = color(source).value_or(dest);
    load_integer(source, input);
    if (value_.opcode == Op::Bswap) {
        const auto whole = std::max<unsigned>(bits, 32);
        move(integer_move(whole), view(input, whole), view(dest, whole));
        if (bits == 16)
            wide_form(Op::ScalarRolw, {imm(8)}, r(dest), true);
        else
            form(bits == 32 ? Op::ScalarBswapl : Op::ScalarBswapq, {}, r(dest), true);
    } else {
        const bool high_bit = value_.opcode == Op::HighBit;
        const bool leading = high_bit || value_.opcode == Op::Clz;
        const auto operation = leading ? CostedBitOperation::CountLeadingZeros
            : value_.opcode == Op::Ctz ? CostedBitOperation::CountTrailingZeros
                                       : CostedBitOperation::PopulationCount;
        const auto path = bit_operation_instructions(subtarget_, operation, bits);
        if (path.empty() && constrained_ && value_.opcode == Op::Popcount) {
            // BT masks a register index to the width of the input.
            // Count in the upper bits of the index, using only two GPRs.
            const unsigned width = std::max<unsigned>(bits, 32);
            const auto count = view(dest, 32);
            const auto loop = new_label();
            const auto next = new_label();
            zero(Op::SimdXorl, count, false);
            place_label(loop);
            form(width == 64 ? Op::SimdBtq : Op::SimdBtl, {r(view(count, width)), r(view(input, width))}).defs = {flags()};
            branch(Op::FlagsUge, next);
            wide_form(Op::SimdAddl, {imm(width)}, r(count), true);
            place_label(next);
            wide_form(Op::SimdAddl, {imm(1)}, r(count), true);
            form(Op::SimdTestl, {imm(bits - 1), r(count)}).defs = {flags()};
            branch(Op::FlagsNe, loop);
            wide_form(Op::SimdSubl, {imm(bits)}, r(count), true);
            wide_form(Op::SimdShrl, {imm(static_cast<unsigned>(std::countr_zero(width)))}, r(count), true);
            store_integer(target, count);
            return;
        }
        if (path.empty()) {
            diagnostics.error(value_.location, "unselected x86 bit operation '" +
                              std::string(opcode_name(value_.opcode)) + "'");
            return;
        }
        using I = x86_64::Instruction;
        if (path.front() == I::Bsrl || path.front() == I::Bsrq ||
            path.front() == I::Bsfl || path.front() == I::Bsfq) {
            if (constrained_) {
                const auto done = new_label();
                wide_form(leading ? (bits == 32 ? Op::ScalarBsrl : Op::SimdBsrq)
                                  : (bits == 32 ? Op::ScalarBsfl : Op::ScalarBsfq), {r(input)}, r(dest));
                branch(Op::FlagsNe, done);
                form(Op::SimdMovl, {imm(high_bit ? UINT32_MAX : leading ? 2 * bits - 1 : bits)}, r(view(dest, 32)));
                place_label(done);
                if (leading && !high_bit) wide_form(Op::SimdXorl, {imm(bits - 1)}, r(view(dest, 32)), true);
                store_integer(target, dest);
                return;
            }
            const auto rcx = gpr("rcx", bits);
            const auto scratch = dest == rcx ? gpr("rax", bits) : rcx;
            wide_form(leading ? (bits == 32 ? Op::ScalarBsrl : Op::SimdBsrq)
                              : (bits == 32 ? Op::ScalarBsfl : Op::ScalarBsfq),
                      {r(input)}, r(scratch));
            const auto zero = high_bit ? UINT32_MAX : leading ? 2 * bits - 1 : bits;
            form(Op::SimdMovl, {imm(zero)}, r(view(dest, 32)));
            form(bits == 32 ? Op::ScalarCmovnel : Op::ScalarCmovneq,
                 {r(scratch)}, r(dest), true).uses.push_back(flags());
            if (leading && !high_bit)
                wide_form(Op::SimdXorl, {imm(bits - 1)}, r(view(dest, 32)), true);
        } else {
            const auto op = value_.opcode == Op::Clz
                ? (bits == 32 ? Op::ScalarLzcntl : Op::ScalarLzcntq)
                : value_.opcode == Op::Ctz ? (bits == 32 ? Op::ScalarTzcntl : Op::ScalarTzcntq)
                                           : (bits == 32 ? Op::ScalarPopcntl : Op::ScalarPopcntq);
            wide_form(op, {r(input)}, r(dest));
        }
    }
    store_integer(target, dest);
}

// Round the magnitude once. Discarded bits are folded into the low
// bit before CVTSI, which lies below the f32/f64 rounding position.
void SimdSelection::integer128_to_float() {
    const auto source = value_.uses.front();
    const auto target = value_.defs.front();
    const auto rax = gpr("rax", 64);
    const auto rdx = gpr("rdx", 64);
    const auto rcx = gpr("rcx", 64);
    const auto r8 = gpr("r8", 64);
    const auto r9 = gpr("r9", 64);
    const auto r11 = gpr("r11", 64);
    const auto ecx = view(rcx, 32);
    const auto r8d = view(r8, 32);
    const auto r9d = view(r9, 32);
    const auto cl = view(rcx, 8);
    const auto narrowed = new_label();
    load_halves(source, rax, rdx);
    zero(Op::SimdXorl, r8d, false);
    code_.back().defs.push_back(flags());
    if (value_.opcode == Op::Sitofp) {
        const auto magnitude = new_label();
        wide_form(Op::SimdTestq, {r(rdx), r(rdx)});
        branch(Op::FlagsNotSign, magnitude);
        form(Op::SimdMovl, {imm(1)}, r(r8d));
        wide_form(Op::SimdNegq, {}, r(rax), true);
        wide_form(Op::SimdAdcq, {imm(0)}, r(rdx), true);
        wide_form(Op::SimdNegq, {}, r(rdx), true);
        place_label(magnitude);
    }
    zero(Op::SimdXorl, r9d, false);
    code_.back().defs.push_back(flags());
    wide_form(Op::SimdTestq, {r(rdx), r(rdx)});
    branch(Op::FlagsEq, narrowed);
    wide_form(Op::SimdBsrq, {r(rdx)}, r(rcx));
    move(Op::SimdMovq, rax, r11);
    wide_form(Op::SimdShrdq, {r(cl), r(rdx)}, r(rax), true);
    wide_form(Op::SimdShrq, {r(cl)}, r(rdx), true);
    wide_form(Op::SimdShrdq, {imm(1), r(rdx)}, r(rax), true);
    auto& shift = form(Op::ScalarLeal, {machine::FrameAddressOperand{rcx, 1}}, r(r9d));
    shift.may_load = false;
    form(Op::SimdMovl, {imm(64)}, r(ecx));
    wide_form(Op::SimdSubl, {r(r9d)}, r(ecx), true);
    wide_form(Op::SimdShlq, {r(cl)}, r(r11), true);
    wide_form(Op::SimdTestq, {r(r11), r(r11)});
    wide_form(Op::SimdSetne, {}, r(view(r11, 8)));
    form(Op::FrameMovzbl, {r(view(r11, 8))}, r(view(r11, 32)));
    wide_form(Op::SimdOrq, {r(r11)}, r(rax), true);
    place_label(narrowed);
    const auto bits = target.mode.bits;
    const auto result = xmm(0, bits);
    integer_lane_to_float(true, bits, rax, result);
    const auto acc = view(rax, bits);
    const auto exponent = view(r9, bits);
    const auto sign = view(r8, bits);
    const bool single = bits == 32;
    const auto transfer = single ? Op::SimdMovd : Op::SimdMovq;
    const auto shift_left = single ? Op::ScalarShll : Op::SimdShlq;
    form(transfer, {r(result)}, r(acc));
    wide_form(shift_left, {imm(single ? 23 : 52)}, r(exponent), true);
    wide_form(single ? Op::SimdAddl : Op::SimdAddq, {r(exponent)}, r(acc), true);
    wide_form(shift_left, {imm(bits - 1)}, r(sign), true);
    wide_form(single ? Op::SimdOrl : Op::SimdOrq, {r(sign)}, r(acc), true);
    form(transfer, {r(acc)}, r(result));
    store_float(target, result);
}

void SimdSelection::scalar_float_intrinsic() {
    const auto op = value_.opcode;
    const auto x = value_.uses.front();
    const auto target = value_.defs.front();
    const auto bits = x.mode.bits;
    const bool single = bits == 32;
    const auto x0 = xmm(0, bits);
    const auto x1 = !constrained_ ? xmm(1, bits) : op == Op::Fcopysign
        ? view(value_.clobbers.front(), bits) : *color(target);
    const auto x2 = xmm(2, bits);
    const auto operand = [&](Reg source, Reg scratch) {
        const auto reg = color(source).value_or(scratch);
        load_float(source, reg);
        return reg;
    };
    const auto binary = [&](Op sse, Op vex, Reg second, Reg first, Reg dest,
                            std::optional<Operand> immediate = {}, bool traps = false) {
        if (avx()) {
            if (immediate) form(vex, {*immediate, r(second), r(first)}, r(dest)).may_trap = traps;
            else form(vex, {r(second), r(first)}, r(dest)).may_trap = traps;
        } else {
            move(Op::SimdMovaps, first, dest);
            if (immediate) form(sse, {*immediate, r(second)}, r(dest), true).may_trap = traps;
            else form(sse, {r(second)}, r(dest), true).may_trap = traps;
        }
    };
    const auto and_op = single ? Op::ScalarAndps : Op::ScalarAndpd;
    const auto vand = single ? Op::ScalarVandps : Op::ScalarVandpd;
    const auto andn = single ? Op::ScalarAndnps : Op::ScalarAndnpd;
    const auto vandn = single ? Op::ScalarVandnps : Op::ScalarVandnpd;
    const auto or_op = single ? Op::ScalarOrps : Op::ScalarOrpd;
    const auto vor = single ? Op::ScalarVorps : Op::ScalarVorpd;
    if (op == Op::Fsqrt) {
        const auto input = operand(x, x0);
        const auto dest = color(target).value_or(x1);
        if (avx())
            form(single ? Op::ScalarVsqrtss : Op::ScalarVsqrtsd,
                 {r(input), r(input)}, r(dest)).may_trap = value_.may_trap;
        else
            form(single ? Op::ScalarSqrtss : Op::ScalarSqrtsd,
                 {r(input)}, r(dest)).may_trap = value_.may_trap;
        store_float(target, dest);
        return;
    }
    if (op == Op::Fabs || op == Op::Fcopysign) {
        const bool sign = op == Op::Fcopysign;
        if (constrained_ || literal_masks()) {
            const auto dest = color(target).value_or(x2);
            const auto value = operand(x, x0);
            if (sign) masked(and_op, vand, operand(value_.uses[1], x1), sign_mask(bits), x1);
            masked(and_op, vand, value, sign_mask(bits, true), dest);
            if (sign) binary(or_op, vor, x1, dest, dest);
            store_float(target, dest);
            return;
        }
        const auto mask = sign ? std::uint64_t{1} << (bits - 1)
                               : (std::uint64_t{1} << (bits - 1)) - 1;
        const auto acc = gpr("rax", bits);
        form(single ? Op::SimdMovl : Op::SimdMovabsq, {imm(mask, !single)}, r(acc));
        form(single ? Op::SimdMovd : Op::SimdMovq, {r(acc)}, r(x1));
        if (!sign) {
            binary(and_op, vand, x1, operand(x, x0), x2);
            store_float(target, x2);
        } else {
            binary(and_op, vand, x1, operand(value_.uses[1], x2), x2);
            binary(andn, vandn, operand(x, x0), x1, x1);
            binary(or_op, vor, x2, x1, x1);
            store_float(target, x1);
        }
        return;
    }
    const auto y = value_.uses[1];
    const auto left = operand(x, x0);
    if (constrained_ || (options_.floating_environment.traps &
         floating::exception_set(floating::Exception::Invalid)) != 0) {
        // A quiet NaN would trap on MINSS/MAXSS. Compare quietly and
        // choose y on unordered inputs unless only y is a NaN.
        const auto right = operand(y, x1);
        const auto compare = avx() ? (single ? Op::ScalarVucomiss : Op::ScalarVucomisd)
                                   : (single ? Op::SimdUcomiss : Op::SimdUcomisd);
        const auto compare_values = [&](Reg first, Reg second) {
            auto& inst = form(compare, {r(second), r(first)});
            inst.defs = {flags()};
            inst.may_trap = true;
        };
        const auto copy = avx() ? Op::SimdVmovaps : Op::SimdMovaps;
        const auto unordered = new_label();
        const auto take_left = new_label();
        const auto take_right = new_label();
        const auto done = new_label();
        compare_values(left, right);
        branch(Op::FlagsParity, unordered);
        branch(op == Op::Fmin ? Op::FlagsUgt : Op::FlagsUlt, take_right);
        place_label(take_left);
        move(copy, left, x1);
        jump(done);
        place_label(unordered);
        compare_values(left, left);
        branch(Op::FlagsNotParity, take_left);
        place_label(take_right);
        move(copy, right, x1);
        place_label(done);
    } else {
        const bool min = op == Op::Fmin;
        // MIN/MAX(y,x) gives x when unordered or equal. The ordered
        // mask substitutes y when x is NaN.
        binary(min ? (single ? Op::ScalarMinss : Op::ScalarMinsd)
                   : (single ? Op::ScalarMaxss : Op::ScalarMaxsd),
               min ? (single ? Op::ScalarVminss : Op::ScalarVminsd)
                   : (single ? Op::ScalarVmaxss : Op::ScalarVmaxsd),
               left, operand(y, x1), x1, {}, value_.may_trap);
        binary(single ? Op::ScalarCmpss : Op::ScalarCmpsd,
               single ? Op::ScalarVcmpss : Op::ScalarVcmpsd, left, left, x2, imm(7),
               value_.may_trap);
        binary(and_op, vand, x2, x1, x1);
        binary(andn, vandn, operand(y, x0), x2, x2);
        binary(or_op, vor, x2, x1, x1);
    }
    store_float(target, x1);
}

void SimdSelection::atomic_bits(Reg value, Reg work, bool load) {
    const bool fp = function_.virtual_register_classes[value.id] ==
                    machine::VirtualRegisterClass::Floating;
    if (!fp) {
        if (load) load_integer(value, work);
        else store_integer(value, work);
        return;
    }
    const auto scratch = xmm(0, work.mode.bits);
    const auto move = work.mode.bits == 32 ? Op::SimdMovd : Op::SimdMovq;
    if (load) {
        load_float(value, scratch);
        form(move, {r(scratch)}, r(work));
    } else {
        form(move, {r(work)}, r(scratch));
        store_float(value, scratch);
    }
}

void SimdSelection::atomic_update(mir::BinaryOperation op, Reg old, Reg rhs, Reg next,
                   bool floating, Diagnostics& diagnostics) {
    using Binary = mir::BinaryOperation;
    const auto bits = old.mode.bits;
    if (floating) {
        const auto x = xmm(0, bits);
        const auto y = xmm(1, bits);
        const auto transfer = bits == 32 ? Op::SimdMovd : Op::SimdMovq;
        const auto binary =
            op == Binary::Add ? (bits == 32 ? Op::SimdAddss : Op::SimdAddsd) :
            op == Binary::Subtract ? (bits == 32 ? Op::SimdSubss : Op::SimdSubsd) :
            op == Binary::Multiply ? (bits == 32 ? Op::SimdMulss : Op::SimdMulsd) :
            op == Binary::SignedDivide ? (bits == 32 ? Op::SimdDivss : Op::SimdDivsd) :
            Op::Invalid;
        if (binary == Op::Invalid) {
            diagnostics.error(value_.location, "unsupported floating atomic compound operation");
            return;
        }
        form(transfer, {r(old)}, r(x));
        form(transfer, {r(rhs)}, r(y));
        form(binary, {r(y)}, r(x), true).may_trap = value_.may_trap;
        form(transfer, {r(x)}, r(next));
        return;
    }
    const bool signed_division = op == Binary::SignedDivide || op == Binary::SignedRemainder;
    const bool remainder = op == Binary::SignedRemainder || op == Binary::UnsignedRemainder;
    if (signed_division || remainder || op == Binary::UnsignedDivide) {
        const auto width = bits == 64 ? 64U : 32U;
        const auto saved = gpr("rcx", width);
        const auto low = view(old, width);
        const auto high = view(next, width);
        const auto divisor = view(rhs, width);
        const auto copy = integer_move(width);
        move(copy, low, saved);
        if (bits < 32) {
            const auto extend = bits == 8 ? (signed_division ? Op::ScalarMovsbl : Op::FrameMovzbl)
                                           : (signed_division ? Op::ScalarMovswl : Op::SimdMovzwl);
            form(extend, {r(old)}, r(low));
            form(extend, {r(rhs)}, r(divisor));
        }
        if (signed_division) {
            auto& sign = form(width == 64 ? Op::SimdCqto : Op::ScalarCltd, {});
            sign.uses = {low};
            sign.defs = {high};
        } else {
            zero(width == 64 ? Op::SimdXorq : Op::SimdXorl, high, false);
            code_.back().defs.push_back(flags());
        }
        auto& divide = form(signed_division ? (width == 64 ? Op::SimdIdivq : Op::ScalarIdivl)
                                           : (width == 64 ? Op::SimdDivq : Op::ScalarDivl),
                            {r(divisor)});
        divide.uses.insert(divide.uses.end(), {low, high});
        divide.defs = {low, high};
        divide.clobbers = {flags()};
        divide.may_trap = true;
        if (!remainder) move(copy, low, high);
        move(copy, saved, low);
        return;
    }

    move(integer_move(bits), old, next);
    if (op == Binary::Multiply && bits == 8) {
        form(Op::FrameMovzbl, {r(next)}, r(view(next, 32)));
        form(Op::FrameMovzbl, {r(rhs)}, r(view(rhs, 32)));
        wide_form(Op::ScalarImull, {r(view(rhs, 32))}, r(view(next, 32)), true);
        return;
    }
    Op binary;
    if (op == Binary::ShiftLeft || op == Binary::ShiftRightArithmetic ||
        op == Binary::ShiftRightLogical) {
        move(Op::SimdMovl, view(rhs, 32), gpr("rcx", 32));
        rhs = gpr("rcx", 8);
        binary = op == Binary::ShiftLeft
            ? by_lane(bits, Op::ScalarShlb, Op::ScalarShlw, Op::ScalarShll, Op::SimdShlq)
            : op == Binary::ShiftRightArithmetic
                ? by_lane(bits, Op::ScalarSarb, Op::ScalarSarw, Op::ScalarSarl, Op::SimdSarq)
                : by_lane(bits, Op::ScalarShrb, Op::ScalarShrw, Op::SimdShrl, Op::SimdShrq);
    } else {
        switch (op) {
        case Binary::Add:
            binary = by_lane(bits, Op::SimdAddb, Op::SimdAddw, Op::SimdAddl, Op::SimdAddq);
            break;
        case Binary::Subtract:
            binary = by_lane(bits, Op::ScalarSubb, Op::ScalarSubw, Op::SimdSubl, Op::SimdSubq);
            break;
        case Binary::Multiply:
            binary = by_lane(bits, Op::Invalid, Op::ScalarImulw, Op::ScalarImull, Op::SimdImulq);
            break;
        case Binary::BitAnd:
            binary = by_lane(bits, Op::SimdAndb, Op::SimdAndw, Op::SimdAndl, Op::SimdAndq);
            break;
        case Binary::BitOr:
            binary = by_lane(bits, Op::SimdOrb, Op::SimdOrw, Op::SimdOrl, Op::SimdOrq);
            break;
        case Binary::BitXor:
            binary = by_lane(bits, Op::SimdXorb, Op::SimdXorw, Op::SimdXorl, Op::SimdXorq);
            break;
        default:
            diagnostics.error(value_.location, "unsupported integer atomic compound operation");
            return;
        }
    }
    wide_form(binary, {r(rhs)}, r(next), true);
}

void SimdSelection::atomic_pair() {
    const auto op = value_.opcode;
    const auto address = gpr("r11", 64);
    const auto expected = gpr("r10", 64);
    const auto lo = gpr("rax", 64);
    const auto hi = gpr("rdx", 64);
    const auto next_lo = gpr("rbx", 64);
    const auto next_hi = gpr("rcx", 64);
    const auto cell = machine::FrameAddressOperand{address, 0};
    const auto expected_lo = machine::FrameAddressOperand{expected, 0};
    const auto expected_hi = machine::FrameAddressOperand{expected, 8};
    load_integer(value_.uses[0], address);
    if (op == Op::AtomicCompareExchange) {
        load_integer(value_.uses[1], expected);
        load_halves(value_.uses[2], next_lo, next_hi);
        form(Op::SimdMovq, {expected_lo}, r(lo)).may_trap = true;
        form(Op::SimdMovq, {expected_hi}, r(hi)).may_trap = true;
    } else {
        form(Op::SimdMovl, {imm(0)}, r(view(lo, 32)));
        form(Op::SimdMovl, {imm(0)}, r(view(hi, 32)));
        if (op == Op::AtomicLoad) {
            move(Op::SimdMovl, view(lo, 32), view(next_lo, 32));
            move(Op::SimdMovl, view(hi, 32), view(next_hi, 32));
        } else {
            load_halves(value_.uses[1], next_lo, next_hi);
        }
    }
    const auto retry = new_label();
    if (op == Op::AtomicStore || op == Op::AtomicExchange) place_label(retry);
    auto& cas = form(Op::ScalarLockCmpxchg16b, {}, cell);
    cas.uses.insert(cas.uses.end(), {lo, hi, next_lo, next_hi});
    cas.defs = {lo, hi, flags()};
    cas.may_load = cas.may_store = cas.may_trap = cas.has_side_effects = true;
    if (op == Op::AtomicStore || op == Op::AtomicExchange) branch(Op::FlagsNe, retry);
    if (op == Op::AtomicStore) return;
    if (op != Op::AtomicCompareExchange) {
        store_halves(value_.defs.front(), lo, hi);
        return;
    }
    const auto failed = new_label();
    const auto done = new_label();
    branch(Op::FlagsNe, failed);
    form(Op::SimdMovl, {imm(1)}, r(view(lo, 32)));
    jump(done);
    place_label(failed);
    form(Op::SimdMovq, {r(lo)}, expected_lo).may_trap = true;
    form(Op::SimdMovq, {r(hi)}, expected_hi).may_trap = true;
    form(Op::SimdMovl, {imm(0)}, r(view(lo, 32)));
    place_label(done);
    atomic_bits(value_.defs.front(), lo, false);
}

void SimdSelection::atomic(Diagnostics& diagnostics) {
    const auto op = value_.opcode;
    const auto metadata = std::get<machine::ImmediateOperand>(value_.operands.back());
    const bool sequential = (metadata.high & 0xffU) ==
                            static_cast<unsigned>(mir::MemoryOrder::SeqCst);
    if (op == Op::AtomicThreadFence || op == Op::AtomicSignalFence) {
        auto& fence = step(op == Op::AtomicThreadFence && sequential ? Op::ScalarMfence
                                                                     : Op::AtomicCompilerFence);
        fence.has_side_effects = true;
        return;
    }
    const auto bits = static_cast<unsigned>(metadata.value);
    if (bits == 128 && subtarget_.has_feature("cx16")) {
        for (const auto name : {"rax", "rdx", "rbx", "rcx"}) {
            if (register_reserved(subtarget_.target(), options_, *abi_model(function_.abi), name)) {
                diagnostics.error(value_.location, "reserved register '" + std::string(name) +
                    "' is required by x86-64 instruction 'cmpxchg16b'");
                return;
            }
        }
        atomic_pair();
        return;
    }
    if (bits != 8 && bits != 16 && bits != 32 && bits != 64) {
        diagnostics.error(value_.location,
            "x86-64 runtime-free atomics require an 8-, 16-, 32-, or 64-bit scalar");
        return;
    }
    if (const auto locked = locked_update(op, bits); value_.defs.empty() && locked != Op::Invalid) {
        // A locked memory destination suffices when no one needs
        // the old value. Neither input is destructive.
        const auto base = color(value_.uses[0]);
        const auto data = color(value_.uses[1]);
        const auto pointer = base.value_or(gpr(data && data->id == gpr("r11", bits).id ? "rax" : "r11", 64));
        const auto source = data.value_or(gpr(pointer.id == gpr("rax", 64).id ? "r11" : "rax", bits));
        load_integer(value_.uses[0], pointer);
        load_integer(value_.uses[1], source);
        auto& update = form(locked, {r(source)}, machine::FrameAddressOperand{pointer, 0});
        update.clobbers = {flags()};
        update.may_load = update.has_side_effects = update.may_trap = true;
        return;
    }
    const auto pointer = gpr("r11", 64);
    const auto address = machine::FrameAddressOperand{pointer, 0};
    const auto acc = gpr("rax", bits);
    const auto rhs = gpr("r10", bits);
    const auto next = gpr("rdx", bits);
    const auto copy = integer_move(bits);
    load_integer(value_.uses[0], pointer);
    const auto read = [&] {
        auto& inst = form(copy, {address}, r(acc));
        inst.has_side_effects = true;
        inst.may_trap = true;
    };
    const auto write = [&](Op opcode, bool reads) {
        auto& inst = form(opcode, {r(acc)}, address);
        inst.may_load = reads;
        inst.has_side_effects = true;
        inst.may_trap = true;
        if (reads) inst.defs = {acc};
        return &inst;
    };
    const auto compare_exchange = [&] {
        if (register_reserved(subtarget_.target(), options_, *abi_model(function_.abi), "rax"))
            diagnostics.error(value_.location, "reserved register 'rax' is required by x86-64 instruction 'cmpxchg'");
        auto& inst = form(by_lane(bits, Op::ScalarLockCmpxchgb, Op::ScalarLockCmpxchgw,
                                  Op::ScalarLockCmpxchgl, Op::ScalarLockCmpxchgq),
                          {r(next)}, address);
        inst.uses.push_back(acc);
        inst.defs = {acc, flags()};
        inst.has_side_effects = true;
        inst.may_load = true;
        inst.may_trap = true;
    };
    if (op == Op::AtomicLoad) {
        read();
    } else if (op == Op::AtomicStore || op == Op::AtomicExchange) {
        atomic_bits(value_.uses[1], acc, true);
        if (op == Op::AtomicExchange || sequential)
            write(by_lane(bits, Op::ScalarXchgb, Op::ScalarXchgw, Op::ScalarXchgl, Op::ScalarXchgq), true);
        else
            write(copy, false);
        if (op == Op::AtomicStore) return;
    } else if (op == Op::AtomicFetchAdd || op == Op::AtomicFetchSub) {
        atomic_bits(value_.uses[1], acc, true);
        if (op == Op::AtomicFetchSub)
            wide_form(by_lane(bits, Op::ScalarNegb, Op::ScalarNegw, Op::ScalarNegl, Op::SimdNegq),
                      {}, r(acc), true);
        auto& inst = *write(by_lane(bits, Op::ScalarLockXaddb, Op::ScalarLockXaddw,
                                    Op::ScalarLockXaddl, Op::ScalarLockXaddq), true);
        inst.clobbers = {flags()};
    } else if (op == Op::AtomicCompareExchange) {
        const auto expected = gpr("r10", 64);
        load_integer(value_.uses[1], expected);
        atomic_bits(value_.uses[2], next, true);
        const auto expected_cell = machine::FrameAddressOperand{expected, 0};
        form(copy, {expected_cell}, r(acc)).may_trap = true;
        compare_exchange();
        const auto failed = new_label();
        const auto done = new_label();
        branch(Op::FlagsNe, failed);
        const auto eax = view(acc, 32);
        form(Op::SimdMovl, {imm(1)}, r(eax));
        jump(done);
        place_label(failed);
        form(copy, {r(acc)}, expected_cell).may_trap = true;
        zero(Op::SimdXorl, eax, false);
        code_.back().defs.push_back(flags());
        place_label(done);
    } else {
        using Binary = mir::BinaryOperation;
        const auto binary = op == Op::AtomicFetchAnd ? Binary::BitAnd :
                            op == Op::AtomicFetchOr ? Binary::BitOr :
                            op == Op::AtomicFetchXor ? Binary::BitXor :
                            static_cast<Binary>((metadata.high >> 24U) & 0xffU);
        atomic_bits(value_.uses[1], rhs, true);
        read();
        const auto retry = new_label();
        place_label(retry);
        atomic_update(binary, acc, rhs, next, metadata.high & (1ULL << 16U), diagnostics);
        compare_exchange();
        branch(Op::FlagsNe, retry);
    }
    atomic_bits(value_.defs.front(), acc, false);
}

} // namespace cross::x86_64
