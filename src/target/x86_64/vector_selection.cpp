// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/final_words.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/simd_selection.hpp"
#include "target/x86_64/symbols.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <ranges>
#include <utility>

namespace cross::x86_64 {

namespace {

machine::LiteralPoolOperand swap16_literal(std::uint16_t bits) {
    return {{0x0607040502030001ULL, 0x0e0f0c0d0a0b0809ULL, {bits}},
            {}, 0, machine::LiteralPoolKind::BytePattern};
}

} // namespace

SimdSelection::Operand SimdSelection::imm(std::uint64_t value, bool is_signed) {
    return machine::ImmediateOperand{value, 0, machine::i64, is_signed};
}

std::optional<SimdSelection::Reg> SimdSelection::color(Reg value) const {
    if (const auto unit = register_unit(function_, value))
        return Reg::physical_register({static_cast<std::uint32_t>(*unit)}, value.mode);
    return std::nullopt;
}

std::optional<SimdSelection::Reg> SimdSelection::resident(Reg value, unsigned bits) const {
    return value.mode.bits == bits ? color(value) : std::nullopt;
}

machine::StackSlotOperand SimdSelection::slot(Reg value, unsigned bits, unsigned offset) const {
    return {homes_[value.id].value(), static_cast<std::int32_t>(offset), mode(bits)};
}

machine::StackSlotOperand SimdSelection::lane_slot(Reg value, unsigned bits, unsigned lane) const {
    return slot(value, bits, lane * (bits / 8U));
}

machine::Instruction& SimdSelection::step(Op opcode) {
    machine::Instruction inst;
    inst.opcode = opcode;
    inst.location = value_.location;
    inst.inline_site = value_.inline_site;
    inst.take_debug_place(value_);
    inst.is_volatile_access = value_.is_volatile_access;
    inst.abi_copy_endpoints = value_.abi_copy_endpoints;
    return code_.emplace_back(std::move(inst));
}

machine::Instruction& SimdSelection::form(Op opcode, std::initializer_list<Operand> inputs,
                           std::optional<Operand> output, bool tied) {
    auto& inst = step(opcode);
    inst.operands.assign(inputs);
    const auto thread_base = [&](const Operand& operand) {
        const auto* symbol = std::get_if<machine::SymbolOperand>(&operand);
        if (symbol && initial_exec_memory(*symbol)) inst.uses.push_back(gpr("r11", 64));
    };
    for (const auto& input : inputs) {
        thread_base(input);
        if (const auto* reg = std::get_if<machine::RegisterOperand>(&input))
            inst.uses.push_back(reg->value);
        if (std::holds_alternative<machine::StackSlotOperand>(input) ||
            std::holds_alternative<machine::SymbolOperand>(input) ||
            std::holds_alternative<machine::LiteralPoolOperand>(input) ||
            std::holds_alternative<machine::AbiStackOperand>(input)) inst.may_load = true;
        if (const auto* address = std::get_if<machine::FrameAddressOperand>(&input)) {
            inst.uses.push_back(address->base);
            inst.may_load = true;
        }
    }
    if (output) {
        if (const auto* reg = std::get_if<machine::RegisterOperand>(&*output)) {
            inst.defs.push_back(reg->value);
            if (tied) {
                inst.ties.push_back({0, static_cast<std::uint16_t>(inst.uses.size())});
                inst.uses.push_back(reg->value);
            }
        } else {
            inst.may_store = true;
            thread_base(*output);
            if (const auto* address = std::get_if<machine::FrameAddressOperand>(&*output))
                inst.uses.push_back(address->base);
        }
        inst.operands.push_back(std::move(*output));
    }
    preserve_slot_access(value_, inst);
    return inst;
}

void SimdSelection::move(Op opcode, Reg from, Reg to) {
    if (from.id != to.id) form(opcode, {r(from)}, r(to));
}

void SimdSelection::zero(Op op, Reg reg, bool vex) {
    auto& inst = vex ? form(op, {r(reg), r(reg)}, r(reg))
                     : form(op, {r(reg)}, r(reg));
    inst.uses.clear();
}

void SimdSelection::zero_word(Reg reg) {
    // XOR with itself defines the whole GPR without reading it.
    zero(Op::SimdXorl, view(reg, 32), false);
    code_.back().defs.push_back(flags());
}

void SimdSelection::all_ones(Reg reg, bool vex) {
    zero(vex ? Op::SimdVpcmpeqd : Op::SimdPcmpeqd, reg, vex);
}

void SimdSelection::vector_zero(Reg reg) {
    zero(reg.mode.bits == 512 ? Op::SimdVpxord : avx() ? Op::SimdVxorps : Op::SimdPxor,
         reg, avx());
}

void SimdSelection::vector_move(Operand from, Operand to) {
    append_location_move(code_, value_, Op::PackedMove, std::move(from), std::move(to));
}

SimdSelection::Reg SimdSelection::load_vector(Reg value, unsigned scratch, unsigned chunk, unsigned bits) {
    if (const auto assigned = resident(value, bits)) return *assigned;
    const auto reg = xmm(scratch, bits);
    if (is_rematerialized_zero_vector(function_, value)) {
        vector_zero(reg);
    } else {
        vector_move(slot(value, bits, chunk * (bits / 8U)), r(reg));
        code_.back().uses.push_back(value);
    }
    return reg;
}

void SimdSelection::store_vector(Reg value, Reg from, unsigned chunk) {
    const auto bits = from.mode.bits;
    if (const auto assigned = resident(value, bits)) {
        vector_move(r(from), r(*assigned));
    } else {
        vector_move(r(from), slot(value, bits, chunk * (bits / 8U)));
    }
}

void SimdSelection::copy_vector(Reg from, Reg to) {
    const auto bits = memory_vector_width(subtarget_, from);
    if (const auto assigned = resident(to, bits);
        assigned && is_rematerialized_zero_vector(function_, from)) {
        vector_zero(*assigned);
        return;
    }
    for (unsigned chunk = 0; chunk < from.mode.bits / bits; ++chunk)
        store_vector(to, load_vector(from, 0, chunk, bits), chunk);
}

SimdSelection::Op SimdSelection::integer_move(unsigned bits) {
    return bits == 64 ? Op::SimdMovq : bits == 32 ? Op::SimdMovl :
           bits == 16 ? Op::SimdMovw : Op::SimdMovb;
}

void SimdSelection::load_integer(Reg value, Reg reg) {
    const auto bits = value.mode.bits;
    reg = view(reg, bits);
    if (const auto assigned = color(value)) {
        move(integer_move(bits), *assigned, reg);
    } else if (const auto* immediate = rematerialized_immediate(function_, value)) {
        form(bits == 64 ? Op::SimdMovabsq : integer_move(bits), {*immediate}, r(reg));
    } else {
        form(integer_move(bits), {slot(value, bits)}, r(reg)).uses.push_back(value);
    }
}

void SimdSelection::store_integer(Reg value, Reg reg) {
    const auto bits = value.mode.bits;
    reg = view(reg, bits);
    if (const auto assigned = color(value)) move(integer_move(bits), reg, *assigned);
    else form(integer_move(bits), {r(reg)}, slot(value, bits));
}

void SimdSelection::load_float(Reg value, Reg reg) {
    const auto bits = value.mode.bits;
    reg = view(reg, bits);
    if (bits == 80 || bits == 128) {
        form(Op::ScalarMovdqu, {slot(value, 128)}, r(view(reg, 128))).uses.push_back(value);
    } else if (const auto assigned = color(value)) {
        move(Op::SimdMovaps, *assigned, reg);
    } else if (const auto* literal = rematerialized_immediate(function_, value)) {
        if (literal->value == 0) {
            zero(bits == 32 ? (avx() ? Op::SimdVxorps : Op::SimdXorps)
                            : (avx() ? Op::SimdVxorpd : Op::SimdXorpd), reg, avx());
        } else {
            form(bits == 32 ? Op::SimdLiteralLoadSs : Op::SimdLiteralLoadSd,
                 {scalar_literal(*literal)}, r(reg));
        }
    } else {
        form(bits == 32 ? Op::SimdMovss : Op::SimdMovsd,
             {slot(value, bits)}, r(reg)).uses.push_back(value);
    }
}

void SimdSelection::store_float(Reg value, Reg reg) {
    const auto bits = value.mode.bits;
    reg = view(reg, bits);
    if (bits == 80 || bits == 128) form(Op::ScalarMovdqu, {r(view(reg, 128))}, slot(value, 128));
    else if (const auto assigned = color(value)) move(Op::SimdMovaps, reg, *assigned);
    else form(bits == 32 ? Op::SimdMovss : Op::SimdMovsd, {r(reg)}, slot(value, bits));
}

void SimdSelection::load_integer_lane(Reg value, unsigned bits, unsigned lane, Reg reg, bool signed_value) {
    if (is_rematerialized_zero_vector(function_, value)) {
        zero(Op::SimdXorl, view(reg, 32), false);
        code_.back().clobbers.push_back(flags());
        return;
    }
    const auto opcode = bits == 8 ? (signed_value ? Op::SimdMovsbq : Op::SimdMovzbq) :
                        bits == 16 ? (signed_value ? Op::SimdMovswq : Op::SimdMovzwq) :
                        bits == 32 ? (signed_value ? Op::SimdMovslq : Op::SimdMovl) :
                                     Op::SimdMovq;
    form(opcode, {lane_slot(value, bits, lane)},
         r(view(reg, bits == 32 && !signed_value ? 32 : 64))).uses.push_back(value);
}

SimdSelection::Op SimdSelection::by_lane(unsigned bits, Op b, Op w, Op d, Op q) {
    return bits == 8 ? b : bits == 16 ? w : bits == 32 ? d : q;
}

void SimdSelection::shift_sign_bit(Reg bias, unsigned bits) {
    all_ones(bias, true);
    form(bits == 16 ? Op::SimdVpsllw : bits == 32 ? Op::SimdVpslld : Op::SimdVpsllq,
         {imm(bits - 1), r(bias)}, r(bias));
}

void SimdSelection::sign_bias(Reg bias, unsigned bits, bool vex) {
    const auto eax = gpr("rax", 32);
    if (!vex) {
        form(Op::SimdMovl, {imm(bits == 8 ? 0x80808080 : bits == 16 ? 0x80008000 : 0x80000000)},
             r(eax));
        form(Op::SimdMovd, {r(eax)}, r(bias));
        form(Op::SimdPshufd, {imm(0), r(bias)}, r(bias));
    } else if (bits == 8) {
        form(Op::SimdMovl, {imm(128)}, r(eax));
        form(Op::SimdVmovd, {r(eax)}, r(view(bias, 128)));
        form(Op::SimdVpbroadcastb, {r(view(bias, 128))}, r(bias));
    } else {
        shift_sign_bit(bias, bits);
    }
}

void SimdSelection::mask_to_vector(Reg mask, unsigned bits) {
    const auto source = gpr("rax", bits == 64 ? 64 : 32);
    form(integer_move(source.mode.bits), {imm(std::uint64_t(-1), true)}, r(source));
    auto& broadcast = form(by_lane(bits, Op::SimdMaskedBroadcastB, Op::SimdMaskedBroadcastW,
                                      Op::SimdMaskedBroadcastD, Op::SimdMaskedBroadcastQ),
                           {r(source)}, r(xmm(0, 512)));
    broadcast.operands.push_back(r(mask));
    broadcast.uses.push_back(mask);
}

void SimdSelection::compare_lanes(const VectorShape& shape) {
    const auto target = value_.defs.front();
    const auto bits = shape.element_bits;
    const auto opcode = value_.opcode;
    const bool signed_compare = opcode == Op::VcmpSlt || opcode == Op::VcmpSle ||
                                opcode == Op::VcmpSgt || opcode == Op::VcmpSge;
    const auto condition = opcode == Op::VcmpEq ? Op::SimdSete :
        opcode == Op::VcmpNe ? Op::SimdSetne :
        opcode == Op::VcmpSlt ? Op::SimdSetl :
        opcode == Op::VcmpSle ? Op::SimdSetle :
        opcode == Op::VcmpSgt ? Op::SimdSetg :
        opcode == Op::VcmpSge ? Op::SimdSetge :
        opcode == Op::VcmpUlt ? Op::SimdSetb :
        opcode == Op::VcmpUle ? Op::SimdSetbe :
        opcode == Op::VcmpUgt ? Op::SimdSeta : Op::SimdSetae;
    const auto left = gpr("rax", 64);
    const auto right = gpr("r10", 64);
    for (unsigned lane = 0; lane < shape.lanes; ++lane) {
        load_integer_lane(value_.uses[0], bits, lane, left, shape.signed_integer);
        load_integer_lane(value_.uses[1], bits, lane, right, signed_compare);
        form(Op::SimdCmpq, {r(right), r(left)}).defs = {flags()};
        form(condition, {}, r(view(left, 8))).uses.push_back(flags());
        form(Op::SimdMovzbq, {r(view(left, 8))}, r(left));
        form(Op::SimdNegq, {}, r(left), true).clobbers = {flags()};
        form(integer_move(bits), {r(view(left, bits))}, lane_slot(target, bits, lane));
    }
}

SimdSelection::Op SimdSelection::compare(const VectorShape& shape, bool branch) {
    const auto target = branch ? Reg{} : value_.defs.front();
    const auto bits = shape.element_bits;
    auto width = branch ? value_.uses.front().mode.bits
        : shape.floating ? floating_operation_width(subtarget_, options_, target)
                         : integer_operation_width(subtarget_, options_, value_, shape);
    if (width == 512 && !comparison_mask_) {
        width = shape.floating ? 256 : 0;
        for (const auto candidate : {256U, 128U}) {
            if (width || !packed_integer_operation_supported(
                    subtarget_, value_.opcode, bits, candidate, false)) continue;
            width = candidate;
        }
    }
    if (!width) {
        compare_lanes(shape);
        return Op::None;
    }
    const auto opcode = branch
        ? machine::TargetOpcodeId{static_cast<std::uint32_t>(std::get<machine::ImmediateOperand>(
            value_.operands[value_.operands.size() - 2]).value)}
        : value_.opcode;
    const bool equal = opcode == Op::VcmpEq || opcode == Op::VcmpNe;
    const bool unsigned_compare = opcode == Op::VcmpUlt || opcode == Op::VcmpUle ||
                                  opcode == Op::VcmpUgt || opcode == Op::VcmpUge;
    const bool invert = opcode == Op::VcmpNe || opcode == Op::VcmpSle || opcode == Op::VcmpUle ||
                        opcode == Op::VcmpSge || opcode == Op::VcmpUge;
    const bool swap = shape.floating ? opcode == Op::VcmpSgt || opcode == Op::VcmpSge :
                      opcode == Op::VcmpSlt || opcode == Op::VcmpUlt ||
                      opcode == Op::VcmpSge || opcode == Op::VcmpUge;
    const bool vex = shape.floating ? avx() : vex_packed_integer_form(subtarget_, width);
    auto predicate = *packed_vector_compare_predicate(opcode);
    if (shape.floating && swap) predicate = opcode == Op::VcmpSgt ? 1 : 2;
    const bool supplied_mask = branch && value_.uses.size() == 3;
    const bool test_all = supplied_mask && invert;
    const auto packed_compare = [&] {
        if (shape.floating)
            return bits == 32 ? (vex ? Op::SimdVcmpps : Op::SimdCmpps) :
                                (vex ? Op::SimdVcmppd : Op::SimdCmppd);
        if (width == 512) {
            return unsigned_compare ?
                by_lane(bits, Op::SimdVpcmpub, Op::SimdVpcmpuw, Op::SimdVpcmpud, Op::SimdVpcmpuq) :
                by_lane(bits, Op::SimdVpcmpb, Op::SimdVpcmpw, Op::SimdVpcmpd, Op::SimdVpcmpq);
        }
        if (equal) return vex ?
            by_lane(bits, Op::SimdVpcmpeqb, Op::SimdVpcmpeqw, Op::SimdVpcmpeqd, Op::SimdVpcmpeqq) :
            by_lane(bits, Op::SimdPcmpeqb, Op::SimdPcmpeqw, Op::SimdPcmpeqd, Op::SimdPcmpeqq);
        return vex ?
            by_lane(bits, Op::SimdVpcmpgtb, Op::SimdVpcmpgtw, Op::SimdVpcmpgtd, Op::SimdVpcmpgtq) :
            by_lane(bits, Op::SimdPcmpgtb, Op::SimdPcmpgtw, Op::SimdPcmpgtd, Op::SimdPcmpgtq);
    }();
    const auto chunks = branch ? 1U : target.mode.bits / width;
    for (unsigned chunk = 0; chunk < chunks; ++chunk) {
        auto left = load_vector(value_.uses[0], 0, chunk, width);
        auto right = load_vector(value_.uses[1], 1, chunk, width);
        const auto scratch = xmm(2, width);
        const auto bias = supplied_mask ? load_vector(value_.uses[2], 2, chunk, width) : scratch;
        if (width == 512) {
            const auto mask = Reg::physical_register({comparison_mask_->storage_id},
                                                     mode(width / bits));
            if (shape.floating && swap) std::swap(left, right);
            form(packed_compare, {imm(predicate), r(right), r(left)}, r(mask)).may_trap = value_.may_trap;
            mask_to_vector(mask, bits);
            store_vector(target, xmm(0, 512), chunk);
            continue;
        }
        const bool split = !shape.floating && !vex && bits == 64 &&
                           !subtarget_.has_feature(equal ? Feature::Sse41 : Feature::Sse42);
        if (unsigned_compare && !split) {
            if (!supplied_mask) sign_bias(bias, bits, vex);
            const auto x0 = xmm(0, width);
            const auto x1 = xmm(1, width);
            if (vex) {
                form(Op::SimdVpxor, {r(bias), r(left)}, r(x0));
                form(Op::SimdVpxor, {r(bias), r(right)}, r(x1));
            } else {
                move(Op::SimdMovdqa, left, x0);
                form(Op::SimdPxor, {r(bias)}, r(x0), true);
                move(Op::SimdMovdqa, right, x1);
                form(Op::SimdPxor, {r(bias)}, r(x1), true);
            }
            left = x0;
            right = x1;
        }
        if (swap) std::swap(left, right);
        const auto color = branch ? std::optional<Reg>{} : resident(target, width);
        auto destination = color.value_or(xmm(shape.floating ? 2 : 0, width));
        if (split) {
            // The scratch numbers follow the loads, even after a swap.
            const auto x = xmm(swap ? 1 : 0);
            const auto y = xmm(swap ? 0 : 1);
            move(Op::SimdMovdqa, left, x);
            if (equal) {
                form(Op::SimdPcmpeqd, {r(right)}, r(x), true);
                form(Op::SimdPshufd, {imm(0xb1), r(x)}, r(scratch));
                form(Op::SimdPand, {r(scratch)}, r(x), true);
                destination = x;
            } else {
                // With equal signs, x > y iff y - x is negative.
                // Otherwise take the sign of x (unsigned) or y
                // (signed). Broadcast the selected high bit.
                move(Op::SimdMovdqa, right, y);
                move(Op::SimdMovdqa, y, scratch);
                form(Op::SimdPsubq, {r(x)}, r(scratch), true);
                const auto sign = unsigned_compare ? x : y;
                destination = unsigned_compare ? y : x;
                form(Op::SimdPxor, {r(sign)}, r(destination), true);
                form(Op::SimdPxor, {r(scratch)}, r(sign), true);
                form(Op::SimdPand, {r(sign)}, r(destination), true);
                form(Op::SimdPxor, {r(scratch)}, r(destination), true);
                form(Op::SimdPsrad, {imm(31)}, r(destination), true);
                form(Op::SimdPshufd, {imm(0xf5), r(destination)}, r(destination));
            }
        } else if (vex) {
            if (shape.floating)
                form(packed_compare, {imm(predicate), r(right), r(left)}, r(destination)).may_trap = value_.may_trap;
            else
                form(packed_compare, {r(right), r(left)}, r(destination));
        } else {
            if (!color || destination == right) {
                destination = left == xmm(0) || left == xmm(1)
                    ? left : xmm(right == xmm(0) ? 1 : 0);
            }
            move(shape.floating ? Op::SimdMovaps : Op::SimdMovdqa, left, destination);
            if (shape.floating)
                form(packed_compare, {imm(predicate), r(right)}, r(destination), true).may_trap = value_.may_trap;
            else
                form(packed_compare, {r(right)}, r(destination), true);
        }
        if (invert && !shape.floating && !test_all) {
            all_ones(scratch, vex);
            if (vex) form(Op::SimdVpxor, {r(scratch), r(destination)}, r(destination));
            else form(Op::SimdPxor, {r(scratch)}, r(destination), true);
        }
        if (branch) {
            form(Op::SimdVptest, {r(test_all ? bias : destination), r(destination)}).defs = {flags()};
            return test_all ? Op::FlagsUlt : Op::FlagsEq;
        }
        store_vector(target, destination, chunk);
    }
    return Op::None;
}

void SimdSelection::shuffle() {
    const auto target = value_.defs.front();
    if (value_.opcode == Op::Vbswap16Mask) {
        const auto width = memory_vector_width(subtarget_, target);
        const auto destination = resident(target, width).value_or(xmm(2, width));
        for (unsigned chunk = 0; chunk < target.mode.bits / width; ++chunk) {
            form(width == 512 ? Op::SimdSwapVmovdqu64 : avx() ? Op::SimdSwapVmovdqu : Op::SimdSwapMovdqu,
                 {swap16_literal(static_cast<std::uint16_t>(width))}, r(destination));
            store_vector(target, destination, chunk);
        }
        return;
    }

    step(Op::SimdSwapLiteralAnchor).operands = {swap16_literal(target.mode.bits)};
    const auto preferred = preferred_vector_width(options_);
    const auto width = preferred >= 512 && target.mode.bits >= 512 &&
                        subtarget_.has_feature(Feature::Avx512bw) ? 512U
        : preferred >= 256 && target.mode.bits >= 256 &&
          subtarget_.has_feature(Feature::Avx2) ? 256U : 128U;
    const bool vex = width != 128 || avx();
    const auto source = value_.uses.front();
    const auto assigned = resident(target, width);
    auto destination = assigned.value_or(xmm(resident(source, width) ? 2 : 0, width));
    for (unsigned chunk = 0; chunk < target.mode.bits / width; ++chunk) {
        const auto input = load_vector(source, 0, chunk, width);
        const bool has_mask = value_.uses.size() >= 2;
        const auto mask = has_mask ? load_vector(value_.uses[1], 1, chunk, width) : Reg{};
        if (!vex) move(Op::SimdMovdqa, input, destination);
        if (has_mask) {
            if (vex) form(Op::SimdVpshufb, {r(mask), r(input)}, r(destination));
            else form(Op::SimdPshufb, {r(mask)}, r(destination), true);
        } else {
            const auto literal = swap16_literal(static_cast<std::uint16_t>(width));
            if (vex) form(Op::SimdSwapVpshufb, {literal, r(input)}, r(destination));
            else form(Op::SimdSwapPshufb, {literal}, r(destination), true);
        }
        store_vector(target, destination, chunk);
    }
}

void SimdSelection::sign_mask(const VectorShape& shape) {
    const auto target = value_.defs.front();
    const auto width = memory_vector_width(subtarget_, target);
    const auto destination = resident(target, width).value_or(xmm(0, width));
    for (unsigned chunk = 0; chunk < target.mode.bits / width; ++chunk) {
        if (shape.element_bits == 8) {
            all_ones(destination, true);
            form(Op::SimdVpsllw, {imm(15), r(destination)}, r(destination));
            const auto scratch = xmm(2, width);
            form(Op::SimdVpsrlw, {imm(8), r(destination)}, r(scratch));
            form(Op::SimdVpor, {r(scratch), r(destination)}, r(destination));
        } else {
            shift_sign_bit(destination, shape.element_bits);
        }
        store_vector(target, destination, chunk);
    }
}

SimdSelection::Op SimdSelection::broadcast_opcode(const VectorShape& shape) {
    if (shape.floating) return shape.element_bits == 32 ? Op::SimdVbroadcastss : Op::SimdVbroadcastsd;
    return by_lane(shape.element_bits, Op::SimdVpbroadcastb, Op::SimdVpbroadcastw,
                   Op::SimdVpbroadcastd, Op::SimdVpbroadcastq);
}

void SimdSelection::splat(const VectorShape& shape) {
    const auto target = value_.defs.front();
    if (is_rematerialized_zero_vector(function_, target)) return;
    const auto bits = shape.element_bits;
    const auto* constant = value_.opcode == Op::VsplatConstant
        ? &std::get<machine::ImmediateOperand>(value_.operands.front()) : nullptr;
    const auto source = constant ? Reg{} : value_.uses.front();
    const auto preferred = preferred_vector_width(options_);
    unsigned wide = 0;
    if (preferred >= 512 && target.mode.bits >= 512 && subtarget_.has_feature(Feature::Avx512f) &&
        (shape.floating || bits >= 32 || subtarget_.has_feature(Feature::Avx512bw))) {
        wide = 512;
    } else if (preferred >= 256 && target.mode.bits >= 256 &&
               (shape.floating ? avx() : subtarget_.has_feature(Feature::Avx2))) {
        wide = 256;
    }
    const auto width = wide ? wide : 128U;
    const auto destination = resident(target, width).value_or(xmm(0, width));
    if (constant && constant->value == 0 && constant->high == 0) {
        const auto op = shape.floating ? (bits == 32 ? (avx() ? Op::SimdVxorps : Op::SimdXorps)
                                                    : (avx() ? Op::SimdVxorpd : Op::SimdXorpd))
                                       : (width == 512 ? Op::SimdVpxord : avx() ? Op::SimdVpxor : Op::SimdPxor);
        for (unsigned chunk = 0; chunk < target.mode.bits / width; ++chunk) {
            zero(op, destination, avx());
            store_vector(target, destination, chunk);
        }
        return;
    }

    auto scalar = view(destination, 128);
    const auto* literal = constant ? constant : color(source) ? nullptr
        : rematerialized_immediate(function_, source);
    const bool can_address_literal = options_.code_model != CodeModel::Medium &&
                                     options_.code_model != CodeModel::Large;
    if (shape.floating && constant && constant->value && can_address_literal && !wide) {
        auto& anchor = step(Op::SimdLiteralAnchor);
        anchor.operands = {scalar_literal(*constant)};
    }
    if (!shape.floating && constant && can_address_literal &&
        options_.optimize_for == OptimizationGoal::Speed) {
        if (wide || subtarget_.has_feature(Feature::Avx2)) {
            // A scalar memory broadcast only needs one lane of pool data.
            const auto lane = machine::ImmediateOperand{
                constant->value, 0, bits == 64 ? machine::i64 : machine::i32};
            form(broadcast_opcode(shape), {scalar_literal(lane)}, r(destination));
        } else {
            // SSE2 can load all copies directly without a GPR transfer.
            const auto lane_mask = ~std::uint64_t{} >> (64U - bits);
            const auto word = (constant->value & lane_mask) * (~std::uint64_t{} / lane_mask);
            const machine::LiteralPoolOperand repeated{{word, word, machine::i128}, {}, 0,
                                                      machine::LiteralPoolKind::Vector};
            form(avx() ? Op::VectorLiteralVmovdqu : Op::VectorLiteralMovdqu,
                 {repeated}, r(destination));
        }
    } else if (shape.floating && wide && literal && literal->value && can_address_literal) {
        form(bits == 32 ? Op::SimdLiteralBroadcastSs : Op::SimdLiteralBroadcastSd,
             {scalar_literal(*literal)}, r(destination));
    } else {
        if (constant) {
            const auto integer = gpr("rax", bits == 64 ? 64 : 32);
            form(bits == 64 ? Op::SimdMovabsq : Op::SimdMovl,
                 {imm(bits == 64 ? constant->value : static_cast<std::uint32_t>(constant->value))},
                 r(integer));
            form(bits == 64 ? (avx() ? Op::SimdVmovq : Op::SimdMovq)
                            : (avx() ? Op::SimdVmovd : Op::SimdMovd),
                 {r(integer)}, r(scalar));
        } else if (shape.floating) {
            if (wide && color(source)) scalar = view(*color(source), 128);
            else load_float(source, scalar);
        } else {
            const auto integer = color(source).value_or(gpr("rax", source.mode.bits));
            load_integer(source, integer);
            form(bits == 64 ? (avx() ? Op::SimdVmovq : Op::SimdMovq)
                            : (avx() ? Op::SimdVmovd : Op::SimdMovd),
                 {r(view(integer, bits == 64 ? 64 : 32))}, r(scalar));
        }
        // VBROADCASTSD has no 128-bit form.
        if (value_.operands.size() == 3) {
            // Only lane 0 is read.
        } else if (wide || (subtarget_.has_feature(Feature::Avx2) && !(shape.floating && bits == 64))) {
            form(broadcast_opcode(shape), {r(scalar)}, r(destination));
        } else if (shape.floating) {
            if (bits == 32) form(Op::SimdShufps, {imm(0), r(scalar)}, r(scalar), true);
            else if (avx()) form(Op::SimdVmovddup, {r(scalar)}, r(destination));
            else form(Op::SimdUnpcklpd, {r(scalar)}, r(scalar), true);
        } else if (bits == 8) {
            form(Op::SimdPunpcklbw, {r(scalar)}, r(scalar), true);
            form(Op::SimdPunpcklwd, {r(scalar)}, r(scalar), true);
            form(Op::SimdPshufd, {imm(0), r(scalar)}, r(scalar));
        } else if (bits == 16) {
            form(Op::SimdPshuflw, {imm(0), r(scalar)}, r(scalar));
            form(Op::SimdPunpcklqdq, {r(scalar)}, r(scalar), true);
        } else if (bits == 32) {
            form(Op::SimdPshufd, {imm(0), r(scalar)}, r(scalar));
        } else {
            form(Op::SimdPunpcklqdq, {r(scalar)}, r(scalar), true);
        }
    }
    for (unsigned chunk = 0; chunk < target.mode.bits / width; ++chunk)
        store_vector(target, destination, chunk);
}

const machine::ImmediateOperand* SimdSelection::lane_index() const {
    return value_.operands.size() >= 2
        ? std::get_if<machine::ImmediateOperand>(&value_.operands[1]) : nullptr;
}

void SimdSelection::record_float_piece() {
    const auto target = value_.defs.front();
    const auto first = value_.uses.front();
    const auto dest = view(color(target).value_or(xmm(0)), 128);
    const auto left = view(color(first).value_or(xmm(0)), 128);
    if (!color(first)) load_float(first, left);
    if (value_.opcode == Op::FrecordLane) {
        if (std::get<machine::ImmediateOperand>(value_.operands.back()).value == 0)
            move(Op::SimdMovaps, left, dest);
        else
            form(avx() ? Op::SimdVpshufd : Op::SimdPshufd, {imm(0x55), r(left)}, r(dest));
    } else {
        const auto second = value_.uses[1];
        const auto right = view(color(second).value_or(xmm(1)), 128);
        if (!color(second)) load_float(second, right);
        if (avx()) {
            form(Op::SimdVunpcklps, {r(right), r(left)}, r(dest));
        } else if (dest.id == right.id && dest.id != left.id) {
            form(Op::SimdUnpcklps, {r(left)}, r(dest), true);
            form(Op::SimdPshufd, {imm(0xe1), r(dest)}, r(dest));
        } else {
            move(Op::SimdMovaps, left, dest);
            form(Op::SimdUnpcklps, {r(right)}, r(dest), true);
        }
    }
    store_float(target, dest);
}

void SimdSelection::extract(const VectorShape& shape) {
    const auto source = value_.uses.front();
    const auto target = value_.defs.front();
    const auto bits = shape.element_bits;
    if (const auto* index = lane_index()) {
        const auto width = memory_vector_width(subtarget_, source);
        const auto lane_bit = static_cast<unsigned>(index->value) * bits;
        const auto chunk = load_vector(source, 0, lane_bit / width, width);
        const auto quarter = (lane_bit % width) / 128;
        const auto lane = (lane_bit % 128) / bits;
        auto part = view(chunk, 128);
        if (quarter) {
            part = xmm(2);
            form(width == 256 ? Op::SimdVextractf128 : Op::SimdVextractf32x4,
                 {imm(quarter), r(chunk)}, r(part));
        }
        if (shape.floating) {
            const auto destination = view(color(target).value_or(xmm(0)), 128);
            if (avx() && lane) {
                form(bits == 32 ? Op::SimdVpermilps : Op::SimdVpermilpd,
                     {imm(bits == 32 ? lane * 0x55U : lane), r(part)}, r(destination));
            } else {
                if (lane && bits == 32)
                    form(Op::SimdPshufd, {imm(lane * 0x55U), r(part)}, r(destination));
                else
                    move(Op::SimdMovaps, part, destination);
                if (lane && bits == 64)
                    form(Op::SimdUnpckhpd, {r(destination)}, r(destination), true);
            }
            store_float(target, destination);
        } else if (bits == 16 || ((bits == 8 || lane) && subtarget_.has_feature(Feature::Sse41))) {
            const auto dest = color(target).value_or(gpr("rax", bits));
            const auto op = by_lane(bits, Op::SimdPextrb, Op::SimdPextrw, Op::SimdPextrd, Op::SimdPextrq);
            form(op, {imm(lane), r(part)}, r(view(dest, bits == 64 ? 64 : 32)));
            store_integer(target, dest);
        } else {
            if (lane && bits >= 32) {
                form(Op::SimdPshufd, {imm(bits == 32 ? lane : 0xee), r(part)}, r(xmm(2)));
                part = xmm(2);
            } else if (lane) {
                move(avx() ? Op::SimdVmovdqa : Op::SimdMovdqa, part, xmm(2));
                part = xmm(2);
                if (avx()) form(Op::SimdVpsrldq, {imm(lane * (bits / 8U)), r(part)}, r(part));
                else form(Op::SimdPsrldq, {imm(lane * (bits / 8U))}, r(part), true);
            }
            const auto destination = color(target).value_or(gpr("rax", bits));
            form(bits == 64 ? (avx() ? Op::SimdVmovq : Op::SimdMovq)
                            : (avx() ? Op::SimdVmovd : Op::SimdMovd),
                 {r(part)}, r(view(destination, bits == 64 ? 64 : 32)));
            store_integer(target, destination);
        }
        return;
    }
    const auto index = value_.uses[1];
    const auto rcx = gpr("rcx", 64);
    load_integer(index, rcx);
    const auto address = slot(source, bits);
    if (shape.floating) {
        const auto reg = xmm(0, bits);
        form(bits == 32 ? Op::SimdFrameLoadSs : Op::SimdFrameLoadSd,
             {address, r(rcx), imm(bits / 8U)}, r(reg)).uses.push_back(source);
        store_float(target, reg);
    } else {
        const auto reg = gpr("rax", bits);
        form(by_lane(bits, Op::SimdFrameLoadB, Op::SimdFrameLoadW,
                          Op::SimdFrameLoadL, Op::SimdFrameLoadQ),
             {address, r(rcx), imm(bits / 8U)}, r(reg)).uses.push_back(source);
        store_integer(target, reg);
    }
}

void SimdSelection::insert(const VectorShape& shape) {
    const auto source = value_.uses.front();
    const auto target = value_.defs.front();
    const auto* index = lane_index();
    const auto element = value_.uses[index ? 1U : 2U];
    const auto bits = shape.element_bits;
    const bool immediate = index && index->high == 0 && index->value < shape.lanes;
    const auto width = memory_vector_width(subtarget_, target);
    if (immediate && width == target.mode.bits) {
        const auto from = load_vector(source, 0, 0, width);
        const auto destination = resident(target, width).value_or(xmm(0, width));
        const auto bit = static_cast<unsigned>(index->value) * bits;
        const auto quarter = bit / 128;
        const auto lane = bit % 128 / bits;
        const auto part = width == 128 && (!shape.floating || !color(element) || color(element)->id != destination.id)
            ? destination : xmm(2);
        if (quarter)
            form(width == 256 ? Op::SimdVextractf128 : Op::SimdVextractf32x4,
                 {imm(quarter), r(from)}, r(part));
        else move(Op::SimdMovaps, view(from, 128), part);
        if (bits == 8 && !subtarget_.has_feature(Feature::Sse41)) {
            // SSE2 inserts words. Keep the other byte of this lane.
            const auto byte = color(element).value_or(gpr("rcx", 8));
            const auto word = gpr(byte.id == gpr("rax", 8).id ? "rcx" : "rax", 32);
            load_integer(element, byte);
            form(Op::SimdPextrw, {imm(lane / 2), r(part)}, r(word));
            const auto swap = [&] {
                if (lane & 1) form(Op::ScalarRolw, {imm(8)}, r(view(word, 16)), true).clobbers = {flags()};
            };
            swap();
            // The partial update must preserve the adjacent byte.
            form(Op::SimdMovb, {r(byte)}, r(view(word, 8)), true);
            swap();
            form(Op::SimdPinsrw, {imm(lane / 2), r(word)}, r(part), true);
        } else if (!shape.floating && (bits == 16 || subtarget_.has_feature(Feature::Sse41))) {
            const auto data = color(element).value_or(gpr("rax", bits));
            load_integer(element, data);
            const auto op = by_lane(bits, Op::SimdPinsrb, Op::SimdPinsrw, Op::SimdPinsrd, Op::SimdPinsrq);
            form(op, {imm(lane), r(view(data, bits == 64 ? 64 : 32))}, r(part), true);
        } else {
            auto scalar = xmm(1, bits);
            if (shape.floating) {
                scalar = color(element).value_or(scalar);
                load_float(element, scalar);
            } else {
                const auto data = color(element).value_or(gpr("rax", bits));
                load_integer(element, data);
                form(bits == 32 ? Op::SimdMovd : Op::SimdMovq, {r(data)}, r(scalar));
            }
            if (bits == 64) {
                form(lane ? Op::SimdUnpcklpd : Op::SimdMovsd, {r(scalar)}, r(part), true);
            } else if (lane && subtarget_.has_feature(Feature::Sse41)) {
                form(Op::SimdInsertps, {imm(lane << 4U), r(scalar)}, r(part), true);
            } else {
                // Swap the updated word into and back out of lane zero.
                const auto swap = 0xe4U ^ lane ^ (lane << (lane * 2));
                if (lane) form(Op::SimdPshufd, {imm(swap), r(part)}, r(part));
                form(Op::SimdMovss, {r(scalar)}, r(part), true);
                if (lane) form(Op::SimdPshufd, {imm(swap), r(part)}, r(part));
            }
        }
        if (width > 128)
            form(width == 256 ? Op::SimdVinsertf128 : Op::SimdVinsertf32x4,
                 {imm(quarter), r(part), r(from)}, r(destination));
        store_vector(target, width == 128 ? part : destination);
        return;
    }

    copy_vector(source, target);
    const auto rcx = gpr("rcx", 64);
    if (!immediate) load_integer(value_.uses[1], rcx);
    const auto scalar = shape.floating ? xmm(0, bits) : gpr("rax", bits);
    if (shape.floating) load_float(element, scalar);
    else load_integer(element, scalar);
    if (immediate) {
        form(shape.floating ? (bits == 32 ? Op::SimdMovss : Op::SimdMovsd) : integer_move(bits),
             {r(scalar)}, lane_slot(target, bits, static_cast<unsigned>(index->value)));
    } else {
        const auto op = shape.floating ? (bits == 32 ? Op::SimdFrameStoreSs : Op::SimdFrameStoreSd)
            : by_lane(bits, Op::SimdFrameStoreB, Op::SimdFrameStoreW, Op::SimdFrameStoreL, Op::SimdFrameStoreQ);
        auto& store = form(op, {r(scalar), slot(target, bits), r(rcx), imm(bits / 8U)});
        store.may_load = false;
        store.may_store = true;
    }
}

void SimdSelection::scalar_add(Reg term, Reg acc, unsigned bits) {
    auto& add = avx()
        ? form(bits == 32 ? Op::SimdVaddss : Op::SimdVaddsd, {r(term), r(acc)}, r(acc))
        : form(bits == 32 ? Op::SimdAddss : Op::SimdAddsd, {r(term)}, r(acc), true);
    add.may_trap = value_.may_trap;
}

void SimdSelection::ordered_reduce(const VectorShape& shape, Reg vector, Reg source, Reg acc,
                    unsigned staging, bool seeded) {
    const auto bits = shape.element_bits;
    const auto width = source.mode.bits;
    if (seeded) load_float(value_.uses.front(), acc);
    else float_zero(acc, bits);
    const auto lanes_per_quarter = 128U / bits;
    unsigned lane = 0;
    for (unsigned quarter = 0; lane < shape.lanes; ++quarter) {
        auto part = view(source, 128);
        if (quarter) {
            if ((width == 256 && quarter == 1) || width == 512) {
                // Keep the quarter intact while each of its lanes is
                // shuffled into XMM2 for the next scalar addition.
                part = xmm(3);
                form(width == 256 ? Op::SimdVextractf128 : Op::SimdVextractf32x4,
                     {imm(quarter), r(source)}, r(part));
            } else {
                part = load_vector(vector, staging, quarter, 128);
            }
        }
        for (unsigned local = 0; local < lanes_per_quarter && lane < shape.lanes; ++local, ++lane) {
            if (!local) {
                scalar_add(part, acc, bits);
            } else if (avx()) {
                if (bits == 32) form(Op::SimdVpermilps, {imm(local * 0x55U), r(part)}, r(xmm(2)));
                else form(Op::SimdVunpckhpd, {r(part), r(part)}, r(xmm(2)));
                scalar_add(xmm(2), acc, bits);
            } else {
                move(Op::SimdMovapd, part, xmm(2));
                form(Op::SimdUnpckhpd, {r(xmm(2))}, r(xmm(2)), true);
                scalar_add(xmm(2), acc, bits);
            }
        }
    }
}

SimdSelection::Op SimdSelection::packed_extremum(unsigned kind, unsigned bits, bool three) {
    static constexpr Op legacy[][3] = {
        {Op::SimdPminub, Op::SimdPminuw, Op::SimdPminud},
        {Op::SimdPmaxub, Op::SimdPmaxuw, Op::SimdPmaxud},
        {Op::SimdPminsb, Op::SimdPminsw, Op::SimdPminsd},
        {Op::SimdPmaxsb, Op::SimdPmaxsw, Op::SimdPmaxsd},
    };
    static constexpr Op vex[][3] = {
        {Op::SimdVpminub, Op::SimdVpminuw, Op::SimdVpminud},
        {Op::SimdVpmaxub, Op::SimdVpmaxuw, Op::SimdVpmaxud},
        {Op::SimdVpminsb, Op::SimdVpminsw, Op::SimdVpminsd},
        {Op::SimdVpmaxsb, Op::SimdVpmaxsw, Op::SimdVpmaxsd},
    };
    const auto lane = std::countr_zero(bits) - 3;
    return three ? vex[kind][lane] : legacy[kind][lane];
}

// Unsigned saturated subtraction gives the excess over the
// smaller operand. Taking it away from the first operand yields
// the minimum, adding it to the second yields the maximum.
void SimdSelection::word_extremum(bool maximum, Reg left, Reg right, Reg dest, Reg excess) {
    packed_operation(Op::SimdPsubusw, {}, left, right, excess, false);
    packed_operation(maximum ? Op::SimdPaddw : Op::SimdPsubw, {},
                     maximum ? right : left, excess, dest, false);
}

void SimdSelection::integer_reduce(const VectorShape& shape, Reg source, Reg target, bool seeded) {
    const auto bits = shape.element_bits;
    const auto width = source.mode.bits;
    // The input may have another reader after this reduction.
    const auto partial = xmm(1);
    const auto acc = xmm(2);
    const auto op = value_.opcode;
    const bool extremum = op == Op::VreduceExtremum;
    const auto kind = extremum ? static_cast<unsigned>(
        std::get<machine::ImmediateOperand>(value_.operands.front()).value) : 0U;
    const auto packed = extremum ? packed_extremum(kind, bits, avx())
        : op == Op::VreduceAdd ? (avx()
        ? by_lane(bits, Op::SimdVpaddb, Op::SimdVpaddw, Op::SimdVpaddd, Op::SimdVpaddq)
        : by_lane(bits, Op::SimdPaddb, Op::SimdPaddw, Op::SimdPaddd, Op::SimdPaddq))
        : op == Op::VreduceXor ? (avx() ? Op::SimdVpxor : Op::SimdPxor)
        : op == Op::VreduceAnd ? (avx() ? Op::SimdVpand : Op::SimdPand)
                               : (avx() ? Op::SimdVpor : Op::SimdPor);
    if (width == 512) {
        const auto upper = xmm(2, 256);
        form(Op::SimdVextracti64x4, {imm(1), r(source)}, r(upper));
        form(packed, {r(upper), r(view(source, 256))}, r(upper));
        form(Op::SimdVextracti128, {imm(1), r(upper)}, r(partial));
        form(packed, {r(partial), r(acc)}, r(acc));
    } else if (width == 256) {
        form(Op::SimdVextracti128, {imm(1), r(source)}, r(acc));
        form(packed, {r(acc), r(view(source, 128))}, r(acc));
    } else {
        move(avx() ? Op::SimdVmovdqa : Op::SimdMovdqa, view(source, 128), acc);
    }
    for (unsigned active = std::min(shape.lanes, 128U / bits); active > 1; active = (active + 1U) / 2U) {
        const auto shift = (active / 2U) * (bits / 8U);
        if (bits == 64 && active == 2) {
            form(avx() ? Op::SimdVpshufd : Op::SimdPshufd, {imm(0xee), r(acc)}, r(partial));
        } else if (avx()) {
            form(Op::SimdVpsrldq, {imm(shift), r(acc)}, r(partial));
        } else {
            form(Op::SimdMovdqa, {r(acc)}, r(partial));
            form(Op::SimdPsrldq, {imm(shift)}, r(partial), true);
        }
        if (extremum && bits == 16 && kind < 2 && !subtarget_.has_feature(Feature::Sse41))
            word_extremum(kind == 1, acc, partial, acc, xmm(0));
        else if (avx()) form(packed, {r(partial), r(acc)}, r(acc));
        else form(packed, {r(partial)}, r(acc), true);
    }
    const auto destination = color(target).value_or(gpr("rax", bits));
    form(bits == 64 ? (avx() ? Op::SimdVmovq : Op::SimdMovq)
                    : (avx() ? Op::SimdVmovd : Op::SimdMovd),
         {r(acc)}, r(view(destination, bits == 64 ? 64 : 32)));
    if (bits < 32)
        form(Op::SimdAndl, {imm((1ULL << bits) - 1)}, r(view(destination, 32)), true).clobbers = {flags()};
    if (seeded) {
        const auto seed = value_.uses.front();
        const auto source_reg = color(seed).value_or(gpr("rcx", bits));
        load_integer(seed, source_reg);
        const auto scalar = op == Op::VreduceAdd
            ? by_lane(bits, Op::SimdAddb, Op::SimdAddw, Op::SimdAddl, Op::SimdAddq)
            : op == Op::VreduceXor
            ? by_lane(bits, Op::SimdXorb, Op::SimdXorw, Op::SimdXorl, Op::SimdXorq)
            : op == Op::VreduceAnd
            ? by_lane(bits, Op::SimdAndb, Op::SimdAndw, Op::SimdAndl, Op::SimdAndq)
            : by_lane(bits, Op::SimdOrb, Op::SimdOrw, Op::SimdOrl, Op::SimdOrq);
        form(scalar, {r(source_reg)}, r(view(destination, bits)), true).clobbers = {flags()};
    }
    store_integer(target, destination);
}

void SimdSelection::reduce(const VectorShape& shape) {
    const auto vector = value_.uses.back();
    const auto target = value_.defs.front();
    const auto width = memory_vector_width(subtarget_, vector);
    const bool seeded = value_.uses.size() == 2;
    const bool ordered = shape.floating && value_.opcode == Op::VreduceAddOrdered;
    const auto acc = shape.floating ? view(color(target).value_or(xmm(0)), 128) : xmm(2);
    const unsigned staging = ordered && acc == xmm(0) ? 1 : 0;
    const auto source = load_vector(vector, staging, 0, width);
    if (ordered) {
        ordered_reduce(shape, vector, source, acc, staging, seeded);
        store_float(target, acc);
        return;
    }
    if (!shape.floating) {
        integer_reduce(shape, source, target, seeded);
        return;
    }
    const auto bits = shape.element_bits;
    const bool extremum = value_.opcode == Op::VreduceExtremum;
    const bool maximum = extremum && std::get<machine::ImmediateOperand>(value_.operands.front()).value;
    const auto combine = !extremum ? (bits == 32 ? Op::SimdVaddps : Op::SimdVaddpd)
                        : maximum ? (bits == 32 ? Op::SimdVmaxps : Op::SimdVmaxpd)
                                  : (bits == 32 ? Op::SimdVminps : Op::SimdVminpd);
    const auto part = xmm(2);
    if (width == 256) {
        form(Op::SimdVextractf128, {imm(1), r(source)}, r(part));
        form(combine, {r(part), r(view(source, 128))}, r(part)).may_trap = value_.may_trap;
    } else {
        move(avx() ? Op::SimdVmovaps : Op::SimdMovaps, view(source, 128), part);
    }
    if (bits == 64) {
        if (avx()) {
            form(Op::SimdVunpckhpd, {r(part), r(part)}, r(acc));
        } else {
            move(Op::SimdMovapd, part, acc);
            form(Op::SimdUnpckhpd, {r(part)}, r(acc), true);
        }
    } else {
        form(Op::SimdVmovshdup, {r(part)}, r(acc));
        form(combine, {r(acc), r(part)}, r(part)).may_trap = value_.may_trap;
        form(Op::SimdVmovhlps, {r(part), r(part)}, r(acc));
    }
    if (!extremum) {
        scalar_add(part, acc, bits);
    } else if (avx()) {
        const auto op = maximum ? (bits == 32 ? Op::ScalarVmaxss : Op::ScalarVmaxsd)
                                : (bits == 32 ? Op::ScalarVminss : Op::ScalarVminsd);
        form(op, {r(part), r(acc)}, r(acc)).may_trap = value_.may_trap;
    } else {
        form(maximum ? Op::ScalarMaxsd : Op::ScalarMinsd, {r(part)}, r(acc), true).may_trap = value_.may_trap;
    }
    if (seeded) {
        load_float(value_.uses.front(), part);
        scalar_add(part, acc, bits);
    }
    store_float(target, acc);
}

void SimdSelection::packed_byte_shift() {
    const bool left = value_.opcode == Op::Vshl;
    auto work = xmm(0);
    const auto counts = xmm(1);
    auto shifted = xmm(2);
    const auto mask = xmm(3);
    const auto literal = [](unsigned byte) {
        const auto word = std::uint64_t{0x0101010101010101} * byte;
        return machine::LiteralPoolOperand{{word, word, machine::i128},
                                           {}, 0, machine::LiteralPoolKind::Vector};
    };
    const auto shift = [&](Reg to, unsigned count) {
        if (count == 0) return;
        if (count >= 8) {
            vector_zero(to);
            return;
        }
        form(left ? Op::SimdPsllw : Op::SimdPsrlw, {imm(count)}, r(to), true);
        // Clear bits that crossed from the adjacent byte in a word.
        const auto keep = left ? (255U << count) & 255U : 255U >> count;
        form(Op::SimdPand, {literal(keep)}, r(to), true);
    };
    const auto load = [&](Reg operand, unsigned scratch, Reg to) {
        const auto from = load_vector(operand, scratch);
        if (from != to) vector_move(r(from), r(to));
    };
    load(value_.uses[0], 0, work);
    if (value_.uses.size() == 1) {
        shift(work, static_cast<unsigned>(std::get<machine::ImmediateOperand>(value_.operands[1]).value));
    } else {
        load(value_.uses[1], 1, counts);
        for (unsigned count : {1U, 2U, 4U}) {
            vector_move(r(work), r(shifted));
            shift(shifted, count);
            vector_move(r(counts), r(mask));
            form(Op::SimdPand, {literal(count)}, r(mask), true);
            form(Op::SimdPcmpeqb, {literal(count)}, r(mask), true);
            form(Op::SimdPand, {r(mask)}, r(shifted), true);
            form(Op::SimdPandn, {r(work)}, r(mask), true);
            form(Op::SimdPor, {r(mask)}, r(shifted), true);
            std::swap(work, shifted);
        }
        // A count above seven shifts every bit out of its lane.
        vector_zero(shifted);
        form(Op::SimdPand, {literal(248)}, r(counts), true);
        form(Op::SimdPcmpeqb, {r(shifted)}, r(counts), true);
        form(Op::SimdPand, {r(counts)}, r(work), true);
    }
    store_vector(value_.defs.front(), work);
}

bool SimdSelection::integer_lane_fallback(const VectorShape& shape) const {
    const auto op = value_.opcode;
    // A uniform constant count is an immediate.
    const bool shift = op == Op::Vshl || op == Op::VshrS || op == Op::VshrU;
    if (shape.floating || value_.defs.size() != 1 ||
        (value_.uses.size() != 2 && (value_.uses.size() != 1 || !shift))) return false;
    const bool supported = shift ||
        op == Op::Vsdiv || op == Op::Vudiv || op == Op::Vsrem || op == Op::Vurem ||
        op == Op::Vadd || op == Op::Vsub || op == Op::Vmul ||
        op == Op::Vand || op == Op::Vor || op == Op::Vxor;
    return supported && integer_operation_width(subtarget_, options_, value_, shape) == 0;
}

void SimdSelection::integer_lanes(const VectorShape& shape) {
    const auto op = value_.opcode;
    const auto bits = shape.element_bits;
    const auto left = gpr("rax", 64);
    const auto right = gpr("r10", 64);
    const auto high = gpr("rdx", 64);
    const auto count = gpr("rcx", 64);
    const bool divide = op == Op::Vsdiv || op == Op::Vudiv || op == Op::Vsrem || op == Op::Vurem;
    const bool signed_divide = op == Op::Vsdiv || op == Op::Vsrem;
    const bool shift = op == Op::Vshl || op == Op::VshrS || op == Op::VshrU;
    // A cast can change the shift's signedness without changing
    // the lane type. Extend for the operation before shifting in a
    // full register, just as we do for division.
    const bool signed_left = shift ? op == Op::VshrS :
                             divide ? signed_divide : shape.signed_integer;
    for (unsigned lane = 0; lane < shape.lanes; ++lane) {
        load_integer_lane(value_.uses[0], bits, lane, left, signed_left);
        if (shift) {
            const auto opcode = op == Op::Vshl ? Op::SimdShlq :
                                op == Op::VshrS ? Op::SimdSarq : Op::SimdShrq;
            auto amount = r(view(count, 8));
            if (value_.uses.size() == 1) amount = imm(std::get<machine::ImmediateOperand>(value_.operands[1]).value);
            else load_integer_lane(value_.uses[1], bits, lane, count, false);
            form(opcode, {amount}, r(left), true).clobbers = {flags()};
        } else if (divide) {
            load_integer_lane(value_.uses[1], bits, lane, right, signed_divide);
            if (signed_divide) {
                auto& extend = step(Op::SimdCqto);
                extend.uses = {left};
                extend.defs = {high};
            } else {
                zero(Op::SimdXorq, high, false);
                code_.back().clobbers = {flags()};
            }
            auto& division = form(signed_divide ? Op::SimdIdivq : Op::SimdDivq, {r(right)});
            division.uses.insert(division.uses.end(), {left, high});
            division.defs = {left, high};
            division.ties = {{0, 1}, {1, 2}};
            division.clobbers = {flags()};
            division.may_trap = true;
            if (op == Op::Vsrem || op == Op::Vurem) move(Op::SimdMovq, high, left);
        } else {
            load_integer_lane(value_.uses[1], bits, lane, right, shape.signed_integer);
            const auto opcode = op == Op::Vadd ? Op::SimdAddq :
                                op == Op::Vsub ? Op::SimdSubq :
                                op == Op::Vmul ? Op::SimdImulq :
                                op == Op::Vand ? Op::SimdAndq :
                                op == Op::Vor ? Op::SimdOrq : Op::SimdXorq;
            form(opcode, {r(right)}, r(left), true).clobbers = {flags()};
        }
        form(integer_move(bits), {r(view(left, bits))}, lane_slot(value_.defs.front(), bits, lane));
    }
}

void SimdSelection::packed_operation(Op legacy, Op vex, Reg left, Reg right, Reg output, bool three) {
    if (three) {
        form(vex, {r(right), r(left)}, r(output));
    } else {
        move(Op::SimdMovdqa, left, output);
        form(legacy, {r(right)}, r(output), true);
    }
}

void SimdSelection::qword_multiply(const VectorShape& shape) {
    const auto target = value_.defs.front();
    const auto width = integer_operation_width(subtarget_, options_, value_, shape);
    const auto x0 = xmm(0, width);
    const auto x1 = xmm(1, width);
    const auto x2 = xmm(2, width);
    const bool immediate_scale = value_.opcode == Op::VmulImm;
    const bool cached_high = !immediate_scale && value_.uses.size() == 3;
    const auto* immediate = std::get_if<machine::ImmediateOperand>(
        &value_.operands[value_.operands.size() - 2]);
    const auto scale = immediate ? std::optional(immediate->value) : std::nullopt;
    const auto scaled_index = !scale || immediate_scale ? 0U
        : std::get<machine::ImmediateOperand>(value_.operands[value_.operands.size() - 3]).value;
    const auto scaled = value_.uses[scaled_index];
    const bool plus_one = scale && *scale > 1 && std::has_single_bit(*scale - 1);
    const bool minus_one = scale && *scale != std::numeric_limits<std::uint64_t>::max() &&
                           std::has_single_bit(*scale + 1);
    const bool simple = scale && (*scale <= 1 || std::has_single_bit(*scale) || plus_one || minus_one);
    const bool direct = subtarget_.has_feature(Feature::Avx512dq) &&
                        (width == 512 || subtarget_.has_feature(Feature::Avx512vl));
    const auto product = [&](Reg left, Reg right, Reg output) {
        form(Op::SimdVpmuludq, {r(right), r(left)}, r(output));
    };
    const auto add = [&](Reg left, Reg right, Reg output) {
        form(Op::SimdVpaddq, {r(right), r(left)}, r(output));
    };
    const auto high = [&](Reg from, Reg to) {
        form(Op::SimdVpsrlq, {imm(32), r(from)}, r(to));
    };
    const auto up = [&](Reg reg) {
        form(Op::SimdVpsllq, {imm(32), r(reg)}, r(reg));
    };
    for (unsigned chunk = 0; chunk < target.mode.bits / width; ++chunk) {
        const auto color_target = resident(target, width);
        auto destination = color_target.value_or(x2);
        if (simple) {
            const auto source = load_vector(scaled, 0, chunk, width);
            if ((plus_one || minus_one) && destination == source) destination = x2;
            const bool vex = width != 128 || avx();
            if (*scale == 0) {
                if (width == 512) zero(Op::SimdVpxord, destination, true);
                else zero(vex ? Op::SimdVpxor : Op::SimdPxor, destination, vex);
            } else if (*scale == 1) {
                destination = source;
            } else {
                const auto shift = static_cast<unsigned>(std::countr_zero(
                    plus_one ? *scale - 1 : minus_one ? *scale + 1 : *scale));
                if (vex) {
                    form(Op::SimdVpsllq, {imm(shift), r(source)}, r(destination));
                } else {
                    move(Op::SimdMovdqa, source, destination);
                    form(Op::SimdPsllq, {imm(shift)}, r(destination), true);
                }
                if (plus_one || minus_one)
                    packed_operation(plus_one ? Op::SimdPaddq : Op::SimdPsubq,
                                     plus_one ? Op::SimdVpaddq : Op::SimdVpsubq,
                                     destination, source, destination, vex);
            }
            store_vector(target, destination, chunk);
            continue;
        }

        const auto left = load_vector(value_.uses[0], 0, chunk, width);
        const auto right = load_vector(value_.uses[1], 1, chunk, width);
        if (direct) {
            form(Op::SimdVpmullq, {r(right), r(left)}, r(destination));
        } else if (color_target && resident(value_.uses[0], width) &&
                   resident(value_.uses[1], width) &&
                   left != x0 && left != x1 && right != x0 && right != x1) {
            // Finish both cross-products before defining a destination
            // that can coalesce with either input.
            auto first = left;
            auto second = right;
            bool both_cross_terms = true;
            const bool high_in_register = cached_high && resident(value_.uses[2], width);
            const bool high_in_pool = options_.fold_memory_operands &&
                options_.optimize_for == OptimizationGoal::Speed &&
                options_.code_model != CodeModel::Medium && options_.code_model != CodeModel::Large;
            if (scale && (high_in_register || high_in_pool)) {
                const auto source = scaled_index == 0 ? left : right;
                const auto low = scaled_index == 0 ? right : left;
                high(source, x0);
                product(x0, low, x0);
                const auto half = *scale >> 32U;
                if (high_in_register) {
                    const auto cached = load_vector(value_.uses[2], 2, chunk, width);
                    product(source, cached, x1);
                } else if (half) {
                    // VPMULUDQ reads the low dword of each memory qword.
                    // Materialize the known cross-product factor there.
                    machine::LiteralPoolOperand literal{{half, half, {static_cast<std::uint16_t>(width)}},
                                                         {}, 0, machine::LiteralPoolKind::Vector};
                    literal.trailing_words.assign(width / 64U - 2U, half);
                    form(Op::SimdVpmuludq, {literal, r(source)}, r(x1));
                }
                first = source;
                second = low;
                both_cross_terms = half != 0;
            } else {
                high(left, x0);
                product(x0, right, x0);
                high(right, x1);
                product(x1, left, x1);
            }
            // Both source halves have been read. Issue the independent
            // low product alongside the cross-term add and shift.
            const bool early = options_.optimize_for == OptimizationGoal::Speed &&
                options_.schedule_insns2 && subtarget_.issue_width() > 1 &&
                destination != x0 && destination != x1;
            if (early) product(first, second, destination);
            if (both_cross_terms) add(x0, x1, x0);
            up(x0);
            if (!early) product(first, second, destination);
            add(destination, x0, destination);
        } else {
            vector_move(r(left), r(x0));
            vector_move(r(right), r(x1));
            product(x0, x1, destination);
            if (!color_target) store_vector(target, destination, chunk);
            high(x0, x2);
            product(x2, x1, x2);
            high(x1, x1);
            product(x1, x0, x1);
            add(x2, x1, x2);
            up(x2);
            if (!color_target) {
                vector_move(slot(target, width, chunk * (width / 8U)), r(x0));
                destination = x0;
            }
            add(destination, x2, destination);
        }
        store_vector(target, destination, chunk);
    }
}

void SimdSelection::byte_multiply() {
    const auto target = value_.defs.front();
    const auto x0 = xmm(0);
    const auto x1 = xmm(1);
    const auto x2 = xmm(2);
    const bool vex = avx();
    const auto shift = [&](bool left, Reg from, Reg to) {
        if (vex) {
            form(left ? Op::SimdVpsllw : Op::SimdVpsrlw, {imm(8), r(from)}, r(to));
        } else {
            move(Op::SimdMovdqa, from, to);
            form(left ? Op::SimdPsllw : Op::SimdPsrlw, {imm(8)}, r(to), true);
        }
    };
    for (unsigned chunk = 0; chunk < target.mode.bits / 128; ++chunk) {
        const auto left = load_vector(value_.uses[0], 0, chunk);
        const auto right = load_vector(value_.uses[1], 1, chunk);
        // A word product already has the even byte's product in its low
        // eight bits. Multiply the odd bytes in separate word lanes.
        packed_operation(Op::SimdPmullw, Op::SimdVpmullw, left, right, x2, vex);
        shift(false, left, x0);
        shift(false, right, x1);
        packed_operation(Op::SimdPmullw, Op::SimdVpmullw, x0, x1, x0, vex);
        shift(true, x0, x0);
        shift(true, x2, x2);
        shift(false, x2, x2);
        packed_operation(Op::SimdPor, Op::SimdVpor, x2, x0, x2, vex);
        store_vector(target, x2, chunk);
    }
}

void SimdSelection::word_binary() {
    auto left = load_vector(value_.uses[0], 0);
    auto right = load_vector(value_.uses[1], 1);
    const auto target = value_.defs.front();
    auto dest = resident(target, 128).value_or(xmm(0));
    const bool zip = value_.opcode == Op::VwordZipLow || value_.opcode == Op::VwordZipHigh;
    if (dest == right && left != right) {
        if (!zip) std::swap(left, right);
        else dest = right == xmm(0) ? xmm(2) : xmm(0);
    }
    const auto op = value_.opcode == Op::VwordZipLow ? Op::SimdPunpcklwd :
                    value_.opcode == Op::VwordZipHigh ? Op::SimdPunpckhwd :
                    value_.opcode == Op::VwordSignedHigh ? Op::SimdPmulhw :
                    value_.opcode == Op::VwordUnsignedHigh ? Op::SimdPmulhuw : Op::SimdPmullw;
    move(Op::SimdMovdqa, left, dest);
    form(op, {r(right)}, r(dest), true);
    store_vector(target, dest);
}

void SimdSelection::widening_word_product() {
    const auto words = [&](Reg input, unsigned scratch) {
        const auto dest = xmm(scratch);
        if (input.mode.bits == 64) {
            if (const auto assigned = color(input)) return view(*assigned, 128);
            load_float(input, dest);
        } else {
            const auto scalar = color(input).value_or(gpr("rax", 16));
            load_integer(input, scalar);
            form(Op::SimdMovd, {r(view(scalar, 32))}, r(dest));
            form(Op::SimdPshuflw, {imm(0), r(dest)}, r(dest));
        }
        return dest;
    };
    auto left = words(value_.uses[0], 0);
    auto right = words(value_.uses[1], 1);
    const auto target = value_.defs.front();
    auto low = resident(target, 128).value_or(xmm(2));
    if (low == right) std::swap(left, right);
    // Finish the high product before overwriting a dying input with
    // the low product. Either input can be the two-address destination.
    const std::array scratch{xmm(0), xmm(1), xmm(2)};
    const auto high = *std::ranges::find_if(scratch, [&](Reg r) { return r != left && r != right; });
    move(Op::SimdMovdqa, left, high);
    form(value_.opcode == Op::VmulWordsSigned ? Op::SimdPmulhw : Op::SimdPmulhuw,
         {r(right)}, r(high), true);
    if (low == high)
        low = *std::ranges::find_if(scratch, [&](Reg r) { return r != high && r != right; });
    move(Op::SimdMovdqa, left, low);
    form(Op::SimdPmullw, {r(right)}, r(low), true);
    form(Op::SimdPunpcklwd, {r(high)}, r(low), true);
    store_vector(target, low);
}

void SimdSelection::dword_multiply_sse2() {
    const auto target = value_.defs.front();
    const auto x0 = xmm(0);
    const auto x1 = xmm(1);
    const auto x2 = xmm(2);
    for (unsigned chunk = 0; chunk < target.mode.bits / 128; ++chunk) {
        const auto left = load_vector(value_.uses[0], 0, chunk);
        const auto right = load_vector(value_.uses[1], 1, chunk);
        if (vector_shape(value_).lanes == 2) {
            // One widening product can cover both low dwords.
            form(Op::SimdPshufd, {imm(0x50), r(left)}, r(x0));
            form(Op::SimdPshufd, {imm(0x50), r(right)}, r(x1));
            form(Op::SimdPmuludq, {r(x1)}, r(x0), true);
            form(Op::SimdPshufd, {imm(0x88), r(x0)}, r(x0));
            store_vector(target, x0, chunk);
            continue;
        }
        // Keep the low dwords of even and odd products, then interleave them.
        move(Op::SimdMovdqa, left, x2);
        form(Op::SimdPmuludq, {r(right)}, r(x2), true);
        form(Op::SimdPshufd, {imm(245), r(left)}, r(x0));
        form(Op::SimdPshufd, {imm(245), r(right)}, r(x1));
        form(Op::SimdPmuludq, {r(x1)}, r(x0), true);
        form(Op::SimdPshufd, {imm(136), r(x2)}, r(x2));
        form(Op::SimdPshufd, {imm(136), r(x0)}, r(x0));
        form(Op::SimdPunpckldq, {r(x0)}, r(x2), true);
        store_vector(target, x2, chunk);
    }
}

void SimdSelection::partial_sum() {
    const auto output = value_.defs.front();
    const auto width = output.mode.bits;
    const auto result = resident(output, width).value_or(xmm(0, width));
    auto left = load_vector(value_.uses[0], 0, 0, width);
    auto right = xmm(1, width);
    if (value_.opcode == Op::VsumBytes) {
        vector_zero(right);
    } else {
        right = load_vector(value_.uses[1], 1, 0, width);
    }
    if (!avx() && result == right) std::swap(left, right);
    if (value_.opcode == Op::VdotPairs) {
        packed_operation(Op::SimdPmaddwd, Op::SimdVpmaddwd, left, right, result, avx());
    } else {
        if (value_.opcode == Op::VcountBytes) {
            packed_operation(Op::SimdPcmpeqb, Op::SimdVpcmpeqb, left, right, result, avx());
            left = xmm(2, width);
            vector_zero(left);
            packed_operation(Op::SimdPsubb, Op::SimdVpsubb, left, result, left, avx());
            right = xmm(1, width);
            vector_zero(right);
        }
        // Each group of eight bytes totals at most 2040, so its
        // high word is zero. Both words feed the modular 32-bit sum.
        packed_operation(Op::SimdPsadbw, Op::SimdVpsadbw, left, right, result, avx());
    }
    store_vector(output, result);
}

void SimdSelection::packed_pair(const VectorShape& shape) {
    const auto target = value_.defs.front();
    const auto width = target.mode.bits;
    const bool bytes = shape.element_bits == 8;
    auto left = load_vector(value_.uses[0], 0, 0, width);
    auto right = load_vector(value_.uses[1], 1, 0, width);
    const auto result = resident(target, width).value_or(xmm(0, width));
    // SSE overwrites the first input. A shuffle cannot commute, so
    // preserve the indices if their register is also the result.
    const bool shuffle_bytes = value_.opcode == Op::VshuffleBytes;
    if (!avx() && result == right && left != right) {
        if (shuffle_bytes) {
            move(Op::SimdMovdqa, right, xmm(2, width));
            right = xmm(2, width);
        } else std::swap(left, right);
    }
    if (shuffle_bytes) {
        packed_operation(Op::SimdPshufb, Op::SimdVpshufb, left, right, result, avx());
    } else if (value_.opcode == Op::VmulDwordsSigned || value_.opcode == Op::VmulDwordsUnsigned) {
        const bool sign = value_.opcode == Op::VmulDwordsSigned;
        packed_operation(sign ? Op::SimdPmuldq : Op::SimdPmuludq,
                         sign ? Op::SimdVpmuldq : Op::SimdVpmuludq, left, right, result, avx());
    } else if (value_.opcode == Op::Vfraction) {
        // Bit 15 of the low product becomes bit zero of the result.
        const auto low = xmm(2, width);
        packed_operation(Op::SimdPmullw, Op::SimdVpmullw, left, right, low, avx());
        packed_operation(Op::SimdPmulhw, Op::SimdVpmulhw, left, right, result, avx());
        if (avx()) {
            form(Op::SimdVpsllw, {imm(1), r(result)}, r(result));
            form(Op::SimdVpsrlw, {imm(15), r(low)}, r(low));
        } else {
            form(Op::SimdPsllw, {imm(1)}, r(result), true);
            form(Op::SimdPsrlw, {imm(15)}, r(low), true);
        }
        packed_operation(Op::SimdPor, Op::SimdVpor, result, low, result, avx());
    } else if (value_.opcode == Op::VabsDiff) {
        // max - min is exact modulo the lane even for opposite
        // signed extremes. The difference is an unsigned magnitude.
        const auto low = xmm(2, width);
        packed_operation(bytes ? Op::SimdPminub : Op::SimdPminsw,
                         bytes ? Op::SimdVpminub : Op::SimdVpminsw, left, right, low, avx());
        packed_operation(bytes ? Op::SimdPmaxub : Op::SimdPmaxsw,
                         bytes ? Op::SimdVpmaxub : Op::SimdVpmaxsw, left, right, result, avx());
        packed_operation(bytes ? Op::SimdPsubb : Op::SimdPsubw,
                         bytes ? Op::SimdVpsubb : Op::SimdVpsubw, result, low, result, avx());
    } else if (value_.opcode == Op::Vaverage) {
        packed_operation(bytes ? Op::SimdPavgb : Op::SimdPavgw,
                         bytes ? Op::SimdVpavgb : Op::SimdVpavgw, left, right, result, avx());
    } else {
        packed_operation(bytes ? Op::SimdPaddusb : Op::SimdPaddusw,
                         bytes ? Op::SimdVpaddusb : Op::SimdVpaddusw, left, right, result, avx());
    }
    store_vector(target, result);
}

void SimdSelection::vector_extremum(const VectorShape& shape) {
    const auto target = value_.defs.front();
    const auto width = target.mode.bits;
    const auto kind = static_cast<unsigned>(std::get<machine::ImmediateOperand>(value_.operands[2]).value);
    const auto left = load_vector(value_.uses[0], 0, 0, width);
    const auto right = load_vector(value_.uses[1], 1, 0, width);
    // xmm0..2 are the staging registers. If a word result
    // needs a home, reuse the left staging register after the
    // saturated subtract has read both inputs.
    const bool excess = !shape.floating && shape.element_bits == 16 && kind < 2 &&
                        !subtarget_.has_feature(Feature::Sse41);
    const auto result = resident(target, width).value_or(xmm(excess ? 0 : 2, width));
    if (shape.floating) {
        const bool single = shape.element_bits == 32;
        const auto sse = kind ? (single ? Op::SimdMaxps : Op::SimdMaxpd)
                              : (single ? Op::SimdMinps : Op::SimdMinpd);
        const auto vex_op = kind ? (single ? Op::SimdVmaxps : Op::SimdVmaxpd)
                                 : (single ? Op::SimdVminps : Op::SimdVminpd);
        packed_operation(sse, vex_op, left, right, result, avx());
    } else if (excess) {
        word_extremum(kind == 1, left, right, result, xmm(2));
    } else {
        const bool exchange = !avx() && result == right;
        packed_operation(packed_extremum(kind, shape.element_bits, false),
                         packed_extremum(kind, shape.element_bits, true),
                         exchange ? right : left, exchange ? left : right, result, avx());
    }
    store_vector(target, result);
}

void SimdSelection::select_vector(const VectorShape& shape) {
    const auto target = value_.defs.front();
    const bool byte_blend = shape.element_bits < 32;
    const bool blend = vector_select_blend(subtarget_, shape.element_bits);
    const auto width = blend && preferred_vector_width(options_) >= 256 &&
                       target.mode.bits >= 256 ? 256U : 128U;
    const bool positive = value_.opcode == Op::Vselect ||
        std::get<machine::ImmediateOperand>(value_.operands[value_.operands.size() - 2]).value != 0;
    for (unsigned chunk = 0; chunk < target.mode.bits / width; ++chunk) {
        const auto mask = load_vector(value_.uses[0], 0, chunk, width);
        const auto truth = load_vector(value_.uses[1], 1, chunk, width);
        const auto falsity = load_vector(value_.uses[2], 2, chunk, width);
        if (blend) {
            const auto dest = resident(target, width).value_or(xmm(2, width));
            const auto opcode = byte_blend ? Op::SimdVpblendvb :
                shape.element_bits == 64 ? Op::SimdVblendvpd : Op::SimdVblendvps;
            form(opcode, {r(mask), r(positive ? truth : falsity),
                         r(positive ? falsity : truth)}, r(dest));
            store_vector(target, dest, chunk);
        } else {
            const auto scratch = xmm(3, width);
            const auto dest = xmm(4, width);
            move(Op::SimdMovdqa, truth, dest);
            form(Op::SimdPand, {r(mask)}, r(dest), true);
            move(Op::SimdMovdqa, mask, scratch);
            form(Op::SimdPandn, {r(falsity)}, r(scratch), true);
            form(Op::SimdPor, {r(scratch)}, r(dest), true);
            store_vector(target, dest, chunk);
        }
    }
}

void SimdSelection::unary_vector(const VectorShape& shape) {
    const auto op = value_.opcode;
    const auto target = value_.defs.front();
    const auto input = value_.uses.front();
    const auto lane = shape.element_bits;
    const auto preferred = preferred_vector_width(options_);
    const bool zmm = preferred >= 512 && target.mode.bits >= 512 &&
        subtarget_.has_feature(Feature::Avx512f) && op != Op::Viszero &&
        (shape.floating || op == Op::Vnot || lane >= 32 ||
         subtarget_.has_feature(Feature::Avx512bw));
    const auto width = zmm ? 512U : preferred >= 256 && target.mode.bits >= 256 &&
        (shape.floating ? avx() : subtarget_.has_feature(Feature::Avx2)) ? 256U : 128U;
    if (op == Op::Viszero && !shape.floating && lane == 64 && width == 128) {
        const auto reg = gpr("rax", 64);
        for (unsigned i = 0; i < shape.lanes; ++i) {
            load_integer_lane(input, 64, i, reg, false);
            wide_form(Op::SimdCmpq, {imm(0), r(reg)});
            wide_form(Op::SimdSete, {}, r(view(reg, 8)));
            wide_form(Op::SimdMovzbq, {r(view(reg, 8))}, r(reg));
            wide_form(Op::SimdNegq, {}, r(reg), true);
            form(Op::SimdMovq, {r(reg)}, lane_slot(target, 64, i));
        }
        return;
    }
    if (width == target.mode.bits && width <= 256 && op != Op::Viszero &&
        options_.code_model != CodeModel::Large && options_.code_model != CodeModel::Medium) {
        const auto source = load_vector(input, 0, 0, width);
        auto dest = resident(target, width).value_or(xmm(0, width));
        const auto mask = xmm(2, width);
        if (shape.floating) {
            const auto sign = lane == 32 ? 0x8000000080000000ULL : 0x8000000000000000ULL;
            machine::LiteralPoolOperand literal{{sign, sign, mode(width)}, {}, 0, machine::LiteralPoolKind::Vector};
            if (width == 256) literal.trailing_words = {sign, sign};
            if (avx()) {
                form(lane == 32 ? Op::SimdVxorps : Op::SimdVxorpd, {literal, r(source)}, r(dest));
            } else {
                move(Op::SimdMovaps, source, dest);
                form(lane == 32 ? Op::SimdXorps : Op::SimdXorpd, {literal}, r(dest), true);
            }
        } else if (op == Op::Vnot) {
            if (!avx() && dest.id != source.id) {
                all_ones(dest, false);
                form(Op::SimdPxor, {r(source)}, r(dest), true);
            } else {
                all_ones(mask, avx());
                packed_operation(Op::SimdPxor, Op::SimdVpxor, source, mask, dest, avx());
            }
        } else {
            const auto zero = !avx() && dest.id != source.id ? dest : mask;
            if (!avx()) dest = zero;
            vector_zero(zero);
            packed_operation(by_lane(lane, Op::SimdPsubb, Op::SimdPsubw, Op::SimdPsubd, Op::SimdPsubq),
                             by_lane(lane, Op::SimdVpsubb, Op::SimdVpsubw, Op::SimdVpsubd, Op::SimdVpsubq),
                             zero, source, dest, avx());
        }
        store_vector(target, dest);
        return;
    }
    const bool three = width != 128;
    const auto scratch = xmm(1, width);
    const auto work = xmm(0, width);
    const bool fp_sign = shape.floating && op == Op::Vneg;
    const auto prepare = [&] {
        if (op == Op::Vnot) {
            if (!zmm) all_ones(scratch, three);
        } else if (fp_sign) {
            if (three) {
                const auto bits = gpr("rax", lane);
                form(lane == 32 ? Op::SimdMovl : Op::SimdMovabsq, {imm(std::uint64_t{1} << (lane - 1))}, r(bits));
                form(lane == 32 ? Op::SimdVmovd : Op::SimdVmovq, {r(bits)}, r(view(scratch, 128)));
                form(lane == 32 ? Op::SimdVbroadcastss : Op::SimdVbroadcastsd,
                     {r(view(scratch, 128))}, r(scratch));
            } else {
                all_ones(scratch, false);
                form(lane == 32 ? Op::SimdPslld : Op::SimdPsllq, {imm(lane - 1)}, r(scratch), true);
            }
        } else {
            zero(zmm ? Op::SimdVpxorq : three ? (shape.floating ? Op::SimdVxorps : Op::SimdVpxor) :
                 Op::SimdPxor, scratch, three);
        }
    };
    if (three) prepare();
    for (unsigned chunk = 0; chunk < target.mode.bits / width; ++chunk) {
        auto source = load_vector(input, 0, chunk, width);
        if (!three) {
            vector_move(r(source), r(work));
            source = work;
            prepare();
        }
        if (op == Op::Vnot) {
            if (zmm)
                form(Op::SimdVpternlogd, {imm(0x55), r(source), r(source)}, r(source), true);
            else
                packed_operation(Op::SimdPxor, Op::SimdVpxor, source, scratch, source, three);
        } else if (op == Op::Viszero) {
            if (shape.floating) {
                const auto cmp = lane == 32 ? (three ? Op::SimdVcmpps : Op::SimdCmpps)
                                            : (three ? Op::SimdVcmppd : Op::SimdCmppd);
                if (three)
                    form(cmp, {imm(0), r(scratch), r(source)}, r(source));
                else
                    form(cmp, {imm(0), r(scratch)}, r(source), true);
            } else {
                packed_operation(by_lane(lane, Op::SimdPcmpeqb, Op::SimdPcmpeqw, Op::SimdPcmpeqd, Op::SimdPcmpeqq),
                                 by_lane(lane, Op::SimdVpcmpeqb, Op::SimdVpcmpeqw, Op::SimdVpcmpeqd, Op::SimdVpcmpeqq),
                                 source, scratch, source, three);
            }
        } else if (fp_sign) {
            packed_operation(lane == 32 ? Op::SimdXorps : Op::SimdXorpd,
                             lane == 32 ? Op::SimdVxorps : Op::SimdVxorpd, source, scratch, source, three);
        } else {
            packed_operation(by_lane(lane, Op::SimdPsubb, Op::SimdPsubw, Op::SimdPsubd, Op::SimdPsubq),
                             by_lane(lane, Op::SimdVpsubb, Op::SimdVpsubw, Op::SimdVpsubd, Op::SimdVpsubq),
                             scratch, source, three ? source : scratch, three);
            if (!three) move(Op::SimdMovdqa, scratch, source);
        }
        store_vector(target, source, chunk);
    }
}

bool SimdSelection::vector_memory() {
    const auto opcode = value_.opcode;
    const bool indexed = opcode == Op::VindexedLoad || opcode == Op::VindexedStore;
    const bool global = opcode == Op::VglobalLoad || opcode == Op::VglobalStore;
    if (!indexed && !global && opcode != Op::VpointerLoad && opcode != Op::VpointerStore &&
        opcode != Op::VmaskedStore)
        return false;
    const bool read = opcode == Op::VindexedLoad || opcode == Op::VglobalLoad ||
                      opcode == Op::VpointerLoad;
    const auto vector = read ? value_.defs.front() : value_.uses.back();
    const auto width = memory_vector_width(subtarget_, vector);
    const auto addr = [&](Reg value, Reg scratch) {
        if (const auto reg = color(value)) return view(*reg, 64);
        load_integer(value, scratch);
        return scratch;
    };
    const auto rax = gpr("rax", 64);
    const auto rcx = gpr("rcx", 64);
    const auto base = global ? rax : addr(value_.uses[0], rax);
    if (opcode == Op::VmaskedStore) {
        // VMASKMOV uses the sign bit of each all-zero or all-one lane.
        const auto data = load_vector(value_.uses[1], 0, 0, width);
        const auto mask = load_vector(value_.uses[2], 1, 0, width);
        const auto op = vector_shape(value_).element_bits == 32 ? Op::SimdMaskStorePs : Op::SimdMaskStorePd;
        auto& store = form(op, {r(data), r(mask), r(base), imm(0, true)});
        store.may_store = store.has_side_effects = true;
        return true;
    }
    if (global) {
        auto& address = step(Op::FixedSymbolAddress);
        address.operands = {value_.operands.front()};
        address.defs = {base};
        address.clobbers = value_.clobbers;
    }
    auto scale = std::uint64_t{1};
    auto displacement = global || indexed ? std::int64_t{} :
        pointer_displacement(value_, read ? 1U : 2U);
    Reg index;
    if (indexed) {
        const auto at = read ? 2U : 3U;
        index = addr(value_.uses[1], rcx);
        scale = value_.operands.size() > at
            ? std::get<machine::ImmediateOperand>(value_.operands[at]).value : mode_bytes(vector.mode);
        if (value_.operands.size() > at + 1)
            displacement = static_cast<std::int64_t>(
                std::get<machine::ImmediateOperand>(value_.operands[at + 1]).value);
        if (scale != 1 && scale != 2 && scale != 4 && scale != 8) {
            move(Op::SimdMovq, index, rcx);
            index = rcx;
            if (std::has_single_bit(scale))
                wide_form(Op::SimdShlq, {imm(static_cast<unsigned>(std::countr_zero(scale)))}, r(index), true);
            else
                wide_form(Op::SimdImulq, {imm(scale), r(index)}, r(index));
            scale = 1;
        }
    }
    const auto move = width == 512 ? Op::SimdMemoryMovdqu64 :
        width == 256 || avx() ? Op::SimdMemoryVmovdqu : Op::SimdMemoryMovdqu;
    for (unsigned chunk = 0; chunk < vector.mode.bits / width; ++chunk) {
        const auto reg = read ? resident(vector, width).value_or(xmm(0, width))
                              : load_vector(vector, 0, chunk, width);
        auto& operation = form(move, {r(reg), r(base)});
        if (read) {
            operation.uses.erase(operation.uses.begin());
            operation.defs = {reg};
        }
        if (indexed) {
            operation.uses.push_back(index);
            operation.operands.push_back(r(index));
            operation.operands.push_back(imm(scale));
        }
        operation.operands.push_back(imm(static_cast<std::uint64_t>(
            displacement + chunk * (width / 8U)), true));
        operation.may_load = read;
        operation.may_store = !read;
        operation.has_side_effects = value_.has_side_effects;
        if (read) store_vector(vector, reg, chunk);
    }
    return true;
}

void SimdSelection::integer_lane_to_float(bool unsigned_qword, unsigned bits, Reg reg, Reg dest) {
    const auto convert = bits == 32 ? Op::SimdCvtsi2ssq : Op::SimdCvtsi2sdq;
    if (!unsigned_qword) {
        form(convert, {r(reg)}, r(dest)).may_trap = value_.may_trap;
        return;
    }
    const auto direct = new_label();
    const auto done = new_label();
    const auto scratch = gpr("r10", 64);
    wide_form(Op::SimdTestq, {r(reg), r(reg)});
    branch(Op::FlagsNotSign, direct);
    if (constrained_) {
        // Keep the discarded bit as a sticky low bit for rounding.
        const auto even = new_label();
        wide_form(Op::SimdShrq, {imm(1)}, r(reg), true);
        branch(Op::FlagsUge, even);
        wide_form(Op::SimdOrq, {imm(1)}, r(reg), true);
        place_label(even);
    } else {
        move(Op::SimdMovq, reg, scratch);
        wide_form(Op::SimdAndl, {imm(1)}, r(view(scratch, 32)), true);
        wide_form(Op::SimdShrq, {imm(1)}, r(reg), true);
        wide_form(Op::SimdOrq, {r(scratch)}, r(reg), true);
    }
    form(convert, {r(reg)}, r(dest)).may_trap = value_.may_trap;
    form(bits == 32 ? Op::SimdAddss : Op::SimdAddsd, {r(dest)}, r(dest), true).may_trap = value_.may_trap;
    jump(done);
    place_label(direct);
    form(convert, {r(reg)}, r(dest)).may_trap = value_.may_trap;
    place_label(done);
}

void SimdSelection::float_lane_to_integer(bool unsigned_qword, unsigned bits, Reg source, Reg result) {
    const auto convert = bits == 32 ? Op::SimdCvttss2siq : Op::SimdCvttsd2siq;
    if (!unsigned_qword) {
        form(convert, {r(source)}, r(result)).may_trap = value_.may_trap;
        return;
    }
    const auto constant = bits == 32 ? 0x5f000000 : 0x43e0000000000000ULL;
    Operand threshold;
    if (constrained_) {
        threshold = scalar_literal({constant, 0, {bits}});
    } else {
        const auto reg = xmm(1, bits);
        const auto scratch = gpr("r10", bits);
        form(bits == 32 ? Op::SimdMovl : Op::SimdMovabsq, {imm(constant)}, r(scratch));
        form(bits == 32 ? Op::SimdMovd : Op::SimdMovq, {r(scratch)}, r(reg));
        threshold = r(reg);
    }
    const auto below = new_label();
    const auto done = new_label();
    auto& cmp = form(bits == 32 ? Op::SimdUcomiss : Op::SimdUcomisd, {threshold, r(source)});
    cmp.defs = {flags()};
    cmp.may_trap = value_.may_trap;
    branch(Op::FlagsUlt, below);
    form(bits == 32 ? Op::SimdSubss : Op::SimdSubsd, {threshold}, r(source), true).may_trap = value_.may_trap;
    form(convert, {r(source)}, r(result)).may_trap = value_.may_trap;
    wide_form(Op::SimdBtcq, {imm(63)}, r(result), true);
    jump(done);
    place_label(below);
    form(convert, {r(source)}, r(result)).may_trap = value_.may_trap;
    place_label(done);
}

void SimdSelection::cast_vector(const VectorShape& to) {
    const auto input = value_.uses.front();
    const auto output = value_.defs.front();
    if (low_vector_view(value_)) {
        const auto packed = input.mode.bits < 128;
        const auto bits = packed ? input.mode.bits : output.mode.bits;
        if (bits == 16) {
            const auto word = packed ? input : output;
            const auto g = color(word).value_or(gpr("rax", 16));
            if (packed) {
                const auto dest = color(output).value_or(xmm(0));
                load_integer(input, g);
                form(Op::SimdMovd, {r(view(g, 32))}, r(dest));
                store_vector(output, dest);
            } else {
                form(Op::SimdMovd, {r(load_vector(input, 0))}, r(view(g, 32)));
                store_integer(output, g);
            }
            return;
        }
        if (packed && to.floating && to.lanes * to.element_bits == bits) {
            // Replicate real inputs before FP arithmetic. Clearing just
            // the high halves would still divide zero by zero.
            const auto dest = color(output).value_or(xmm(0));
            const auto src = color(input).value_or(dest);
            if (!color(input)) load_float(input, src);
            form(Op::SimdPshufd, {imm(bits == 32 ? 0 : 0x44), r(view(src, 128))}, r(dest));
            store_vector(output, dest);
            return;
        }
        if (same_storage(function_, input, output)) return;
        if (packed) {
            const auto dest = resident(output, 128);
            const auto temp = dest.value_or(color(input).value_or(xmm(0)));
            load_float(input, temp);
            if (!dest) store_vector(output, view(temp, 128));
        } else if (const auto reg = resident(input, 128)) {
            store_float(output, *reg);
        } else {
            const auto temp = color(output).value_or(xmm(0));
            if (is_rematerialized_zero_vector(function_, input)) {
                vector_zero(view(temp, 128));
            } else {
                form(bits == 32 ? Op::SimdMovss : Op::SimdMovsd,
                     {slot(input, bits)}, r(temp)).uses.push_back(input);
            }
            store_float(output, temp);
        }
        return;
    }
    const auto& metadata = std::get<machine::ImmediateOperand>(value_.operands[1]);
    const auto from_bits = static_cast<unsigned>(metadata.value);
    const bool from_float = (metadata.high & (1ULL << 32U)) != 0;
    if (packed_word_extension(value_, function_, subtarget_, options_)) {
        const auto width = output.mode.bits;
        const auto destination = resident(output, width).value_or(xmm(0, width));
        if (width == 128 && value_.uses.size() == 2) {
            const auto zeros = load_vector(value_.uses.back(), 1);
            load_float(input, destination);
            const auto unpack = from_bits == 8 ? Op::SimdPunpcklbw :
                                from_bits == 16 ? Op::SimdPunpcklwd : Op::SimdPunpckldq;
            form(unpack, {r(zeros)}, r(destination), true);
        } else if (width == 128 && from_bits == 32) {
            load_float(input, destination);
            const auto high = xmm(1);
            if (metadata.is_signed) {
                move(Op::SimdMovdqa, destination, high);
                form(Op::SimdPsrad, {imm(31)}, r(high), true);
            } else {
                zero(Op::SimdPxor, high, false);
            }
            form(Op::SimdPunpckldq, {r(high)}, r(destination), true);
        } else if (width == 128) {
            load_float(input, destination);
            const auto unpack = from_bits == 8 ? Op::SimdPunpcklbw : Op::SimdPunpcklwd;
            const auto shift = from_bits == 8 ? (metadata.is_signed ? Op::SimdPsraw : Op::SimdPsrlw)
                                              : (metadata.is_signed ? Op::SimdPsrad : Op::SimdPsrld);
            form(unpack, {r(destination)}, r(destination), true);
            form(shift, {imm(from_bits)}, r(destination), true);
        } else if (input.mode.bits == 64) {
            const auto assigned = color(input);
            const auto narrow = view(assigned.value_or(xmm(0)), 128);
            if (!assigned) load_float(input, narrow);
            form(metadata.is_signed ? Op::SimdVpmovsxbd : Op::SimdVpmovzxbd, {r(narrow)}, r(destination));
        } else {
            const auto narrow = load_vector(input, 0);
            const auto op = from_bits == 8 ? (metadata.is_signed ? Op::SimdVpmovsxbw : Op::SimdVpmovzxbw)
                          : from_bits == 16 ? (metadata.is_signed ? Op::SimdVpmovsxwd : Op::SimdVpmovzxwd)
                                            : (metadata.is_signed ? Op::SimdVpmovsxdq : Op::SimdVpmovzxdq);
            form(op, {r(narrow)}, r(destination));
        }
        store_vector(output, destination);
        return;
    }
    if (from_bits == to.element_bits && from_float == to.floating) {
        copy_vector(input, output);
        return;
    }
    const auto reg = gpr("rax", 64);
    const auto ieee_input = xmm(0, from_bits);
    const auto ieee_output = xmm(0, to.element_bits);
    for (unsigned lane = 0; lane < to.lanes; ++lane) {
        if (from_float) {
            if (is_rematerialized_zero_vector(function_, input))
                zero(Op::SimdXorps, ieee_input, false);
            else
                form(from_bits == 32 ? Op::SimdMovss : Op::SimdMovsd,
                     {lane_slot(input, from_bits, lane)}, r(ieee_input)).uses.push_back(input);
        } else {
            load_integer_lane(input, from_bits, lane, reg, metadata.is_signed);
        }
        if (to.floating) {
            if (from_float) {
                form(from_bits == 32 ? Op::SimdCvtss2sd : Op::SimdCvtsd2ss,
                     {r(ieee_input)}, r(ieee_output)).may_trap = value_.may_trap;
            } else {
                integer_lane_to_float(!metadata.is_signed && from_bits == 64,
                                      to.element_bits, reg, ieee_output);
            }
            form(to.element_bits == 32 ? Op::SimdMovss : Op::SimdMovsd,
                 {r(ieee_output)}, lane_slot(output, to.element_bits, lane));
        } else {
            if (from_float)
                float_lane_to_integer(!to.signed_integer && to.element_bits == 64,
                                      from_bits, ieee_input, reg);
            form(integer_move(to.element_bits), {r(view(reg, to.element_bits))},
                 lane_slot(output, to.element_bits, lane));
        }
    }
}

} // namespace cross::x86_64
