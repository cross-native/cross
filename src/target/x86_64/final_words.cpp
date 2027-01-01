// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/final_words.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/flag_reuse.hpp"
#include "backend/native/jump_tables.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/tls.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/assembly_emitter.hpp"
#include "target/x86_64/block_layout.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/emission.hpp"
#include "target/x86_64/expansion_audit.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/jump_tables.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/register_extensions.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/simd_selection.hpp"
#include "target/x86_64/symbols.hpp"
#include "target/x86_64/vector_forms.hpp"
#include "target/x86_64/x87_stack.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

namespace {

machine::TargetOpcodeId condition_flags(machine::TargetOpcodeId predicate) {
    switch (decode_opcode(predicate)) {
    case Opcode::TestEq: case Opcode::CmpEq: return Opcode::FlagsEq;
    case Opcode::None: case Opcode::TestNe: case Opcode::CmpNe: return Opcode::FlagsNe;
    case Opcode::CmpSlt: return Opcode::FlagsSlt;
    case Opcode::CmpSle: return Opcode::FlagsSle;
    case Opcode::CmpSgt: return Opcode::FlagsSgt;
    case Opcode::CmpSge: return Opcode::FlagsSge;
    case Opcode::CmpUlt: return Opcode::FlagsUlt;
    case Opcode::CmpUle: return Opcode::FlagsUle;
    case Opcode::CmpUgt: return Opcode::FlagsUgt;
    case Opcode::CmpUge: return Opcode::FlagsUge;
    default: return predicate;
    }
}

} // namespace

const machine::ImmediateOperand* rematerialized_immediate(
    const machine::Function& function, machine::Register value) {
    if (value.kind != machine::RegisterKind::Virtual ||
        value.id >= function.rematerialized_immediates.size()) {
        return nullptr;
    }
    const auto& immediate = function.rematerialized_immediates[value.id];
    return immediate ? &*immediate : nullptr;
}

bool is_rematerialized_zero_vector(
    const machine::Function& function,
    machine::Register value) {
    const auto* immediate = rematerialized_immediate(function, value);
    return value.mode.bits > 64 && immediate &&
           immediate->value == 0 && immediate->high == 0;
}

namespace {

bool x87_precision_sensitive(machine::TargetOpcodeId opcode) {
    return opcode == Opcode::X87Add || opcode == Opcode::X87Sub ||
           opcode == Opcode::X87Mul || opcode == Opcode::X87Div ||
           opcode == Opcode::SimdFaddp || opcode == Opcode::SimdFmulp ||
           opcode == Opcode::SimdFsqrt;
}

unsigned masked_test_bits(unsigned source_bits, const machine::ImmediateOperand& mask);

bool selects_register(unsigned bits, const machine::ImmediateOperand& mask);

} // namespace

bool SimdSelection::run(Diagnostics& diagnostics) {
    const auto start = code_.size();
    const auto shape = vector_shape(value_);
    if (constrained_ && !variable_shift(value_.opcode).empty()) {
        // No implicit use of the count register. Each bit selects a
        // shift by a power of two, preserving the source count.
        const auto target = value_.defs.front();
        const auto dest = *color(target);
        const auto count = *color(value_.uses.back());
        load_integer(value_.uses.front(), dest);
        const auto opcode = alu_form(decode_opcode(value_.opcode), dest.mode.bits);
        for (unsigned step = 1; step < dest.mode.bits; step *= 2) {
            const auto next = new_label();
            form(Op::SimdTestb, {imm(step), r(view(count, 8))}).defs = {flags()};
            branch(Op::FlagsEq, next);
            wide_form(opcode, {imm(step)}, r(dest), true);
            place_label(next);
        }
    } else if (packed_vector_compare_predicate(value_.opcode)) {
        compare(shape);
    } else if (value_.opcode == Op::Vbswap16 || value_.opcode == Op::Vbswap16Mask) {
        shuffle();
    } else if (value_.opcode == Op::VpackMask) {
        const auto input = value_.uses.front();
        const auto source = load_vector(input, 0, 0, input.mode.bits);
        const auto target = value_.defs.front();
        const auto dest = color(target).value_or(gpr("rax", 32));
        form(avx() ? Op::SimdVpmovmskb : Op::SimdPmovmskb, {r(source)}, r(dest));
        store_integer(target, dest);
    } else if (value_.opcode == Op::VsignMask) {
        sign_mask(shape);
    } else if (value_.opcode == Op::VmulWordsSigned || value_.opcode == Op::VmulWordsUnsigned) {
        widening_word_product();
    } else if (value_.opcode == Op::Vsplice) {
        const auto previous = load_vector(value_.uses[0], 0);
        const auto current = load_vector(value_.uses[1], 1);
        const auto target = value_.defs.front();
        const auto dest = resident(target, 128).value_or(xmm(1));
        const auto bytes = shape.element_bits / 8;
        move(Op::SimdMovdqa, previous, xmm(0));
        form(Op::SimdPsrldq, {imm(16 - bytes)}, r(xmm(0)), true);
        move(Op::SimdMovdqa, current, dest);
        form(Op::SimdPslldq, {imm(bytes)}, r(dest), true);
        form(Op::SimdPor, {r(xmm(0))}, r(dest), true);
        store_vector(target, dest);
    } else if (value_.opcode == Op::VpermuteLanes) {
        const auto target = value_.defs.front();
        const auto bits = target.mode.bits;
        const auto& control = std::get<machine::ImmediateOperand>(value_.operands[value_.uses.size()]);
        const auto word = permutation_word(InstructionCostId{static_cast<std::uint16_t>(control.high)});
        const auto src = load_vector(value_.uses[0], 0, 0, bits);
        auto dest = resident(target, bits).value_or(xmm(2, bits));
        if (word.form == PermutationWord::Convert) {
            form(word.opcode, {r(src)}, r(dest)).may_trap = value_.may_trap;
        } else if (word.form == PermutationWord::Unary) {
            form(word.opcode, {imm(control.value), r(src)}, r(dest));
        } else if (word.form == PermutationWord::Shift) {
            if (avx()) form(word.opcode, {imm(control.value), r(src)}, r(dest));
            else {
                move(Op::SimdMovaps, src, dest);
                form(word.opcode, {imm(control.value)}, r(dest), true);
            }
        } else {
            const auto other = load_vector(value_.uses[1], 1, 0, bits);
            const auto immediate = word.form == PermutationWord::Immediate;
            if (avx()) {
                if (immediate) form(word.opcode, {imm(control.value), r(other), r(src)}, r(dest));
                else form(word.opcode, {r(other), r(src)}, r(dest));
            } else {
                if (dest == other && dest != src) dest = xmm(2);
                move(Op::SimdMovaps, src, dest);
                if (immediate) form(word.opcode, {imm(control.value), r(other)}, r(dest), true);
                else form(word.opcode, {r(other)}, r(dest), true);
            }
        }
        store_vector(target, dest);
    } else if (value_.opcode == Op::VshuffleSingles) {
        const auto target = value_.defs.front();
        const auto left = load_vector(value_.uses[0], 0);
        const auto right = load_vector(value_.uses[1], 1);
        const auto mask = value_.operands[2];
        auto dest = resident(target, 128).value_or(xmm(2));
        if (avx()) {
            form(Op::SimdVshufps, {mask, r(right), r(left)}, r(dest));
        } else {
            if (dest == right && dest != left) dest = xmm(2);
            move(Op::SimdMovaps, left, dest);
            form(Op::SimdShufps, {mask, r(right)}, r(dest), true);
        }
        store_vector(target, dest);
    } else if (value_.opcode == Op::VpackSignedToFloat ||
               value_.opcode == Op::PackClampedBytes) {
        const auto target = value_.defs.front();
        const bool bytes = value_.opcode == Op::PackClampedBytes;
        const auto dest = bytes ? xmm(0) : resident(target, 128).value_or(xmm(0));
        const auto dword = [&](unsigned lane, Reg out) {
            const auto& operand = value_.operands[lane];
            if (const auto* literal = std::get_if<machine::ImmediateOperand>(&operand)) {
                const auto scratch = gpr("rax", 32);
                form(Op::SimdMovl, {*literal}, r(scratch));
                form(Op::SimdMovd, {r(scratch)}, r(out));
                return;
            }
            const auto input = std::get<machine::RegisterOperand>(operand).value;
            auto from = color(input);
            if (!from) {
                from = gpr("rax", 32);
                load_integer(input, *from);
            }
            form(Op::SimdMovd, {r(*from)}, r(out));
        };
        dword(0, dest);
        dword(1, xmm(1));
        form(Op::SimdPunpckldq, {r(xmm(1))}, r(dest), true);
        dword(2, xmm(1));
        dword(3, xmm(2));
        form(Op::SimdPunpckldq, {r(xmm(2))}, r(xmm(1)), true);
        form(Op::SimdPunpcklqdq, {r(xmm(1))}, r(dest), true);
        if (bytes) {
            // Signed word saturation preserves the entire unsigned byte range.
            form(Op::SimdPackssdw, {r(dest)}, r(dest), true);
            form(Op::SimdPackuswb, {r(dest)}, r(dest), true);
            const auto result = color(target).value_or(gpr("rax", 32));
            form(Op::SimdMovd, {r(dest)}, r(result));
            store_integer(target, result);
        } else {
            form(Op::SimdCvtdq2ps, {r(dest)}, r(dest)).may_trap = value_.may_trap;
            store_vector(target, dest);
        }
    } else if (value_.opcode == Op::VwordHalf) {
        const auto source = load_vector(value_.uses.front(), 0);
        const auto target = value_.defs.front();
        const auto half = std::get<machine::ImmediateOperand>(value_.operands.back()).value;
        if (half) {
            const auto dest = color(target) ? view(*color(target), 128) : xmm(0);
            form(Op::SimdPshufd, {imm(0xee), r(source)}, r(dest));
            store_float(target, dest);
        } else store_float(target, source);
    } else if (value_.opcode == Op::VwordLowProduct || value_.opcode == Op::VwordSignedHigh ||
               value_.opcode == Op::VwordUnsignedHigh || value_.opcode == Op::VwordZipLow ||
               value_.opcode == Op::VwordZipHigh) {
        word_binary();
    } else if (value_.opcode == Op::Vmul && !shape.floating && shape.element_bits == 8) {
        byte_multiply();
    } else if (shape.element_bits == 8 && shape.lanes == 16 &&
               (value_.opcode == Op::VshrU || value_.opcode == Op::Vshl)) {
        packed_byte_shift();
    } else if (integer_lane_fallback(shape)) {
        integer_lanes(shape);
    } else if (value_.opcode == Op::Vselect || value_.opcode == Op::VselectSign) {
        select_vector(shape);
    } else if (value_.opcode == Op::VandNot) {
        const auto target = value_.defs.front();
        const auto width = target.mode.bits;
        const auto left = load_vector(value_.uses[0], 0, 0, width);
        const auto right = load_vector(value_.uses[1], 1, 0, width);
        auto dest = resident(target, width).value_or(xmm(2, width));
        if (!avx() && dest == right && dest != left) dest = xmm(2, width);
        packed_operation(Op::SimdPandn, Op::SimdVpandn, left, right, dest, avx());
        store_vector(target, dest);
    } else if (value_.opcode == Op::VsumBytes || value_.opcode == Op::Vsad ||
               value_.opcode == Op::VcountBytes || value_.opcode == Op::VdotPairs) {
        partial_sum();
    } else if (value_.opcode == Op::VshuffleBytes || value_.opcode == Op::Vaverage ||
               value_.opcode == Op::VsaturatingAdd ||
               value_.opcode == Op::Vfraction || value_.opcode == Op::VabsDiff ||
               value_.opcode == Op::VmulDwordsSigned || value_.opcode == Op::VmulDwordsUnsigned) {
        packed_pair(shape);
    } else if (value_.opcode == Op::Vextremum) {
        vector_extremum(shape);
    } else if (value_.opcode == Op::Vneg || value_.opcode == Op::Vnot || value_.opcode == Op::Viszero) {
        unary_vector(shape);
    } else if (value_.opcode == Op::Vcast) {
        cast_vector(shape);
    } else if ((value_.opcode == Op::Vmul || value_.opcode == Op::VmulImm) &&
               shape.element_bits == 64 && !shape.floating) {
        qword_multiply(shape);
    } else if (value_.opcode == Op::Vmul && !shape.floating && shape.element_bits == 32 &&
               !subtarget_.has_feature(Feature::Sse41) &&
               integer_operation_width(subtarget_, options_, value_, shape) == 128) {
        dword_multiply_sse2();
    } else if (value_.opcode == Op::Fselect && value_.uses.size() == 1 &&
               value_.operands.size() >= 4) {
        select_floating_constant();
    } else if (value_.opcode == Op::PairShl || value_.opcode == Op::PairShrS ||
               value_.opcode == Op::PairShrU) {
        shift_words(value_.opcode == Op::PairShl, value_.opcode == Op::PairShrS);
    } else if (value_.opcode == Op::PairNeg) {
        wide_form(Op::SimdNegq, {}, r(value_.defs[0]), true);
        wide_form(Op::SimdAdcq, {imm(0)}, r(value_.defs[1]), true);
        wide_form(Op::SimdNegq, {}, r(value_.defs[1]), true);
    } else if (value_.opcode == Op::PairAdd || value_.opcode == Op::PairSub ||
               value_.opcode == Op::PairSubBorrow) {
        const bool add = value_.opcode == Op::PairAdd;
        const auto source = [&](const Operand& operand) -> Operand {
            const auto* input = std::get_if<machine::RegisterOperand>(&operand);
            if (!input) return operand;
            if (const auto reg = color(input->value)) return r(*reg);
            return slot(input->value, 64);
        };
        wide_form(add ? Op::SimdAddq : Op::SimdSubq, {source(value_.operands[2])}, r(value_.defs[0]), true);
        if (value_.opcode == Op::PairSubBorrow)
            wide_form(Op::SimdAdcq, {imm(0)}, r(value_.defs[1]), true);
        else
            wide_form(add ? Op::SimdAdcq : Op::SimdSbbq, {source(value_.operands[3])}, r(value_.defs[1]), true);
    } else if (value_.opcode == Op::PairDivSign) {
        const auto source = [&](Reg value) -> Operand {
            if (const auto reg = color(value)) return r(*reg);
            return slot(value, 64);
        };
        const auto sign = source(value_.uses[2]);
        const auto other = value_.uses.size() == 4
            ? std::optional{source(value_.uses[3])} : std::nullopt;
        negate_when_negative(value_.uses[0], value_.uses[1], sign, other);
    } else if (vector_memory() || wide_control()) {
    } else if (value_.opcode == Op::ExtractField) {
        const auto target = value_.defs.front();
        const auto source = value_.uses.front();
        const auto dest = view(color(target).value_or(gpr("rax", 64)), source.mode.bits);
        const auto input = color(source).value_or(dest);
        load_integer(source, input);
        const auto count = value_.operands[1];
        form(source.mode.bits == 64 ? Op::ScalarRorxq : Op::ScalarRorxl,
             {count, r(input)}, r(dest));
        store_integer(target, dest);
    } else if (value_.opcode == Op::ComposeWords) {
        const auto target = value_.defs.front();
        for (unsigned i = 0; i < 2; ++i) {
            const auto source = value_.uses[i];
            const auto work = color(source).value_or(gpr("rax", 64));
            load_integer(source, work);
            const unsigned bits = i == 1 && target.mode.bits == 80 ? 16 : 64;
            form(integer_move(bits), {r(view(work, bits))}, slot(target, bits, i * 8));
        }
    } else if (value_.opcode == Op::MemoryCopy || value_.opcode == Op::MemoryFill) {
        const auto dest = value_.uses[0], source = value_.uses[1], count = value_.uses[2];
        const auto byte = gpr("rax", 8);
        const auto loop = new_label(), done = new_label();
        wide_form(Op::SimdTestq, {r(count), r(count)});
        branch(Op::FlagsEq, done);
        place_label(loop);
        if (value_.opcode == Op::MemoryCopy) {
            form(Op::SimdMovb, {machine::FrameAddressOperand{source, 0}}, r(byte));
            wide_form(Op::SimdAddq, {imm(1)}, r(source), true);
        }
        form(Op::SimdMovb, {r(byte)}, machine::FrameAddressOperand{dest, 0});
        wide_form(Op::SimdAddq, {imm(1)}, r(dest), true);
        wide_form(Op::SimdSubq, {imm(1)}, r(count), true);
        branch(Op::FlagsNe, loop);
        place_label(done);
    } else if (has_property(value_.opcode, OpcodeProperty::Atomic)) {
        atomic(diagnostics);
    } else if (value_.opcode == Op::Constant || value_.opcode == Op::Fconstant) {
        scalar_constant();
    } else if (value_.opcode == Op::Clz || value_.opcode == Op::HighBit ||
               value_.opcode == Op::Ctz ||
               value_.opcode == Op::Popcount || value_.opcode == Op::Bswap) {
        bit_operation(diagnostics);
    } else if (value_.opcode == Op::ScalarUintToFloat) {
        const auto dest = constrained_ ? *color(value_.defs.front()) : xmm(0, value_.defs.front().mode.bits);
        integer_lane_to_float(true, dest.mode.bits, value_.uses.front(), dest);
    } else if (value_.opcode == Op::ScalarFloatToUint) {
        const auto input = value_.uses.front();
        const auto dest = constrained_ ? *color(value_.defs.front()) : gpr("rax", 64);
        float_lane_to_integer(true, input.mode.bits, input, dest);
    } else if ((value_.opcode == Op::Sitofp || value_.opcode == Op::Uitofp) &&
               value_.uses.front().mode.bits == 128 && value_.defs.front().mode.bits <= 64) {
        integer128_to_float();
    } else if (x87_form(value_)) {
        x87();
    } else if (value_.opcode == Op::Fabs || value_.opcode == Op::Fcopysign ||
               value_.opcode == Op::Fsqrt || value_.opcode == Op::Fmin ||
               value_.opcode == Op::Fmax) {
        scalar_float_intrinsic();
    } else if (wide_integer_form(value_)) {
        wide_integer();
    } else if (value_.opcode == Op::FrecordPack || value_.opcode == Op::FrecordLane) {
        record_float_piece();
    } else if (value_.opcode == Op::Vextract) {
        extract(shape);
    } else if (value_.opcode == Op::Vinsert) {
        insert(shape);
    } else if (value_.opcode == Op::Vsplat || value_.opcode == Op::VsplatConstant) {
        splat(shape);
    } else if (has_property(value_.opcode, OpcodeProperty::Reduction)) {
        reduce(shape);
    } else if (value_.opcode == Op::VinsertPointer || value_.opcode == Op::VinsertIndexed ||
               value_.opcode == Op::VbroadcastPointer || value_.opcode == Op::VbroadcastIndexed ||
               value_.opcode == Op::VlaneStorePointer || value_.opcode == Op::VlaneStoreIndexed) {
        lane_access(shape);
    } else {
        return false;
    }
    bind_result(start);
    return true;
}

void SimdSelection::select_x87_environment(std::size_t start,
                            std::optional<machine::StackSlotId> control,
                            std::optional<machine::StackSlotId> underflow) {
    if (control) {
        // Bracket only the instructions that observe precision control.
        // The saved word retains the rounding mode and exception masks.
        const machine::StackSlotOperand saved{*control, 0, mode(16)};
        const machine::StackSlotOperand extended{*control, 2, mode(16)};
        std::vector<machine::Instruction> selected(
            std::make_move_iterator(code_.begin() + static_cast<std::ptrdiff_t>(start)),
            std::make_move_iterator(code_.end()));
        code_.resize(start);
        for (auto& inst : selected) {
            const bool adjust = x87_precision_sensitive(inst.opcode);
            if (adjust) {
                form(Op::SimdFnstcw, {}, saved);
                form(Op::SimdFnstcw, {}, extended);
                wide_form(Op::SimdOrw, {imm(0x300)}, extended, true);
                form(Op::SimdFldcw, {extended}).has_side_effects = true;
            }
            code_.push_back(std::move(inst));
            if (adjust) form(Op::SimdFldcw, {saved}).has_side_effects = true;
        }
    }
    if (underflow) {
        std::erase(code_.back().defs, value_.defs.front());
        flush_x87_result(*underflow);
        bind_result(start);
    }
}

bool SimdSelection::storage_access(SymbolAddress kind, const machine::SymbolOperand* symbol,
                    bool large_pic, unsigned& next_anchor, Diagnostics& diagnostics) {
    const auto start = code_.size();
    const auto op = value_.opcode;
    if (op == Op::AbiAddress || op == Op::AbiLoad || op == Op::AbiStore || op == Op::AbiImmediate ||
        op == Op::AbiMemoryCopy || op == Op::AbiX87Push || op == Op::AbiX87Pop) {
        abi_access(diagnostics);
    } else if (op == Op::IndexedLoad || op == Op::IndexedStore ||
               op == Op::FindexedLoad || op == Op::FindexedStore) {
        indexed_access(diagnostics);
    } else if (op == Op::IncomingLoad || op == Op::IncomingStore || op == Op::OutgoingStore) {
        scalar_stack_transfer(op == Op::IncomingLoad, op != Op::OutgoingStore
            ? machine::AbiStackArea::Incoming : machine::AbiStackArea::Outgoing);
    } else if (op == Op::IndexedAddress || op == Op::ScaleIndex ||
        op == Op::StackAddress || op == Op::LabelAddress) {
        local_address();
    } else if (op == Op::AggregateLoad || op == Op::AggregateStore ||
               op == Op::AggregatePointerLoad || op == Op::AggregatePointerStore) {
        aggregate_access();
    } else if (op == Op::GlobalAddress || op == Op::FixedSymbolAddress) {
        const auto target = value_.defs.front();
        const auto work = color(target).value_or(gpr("rax", 64));
        symbol_address(*symbol, kind, work, large_pic, next_anchor);
        if (target.kind == machine::RegisterKind::Virtual) store_integer(target, work);
    } else if (op == Op::PrepareCall) {
        const auto target = gpr("r11", 64);
        symbol_address(*symbol, kind, target, large_pic, next_anchor);
        const auto cell = std::ranges::find(function_.stack_slots, "$large.call.target",
                                            &machine::StackSlot::name)->id;
        form(Op::SimdMovq, {r(target)}, machine::StackSlotOperand{cell, 0, machine::i64});
    } else if (op == Op::GlobalLoad || op == Op::GlobalStore ||
               op == Op::FglobalLoad || op == Op::FglobalStore ||
               op == Op::AggregateGlobalLoad || op == Op::AggregateGlobalStore ||
               (symbol && (op == Op::SextLoad || op == Op::ZextLoad))) {
        Operand address = *symbol;
        if (kind == SymbolAddress::ElfLocalExec && direct_thread_access(value_)) {
            std::get<machine::SymbolOperand>(address).relocation =
                {static_cast<std::uint16_t>(AddressRelocation::ThreadOffset)};
        } else if (kind != SymbolAddress::Rip) {
            const auto temp = gpr("r11", 64);
            if (kind == SymbolAddress::ElfInitialExec && direct_thread_access(value_) &&
                std::in_range<std::int32_t>(symbol->addend)) {
                // The GOT entry contains the offset, without any
                // field displacement. FS supplies the thread pointer.
                auto base = *symbol;
                base.addend = 0;
                relocation(Op::RelocMovq, std::move(base), AddressRelocation::GotThreadOffset, temp);
                std::get<machine::SymbolOperand>(address).relocation =
                    {static_cast<std::uint16_t>(AddressRelocation::GotThreadOffset)};
            } else {
                symbol_address(*symbol, kind, temp, large_pic, next_anchor);
                address = machine::FrameAddressOperand{temp, 0};
            }
        }
        global_access(address);
    } else {
        return false;
    }
    bind_result(start);
    return true;
}

void SimdSelection::vector_literal() {
    const auto target = value_.defs.front();
    const auto bits = static_cast<unsigned>(target.mode.bits);
    const auto width = color(target) ? bits : std::min(bits, memory_vector_width(subtarget_, target));
    const auto op = width == 512 ? Op::VectorLiteralVmovdqu64 :
        width == 256 || avx() ? Op::VectorLiteralVmovdqu : Op::VectorLiteralMovdqu;
    auto literal = vector_pool_entry(value_);
    const auto start = code_.size();
    for (unsigned chunk = 0; chunk < bits / width; ++chunk) {
        const auto work = resident(target, width).value_or(xmm(0, width));
        literal.addend = chunk * (width / 8U);
        form(op, {literal}, r(work));
        store_vector(target, work, chunk);
    }
    bind_result(start);
}

void SimdSelection::zero_test() {
    const auto input = value_.uses.front();
    const auto assigned = color(input);
    if (options_.fold_memory_operands && !assigned && !rematerialized_immediate(function_, input)) {
        // CMP with zero tests the whole spilled value in its home.
        auto& test = form(compare_form(input.mode.bits, false), {imm(0), slot(input, input.mode.bits)});
        test.uses.push_back(input);
        test.defs = {flags()};
        return;
    }
    const auto work = assigned.value_or(gpr("rax", input.mode.bits));
    load_integer(input, work);
    form(compare_form(input.mode.bits, true), {r(work), r(work)}).defs = {flags()};
}

void SimdSelection::layout_dispatch(const machine::JumpTable& table, std::uint32_t table_index) {
    const auto input = value_.uses.front();
    const auto bits = input.mode.bits;
    const auto kind = jump_table_form(subtarget_, options_);
    const bool based = dispatch_scratch(kind, table, bits, false).base;
    const auto& scratch = value_.clobbers;
    const auto copy = scratch.size() > based ? std::optional{scratch.back()} : std::nullopt;
    // Rebase in the comparison width, preserving the original selector
    // on every edge when it has other users.
    const auto selector = table.base && copy ? view(*copy, bits) : color(input).value_or(gpr("rax", bits));
    load_integer(input, selector);
    if (table.base) {
        if (bits == 64 && based && !std::in_range<std::int32_t>(static_cast<std::int64_t>(table.base))) {
            form(Op::SimdMovabsq, {imm(table.base)}, r(scratch.front()));
            wide_form(Op::SimdSubq, {r(scratch.front())}, r(selector), true);
        } else {
            wide_form(alu_form(Op::Sub, bits), {imm(table.base, true)}, r(selector), true);
        }
    }
    if (bits < 32 || (bits == 32 && !table.base))
        form(extension(bits, 32, false), {r(selector)}, r(view(selector, 32)));
    const auto wide = view(selector, 64);
    if (table.bounded) {
        const auto last = imm(table.entries.size() - 1);
        (bits == 64 ? form(Op::SimdCmpq, {last, r(wide)})
                    : form(Op::SimdCmpl, {last, r(view(selector, 32))})).defs = {flags()};
        code_.push_back(layout_branch(value_, machine::BlockOperand{table.fallback}, Op::FlagsUgt));
    }
    const machine::SymbolOperand symbol{"jump.table." + std::to_string(table_index),
                                        0, false, {}, {}, {}, table_index};
    if (kind == JumpTableForm::Qword) {
        form(Op::LayoutJumpIndirect, {symbol, r(wide), imm(8)}).has_side_effects = true;
        return;
    }
    const auto target = copy ? view(*copy, 64) : wide;
    if (kind == JumpTableForm::Dword) {
        auto& entry = form(Op::LayoutTableEntry,
                           {r(view(target, 32)), symbol, r(wide), imm(4), imm(0)});
        entry.defs = {view(target, 32)};
        entry.uses = {wide};
        entry.may_load = true;
    } else {
        const auto base = scratch.front();
        auto& address = form(Op::LayoutTableAddress, {symbol}, r(base));
        address.may_load = false;
        auto& load = form(Op::LayoutTableOffset, {r(target)});
        load.defs = {target};
        load.uses.clear();
        load.may_load = true;
        append_address(load, base, wide, 4, machine::ImmediateOperand{0, 0, machine::i64, true});
        wide_form(Op::SimdAddq, {r(base)}, r(target), true);
    }
    form(Op::LayoutJumpIndirect, {r(target)}).has_side_effects = true;
}

bool SimdSelection::residual_scalar(bool zero_extended, bool literal_pool, Diagnostics& diagnostics) {
    const auto start = code_.size();
    const auto op = value_.opcode;
    if (value_.kind == machine::InstructionKind::Copy || op == Op::ScalarMove ||
        op == Op::Expect) {
        scalar_copy(literal_pool);
    } else if (op == Op::AddWithCarry || op == Op::SubWithBorrow) {
        scalar_carry();
    } else if (op == Op::CarryPreservingAdd) {
        carry_preserving_add();
    } else if (op == Op::CrcByte) {
        crc_byte();
    } else if (op == Op::PhiLiteral) {
        const auto literal = std::get<machine::ImmediateOperand>(value_.operands[0]);
        const auto dest = std::get<machine::RegisterOperand>(value_.operands[1]).value;
        if (literal.value == 0) {
            float_zero(dest, literal.mode.bits);
        } else {
            form(literal.mode.bits == 32 ? Op::SimdLiteralLoadSs : Op::SimdLiteralLoadSd,
                 {scalar_literal(literal)}, r(dest));
        }
    } else if (op == Op::Sext || op == Op::Zext || op == Op::Trunc || op == Op::Reinterpret) {
        scalar_cast(zero_extended);
    } else if (op == Op::Fextend || op == Op::Ftruncate || op == Op::Freinterpret ||
               op == Op::ScalarIntToFloat || op == Op::ScalarFloatToInt || op == Op::ScalarClearFloat) {
        float_conversion();
    } else if (op == Op::Fneg) {
        float_negate();
    } else if (!scalar_float_arithmetic(base_opcode(op)).empty()) {
        float_arithmetic(literal_pool);
    } else if (op == Op::ScalarFma) {
        form(value_.defs.front().mode.bits == 32 ? Op::ScalarVfmadd132ss : Op::ScalarVfmadd132sd,
             {physical(value_.operands[2]), physical(value_.operands[1])},
             physical(value_.operands[0]), true);
    } else if (op == Op::ScalarMaskCompare || op == Op::ScalarMaskBits ||
               op == Op::ScalarMaskNegate || op == Op::ScalarMaskBlend ||
               op == Op::ScalarMaskAnd || op == Op::ScalarMaskAndNot || op == Op::ScalarMaskOr) {
        scalar_mask();
    } else if (op == Op::ScalarSelectTest || op == Op::ScalarCmov ||
               op == Op::ScalarCmovInverted || !flags_condition(op).empty() ||
               has_property(base_opcode(op), OpcodeProperty::Comparison) ||
               has_property(op, OpcodeProperty::Test)) {
        if (!scalar_condition()) return false;
    } else if (op == Op::Load || op == Op::Store || op == Op::Fload || op == Op::Fstore ||
               op == Op::FixedLoad || op == Op::FixedStore || op == Op::PointerLoad ||
               op == Op::PointerStore || op == Op::FpointerLoad || op == Op::FpointerStore ||
               op == Op::SextLoad || op == Op::ZextLoad) {
        scalar_access(diagnostics);
    } else if (op == Op::FrameLoad || op == Op::FrameStore) {
        scalar_frame_access(op == Op::FrameLoad);
    } else {
        return false;
    }
    bind_result(start, true);
    return true;
}

void SimdSelection::wrapped_dword_offset(Reg input, const machine::Instruction& add) {
    const auto base = view(*color(input), 64);
    const auto dest = view(*color(value_.defs.front()), 32);
    const auto displacement = static_cast<std::int32_t>(
        std::get<machine::ImmediateOperand>(add.operands[1]).value);
    const auto first = code_.size();
    form(Op::ScalarLeal, {machine::FrameAddressOperand{base, displacement}}, r(dest)).may_load = false;
    bind_result(first);
}

bool SimdSelection::integer_arithmetic(bool dword_sum) {
    if (value_.kind != machine::InstructionKind::Target || value_.defs.size() != 1 ||
        value_.defs.front().mode.bits > 64 || value_.uses.empty()) return false;
    const auto opcode = decode_opcode(base_opcode(value_.opcode));
    const auto target = value_.defs.front();
    const auto bits = target.mode.bits;
    const auto op = alu_form(opcode, bits);
    const auto start = code_.size();
    if (opcode == Op::ShldImm || opcode == Op::ShrdImm) {
        const auto dest = *color(target);
        const auto& count = value_.operands[2];
        move(Op::SimdMovq, *color(value_.uses[0]), dest);
        wide_form(opcode == Op::ShldImm ? Op::SimdShldq : Op::SimdShrdq,
                  {count, r(*color(value_.uses[1]))}, r(dest), true);
        bind_result(start, true);
        return true;
    }
    if (op == Op::Invalid) return false;
    if (has_property(value_.opcode, OpcodeProperty::Immediate)) {
        integer_immediate(opcode, op, dword_sum);
    } else if (has_property(value_.opcode, OpcodeProperty::Memory)) {
        integer_memory(opcode, op);
    } else if (opcode == Op::Neg || opcode == Op::Not) {
        const auto dest = color(target).value_or(gpr("rax", bits));
        load_integer(value_.uses.front(), dest);
        wide_form(op, {}, r(dest), true);
        store_integer(target, dest);
    } else if (!scalar_arithmetic(opcode).empty()) {
        const auto dest = *color(target);
        auto left = *color(value_.uses[0]);
        if (!value_.ties.empty()) {
            const auto& right = value_.operands[1];
            const auto input = std::get_if<machine::RegisterOperand>(&right);
            wide_form(op, {input ? r(*color(input->value)) : right}, r(dest), true);
            if (!input) code_.back().uses.push_back(value_.uses[1]);
        } else {
            auto right = *color(value_.uses[1]);
            if (opcode == Op::Add && options_.peephole2 &&
                !defines_arithmetic_flags(value_) && bits >= 32 &&
                left != dest && right != dest) {
                lea(left, right, 1, 0, dest);
            } else {
                if (right == dest && left != dest) std::swap(left, right);
                move(integer_move(bits), left, dest);
                wide_form(op, {r(left == right ? dest : right)}, r(dest), true);
            }
        }
    } else {
        return false; // Variable shifts already have selected CL or BMI2 forms.
    }
    bind_result(start);
    return true;
}

void SimdSelection::patch_cell(bool first, Diagnostics& diagnostics) {
    const auto target = value_.defs.front();
    if (target.mode.bits > 64 || !value_.patch) {
        diagnostics.error(value_.location,
            "x86-64 patch materializer requires a scalar field no wider than 64 bits");
        return;
    }
    const auto bits = target.mode.bits;
    const auto work = target.kind == machine::RegisterKind::Physical ? target :
        value_.clobbers.empty() ? color(target).value_or(gpr("rax", bits)) : gpr("rax", bits);
    const auto identity = imm(value_.patch->identity);
    if (first) {
        const auto& operand = value_.operands.front();
        if (const auto* symbol = std::get_if<machine::SymbolOperand>(&operand);
            symbol && (bits != 64 || !safe_assembly_text(symbol->name))) {
            diagnostics.error(value_.location,
                "x86-64 patch relocation requires a safe 64-bit symbol field");
            return;
        }
        auto& field = form(Op::PatchField, {operand}, r(work));
        field.may_load = false;
        field.patch = value_.patch;
        field.has_side_effects = true;
        step(Op::PatchFieldEnd).operands = {identity};
    } else {
        form(Op::PatchFieldRead, {identity}, r(work)).may_load = true;
    }
    if (target.kind == machine::RegisterKind::Virtual) {
        store_integer(target, work);
        code_.back().defs.push_back(target);
    }
}

void SimdSelection::fused_address_add(const machine::Instruction& final) {
    const auto left = *color(value_.uses.front());
    const auto target = final.defs.front();
    const auto dest = *color(target);
    const auto immediate = std::get<machine::ImmediateOperand>(final.operands[1]).value;
    const auto disp = target.mode.bits == 64 ? static_cast<std::int64_t>(immediate)
                                           : static_cast<std::int32_t>(immediate);
    const bool scaled = value_.opcode == Op::MulImm;
    const auto right = scaled ? left : *color(value_.uses[1]);
    const auto scale = scaled
        ? std::get<machine::ImmediateOperand>(value_.operands[1]).value - 1 : 1;
    lea(left, right, scale, disp, dest);
    code_.back().defs.push_back(target);
}

SimdSelection::Op SimdSelection::predicate(std::optional<machine::Instruction> advance) {
    const auto op = value_.condition_predicate;
    if (op == Op::VcmpNone) {
        if (advance) code_.push_back(std::move(*advance));
        return compare(vector_shape(value_), true);
    }
    if (op == Op::VtestNone) {
        const auto input = value_.uses.front();
        const auto tested = load_vector(input, 0, 0, input.mode.bits);
        if (advance) code_.push_back(std::move(*advance));
        form(Op::SimdVptest, {r(tested), r(tested)}).defs = {flags()};
        return Op::FlagsEq;
    }
    if (has_property(op, OpcodeProperty::Floating)) {
        const bool swap = op == Op::FcmpLt || op == Op::FcmpLe;
        const bool quiet = op == Op::FcmpEq || op == Op::FcmpNe;
        const auto left = value_.uses[swap ? 1 : 0];
        const auto right = value_.uses[swap ? 0 : 1];
        const auto first = color(left).value_or(xmm(0, left.mode.bits));
        const auto second = right == left ? first : color(right).value_or(xmm(1, right.mode.bits));
        load_float(left, first);
        if (right != left) load_float(right, second);
        const bool single = left.mode.bits == 32;
        auto& cmp = form(
            quiet ? (avx() ? (single ? Op::ScalarVucomiss : Op::ScalarVucomisd)
                           : (single ? Op::SimdUcomiss : Op::SimdUcomisd))
                  : (avx() ? (single ? Op::SimdVcomiss : Op::SimdVcomisd)
                           : (single ? Op::SimdComiss : Op::SimdComisd)),
            {r(second), r(first)});
        cmp.defs = {flags()};
        cmp.may_trap = true;
        return quiet ? (op == Op::FcmpEq ? Op::FlagsFloatEq : Op::FlagsFloatNe)
            : op == Op::FcmpGt || op == Op::FcmpLt ? Op::FlagsUgt : Op::FlagsUge;
    }

    const auto left = value_.uses.front();
    const auto bits = left.mode.bits;
    const bool memory = has_property(op, OpcodeProperty::Memory);
    const auto left_reg = color(left).value_or(gpr(memory ? "rdx" : "rax", bits));
    const auto base = base_opcode(op);
    if (memory) {
        const auto address = std::get<machine::RegisterOperand>(value_.operands[3]).value;
        const auto* idx = std::get_if<machine::RegisterOperand>(&value_.operands[4]);
        const auto base_reg = color(address).value_or(gpr("rax", 64));
        load_integer(address, base_reg);
        std::optional<Reg> index;
        if (idx) {
            index = color(idx->value).value_or(gpr("rcx", 64));
            load_integer(idx->value, *index);
        }
        load_integer(left, left_reg);
        const auto code = by_lane(bits, Op::SimdMemoryCmpB, Op::SimdMemoryCmpW,
                                        Op::SimdMemoryCmpL, Op::SimdMemoryCmpQ);
        auto& cmp = form(code, {r(left_reg)});
        cmp.defs = {flags()};
        cmp.may_load = true;
        append_address(cmp, view(base_reg, 64), index,
            std::get<machine::ImmediateOperand>(value_.operands[5]).value,
            std::get<machine::ImmediateOperand>(value_.operands[6]));
    } else {
        const auto frame_input = [&](Reg input) {
            return options_.fold_memory_operands && options_.optimize_for == OptimizationGoal::Speed &&
                   !color(input) && !rematerialized_immediate(function_, input);
        };
        const bool bit = op == Op::BitSet || op == Op::BitClear;
        const bool in_frame = !bit && frame_input(left) &&
            (value_.uses.size() == 1 || color(value_.uses.back()));
        const auto lhs = [&](unsigned width) -> Operand {
            if (in_frame) return slot(left, width);
            return r(view(left_reg, width));
        };
        if (!in_frame) load_integer(left, left_reg);
        const auto compare = [&](Op selected, Operand right, Operand left_operand, std::optional<Reg> home = {}) {
            auto& inst = form(selected, {std::move(right), std::move(left_operand)});
            if (in_frame) inst.uses.push_back(left);
            if (home) inst.uses.push_back(*home);
            inst.defs = {flags()};
        };
        const auto cmp = compare_form(bits, false);
        const auto test = [](unsigned width) {
            return by_lane(width, Op::SimdTestb, Op::SimdTestw, Op::SimdTestl, Op::SimdTestq);
        };
        if (has_property(op, OpcodeProperty::Test)) {
            const auto& mask = std::get<machine::ImmediateOperand>(value_.operands.back());
            const auto width = masked_test_bits(bits, mask);
            if (!in_frame && selects_register(width, mask))
                form(test(width), {lhs(width), lhs(width)}).defs = {flags()};
            else compare(test(width), imm(mask.value, true), lhs(width));
            return op == Op::TestEqImm ? Op::FlagsEq : Op::FlagsNe;
        }
        if (has_property(op, OpcodeProperty::Immediate)) {
            const auto& bound = std::get<machine::ImmediateOperand>(value_.operands.back());
            // The predicates read the same flags from either form.
            // A register test omits the encoded zero.
            if (!in_frame && bound.value == 0 && bound.high == 0) {
                form(test(bits), {r(left_reg), r(left_reg)}).defs = {flags()};
            } else {
                compare(cmp, imm(bound.value, bits == 64), lhs(bits));
            }
        } else {
            const auto right = value_.uses.back();
            if (!bit && frame_input(right)) {
                compare(cmp, slot(right, bits), lhs(bits), right);
            } else {
                const auto right_reg = color(right).value_or(gpr("rcx", bits));
                load_integer(right, right_reg);
                const auto rhs = r(view(right_reg, bits));
                if (bit) {
                    form(bits == 64 ? Op::SimdBtq : Op::SimdBtl, {rhs, r(left_reg)}).defs = {flags()};
                    return op == Op::BitSet ? Op::FlagsUlt : Op::FlagsUge;
                }
                compare(cmp, rhs, lhs(bits));
            }
        }
    }
    switch (decode_opcode(base)) {
    case Op::CmpEq: return Op::FlagsEq;
    case Op::CmpNe: return Op::FlagsNe;
    case Op::CmpSlt: return Op::FlagsSlt;
    case Op::CmpSle: return Op::FlagsSle;
    case Op::CmpSgt: return Op::FlagsSgt;
    case Op::CmpSge: return Op::FlagsSge;
    case Op::CmpUlt: return Op::FlagsUlt;
    case Op::CmpUle: return Op::FlagsUle;
    case Op::CmpUgt: return Op::FlagsUgt;
    case Op::CmpUge: return Op::FlagsUge;
    default: return Op::Invalid;
    }
}

SimdSelection::Operand SimdSelection::physical(const Operand& operand) const {
    if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand))
        return r(*color(reg->value));
    return operand;
}

bool SimdSelection::floating(Reg reg) const {
    if (reg.kind == machine::RegisterKind::Virtual)
        return function_.virtual_register_classes[reg.id] == machine::VirtualRegisterClass::Floating;
    return canonical_storage_view({reg.id})->register_class == RegisterClass::simd;
}

SimdSelection::Op SimdSelection::float_move(unsigned bits) {
    return bits == 128 || bits == 80 ? Op::ScalarMovdqu :
           bits == 32 ? Op::SimdMovss : Op::SimdMovsd;
}

void SimdSelection::float_zero(Reg dest, unsigned bits) {
    zero(bits == 32 ? (avx() ? Op::SimdVxorps : Op::SimdXorps)
                    : (avx() ? Op::SimdVxorpd : Op::SimdXorpd), dest, avx());
}

void SimdSelection::load_integer_pair(Reg source, Reg low, Reg high) {
    if (source.mode.bits != 128) {
        load_integer(source, low);
        return;
    }
    form(Op::SimdMovq, {slot(source, 64)}, r(view(low, 64))).uses.push_back(source);
    form(Op::SimdMovq, {slot(source, 64, 8)}, r(view(high, 64))).uses.push_back(source);
}

void SimdSelection::store_integer_pair(Reg target, Reg low, Reg high) {
    if (target.mode.bits != 128) {
        store_integer(target, low);
        return;
    }
    form(Op::SimdMovq, {r(view(low, 64))}, slot(target, 64));
    form(Op::SimdMovq, {r(view(high, 64))}, slot(target, 64, 8));
}

void SimdSelection::scalar_copy(bool literal_pool) {
    const auto source = value_.uses.front();
    const auto target = value_.defs.front();
    const auto from = color(source);
    const auto to = color(target);
    if (source.mode.bits >= 128 && target.mode == source.mode && !value_.abi_copy_endpoints.empty()) {
        // Load into the endpoint itself. Staging in XMM0 could destroy
        // an earlier argument or the low half of a split result.
        if (!from && to) {
            if (is_rematerialized_zero_vector(function_, source)) vector_zero(*to);
            else {
                vector_move(slot(source, source.mode.bits), r(*to));
                code_.back().uses.push_back(source);
            }
        } else {
            copy_vector(source, target);
        }
    } else if (source.kind == machine::RegisterKind::Physical &&
               target.kind == machine::RegisterKind::Physical && value_.opcode == Op::ScalarMove) {
        const auto bits = target.mode.bits;
        form(floating(source) && floating(target) ? Op::SimdMovaps : integer_move(bits),
             {r(view(source, bits))}, r(target));
    } else if (floating(source) != floating(target) &&
               (source.kind == machine::RegisterKind::Physical || target.kind == machine::RegisterKind::Physical)) {
        const auto bits = target.kind == machine::RegisterKind::Physical ? source.mode.bits : target.mode.bits;
        const auto literal = literal_pool && !from ? rematerialized_immediate(function_, source) : nullptr;
        const auto output = to ? r(view(*to, bits)) : Operand{slot(target, bits)};
        if (literal && literal->value) {
            form(bits == 64 ? Op::ScalarLiteralMovq : Op::ScalarLiteralMovl, {scalar_literal(*literal)}, output);
        } else {
            const bool simd_operand = (from && floating(source)) || (to && floating(target));
            const auto op = bits == 64 ? Op::SimdMovq : simd_operand ? Op::SimdMovd : Op::SimdMovl;
            form(op, {from ? r(view(*from, bits)) : Operand{slot(source, bits)}}, output);
        }
    } else if (!same_storage(function_, source, target)) {
        const auto bits = target.mode.bits;
        if (floating(target)) {
            const auto work = to.value_or(source.kind == machine::RegisterKind::Physical ? source : xmm(0, bits));
            load_float(source, work);
            store_float(target, work);
        } else {
            const auto work = to.value_or(source.kind == machine::RegisterKind::Physical ? source : gpr("rax", bits));
            load_integer_pair(source, work, gpr("rdx", 64));
            store_integer_pair(target, work, gpr("rdx", 64));
        }
    }
}

SimdSelection::Op SimdSelection::extension(unsigned from, unsigned to, bool sign) {
    if (from == 8)
        return sign ? (to == 64 ? Op::SimdMovsbq : Op::ScalarMovsbl) : Op::FrameMovzbl;
    if (from == 16)
        return sign ? (to == 64 ? Op::SimdMovswq : Op::ScalarMovswl) : Op::SimdMovzwl;
    return sign ? Op::SimdMovslq : Op::SimdMovl;
}

void SimdSelection::scalar_cast(bool zero_extended) {
    const auto source = value_.uses.front();
    const auto target = value_.defs.front();
    const unsigned from = source.mode.bits;
    const unsigned to = target.mode.bits;
    const bool sign = value_.opcode == Op::Sext;
    const bool extend = (sign || value_.opcode == Op::Zext) && from < to;
    const auto input = color(source);
    const auto output = color(target);
    if (value_.opcode == Op::Reinterpret &&
        ((from == 80 && to == 128) || (from == 128 && to == 80))) {
        const auto low = gpr("rax", 64);
        const auto high = gpr("rdx", 64);
        form(Op::SimdMovq, {slot(source, 64)}, r(low)).uses.push_back(source);
        form(Op::SimdMovzwl, {slot(source, 16, 8)}, r(view(high, 32))).uses.push_back(source);
        form(Op::SimdMovq, {r(low)}, slot(target, 64));
        form(to == 80 ? Op::SimdMovw : Op::SimdMovq,
             {r(view(high, to == 80 ? 16 : 64))}, slot(target, to == 80 ? 16 : 64, 8));
        return;
    }
    if (from <= 64 && to <= 64) {
        const auto& operand = value_.operands.front();
        const bool memory = std::holds_alternative<machine::StackSlotOperand>(operand);
        const bool same = !memory && input && input->id == output->id;
        if (!memory && floating(*input) != floating(*output)) {
            form(to == 32 ? Op::SimdMovd : Op::SimdMovq, {physical(operand)}, r(*output));
        } else if (extend) {
            if (!sign && from == 32 && same && zero_extended) return;
            form(extension(from, to, sign), {physical(operand)}, r(view(*output, sign && to == 64 ? 64 : 32)));
        } else if (!same) {
            if (floating(*output)) {
                form(float_move(to), {physical(operand)}, r(*output));
            } else {
                // A distinct dword destination clears its upper half,
                // including when other readers still need the source.
                const bool dword_truncation = value_.opcode == Op::Trunc && to == 32 && from == 64;
                const auto width = memory || dword_truncation ? to : from;
                form(integer_move(width), {memory ? operand : r(view(*input, width))}, r(view(*output, width)));
            }
        }
        return;
    }
    const auto low = to <= 64 && output ? *output : gpr("rax", 64);
    const auto high = gpr("rdx", 64);
    load_integer_pair(source, low, high);
    if (extend && from < 64 && (sign || from < 32 || (input && input->id == low.id))) {
        form(extension(from, 64, sign), {r(view(low, from))}, r(view(low, sign ? 64 : 32)));
    }
    if (to == 128 && from <= 64) {
        if (sign && extend) {
            auto& cqto = form(Op::SimdCqto, {});
            cqto.uses = {low};
            cqto.defs = {high};
        } else {
            zero_word(high);
        }
    }
    store_integer_pair(target, low, high);
}

void SimdSelection::float_conversion() {
    const auto target = value_.defs.front();
    const auto op = value_.opcode;
    if (op == Op::ScalarClearFloat) {
        if (const auto reg = color(target)) float_zero(*reg, 32);
        return;
    }
    const auto source = value_.uses.front();
    if (op == Op::Freinterpret && target.mode.bits > 64) {
        if (same_storage(function_, source, target)) return;
        load_float(source, xmm(0));
        store_float(target, xmm(0));
        return;
    }
    const auto input = physical(value_.operands.front());
    const auto dest = *color(target);
    if (op == Op::Freinterpret) {
        if (!same_storage(function_, source, target)) form(Op::SimdMovaps, {input}, r(dest));
    } else if (op == Op::Fextend || op == Op::Ftruncate) {
        const bool extend = op == Op::Fextend;
        if (avx()) form(extend ? Op::ScalarVcvtss2sd : Op::ScalarVcvtsd2ss, {input, input}, r(dest));
        else form(extend ? Op::SimdCvtss2sd : Op::SimdCvtsd2ss, {input}, r(dest), true);
    } else if (op == Op::ScalarFloatToInt) {
        form(source.mode.bits == 32 ? Op::SimdCvttss2siq : Op::SimdCvttsd2siq,
             {input}, r(view(dest, 64)));
    } else {
        const bool single = target.mode.bits == 32;
        const bool dword = source.mode.bits == 32;
        if (avx() && value_.uses.size() == 2) {
            const auto merge = *color(value_.uses[1]);
            form(single ? (dword ? Op::ScalarVcvtsi2ssl : Op::ScalarVcvtsi2ssq)
                        : (dword ? Op::ScalarVcvtsi2sdl : Op::ScalarVcvtsi2sdq), {input, r(merge)}, r(dest));
        } else {
            form(single ? (dword ? Op::ScalarCvtsi2ssl : Op::SimdCvtsi2ssq)
                        : (dword ? Op::ScalarCvtsi2sdl : Op::SimdCvtsi2sdq), {input}, r(dest));
        }
    }
}

// At speed goals a mask of the sign bit is a constant in memory. A size
// goal forms it in RAX, which takes fewer bytes than the constant.
bool SimdSelection::literal_masks() const {
    return double_literal_pool(options_) && !optimizing_for_size(options_);
}

SimdSelection::Operand SimdSelection::sign_mask(unsigned bits, bool inverted) {
    auto word = bits == 32 ? 0x8000000080000000U : 0x8000000000000000U;
    if (inverted) word = ~word;
    return machine::LiteralPoolOperand{{word, word, machine::i128}, {}, 0, machine::LiteralPoolKind::Vector};
}

void SimdSelection::masked(Op sse, Op vex, Reg input, const Operand& mask, Reg dest) {
    if (avx()) {
        form(vex, {mask, r(input)}, r(dest));
    } else {
        move(Op::SimdMovaps, input, dest);
        form(sse, {mask}, r(dest), true);
    }
}

void SimdSelection::float_negate() {
    const auto source = value_.uses.front();
    const auto target = value_.defs.front();
    const bool single = source.mode.bits == 32;
    const auto input = color(source).value_or(xmm(0, source.mode.bits));
    const auto dest = color(target).value_or(xmm(0, target.mode.bits));
    const auto mask = xmm(1, source.mode.bits);
    const auto word = gpr("rax", source.mode.bits);
    load_float(source, input);
    if (constrained_ || literal_masks()) {
        masked(single ? Op::SimdXorps : Op::SimdXorpd, single ? Op::SimdVxorps : Op::SimdVxorpd,
               input, sign_mask(source.mode.bits), dest);
        store_float(target, dest);
        return;
    }
    form(single ? Op::SimdMovl : Op::SimdMovabsq,
         {imm(std::uint64_t{1} << (source.mode.bits - 1), !single)}, r(word));
    form(single ? Op::SimdMovd : Op::SimdMovq, {r(word)}, r(mask));
    if (avx()) form(single ? Op::SimdVxorps : Op::SimdVxorpd, {r(mask), r(input)}, r(dest));
    else {
        move(Op::SimdMovaps, input, dest);
        form(single ? Op::SimdXorps : Op::SimdXorpd, {r(mask)}, r(dest), true);
    }
    store_float(target, dest);
}

SimdSelection::Address SimdSelection::folded_address(std::size_t first) {
    const auto source = std::get<machine::RegisterOperand>(value_.operands[first]).value;
    const auto base = color(source).value_or(gpr("rax", 64));
    load_integer(source, base);
    std::optional<Reg> index;
    if (const auto* operand = std::get_if<machine::RegisterOperand>(&value_.operands[first + 1])) {
        index = color(operand->value).value_or(gpr("rcx", 64));
        load_integer(operand->value, *index);
    }
    return {base, index, std::get<machine::ImmediateOperand>(value_.operands[first + 2]),
            std::get<machine::ImmediateOperand>(value_.operands[first + 3])};
}

void SimdSelection::float_arithmetic(bool literal_pool) {
    const auto target = value_.defs.front();
    const auto bits = target.mode.bits;
    const auto base = base_opcode(value_.opcode);
    const bool single = bits == 32;
    const auto opcode = avx() ?
        (base == Op::FselectMin ? (single ? Op::ScalarVminss : Op::ScalarVminsd) :
         base == Op::FselectMax ? (single ? Op::ScalarVmaxss : Op::ScalarVmaxsd) :
         base == Op::Fadd ? (single ? Op::ScalarVaddss : Op::ScalarVaddsd) :
         base == Op::Fsub ? (single ? Op::ScalarVsubss : Op::ScalarVsubsd) :
         base == Op::Fmul ? (single ? Op::ScalarVmulss : Op::ScalarVmulsd) :
                           (single ? Op::ScalarVdivss : Op::ScalarVdivsd)) :
        (base == Op::FselectMin ? (single ? Op::ScalarMinss : Op::ScalarMinsd) :
         base == Op::FselectMax ? (single ? Op::ScalarMaxss : Op::ScalarMaxsd) :
         base == Op::Fadd ? (single ? Op::SimdAddss : Op::SimdAddsd) :
         base == Op::Fsub ? (single ? Op::SimdSubss : Op::SimdSubsd) :
         base == Op::Fmul ? (single ? Op::SimdMulss : Op::SimdMulsd) :
                           (single ? Op::SimdDivss : Op::SimdDivsd));
    auto dest = color(target).value_or(xmm(0, bits));
    auto lhs = value_.uses.front();
    Reg left;
    Operand right;
    std::optional<Address> address;
    if (has_property(value_.opcode, OpcodeProperty::Memory)) {
        address = folded_address(1);
        left = color(lhs).value_or(xmm(0, bits));
        load_float(lhs, left);
        right = machine::FrameAddressOperand{address->base, static_cast<std::int32_t>(address->displacement.value)};
    } else if (lhs.kind == machine::RegisterKind::Physical) {
        left = *color(lhs);
        right = physical(value_.operands[1]);
    } else {
        auto rhs = value_.uses[1];
        const auto literal = [&](Reg reg) { return rematerialized_immediate(function_, reg); };
        const bool commutative = base == Op::Fadd || base == Op::Fmul;
        if (commutative && literal(lhs) && !literal(rhs)) std::swap(lhs, rhs);
        if (!avx() && color(target) && same_storage(function_, target, rhs) &&
            !same_storage(function_, target, lhs)) {
            if (commutative) std::swap(lhs, rhs);
            else dest = xmm(0, bits);
        }
        const auto left_scratch = !literal(lhs) ? xmm(0, bits)
            : color(target) && !same_storage(function_, target, rhs) ? dest : xmm(2, bits);
        left = color(lhs).value_or(left_scratch);
        load_float(lhs, left);
        if (rhs == lhs) {
            right = r(left);
        } else if (const auto* immediate = literal(rhs);
                   literal_pool && !color(rhs) && immediate && immediate->value) {
            right = scalar_literal(*immediate);
        } else {
            const auto scratch = literal(rhs) && left.id != xmm(2).id ? 2U : 1U;
            const auto reg = color(rhs).value_or(xmm(scratch, bits));
            load_float(rhs, reg);
            right = r(reg);
        }
    }
    if (!avx()) move(Op::SimdMovaps, left, dest);
    auto& inst = avx() ? form(opcode, {right, r(left)}, r(dest))
                       : form(opcode, {right}, r(dest), true);
    if (address && address->index) {
        inst.uses.push_back(*address->index);
        inst.operands.insert(inst.operands.begin() + 1, {r(*address->index), address->scale});
    }
    inst.may_load |= value_.may_load;
    inst.may_trap = value_.may_trap;
    store_float(target, dest);
}

SimdSelection::Op SimdSelection::compare_form(unsigned bits, bool test) {
    return test ? by_lane(bits, Op::SimdTestb, Op::SimdTestw, Op::SimdTestl, Op::SimdTestq)
                : by_lane(bits, Op::SimdCmpb, Op::SimdCmpw, Op::SimdCmpl, Op::SimdCmpq);
}

void SimdSelection::set_condition(machine::TargetOpcodeId condition, Reg dest) {
    auto& set = form(Op::ScalarSetcc, {}, r(view(dest, 8)));
    set.condition_predicate = condition;
    set.uses = {flags()};
}

bool SimdSelection::scalar_condition() {
    const auto op = value_.opcode;
    if (value_.kind != machine::InstructionKind::Target || value_.defs.empty() ||
        has_property(op, OpcodeProperty::Vector)) return false;
    if (!flags_condition(op).empty()) {
        set_condition(op, *color(value_.defs.front()));
        return true;
    }
    if (op == Op::ScalarCmov || op == Op::ScalarCmovInverted) {
        const auto dest = *color(value_.defs.front());
        const unsigned bits = std::max<unsigned>(32, dest.mode.bits);
        const auto& input = value_.operands[1];
        const auto source = std::holds_alternative<machine::StackSlotOperand>(input)
            ? input : r(view(*color(value_.uses[1]), bits));
        auto& inst = form(bits == 64 ? Op::ScalarCmovq : Op::ScalarCmovl,
                          {source}, r(view(dest, bits)), true);
        const auto predicate = condition_flags(base_opcode(value_.condition_predicate));
        inst.condition_predicate = op == Op::ScalarCmovInverted ? inverse_flags(predicate) : predicate;
        inst.uses.push_back(flags());
        return true;
    }
    if (has_property(op, OpcodeProperty::Floating)) {
        float_comparison();
        return true;
    }
    const auto source = value_.uses.front();
    if (source.mode.bits > 64) return false;
    auto bits = static_cast<unsigned>(source.mode.bits);
    const auto predicate = base_opcode(op == Op::ScalarSelectTest ? value_.condition_predicate : op);
    const bool masked = predicate == Op::TestEq || predicate == Op::TestNe;
    bool test = masked || predicate.empty();
    if (has_property(op, OpcodeProperty::Memory)) {
        const auto addr = folded_address(1);
        auto& cmp = form(by_lane(bits, Op::SimdMemoryCmpB, Op::SimdMemoryCmpW,
                                 Op::SimdMemoryCmpL, Op::SimdMemoryCmpQ), {physical(value_.operands.front())});
        cmp.defs = {flags()};
        cmp.may_load = true;
        append_address(cmp, addr.base, addr.index, addr.scale.value, addr.displacement);
    } else {
        std::optional<Operand> right;
        if (value_.operands.size() > 1) {
            const auto& input = value_.operands[1];
            if (const auto* immediate = std::get_if<machine::ImmediateOperand>(&input)) {
                if (masked) bits = masked_test_bits(bits, *immediate);
                // For integer predicates, CMP reg, 0 and TEST reg, reg
                // produce the same condition flags.
                if (!test && immediate->value == 0 && immediate->high == 0) {
                    test = true;
                } else if (!masked || !selects_register(bits, *immediate)) {
                    right = imm(immediate->value, (op == Op::ScalarSelectTest ? source.mode.bits : bits) == 64);
                }
            } else {
                right = physical(input);
            }
        }
        const auto left = r(view(*color(source), bits));
        form(compare_form(bits, test), {right.value_or(left), left}).defs = {flags()};
    }
    if (op != Op::ScalarSelectTest) set_condition(condition_flags(predicate), *color(value_.defs.front()));
    return true;
}

void SimdSelection::float_comparison() {
    const auto op = value_.opcode;
    const bool single = value_.uses.front().mode.bits == 32;
    const bool quiet = op == Op::FcmpEq || op == Op::FcmpNe;
    const bool swap = op == Op::FcmpLt || op == Op::FcmpLe;
    const auto cmp = avx() ?
        (quiet ? (single ? Op::ScalarVucomiss : Op::ScalarVucomisd) :
                 (single ? Op::SimdVcomiss : Op::SimdVcomisd)) :
        (quiet ? (single ? Op::SimdUcomiss : Op::SimdUcomisd) :
                 (single ? Op::SimdComiss : Op::SimdComisd));
    const auto& rhs = value_.operands[swap ? 0 : 1];
    const auto* literal = std::get_if<machine::ImmediateOperand>(&rhs);
    const auto right = literal ? scalar_literal(*literal) : physical(rhs);
    auto& compare = form(cmp, {right, physical(value_.operands[swap ? 1 : 0])});
    compare.defs = {flags()};
    compare.may_trap = true;
    const auto dest = *color(value_.defs.front());
    const bool unequal = op == Op::FcmpNe;
    set_condition(quiet ? (unequal ? Op::FlagsNe : Op::FlagsEq)
                        : (op == Op::FcmpLt || op == Op::FcmpGt) ? Op::FlagsUgt : Op::FlagsUge, dest);
    if (quiet && constrained_) {
        // SETcc leaves PF intact. Correct the unordered case in place
        // without borrowing a second byte register.
        const auto ordered = new_label();
        branch(Op::FlagsNotParity, ordered);
        form(Op::SimdMovb, {imm(unequal)}, r(view(dest, 8)));
        place_label(ordered);
    } else if (quiet) {
        const auto parity = std::get<machine::RegisterOperand>(value_.operands[2]).value;
        set_condition(unequal ? Op::FlagsParity : Op::FlagsNotParity, *color(parity));
        wide_form(unequal ? Op::SimdOrb : Op::SimdAndb, {physical(value_.operands[2])}, r(view(dest, 8)), true);
    }
}

void SimdSelection::scalar_mask() {
    const auto op = value_.opcode;
    const auto dest = *color(value_.defs.front());
    const bool single = dest.mode.bits == 32;
    const auto source = [&](std::size_t index) { return physical(value_.operands[index]); };
    if (op == Op::ScalarMaskNegate) {
        wide_form(single ? Op::ScalarNegl : Op::SimdNegq, {}, r(dest), true);
        return;
    }
    if (op == Op::ScalarMaskBits) {
        form(avx() ? (single ? Op::SimdVmovd : Op::ScalarVmovq)
                   : (single ? Op::SimdMovd : Op::SimdMovq), {source(0)}, r(dest));
        return;
    }
    if (op == Op::ScalarMaskBlend) {
        if (value_.ties.empty()) form(single ? Op::SimdVblendvps : Op::SimdVblendvpd,
                                      {source(2), source(1), source(0)}, r(dest));
        else form(single ? Op::ScalarBlendvps : Op::ScalarBlendvpd, {source(2), source(1)}, r(dest), true);
        return;
    }
    Op selected;
    if (op == Op::ScalarMaskCompare) {
        const auto pred = value_.condition_predicate;
        const unsigned index = pred == Op::FcmpEq ? 0 : pred == Op::FcmpNe ? 1 :
            pred == Op::FcmpLt || pred == Op::FcmpGt ? 2 : 3;
        static constexpr Op compare[2][2][4] = {
            {{Op::ScalarCmpeqsd, Op::ScalarCmpneqsd, Op::ScalarCmpltsd, Op::ScalarCmplesd},
             {Op::ScalarCmpeqss, Op::ScalarCmpneqss, Op::ScalarCmpltss, Op::ScalarCmpless}},
            {{Op::ScalarVcmpeqsd, Op::ScalarVcmpneqsd, Op::ScalarVcmpltsd, Op::ScalarVcmplesd},
             {Op::ScalarVcmpeqss, Op::ScalarVcmpneqss, Op::ScalarVcmpltss, Op::ScalarVcmpless}},
        };
        selected = compare[avx()][single][index];
    } else if (op == Op::ScalarMaskAnd) {
        selected = avx() ? (single ? Op::ScalarVandps : Op::ScalarVandpd) : (single ? Op::ScalarAndps : Op::ScalarAndpd);
    } else if (op == Op::ScalarMaskAndNot) {
        selected = avx() ? (single ? Op::ScalarVandnps : Op::ScalarVandnpd) : (single ? Op::ScalarAndnps : Op::ScalarAndnpd);
    } else {
        selected = avx() ? (single ? Op::ScalarVorps : Op::ScalarVorpd) : (single ? Op::ScalarOrps : Op::ScalarOrpd);
    }
    if (avx()) form(selected, {source(1), source(0)}, r(dest));
    else form(selected, {source(1)}, r(dest), true);
}

void SimdSelection::bind_result(std::size_t start, bool preserve_capture) {
    for (const auto def : value_.defs) {
        if (def.kind != machine::RegisterKind::Virtual) continue;
        const bool separate_capture = preserve_capture &&
            (value_.parameter_byte_offset || value_.parameter_address);
        if (code_.size() == start || (separate_capture && !code_.back().defs.empty())) {
            auto& marker = step(Op::IntrinsicNoop);
            if (const auto assigned = color(def)) marker.uses = {*assigned};
        }
        auto& selected = code_.back();
        if (std::ranges::find(selected.defs, def) == selected.defs.end())
            selected.defs.push_back(def);
        if (preserve_capture) {
            selected.source_parameter = value_.source_parameter;
            selected.parameter_byte_offset = value_.parameter_byte_offset;
            selected.parameter_address = value_.parameter_address;
            selected.parameter_memory = value_.parameter_memory;
            selected.input_projection = value_.input_projection;
        }
    }
}

SimdSelection::Op SimdSelection::locked_update(machine::TargetOpcodeId op, unsigned bits) {
    switch (decode_opcode(op)) {
    case Op::AtomicFetchAdd:
        return by_lane(bits, Op::ScalarLockAddb, Op::ScalarLockAddw, Op::ScalarLockAddl, Op::ScalarLockAddq);
    case Op::AtomicFetchSub:
        return by_lane(bits, Op::ScalarLockSubb, Op::ScalarLockSubw, Op::ScalarLockSubl, Op::ScalarLockSubq);
    case Op::AtomicFetchAnd:
        return by_lane(bits, Op::ScalarLockAndb, Op::ScalarLockAndw, Op::ScalarLockAndl, Op::ScalarLockAndq);
    case Op::AtomicFetchOr:
        return by_lane(bits, Op::ScalarLockOrb, Op::ScalarLockOrw, Op::ScalarLockOrl, Op::ScalarLockOrq);
    case Op::AtomicFetchXor:
        return by_lane(bits, Op::ScalarLockXorb, Op::ScalarLockXorw, Op::ScalarLockXorl, Op::ScalarLockXorq);
    default: return Op::Invalid;
    }
}

SimdSelection::Op SimdSelection::step_form(unsigned bits, bool increment) {
    return increment ? by_lane(bits, Op::ScalarIncb, Op::ScalarIncw, Op::ScalarIncl, Op::ScalarIncq)
                     : by_lane(bits, Op::ScalarDecb, Op::ScalarDecw, Op::SimdDecl, Op::ScalarDecq);
}

SimdSelection::Op SimdSelection::alu_form(Op opcode, unsigned bits) {
    switch (opcode) {
    case Op::Add: return by_lane(bits, Op::SimdAddb, Op::SimdAddw, Op::SimdAddl, Op::SimdAddq);
    case Op::Sub: return by_lane(bits, Op::ScalarSubb, Op::ScalarSubw, Op::SimdSubl, Op::SimdSubq);
    case Op::Mul: return by_lane(bits, Op::Invalid, Op::ScalarImulw, Op::ScalarImull, Op::SimdImulq);
    case Op::And: return by_lane(bits, Op::SimdAndb, Op::SimdAndw, Op::SimdAndl, Op::SimdAndq);
    case Op::Or: return by_lane(bits, Op::SimdOrb, Op::SimdOrw, Op::SimdOrl, Op::SimdOrq);
    case Op::Xor: return by_lane(bits, Op::SimdXorb, Op::SimdXorw, Op::SimdXorl, Op::SimdXorq);
    case Op::Shl: return by_lane(bits, Op::ScalarShlb, Op::ScalarShlw, Op::ScalarShll, Op::SimdShlq);
    case Op::ShrS: return by_lane(bits, Op::ScalarSarb, Op::ScalarSarw, Op::ScalarSarl, Op::SimdSarq);
    case Op::ShrU: return by_lane(bits, Op::ScalarShrb, Op::ScalarShrw, Op::SimdShrl, Op::SimdShrq);
    case Op::Rotl: return by_lane(bits, Op::ScalarRolb, Op::ScalarRolw, Op::ScalarRoll, Op::ScalarRolq);
    case Op::Rotr: return by_lane(bits, Op::ScalarRorb, Op::ScalarRorw, Op::ScalarRorl, Op::ScalarRorq);
    case Op::Neg: return by_lane(bits, Op::ScalarNegb, Op::ScalarNegw, Op::ScalarNegl, Op::SimdNegq);
    case Op::Not: return by_lane(bits, Op::ScalarNotb, Op::ScalarNotw, Op::ScalarNotl, Op::SimdNotq);
    default: return Op::Invalid;
    }
}

void SimdSelection::lea(Reg base, Reg index, std::uint64_t scale, std::int64_t disp, Reg dest) {
    auto& inst = form(dest.mode.bits == 64 ? Op::ScalarLeaqIndexed : Op::ScalarLealIndexed,
                     {r(view(base, 64)), r(view(index, 64)), imm(scale), imm(static_cast<std::uint64_t>(disp), true)}, r(dest));
    inst.may_load = false;
}

void SimdSelection::scalar_carry() {
    const auto target = value_.defs.front();
    const auto bits = target.mode.bits;
    const auto subtract = value_.opcode == Op::SubWithBorrow;
    const bool in_flags = value_.uses[2] == flags();
    if (!in_flags) {
        const auto input = value_.uses[2];
        const auto from = color(input).value_or(gpr("rax", input.mode.bits));
        load_integer(input, from);
        // BT has no byte or word register form. Bit zero of that
        // register's dword view is still the incoming carry.
        const auto wide = input.mode.bits == 64 ? 64U : 32U;
        wide_form(wide == 64 ? Op::SimdBtq : Op::SimdBtl, {imm(0), r(view(from, wide))});
    }

    auto left = value_.uses[0];
    auto right = value_.uses[1];
    const auto destination = color(target);
    if (!subtract && destination && color(right) == destination)
        std::swap(left, right);
    auto work = destination.value_or(gpr("rax", bits));
    if (left != right && color(right) == work) work = gpr("rax", bits);
    Operand rhs;
    if (left == right) {
        rhs = r(work);
    } else if (const auto assigned = color(right)) {
        rhs = r(*assigned);
    } else if (!rematerialized_immediate(function_, right)) {
        rhs = slot(right, bits);
    } else {
        const auto scratch = gpr("r11", bits);
        load_integer(right, scratch);
        rhs = r(scratch);
    }
    load_integer(left, work);
    const auto adc = by_lane(bits, Op::ScalarAdcb, Op::ScalarAdcw, Op::ScalarAdcl, Op::SimdAdcq);
    const auto sbb = by_lane(bits, Op::ScalarSbbb, Op::ScalarSbbw, Op::ScalarSbbl, Op::SimdSbbq);
    auto& arithmetic = form(subtract ? sbb : adc, {rhs}, r(work), true);
    arithmetic.uses.push_back(flags());
    arithmetic.defs.push_back(flags());
    if (std::holds_alternative<machine::StackSlotOperand>(rhs)) {
        code_.back().uses.push_back(right);
        code_.back().may_load = true;
    }
    store_integer(target, work);
    if (value_.defs.size() != 2 || value_.defs[1] == flags()) return;
    const auto output = value_.defs[1];
    const auto out = color(output).value_or(gpr("rax", output.mode.bits));
    const auto byte = view(out, 8);
    wide_form(Op::SimdSetb, {}, r(byte));
    if (output.mode.bits > 8)
        form(Op::FrameMovzbl, {r(byte)}, r(view(out, 32)));
    store_integer(output, out);
}

void SimdSelection::crc_byte() {
    const auto target = value_.defs.front();
    const auto state = value_.uses[0];
    const auto byte = value_.uses[1];
    const auto dest = color(target).value_or(gpr("rax", 32));
    const auto assigned = color(byte);
    const auto from = !assigned || assigned->id == dest.id ? gpr("r11", 8) : *assigned;
    load_integer(byte, from);
    load_integer(state, dest);
    form(Op::ScalarCrc32b, {r(from)}, r(dest), true);
    store_integer(target, dest);
}

void SimdSelection::carry_preserving_add() {
    const auto target = value_.defs.front();
    const auto bits = target.mode.bits;
    const auto dest = color(target).value_or(gpr("rax", bits));
    const auto left = value_.uses[0];
    const auto right = value_.uses[1];
    const auto base = color(left).value_or(gpr("rax", bits));
    const auto index = color(right).value_or(gpr("r11", bits));
    load_integer(left, base);
    load_integer(right, index);
    lea(base, index, 1, 0, dest);
    store_integer(target, dest);
}

void SimdSelection::integer_immediate(Op base, Op opcode, bool dword_sum) {
    const auto source = value_.uses.front();
    const auto target = value_.defs.front();
    const auto bits = source.mode.bits;
    const auto input = color(source);
    const auto dest = color(target).value_or(gpr("rax", target.mode.bits));
    const auto immediate = std::get<machine::ImmediateOperand>(value_.operands[1]);
    const auto signed_value = static_cast<std::int64_t>(immediate.value);
    const bool peephole = options_.peephole2;
    const bool flags_needed = defines_arithmetic_flags(value_);
    if (peephole && !(constrained_ && flags_needed) && base == Op::Mul && bits >= 32 && immediate.high == 0) {
        const auto mask = bits == 64 ? std::numeric_limits<std::uint64_t>::max()
                                     : (std::uint64_t{1} << bits) - 1;
        const auto factor = immediate.value & mask;
        const auto reg = input.value_or(dest);
        load_integer(source, reg);
        if (factor == 0) {
            zero(alu_form(Op::Xor, bits), dest, false);
            code_.back().defs.push_back(flags());
            store_integer(target, dest);
            return;
        }
        if (factor == 3 || factor == 5 || factor == 9) {
            lea(reg, reg, factor - 1, 0, dest);
            store_integer(target, dest);
            return;
        }
        if (std::has_single_bit(factor) || factor == mask) {
            move(integer_move(bits), reg, dest);
            if (factor == mask)
                wide_form(alu_form(Op::Neg, bits), {}, r(dest), true);
            else if (factor != 1)
                wide_form(alu_form(Op::Shl, bits), {imm(static_cast<unsigned>(std::countr_zero(factor)))}, r(dest), true);
            store_integer(target, dest);
            return;
        }
    }
    if (peephole && !flags_needed && bits >= 32 &&
        (base == Op::Add || base == Op::Sub) && input && *input != dest &&
        target.kind == machine::RegisterKind::Virtual && color(target)) {
        const auto wrapped = bits == 32 ? static_cast<std::int32_t>(immediate.value) : signed_value;
        const auto multiplier = base == Op::Add ? 1 : -1;
        if (wrapped != std::numeric_limits<std::int64_t>::min() &&
            std::in_range<std::int32_t>(multiplier * wrapped)) {
            const unsigned width = dword_sum ? 32U : bits;
            auto& inst = form(width == 64 ? Op::FrameLea : Op::ScalarLeal,
                {machine::FrameAddressOperand{view(*input, 64),
                 static_cast<std::int32_t>(multiplier * wrapped)}}, r(view(dest, width)));
            inst.may_load = false;
            return;
        }
    }
    if (peephole && !flags_needed && bits >= 32 && base == Op::And && input &&
        (immediate.value == 255 || immediate.value == 65535)) {
        const unsigned width = immediate.value == 255 ? 8 : 16;
        form(extension(width, 32, false), {r(view(*input, width))}, r(view(dest, 32)));
        store_integer(target, dest);
        return;
    }
    if (peephole && !flags_needed && bits >= 32 && base == Op::Shl && immediate.value % bits == 1 &&
        input && input->id != dest.id) {
        lea(*input, *input, 1, 0, dest);
        store_integer(target, dest);
        return;
    }
    if (peephole && !flags_needed && (base == Op::Rotl || base == Op::Rotr) &&
        bits >= 32 && input && *input != dest && subtarget_.has_feature(Feature::Bmi2) &&
        subtarget_.has_instruction(bits == 64 ? Instruction::Rorxq : Instruction::Rorxl)) {
        const auto amount = immediate.value % bits;
        const auto right = base == Op::Rotr ? amount : (bits - amount) % bits;
        form(bits == 64 ? Op::ScalarRorxq : Op::ScalarRorxl, {imm(right), r(*input)}, r(dest));
        store_integer(target, dest);
        return;
    }
    // IMUL takes an independent source. Only the qword form
    // sign-extends its full immediate field to the operand width.
    if (base == Op::Mul && input && input->id != dest.id &&
        (bits == 16 || bits == 32 || (bits == 64 && std::in_range<std::int32_t>(signed_value)))) {
        wide_form(opcode, {imm(immediate.value, bits == 64), r(*input)}, r(dest));
        store_integer(target, dest);
        return;
    }
    const bool dword_mask = base == Op::And && bits == 64 && immediate.high == 0 &&
        immediate.value <= std::numeric_limits<std::uint32_t>::max();
    if (dword_mask && input)
        move(Op::SimdMovl, view(*input, 32), view(dest, 32));
    else
        load_integer(source, dest);
    if (peephole && !flags_needed && (base == Op::Add || base == Op::Sub) &&
        (options_.optimize_for == OptimizationGoal::Size ||
         options_.optimize_for == OptimizationGoal::MinimumSize) &&
        immediate.value == 1 && immediate.high == 0) {
        wide_form(step_form(bits, base == Op::Add), {}, r(dest), true);
    } else {
        const bool shift = !variable_shift(base).empty();
        const unsigned width = dword_mask || dword_sum ? 32 : bits;
        wide_form(width == bits ? opcode : alu_form(base, width),
                  {imm(shift ? immediate.value % bits : immediate.value, !shift && bits == 64)},
                  r(view(dest, width)), true);
    }
    store_integer(target, dest);
}

void SimdSelection::integer_memory(Op base, Op opcode) {
    const auto lhs = value_.uses.front();
    const auto target = value_.defs.front();
    const auto bits = lhs.mode.bits;
    const auto dest = color(target).value_or(gpr("rax", bits));
    const auto address_value = std::get<machine::RegisterOperand>(value_.operands[1]).value;
    const auto pointer = color(address_value).value_or(gpr("rax", 64));
    load_integer(address_value, pointer);
    const auto* index_operand = std::get_if<machine::RegisterOperand>(&value_.operands[2]);
    std::optional<Reg> index;
    if (index_operand) {
        index = color(index_operand->value).value_or(gpr("rcx", 64));
        load_integer(index_operand->value, *index);
    }
    const auto scale = std::get<machine::ImmediateOperand>(value_.operands[3]).value;
    const auto disp = std::get<machine::ImmediateOperand>(value_.operands[4]).value;
    const auto left_reg = color(lhs);
    const bool load_first = left_reg != dest &&
        ((color(target) && left_reg && base != Op::Sub) ||
         dest.id == pointer.id || (index && dest.id == index->id));
    const auto memory = [&](Op semantic, bool tied) {
        auto& inst = step(semantic);
        inst.defs = {dest};
        inst.uses = {pointer};
        if (index) inst.uses.push_back(*index);
        inst.operands = {r(dest), r(pointer)};
        if (index) {
            inst.operands.push_back(r(*index));
            inst.operands.push_back(imm(scale));
        }
        inst.operands.push_back(imm(disp, true));
        inst.may_load = true;
        inst.may_trap = value_.may_trap;
        if (tied) {
            inst.ties = {{0, static_cast<std::uint16_t>(inst.uses.size())}};
            inst.uses.push_back(dest);
            inst.defs.push_back(flags());
        }
    };
    if (load_first) {
        memory(Op::ScalarFoldedLoad, false);
        const auto left = left_reg.value_or(gpr(dest.id == gpr("rax", bits).id ? "rcx" : "rax", bits));
        load_integer(lhs, left);
        if (base == Op::Sub) wide_form(alu_form(Op::Neg, bits), {}, r(dest), true);
        wide_form(base == Op::Sub ? alu_form(Op::Add, bits) : opcode, {r(left)}, r(dest), true);
    } else {
        load_integer(lhs, dest);
        memory(value_.opcode == Op::AddMem ? Op::ScalarFoldedAdd :
               value_.opcode == Op::SubMem ? Op::ScalarFoldedSub :
               value_.opcode == Op::MulMem ? Op::ScalarFoldedMul :
               value_.opcode == Op::AndMem ? Op::ScalarFoldedAnd :
               value_.opcode == Op::OrMem ? Op::ScalarFoldedOr : Op::ScalarFoldedXor, true);
    }
    store_integer(target, dest);
}

namespace {

unsigned masked_test_bits(unsigned source_bits,
                          const machine::ImmediateOperand& mask) {
    // TEST only observes bits selected by the mask.  Use the narrowest
    // subregister that contains every selected bit: this drops an immediate
    // byte and, for 64-bit values, the REX.W prefix without changing the
    // predicate.  Every allocatable x86-64 GPR has a byte-register view.
    if (source_bits >= 8 && mask.high == 0 && mask.value <= 0xffU) return 8;
    if (source_bits >= 16 && mask.high == 0 && mask.value <= 0xffffU) {
        return 16;
    }
    if (source_bits >= 32 && mask.high == 0 &&
        mask.value <= 0xffffffffU) {
        return 32;
    }
    return source_bits;
}

// TEST reg, reg then needs no immediate. A 16-bit one would also slow the decoder.
bool selects_register(unsigned bits, const machine::ImmediateOperand& mask) {
    return bits < 64 && mask.high == 0 && mask.value == (std::uint64_t{1} << bits) - 1;
}

} // namespace

void AssemblyEmitter::plan_edge_programs(machine::Function& function) {
    index_storage(function);
    copy_locations_.emplace(function);

    std::optional<native::MachineLiveness> live;
    for (auto& source : function.blocks) {
        if (source.instructions.empty() || source.successors.empty()) continue;
        const auto& branch = source.instructions.back();
        // A speculative vector advance has a single-use backedge
        // result, so it cannot share a copy with the exit.
        if (branch.kind == machine::InstructionKind::ConditionalBranch) {
            machine::EdgeProgram prefix;
            const auto truth = source.successors[0];
            const auto falsity = source.successors[1];
            if (flags_condition(branch.condition_predicate).empty())
                hoist_shared_edge_copies(function, source.id, branch, truth, falsity,
                                         prefix.instructions);
            hoist_dead_edge_copies(function, source.id, branch, truth, falsity,
                                   prefix.instructions);
            if (!prefix.instructions.empty()) source.edge_programs.push_back(std::move(prefix));
        }
        std::vector<machine::BlockId> lowered;
        for (const auto target : source.successors) {
            if (std::ranges::find(lowered, target) != lowered.end()) continue;
            lowered.push_back(target);
            auto code = lower_edge_copies(function, source.id, target, branch, live);
            if (code.empty()) continue;
            // Source MIR keeps locals of addressable entries in their cells.
            if (branch.kind == machine::InstructionKind::IndirectBranch &&
                !native::jump_table_index(branch)) {
                diagnostics_.error(branch.location, "computed goto edge requires phi copies");
            }
            source.edge_programs.push_back({target, std::move(code)});
        }
    }
}

void AssemblyEmitter::select_block_instructions() {
    for (auto& function : module_.functions) {
        active_ = function.target_override;
        index_storage(function);
        if (hir_.function(function.source).naked) {
            prepare_predicates(function);
            select_integer_arithmetic(function);
            select_storage(function);
            select_residual_scalars(function);
            for (auto& slot : function.stack_slots) slot.elided = true;
            continue;
        }
        plan_fused_integer_address_adds(function);
        plan_speculative_vector_advances(function);
        prepare_predicates(function);
        select_integer_arithmetic(function);
        select_storage(function);
        select_residual_scalars(function);
        if (options_.machine_combine && options_.compare_select_fusion &&
            options_.optimize_for == OptimizationGoal::Speed)
            fold_carry_addresses(function);
        if (options_.machine_combine && processor().has_feature(Feature::Movbe))
            fold_byte_reversing_accesses(function);
        select_vector_literals(function);
        if (options_.peephole2) reuse_edge_register_copies(function);
        if (options_.cprop_registers) elide_repeated_copies(function);
        if (options_.machine_combine) reuse_integer_flags(function);
        compact_integer_forms(function);
        if (options_.peephole2) widen_copies(function);
    }
}

// A copy of a whole dword, unlike one of its low byte or word, does not
// wait for the old upper bits of its destination.
void AssemblyEmitter::widen_copies(machine::Function& function) {
    const auto high_bytes = high_byte_storages(function);
    const auto widen = [high_bytes](machine::Instruction& op) {
        if ((op.opcode != Opcode::SimdMovb && op.opcode != Opcode::SimdMovw) || op.patch ||
            op.defs.size() != 1 || op.uses.size() != 1 || op.operands.size() != 2) return;
        auto* from = std::get_if<machine::RegisterOperand>(&op.operands[0]);
        auto* to = std::get_if<machine::RegisterOperand>(&op.operands[1]);
        if (!from || !to || from->value.kind != machine::RegisterKind::Physical ||
            to->value.kind != machine::RegisterKind::Physical) return;
        // A separate ABI value may already occupy the high byte.
        if (op.opcode == Opcode::SimdMovb && to->value.id < 32 && (high_bytes >> to->value.id & 1U)) return;
        op.opcode = Opcode::SimdMovl;
        for (auto* reg : {&from->value, &to->value, &op.defs.front(), &op.uses.front()}) reg->mode = machine::i32;
    };
    for (auto& block : function.blocks) {
        for (auto& op : block.instructions) widen(op);
        for (auto& program : block.edge_programs)
            for (auto& op : program.instructions) widen(op);
    }
}

// Drops a copy into a register that still holds the value, as an argument
// register does after a call whose callee only reads it.
void AssemblyEmitter::elide_repeated_copies(machine::Function& function) const {
    const auto copy = [](const machine::Instruction& op, Opcode form, unsigned bits) {
        if (op.opcode != form || op.patch || op.defs.empty() || op.uses.size() != 1 || op.operands.size() != 2 ||
            !op.clobbers.empty() || op.may_load || op.may_store) return false;
        const auto* from = std::get_if<machine::RegisterOperand>(&op.operands[0]);
        const auto* to = std::get_if<machine::RegisterOperand>(&op.operands[1]);
        const auto integer = [&](machine::Register reg) {
            const auto* view = reg.kind == machine::RegisterKind::Physical ? canonical_storage_view({reg.id}) : nullptr;
            return view && view->register_class == RegisterClass::integer && reg.mode.bits == bits;
        };
        return from && to && integer(from->value) && integer(to->value) &&
            op.defs.front() == to->value && op.uses.front() == from->value;
    };
    native::PhysicalCopyPolicy policy{16};
    policy.full_copy = [&](const auto& op) { return copy(op, Opcode::SimdMovq, 64); };
    policy.extending_copy = [&](const auto& op) { return copy(op, Opcode::SimdMovl, 32); };
    policy.marker = [](const auto& op) { return op.opcode == Opcode::IntrinsicNoop; };
    // A jump through a table biases or extends its index in place.
    policy.consumes = [](const auto& op) { return op.kind == machine::InstructionKind::IndirectBranch; };
    policy.barrier = [&](const auto& op) {
        return op.kind == machine::InstructionKind::Target && !policy.marker(op) &&
            !explicit_simd_form(op.opcode) && !lea_form(op.opcode) && !integer_move_form(op.opcode) &&
            op.opcode != Opcode::SpillSave && op.opcode != Opcode::SpillRestore &&
            op.opcode != Opcode::ScalarPointerLoad && op.opcode != Opcode::ScalarPointerStore &&
            op.opcode != Opcode::ScalarIndexedLoad && op.opcode != Opcode::ScalarIndexedStore;
    };
    policy.elide = [](machine::Instruction& op) {
        // Keep the register's name for the values it holds.
        op.opcode = Opcode::IntrinsicNoop;
        op.operands.clear();
        op.uses = {op.defs.front()};
        op.defs.erase(op.defs.begin());
    };
    native::elide_redundant_physical_copies(function, policy);
}

// A copy hoisted ahead of a flags branch initializes the destination on
// either arm. A single-predecessor arm need not repeat that exact write
// before its destructive update while both physical registers survive.
void AssemblyEmitter::reuse_edge_register_copies(machine::Function& function) const {
    using Reg = machine::Register;
    using Copy = std::pair<Reg, Reg>;
    const auto copy = [](const machine::Instruction& op) -> std::optional<Copy> {
        if (op.patch || op.operands.size() != 2 || op.defs.size() != 1) return {};
        const auto* from = std::get_if<machine::RegisterOperand>(&op.operands[0]);
        const auto* to = std::get_if<machine::RegisterOperand>(&op.operands[1]);
        const auto integer = [](const machine::RegisterOperand* operand) {
            if (!operand || operand->value.kind != machine::RegisterKind::Physical) return false;
            const auto* view = canonical_storage_view({operand->value.id});
            return view && view->register_class == RegisterClass::integer;
        };
        if (!integer(from) || !integer(to) || op.defs[0] != to->value ||
            to->value.mode != from->value.mode ||
            (to->value.mode.bits != 32 && to->value.mode.bits != 64)) return {};
        return Copy{from->value, to->value};
    };
    const auto invalidate = [&](auto& known, Reg reg) {
        const auto unit = register_unit(function, reg);
        std::erase_if(known, [&](const Copy& item) { return unit == item.first.id || unit == item.second.id; });
    };
    for (auto& block : function.blocks) {
        if (block.id == function.entry || block.predecessors.size() != 1) continue;
        const auto& pred = function.blocks[block.predecessors[0].value];
        if (pred.instructions.empty() ||
            flags_condition(pred.instructions.back().condition_predicate).empty() ||
            edge_program(function, pred.id, block.id)) continue;
        const auto* prefix = edge_program(function, pred.id, std::nullopt);
        std::span<const machine::Instruction> moves;
        if (prefix) {
            moves = prefix->instructions;
        } else if (options_.optimize_for == OptimizationGoal::Speed &&
                   pred.instructions.size() >= 3) {
            // Predicate selection can put the hoisted move in the
            // predecessor itself, immediately before a flag-only TEST.
            const auto& test = pred.instructions[pred.instructions.size() - 2];
            if ((test.opcode != Opcode::SimdTestb && test.opcode != Opcode::SimdTestw &&
                 test.opcode != Opcode::SimdTestl && test.opcode != Opcode::SimdTestq) ||
                test.patch || test.has_side_effects || !test.clobbers.empty() ||
                test.defs.size() != 1 ||
                test.defs.front() != machine::Register::physical_register(flags_storage, machine::i64)) continue;
            moves = std::span(pred.instructions).subspan(pred.instructions.size() - 3, 1);
        } else continue;
        std::vector<Copy> known;
        for (const auto& op : moves) {
            const auto move = copy(op);
            if (op.opcode != Opcode::PhiMove || !move) { known.clear(); continue; }
            invalidate(known, move->second);
            known.push_back(*move);
        }
        std::erase_if(block.instructions, [&](const auto& op) {
            if (known.empty()) return false;
            const bool address = options_.optimize_for == OptimizationGoal::Speed && lea_form(op.opcode);
            if (op.patch || (!explicit_simd_form(op.opcode) && !address)) {
                known.clear();
                return false;
            }
            if (op.opcode == Opcode::SimdMovl || op.opcode == Opcode::SimdMovq) {
                if (const auto move = copy(op); move && std::ranges::find(known, *move) != known.end())
                    return true;
            }
            for (const auto reg : op.defs) invalidate(known, reg);
            for (const auto reg : op.clobbers) invalidate(known, reg);
            return false;
        });
    }
}

// Keep a layout reference to the allocated tail. Its SSA definitions
// and incoming PHI copies stay in the original blocks.
void AssemblyEmitter::duplicate_dispatch(machine::Function& function) const {
    const auto price = [](const machine::Instruction& op) -> std::optional<unsigned> {
        if (phi_instruction(op) || op.opcode == Opcode::LayoutAlign ||
            op.opcode == Opcode::IntrinsicNoop) return 0;
        if (integer_move_form(op.opcode) || op.opcode == Opcode::PhiMove) return 1;
        // An immediate symbol and its RIP-relative LEA both form
        // one address. A TLS relocation that reads memory does not.
        if (lea_form(op.opcode) || extension_form(op.opcode) || op.opcode == Opcode::RelocLeaq ||
            (op.opcode == Opcode::RelocMovl && !op.may_load)) return 2;
        switch (decode_opcode(op.opcode)) {
        case Opcode::ScalarPointerLoad: case Opcode::ScalarIndexedLoad:
        case Opcode::SpillSave: case Opcode::SpillRestore:
        case Opcode::SimdAddl: case Opcode::SimdAddq: case Opcode::SimdSubl: case Opcode::SimdSubq:
        case Opcode::SimdAndl: case Opcode::SimdAndq: case Opcode::SimdOrl: case Opcode::SimdOrq:
        case Opcode::SimdXorl: case Opcode::SimdXorq: case Opcode::ScalarShll: case Opcode::SimdShlq:
        case Opcode::SimdShrl: case Opcode::SimdShrq: return 2;
        default: return std::nullopt;
        }
    };
    const native::DispatchPolicy policy{Opcode::LayoutJump, Opcode::LayoutJumpIndirect, 1, price};
    for (const auto& site : native::dispatch_copies(function, processor(), options_, policy)) {
        auto& code = function.blocks[site.source.value].instructions;
        code[code.size() - 2].opcode = Opcode::LayoutDispatch;
    }
}

// At a scalar call boundary the callee takes over with clean upper
// lanes and is expected to return that way. Keep the first clear on
// entry, and one after any path that may have used a wide vector.
// Work on the selected transfers so edge copies count too. Only
// LayoutVzeroupper is ours, never a source instruction.
void AssemblyEmitter::elide_upper_clears(machine::Function& function) const {
    enum class State : std::uint8_t { Incoming, Clean, Dirty };
    const auto wide = [](machine::Register reg) { return reg.mode.bits > 128; };
    const auto scan = [&](machine::Block& block, State state, bool prune) {
        auto& code = block.instructions;
        std::size_t kept = 0;
        bool wide_result = false;
        for (std::size_t i = 0; i < code.size(); ++i) {
            const auto& op = code[i];
            bool redundant = false;
            if (op.opcode == Opcode::LayoutVzeroupper) {
                redundant = state == State::Clean;
                state = wide_result ? State::Dirty : State::Clean;
                wide_result = false;
            } else if (op.kind == machine::InstructionKind::Call) {
                // Call metadata precedes the clear and the actual transfer.
                wide_result = std::ranges::any_of(op.defs, wide);
                // A transfer that passes wide arguments or preserves
                // upper lanes has no ordinary clean boundary.
                if (i + 1 == code.size() || code[i + 1].opcode != Opcode::LayoutVzeroupper) {
                    state = State::Dirty;
                    wide_result = false;
                }
            } else if (std::ranges::any_of(op.uses, wide) || std::ranges::any_of(op.defs, wide)) {
                state = State::Dirty;
            }
            if (!prune || redundant) continue;
            if (kept != i) code[kept] = std::move(code[i]);
            ++kept;
        }
        if (prune) code.resize(kept);
        return state;
    };
    std::vector<State> exit(function.blocks.size());
    std::vector<bool> dirty(function.blocks.size());
    std::vector<machine::BlockId> work;
    for (auto& block : function.blocks) {
        const auto id = block.id.value;
        exit[id] = scan(block, State::Incoming, false);
        dirty[id] = block.id == function.entry || block.predecessors.empty();
        if (exit[id] == State::Dirty || (dirty[id] && exit[id] == State::Incoming))
            work.push_back(block.id);
    }
    while (!work.empty()) {
        const auto id = work.back();
        work.pop_back();
        for (const auto next : function.blocks[id.value].successors) {
            if (dirty[next.value]) continue;
            dirty[next.value] = true;
            if (exit[next.value] == State::Incoming) work.push_back(next);
        }
    }
    for (auto& block : function.blocks)
        scan(block, dirty[block.id.value] ? State::Dirty : State::Clean, true);
}

void AssemblyEmitter::prepare_control() {
    for (auto& function : module_.functions) {
        active_ = function.target_override;
        index_storage(function);
        const bool naked = hir_.function(function.source).naked;
        const auto align = naked ? decltype(aligned_loop_headers(function)){} : aligned_loop_headers(function);
        const bool wide = !naked && uses_wide_vectors(function);
        if (!naked && share_allocated_tails(function, wide)) index_storage(function);
        const auto* manual = manual_plans_.find(function.source);
        if (!naked && !verify_x87_stack(function, manual ? manual->x87.input_depth : 0, diagnostics_)) return;
        const auto targets = naked ? decltype(compact_layout(function, align)){} :
            compact_layout(function, align);
        const auto framed = machine::framed_blocks(function);
        const auto depths = options_.cprop_registers && options_.optimize_for == OptimizationGoal::Speed
            ? native::loop_depths(function) : std::vector<unsigned>{};
        const auto homes = spill_slots(function);
        const native::DispatchPaths dispatches(function, native::dispatch_budget(function, processor(), options_), phi_instruction);
        std::vector<DeferredEdgeStub> stubs;
        unsigned next_label = 0;
        for (std::size_t index = 0; index < function.layout.size(); ++index) {
            auto& owner = function.blocks[function.layout[index].value];
            if (owner.instructions.empty()) continue;
            auto next = index + 1 < function.layout.size() &&
                    block(function, function.layout[index + 1]).cold == owner.cold
                ? std::optional(function.layout[index + 1]) : std::nullopt;
            if (next && !targets.empty()) {
                for (const auto id : owner.successors)
                    if (targets[id.value] == targets[next->value]) {
                        next = id;
                        break;
                    }
            }
            // Calls insert transfers in the body. With just an exit
            // transfer, keep the body in place and extend its end.
            auto& body = owner.instructions;
            const bool aligned = !owner.cold && align.contains(owner.id.value);
            const bool vex = wide && owner.id == function.entry;
            const auto calls = static_cast<std::size_t>(
                std::ranges::count(body, machine::InstructionKind::Call, &machine::Instruction::kind));
            if (aligned || vex || calls) {
                std::vector<machine::Instruction> code;
                code.reserve(body.size() + calls + aligned + vex + 2);
                if (aligned)
                    code.emplace_back(layout_step(body.front(), Opcode::LayoutAlign)).operands =
                        {immediate_operand(options_.loop_alignment, 0, machine::i64)};
                if (vex) code.push_back(layout_step(body.front(), Opcode::LayoutVexEncoding));
                bool tail = false;
                for (auto& value : body) {
                    if (value.kind == machine::InstructionKind::Call) {
                        code.push_back(value);
                        select_call_transfer(function, value, homes, code, framed[owner.id.value], wide);
                        if (value.tail_transfer) {
                            // The tail jump replaces the rest of the block's code.
                            code.push_back(std::move(body.back()));
                            tail = true;
                            break;
                        }
                    } else code.push_back(std::move(value));
                }
                body = std::move(code);
                if (tail) continue;
            }
            if (body.back().kind == machine::InstructionKind::Target) continue;
            auto transfer = std::move(body.back());
            body.pop_back();
            select_block_transfer(function, owner, transfer, next, homes, depths, dispatches, body,
                                  stubs, next_label, framed[owner.id.value], wide);
            // The words of a table jump can overwrite its selector.
            if (native::jump_table_index(transfer)) transfer.uses = body.back().uses;
            body.push_back(std::move(transfer));
        }
        place_edge_stubs(function, stubs);
        if (!naked && wide && !manual && function.labels.empty() && options_.peephole2 &&
            options_.optimize_for == OptimizationGoal::Speed)
            elide_upper_clears(function);
        select_empty_body_trap(function);
        if (naked) {
            // Expansion can add fixed temporaries. None may escape the
            // interface, even when all virtual registers have colors.
            std::unordered_set<unsigned> allowed;
            for (const auto& name : hir_.function(function.source).clobbers)
                if (const auto* view = find_register_view(name)) allowed.insert(view->storage_id);
            for (const auto& slot : function.stack_slots)
                if (slot.hard_register)
                    allowed.insert(machine_register_view(*slot.hard_register)->storage_id);
            machine::for_each_instruction(function, [&](const machine::Instruction& op) {
                if (op.fixed_form || op.opcode == Opcode::IntrinsicNoop) return;
                for (const auto& operand : op.operands) {
                    const auto* home = std::get_if<machine::StackSlotOperand>(&operand);
                    if (home && !function.stack_slots[home->slot.value].hard_register)
                        diagnostics_.error(op.location, "a naked function cannot use a spill slot");
                }
                for (const auto def : op.defs) {
                    if (def.kind != machine::RegisterKind::Physical || def.id == flags_storage.value ||
                        allowed.contains(def.id)) continue;
                    const auto* reg = canonical_storage_view({def.id});
                    diagnostics_.error(op.location, "operation requires register '" +
                        std::string(reg ? reg->name : "unknown") + "' outside the naked function's clobber contract");
                }
            });
            continue;
        }
        if (options_.peephole2) reuse_register_extensions(function);
        duplicate_dispatch(function);
        if (options_.fold_memory_operands) fold_indirect_loads(function);
    }
}

// Use the load's address as the jump operand. A register-only
// advance may separate them if independent of the whole access.
void AssemblyEmitter::fold_indirect_loads(machine::Function& function) {
    std::optional<native::MachineLiveness> live;
    for (auto& block : function.blocks) {
        auto& code = block.instructions;
        if (code.size() < 3 || code.back().kind != machine::InstructionKind::IndirectBranch ||
            !block.edge_programs.empty() || native::jump_table_index(code.back())) continue;
        auto& jump = code[code.size() - 2];
        if (jump.opcode != Opcode::LayoutJumpIndirect || jump.patch || jump.uses.size() != 1) continue;
        auto load = code.end() - 3;
        const auto target = register_unit(function, jump.uses.front());
        if (!target) continue;
        if (load != code.begin() && (load->opcode == Opcode::SimdAddq || load->opcode == Opcode::SimdSubq)) {
            const auto& advance = *load--;
            if (advance.patch || advance.has_side_effects || advance.may_load || advance.may_store ||
                advance.may_trap || advance.frame_effect || !advance.clobbers.empty() ||
                !advance.register_reservations.empty()) continue;
            const auto overlaps = [&](machine::Register reg) {
                return register_unit(function, reg) == target;
            };
            if (std::ranges::any_of(advance.uses, overlaps) || std::ranges::any_of(advance.defs, overlaps) ||
                std::ranges::any_of(advance.defs, [&](auto def) {
                    return std::ranges::any_of(load->uses, [&](auto use) {
                        return same_storage(function, use, def);
                    });
                })) continue;
        }
        if ((load->opcode != Opcode::ScalarPointerLoad && load->opcode != Opcode::ScalarIndexedLoad) ||
            load->patch || load->has_side_effects || load->may_trap ||
            load->defs.size() != 1 || load->defs.front().mode != machine::i64 ||
            register_unit(function, load->defs.front()) != target) continue;
        if (!live) live = native::unit_liveness(function, flags_storage.value + 1, phi_instruction, true);
        if (live->blocks[live->index(block.id)].out.contains(*target)) continue;
        jump.uses = std::move(load->uses);
        jump.operands = std::move(load->operands);
        jump.memory = std::move(load->memory);
        jump.may_load = true;
        code.erase(load);
    }
}

bool AssemblyEmitter::integer_move_form(machine::TargetOpcodeId op) {
    return op == Opcode::SimdMovb || op == Opcode::SimdMovw ||
           op == Opcode::SimdMovl || op == Opcode::SimdMovq;
}

bool AssemblyEmitter::extension_form(machine::TargetOpcodeId op) {
    return op == Opcode::FrameMovzbl || op == Opcode::SimdMovzwl || op == Opcode::ScalarMovsbl ||
           op == Opcode::ScalarMovswl || op == Opcode::SimdMovsbq || op == Opcode::SimdMovswq ||
           op == Opcode::SimdMovslq;
}

bool AssemblyEmitter::lea_form(machine::TargetOpcodeId op) {
    return op == Opcode::FrameLea || op == Opcode::ScalarLeal ||
           op == Opcode::ScalarLealIndexed || op == Opcode::ScalarLeaqIndexed;
}

bool AssemblyEmitter::integer_result_flags(machine::TargetOpcodeId op) {
    switch (decode_opcode(op)) {
    case Opcode::SimdSubl: case Opcode::SimdSubq: case Opcode::ScalarFoldedSub:
    case Opcode::SimdAddl: case Opcode::SimdAddq: case Opcode::ScalarFoldedAdd:
    case Opcode::SimdAndl: case Opcode::SimdAndq: case Opcode::ScalarFoldedAnd:
    case Opcode::SimdOrl:  case Opcode::SimdOrq:  case Opcode::ScalarFoldedOr:
    case Opcode::SimdXorl: case Opcode::SimdXorq: case Opcode::ScalarFoldedXor:
    case Opcode::SimdAndb: case Opcode::SimdAndw: case Opcode::SimdOrb: case Opcode::SimdOrw:
    case Opcode::SimdXorb: case Opcode::SimdXorw:
        return true;
    default: return false;
    }
}

machine::Instruction AssemblyEmitter::vector_advance_step(const machine::Function& function, const machine::Instruction& branch,
                                         const SpeculativeVectorAdvance& advance, bool restore) {
    const auto mode = advance.index.mode;
    const auto unit = register_unit(function, advance.index).value();
    const auto index = machine::Register::physical_register({static_cast<std::uint32_t>(unit)}, mode);
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    machine::Instruction result;
    result.location = branch.location;
    result.inline_site = branch.inline_site;
    result.take_debug_place(branch);
    result.opcode = restore ? (mode.bits == 32 ? Opcode::SimdSubl : Opcode::SimdSubq)
                            : (mode.bits == 32 ? Opcode::SimdAddl : Opcode::SimdAddq);
    result.defs = {index};
    result.uses = {index};
    result.operands = {machine::ImmediateOperand{advance.step, 0, mode, false}, register_operand(index)};
    result.ties = {{0, 0}};
    result.clobbers = {flags};
    if (!restore) result.defs.push_back(advance.additive->defs.front());
    return result;
}

std::vector<const machine::Instruction*> AssemblyEmitter::plan_early_select_tests(
    const machine::Function& function, const machine::Block& value) const {
    std::vector<const machine::Instruction*> early_test_before(
        value.instructions.size());
    if (options_.compare_select_fusion && options_.schedule_insns &&
        options_.expensive_optimizations &&
        options_.optimize_for == OptimizationGoal::Speed) {
        for (std::size_t index = 0;
             index < value.instructions.size(); ++index) {
            const auto& selection = value.instructions[index];
            if ((selection.condition_predicate !=
                     Opcode::TestEqImm &&
                 selection.condition_predicate !=
                     Opcode::TestNeImm) ||
                selection.opcode != Opcode::ScalarSelectTest ||
                selection.uses.empty() || selection.operands.size() < 2 ||
                !assigned_integer_register(function, selection.uses.front()) ||
                !std::holds_alternative<machine::ImmediateOperand>(selection.operands[1])) {
                continue;
            }
            auto start = index;
            while (start != 0 && emitted_instruction_preserves_flags(
                                     function,
                                     value.instructions[start - 1])) {
                --start;
            }
            if (start == index) continue;
            const auto source = selection.uses.front();
            const bool source_defined_in_suffix = std::any_of(
                value.instructions.begin() +
                    static_cast<std::ptrdiff_t>(start),
                value.instructions.begin() +
                    static_cast<std::ptrdiff_t>(index),
                [&](const machine::Instruction& candidate) {
                    return std::ranges::any_of(candidate.defs, [&](auto reg) {
                        return register_unit(function, reg) == register_unit(function, source);
                    });
                });
            const bool overlaps_prior_test = std::any_of(
                early_test_before.begin() +
                    static_cast<std::ptrdiff_t>(start),
                early_test_before.begin() +
                    static_cast<std::ptrdiff_t>(index),
                [](const machine::Instruction* candidate) {
                    return candidate != nullptr;
                });
            if (source_defined_in_suffix || overlaps_prior_test ||
                early_test_before[start]) {
                continue;
            }
            early_test_before[start] = &selection;
        }
    }
    return early_test_before;
}

// Final selection replaces virtual operands with storage views. Keep
// the result identity at the end of its expansion for debug tracking.
void AssemblyEmitter::debug_result(const machine::Function& function, const machine::Instruction& op,
                         std::span<machine::Instruction> selected) {
    if (function.debug_states.empty() || selected.empty() || op.defs.empty()) return;
    const auto result = op.defs.front();
    if (result.kind == machine::RegisterKind::Virtual && function.virtual_register_assignments[result.id])
        selected.back().debug_definition = machine::VirtualRegisterId{result.id};
}

// A dword write computes the full qword sum when the input bound and
// the immediate fit together. Track SSA bounds through straight-line
// masks and additions, independently of their assigned registers.
bool AssemblyEmitter::bounded_dword_sum(const machine::Instruction& op,
                              std::unordered_map<std::uint32_t, std::uint32_t>& bounds) {
    if (op.defs.size() != 1 || op.defs.front().kind != machine::RegisterKind::Virtual ||
        op.defs.front().mode.bits != 64 || op.uses.size() != 1 || op.patch) return false;
    const auto source = op.uses.front();
    const auto result = op.defs.front().id;
    if (op.opcode == Opcode::Zext && source.mode.bits <= 32) {
        bounds[result] = static_cast<std::uint32_t>((1ULL << source.mode.bits) - 1);
        return false;
    }
    if ((op.opcode != Opcode::AndImm && op.opcode != Opcode::AddImm) ||
        op.operands.size() != 2) return false;
    const auto* immediate = std::get_if<machine::ImmediateOperand>(&op.operands[1]);
    if (!immediate || immediate->high || immediate->value > UINT32_MAX) return false;
    if (op.opcode == Opcode::AndImm) {
        bounds[result] = static_cast<std::uint32_t>(immediate->value);
        return false;
    }
    if (source.kind != machine::RegisterKind::Virtual) return false;
    const auto it = bounds.find(source.id);
    if (it == bounds.end() || it->second > UINT32_MAX - immediate->value) return false;
    bounds[result] = static_cast<std::uint32_t>(it->second + immediate->value);
    return !defines_arithmetic_flags(op);
}

void AssemblyEmitter::select_integer_arithmetic(machine::Function& function) {
    plan_fused_integer_address_adds(function);
    const auto homes = spill_slots(function);
    std::vector<bool> elided(function.virtual_registers.size());
    // LEAL computes a wrapping dword offset and zero-extends it even
    // if allocation gave the widened value a different register.
    const auto eligible = [&](const machine::Instruction& op) {
        if (op.patch || op.defs.size() != 1 || op.operands.empty() ||
            defines_arithmetic_flags(op) || op.has_side_effects || op.may_load || op.may_store)
            return false;
        const auto dest = register_unit(function, op.defs.front());
        const auto input = register_unit(function, op.uses.front());
        if (!dest || !input) return false;
        if (op.opcode == Opcode::Trunc)
            return op.uses.front().mode.bits == 64 && op.defs.front().mode.bits == 32 && dest != input;
        if (op.uses.front().mode.bits != 32) return false;
        return op.opcode == Opcode::Zext
            ? op.defs.front().mode.bits == 64 && dest != input
            : op.defs.front().mode.bits == 32 && op.operands.size() == 2 &&
              std::holds_alternative<machine::ImmediateOperand>(op.operands[1]);
    };
    using Folds = std::unordered_map<const machine::Instruction*, const machine::Instruction*>;
    Folds offsets;
    if (options_.peephole2 && options_.combine_addresses &&
        options_.optimize_for == OptimizationGoal::Speed) {
        offsets = find_contractions(function, Opcode::Zext, Opcode::AddImm, eligible, 1);
        // A narrowing copy feeding a dword add is also redundant. The
        // resulting dword may have any number of independent readers.
        auto narrowed = find_contractions(function, Opcode::AddImm, Opcode::Trunc, eligible, 1);
        // An ADD fused into its producer's LEA leaves no register
        // holding that ADD's input.
        const auto ineligible = [&](const auto& match) {
            return match.second + 1 != match.first ||
                   fused_integer_add_outputs_.contains(match.second);
        };
        std::erase_if(offsets, ineligible);
        std::erase_if(narrowed, ineligible);
        for (const auto& [add, trunc] : narrowed) {
            // A preceding contraction cannot take the ADD away from
            // an already selected widening or address computation.
            const auto next = offsets.find(add + 1);
            if ((next != offsets.end() && next->second == add) ||
                fused_integer_adds_.contains(add) || fused_integer_add_outputs_.contains(add)) continue;
            offsets.emplace(add, trunc);
        }
    }
    ExpansionAudit audit(function, hir_, options_, diagnostics_);
    for (auto& block : function.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        audit.enter(block);
        std::unordered_map<std::uint32_t, std::uint32_t> bounds;
        const auto early_tests = plan_early_select_tests(function, block);
        std::vector<bool> moved(block.instructions.size());
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            auto& operation = block.instructions[index];
            audit.step(code);
            if (const auto* test = early_tests[index]) {
                moved[static_cast<std::size_t>(test - block.instructions.data())] = true;
                auto& hoisted = code.emplace_back(*test);
                hoisted.location = operation.location;
                hoisted.inline_site = operation.inline_site;
                hoisted.take_debug_place(operation);
            }
            if (moved[index] || fused_integer_add_outputs_.contains(&operation) ||
                (index + 1 < block.instructions.size() && offsets.contains(&block.instructions[index + 1])))
                continue;
            const auto first = code.size();
            SimdSelection selection(temps_, function, processor(), options_, homes, operation, code);
            const bool dword_sum = options_.peephole2 &&
                options_.optimize_for == OptimizationGoal::Speed &&
                bounded_dword_sum(operation, bounds);
            if (const auto fused = fused_integer_adds_.find(&operation); fused != fused_integer_adds_.end()) {
                elided[operation.defs.front().id] = true;
                selection.fused_address_add(*fused->second);
            } else if (const auto offset = offsets.find(&operation); offset != offsets.end()) {
                const auto& producer = *offset->second;
                elided[producer.defs.front().id] = true;
                const auto& add = operation.opcode == Opcode::AddImm ? operation : producer;
                selection.wrapped_dword_offset(producer.uses.front(), add);
                debug_result(function, operation, std::span(code).subspan(first));
            } else if (!selection.integer_arithmetic(dword_sum)) {
                code.push_back(std::move(operation));
            } else {
                debug_result(function, operation, std::span(code).subspan(first));
            }
        }
        audit.step(code);
        block.instructions = std::move(code);
    }
    native::discard_debug_values(function, elided);
    fused_integer_adds_.clear();
    fused_integer_add_outputs_.clear();
}

SymbolAddress AssemblyEmitter::select_symbol_address(const machine::SymbolOperand& symbol, bool call) const {
    if (call) {
        const auto& callee = hir_.function(*symbol.function);
        if (elf_large_pic_model()) {
            if (!externally_preemptible(callee)) return SymbolAddress::ElfGotOffset;
            return options_.use_plt ? SymbolAddress::ElfPltOffset : SymbolAddress::ElfGot;
        }
        return macho_large_pic_model() && !callee.definition ? SymbolAddress::MachOGot
                                                              : SymbolAddress::Absolute;
    }
    if (const auto* object = symbol_object(symbol); object && object->is_thread_local) {
        if (format_ == ObjectFormat::Coff)
            return absolute_data_model() ? SymbolAddress::CoffFarTls : SymbolAddress::CoffTls;
        const auto model = native::elf_tls_model(*object, options_);
        if (native::uses_tls_descriptor(model)) return SymbolAddress::ElfTlsDescriptor;
        return model == native::TlsModel::LocalExec ? SymbolAddress::ElfLocalExec
                                                    : SymbolAddress::ElfInitialExec;
    }
    if (global_requires_got(symbol))
        return elf_large_pic_model() ? SymbolAddress::ElfGot :
               macho_large_pic_model() ? SymbolAddress::MachOGot : SymbolAddress::GotRip;
    if (!absolute_data_model()) return SymbolAddress::Rip;
    return options_.position_independent && format_ == ObjectFormat::Elf
        ? SymbolAddress::ElfGotOffset : SymbolAddress::Absolute;
}

void AssemblyEmitter::select_storage(machine::Function& function) {
    const auto homes = spill_slots(function);
    unsigned next_anchor = 0;
    unsigned next_local_label = 0;
    for (const auto& block : function.blocks) {
        for (const auto& op : block.instructions) {
            if (op.opcode == Opcode::LateLabel) {
                const auto label = std::get<machine::ImmediateOperand>(op.operands.front()).value;
                next_local_label = std::max(next_local_label, static_cast<unsigned>(label) + 1);
            }
        }
    }
    ExpansionAudit audit(function, hir_, options_, diagnostics_);
    for (const auto id : function.layout) {
        auto& block = *std::ranges::find(function.blocks, id, &machine::Block::id);
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        audit.enter(block);
        for (auto& op : block.instructions) {
            audit.step(code);
            if (op.kind == machine::InstructionKind::ImplicitDef) continue;
            if (op.opcode == Opcode::Patch) {
                const bool first = op.patch && selected_patch_cells_.insert(op.patch->identity).second;
                SimdSelection(temps_, function, processor(), options_, homes, op, code).patch_cell(first, diagnostics_);
                continue;
            }
            const auto* symbol = op.operands.empty() ? nullptr
                : std::get_if<machine::SymbolOperand>(&op.operands.front());
            const auto kind = symbol ? select_symbol_address(*symbol, op.opcode == Opcode::PrepareCall)
                                     : SymbolAddress::Rip;
            const auto count = code.size();
            const bool constrained = hir_.function(function.source).naked;
            if (op.opcode == Opcode::EntryJump && op.direct_callee) {
                const auto& callee = hir_.function(*op.direct_callee);
                if ((!options_.use_plt && externally_preemptible(callee)) ||
                    (macho_large_pic_model() && !callee.definition))
                    diagnostics_.error(op.location, "musttail in a naked function cannot reach '" +
                                       callee.source_name + "' through a GOT entry");
            }
            if (constrained && symbol && symbol->object) {
                const auto& object = hir_.object(*symbol->object);
                if (object.fixed_address) {
                    const auto address = *object.fixed_address + static_cast<std::uint64_t>(symbol->addend);
                    if (!std::in_range<std::int32_t>(static_cast<std::int64_t>(address)))
                        diagnostics_.error(op.location, "raw code reaches fixed-address object '" + object.source_name +
                                           "' only through a 32-bit absolute address");
                } else if (object.is_thread_local)
                    diagnostics_.error(op.location, "raw code cannot address thread-local object '" +
                                       object.source_name + "'");
                else if (options_.code_model == CodeModel::Large || options_.code_model == CodeModel::Medium)
                    diagnostics_.error(op.location, "raw code addresses object '" + object.source_name +
                                       "' relative to the instruction pointer, which needs the small or kernel code model");
                else if (kind != SymbolAddress::Rip)
                    diagnostics_.error(op.location, "raw code cannot address preemptible object '" +
                                       object.source_name + "' without a GOT entry");
            }
            if (!SimdSelection(temps_, function, processor(), options_, homes, op, code, &next_local_label,
                               nullptr, constrained)
                    .storage_access(kind, symbol, elf_large_pic_model(), next_anchor, diagnostics_)) {
                code.push_back(std::move(op));
            } else if (symbol && !safe_assembly_text(symbol->name)) {
                code.resize(count);
                diagnostics_.error(op.location,
                    "global symbol cannot be represented by the selected assembler");
            } else {
                debug_result(function, op, std::span(code).subspan(count));
            }
        }
        audit.step(code);
        block.instructions = std::move(code);
    }
}

// A count of zero would leave the flags as they were.
bool AssemblyEmitter::shift_flags(const machine::Instruction& op) {
    switch (decode_opcode(op.opcode)) {
    case Opcode::ScalarShll: case Opcode::SimdShlq: case Opcode::SimdShrl: case Opcode::SimdShrq:
    case Opcode::ScalarSarl: case Opcode::SimdSarq: break;
    default: return false;
    }
    const auto* count = std::get_if<machine::ImmediateOperand>(&op.operands.front());
    return count && (count->value & (op.defs.front().mode.bits - 1U));
}

native::FlagEffect AssemblyEmitter::flag_effect(const machine::Instruction& op) {
    using Effect = native::FlagEffect;
    using Kind = machine::InstructionKind;
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    if (!op.clobbers.empty()) return Effect::Barrier;
    if (op.kind == Kind::Branch || (op.kind == Kind::ConditionalBranch &&
        !flags_condition(op.condition_predicate).empty()))
        return op.defs.empty() ? Effect::Transfer : Effect::Barrier;
    if (op.kind == Kind::Return) return Effect::Preserve;
    if (op.kind != Kind::Target) return Effect::Barrier;
    // prepare_edge_programs has already placed all physical phi copies.
    if (phi_instruction(op)) return Effect::Phi;
    const auto form = op.opcode;
    if (integer_move_form(form) || extension_form(form) || lea_form(form) || form == Opcode::IntrinsicNoop ||
        form == Opcode::ScalarCmovl || form == Opcode::ScalarCmovq || form == Opcode::ScalarSetcc ||
        form == Opcode::ScalarIndexedLoad || form == Opcode::ScalarPointerLoad ||
        form == Opcode::ScalarIndexedStore || form == Opcode::ScalarPointerStore ||
        form == Opcode::SpillSave || form == Opcode::SpillRestore)
        return Effect::Preserve;
    if (op.has_side_effects || op.may_store || op.defs.empty()) return Effect::Barrier;
    if (op.defs.size() >= 2 && op.defs[1] == flags && op.defs.front().kind == machine::RegisterKind::Physical &&
        (integer_result_flags(form) || shift_flags(op))) return Effect::Result;
    if (op.defs.size() != 1 || op.defs.front() != flags || op.may_load || op.may_trap ||
        op.operands.size() != 2 || !std::ranges::all_of(op.operands, [](const auto& operand) {
            const auto* reg = std::get_if<machine::RegisterOperand>(&operand);
            return reg ? reg->value.kind == machine::RegisterKind::Physical
                       : std::holds_alternative<machine::ImmediateOperand>(operand);
        })) return Effect::Barrier;
    // A self-TEST and CMP with zero agree on all condition codes.
    if (!op.uses.empty()) {
        const auto* imm = std::get_if<machine::ImmediateOperand>(&op.operands[0]);
        if ((form == Opcode::SimdCmpb || form == Opcode::SimdCmpw || form == Opcode::SimdCmpl ||
             form == Opcode::SimdCmpq) && imm && imm->value == 0 && imm->high == 0) return Effect::Zero;
        if ((form == Opcode::SimdTestb || form == Opcode::SimdTestw || form == Opcode::SimdTestl ||
             form == Opcode::SimdTestq) && op.operands[0] == op.operands[1]) return Effect::Zero;
    }
    switch (decode_opcode(form)) {
    case Opcode::SimdCmpb: case Opcode::SimdCmpw:
    case Opcode::SimdCmpl: case Opcode::SimdCmpq: return Effect::Compare;
    case Opcode::SimdTestb: case Opcode::SimdTestw:
    case Opcode::SimdTestl: case Opcode::SimdTestq: return Effect::Test;
    default: return Effect::Barrier;
    }
}

bool AssemblyEmitter::rewrite_flag_reader(machine::Instruction& reader, native::FlagRelation relation) {
    auto& pred = reader.condition_predicate;
    if (pred == Opcode::FlagsEq || pred == Opcode::FlagsNe) return true;
    if (relation == native::FlagRelation::Result) {
        // TEST clears OF. For a wrapped arithmetic result use SF alone.
        if (pred == Opcode::FlagsSlt) pred = Opcode::FlagsSign;
        else if (pred == Opcode::FlagsSge) pred = Opcode::FlagsNotSign;
        else return false;
        return true;
    }
    switch (decode_opcode(pred)) {
    case Opcode::FlagsSlt: pred = Opcode::FlagsSgt; break;
    case Opcode::FlagsSle: pred = Opcode::FlagsSge; break;
    case Opcode::FlagsSgt: pred = Opcode::FlagsSlt; break;
    case Opcode::FlagsSge: pred = Opcode::FlagsSle; break;
    case Opcode::FlagsUlt: pred = Opcode::FlagsUgt; break;
    case Opcode::FlagsUle: pred = Opcode::FlagsUge; break;
    case Opcode::FlagsUgt: pred = Opcode::FlagsUlt; break;
    case Opcode::FlagsUge: pred = Opcode::FlagsUle; break;
    default: return false;
    }
    return true;
}

bool AssemblyEmitter::preserve_flags(machine::Instruction& op, const machine::Instruction& compare) const {
    if (options_.optimize_for != OptimizationGoal::Speed || op.operands.size() != 2 ||
        op.uses.empty() || op.uses.back() != op.defs.front() || op.may_load || op.may_trap) return false;
    const bool sub = op.opcode == Opcode::SimdSubl || op.opcode == Opcode::SimdSubq;
    if (!sub && op.opcode != Opcode::SimdAddl && op.opcode != Opcode::SimdAddq) return false;
    auto base = op.defs.front();
    const bool wide = base.mode.bits == 64;
    const auto lea = wide ? Instruction::Leaq : Instruction::Leal;
    const auto alu = sub ? (wide ? Instruction::Subq : Instruction::Subl)
                         : (wide ? Instruction::Addq : Instruction::Addl);
    if (compare.opcode != Opcode::SimdCmpl && compare.opcode != Opcode::SimdCmpq) return false;
    const auto cmp = compare.opcode == Opcode::SimdCmpq ? Instruction::Cmpq : Instruction::Cmpl;
    const auto cost = [&](Instruction insn) { return processor().instruction_cost(insn); };
    if (!processor().has_instruction(lea) || cost(lea).latency > cost(alu).latency + cost(cmp).latency ||
        cost(lea).issue >= cost(alu).issue + cost(cmp).issue) return false;
    base.mode = machine::i64;
    if (const auto* imm = std::get_if<machine::ImmediateOperand>(&op.operands[0])) {
        const auto amount = wide ? static_cast<std::int64_t>(imm->value) : static_cast<std::int32_t>(imm->value);
        if (!std::in_range<std::int32_t>(amount) || (sub && !std::in_range<std::int32_t>(-amount)))
            return false;
        op.opcode = wide ? Opcode::FrameLea : Opcode::ScalarLeal;
        op.operands[0] = machine::FrameAddressOperand{base, static_cast<std::int32_t>(sub ? -amount : amount)};
        op.uses = {base};
    } else {
        if (sub || op.uses.size() != 2 || op.operands[0] != register_operand(op.uses[0])) return false;
        auto index = op.uses[0];
        index.mode = machine::i64;
        if (index == fixed_gpr("rsp", machine::i64)) return false;
        op.opcode = wide ? Opcode::ScalarLeaqIndexed : Opcode::ScalarLealIndexed;
        op.operands = {register_operand(base), register_operand(index), immediate_operand(1, 0, machine::i64),
                       immediate_operand(0, 0, machine::i64, true), register_operand(op.defs.front())};
        op.uses = {base, index};
    }
    op.defs.erase(op.defs.begin() + 1);
    op.ties.clear();
    return true;
}

void AssemblyEmitter::reuse_integer_flags(machine::Function& function) const {
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    native::reuse_flags(function, {flags, Opcode::IntrinsicNoop, flag_effect, rewrite_flag_reader,
        [&](auto& op, const auto& cmp) { return preserve_flags(op, cmp); }});
}

bool AssemblyEmitter::same_spill_home(const machine::Function& function, const machine::StackSlotOperand& a,
                            const machine::StackSlotOperand& b) {
    if (a.mode != b.mode || a.offset != b.offset) return false;
    const auto& left = function.stack_slots[a.slot.value];
    const auto& right = function.stack_slots[b.slot.value];
    return left.spill_for && right.spill_for && left.frame_offset && left.frame_offset == right.frame_offset;
}

void AssemblyEmitter::fold_spill_updates(const machine::Function& function, std::vector<machine::Instruction>& code) {
    const auto same_home = [&](const machine::StackSlotOperand& a, const machine::Operand& operand) {
        const auto* b = std::get_if<machine::StackSlotOperand>(&operand);
        return b && same_spill_home(function, a, *b);
    };
    const auto overwritten = [&](std::span<const machine::Instruction> tail, machine::Register scratch) {
        const auto aliases = [&](machine::Register r) { return same_storage(function, r, scratch); };
        for (const auto& op : tail) {
            if (op.patch || op.kind != machine::InstructionKind::Target ||
                std::ranges::any_of(op.uses, aliases)) return false;
            // A dword write clears the upper half of a GPR. A narrower
            // write, implicit expansion or branch ends the local proof.
            if ((op.opcode == Opcode::SpillRestore || op.opcode == Opcode::SimdMovl ||
                 op.opcode == Opcode::SimdMovq) && !op.defs.empty() &&
                op.defs.front().kind == machine::RegisterKind::Physical &&
                aliases(op.defs.front()) && op.defs.front().mode.bits >= 32)
                return true;
            if ((!(explicit_simd_form(op.opcode) && integer_result_flags(op.opcode)) && !integer_move_form(op.opcode) &&
                 op.opcode != Opcode::SpillRestore && op.opcode != Opcode::SpillSave) ||
                std::ranges::any_of(op.defs, aliases) || std::ranges::any_of(op.clobbers, aliases) ||
                !op.register_reservations.empty()) return false;
        }
        return false;
    };
    std::vector<bool> removed(code.size());
    const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
    for (std::size_t i = 0; i + 3 < code.size(); ++i) {
        auto& load = code[i];
        auto& alu = code[i + 1];
        const auto& save = code[i + 2];
        if (load.opcode != Opcode::SpillRestore || save.opcode != Opcode::SpillSave ||
            load.uses.size() != 1 || save.defs.size() != 1 ||
            alu.operands.size() != 2 || alu.uses.empty() || alu.defs.size() != 2 || alu.defs[1] != flags ||
            alu.patch || alu.has_side_effects) continue;
        const auto reg = load.defs.front();
        const auto bits = reg.mode.bits;
        if ((bits != 32 && bits != 64) || alu.defs.front() != reg || save.uses.front() != reg ||
            alu.operands[1] != register_operand(reg) ||
            !overwritten(std::span(code).subspan(i + 3), reg)) continue;
        const auto op = alu.opcode;
        if (op != Opcode::SimdAddl && op != Opcode::SimdAddq &&
            op != Opcode::SimdXorl && op != Opcode::SimdXorq &&
            op != Opcode::SimdAndl && op != Opcode::SimdAndq &&
            op != Opcode::SimdOrl && op != Opcode::SimdOrq) continue;
        const auto home = std::get<machine::StackSlotOperand>(save.operands.front());
        if (home.mode != reg.mode) continue;
        const auto* other = std::get_if<machine::StackSlotOperand>(&alu.operands[0]);
        auto previous = load.uses.front();
        auto input = alu.operands[0];
        if (other && same_home(home, *other)) {
            // The second input is already the destination. Keep the first load.
            previous = alu.uses.back();
            input = register_operand(reg);
        } else if (same_home(home, load.operands.front())) {
            if (other) {
                // A memory destination needs its other input in a register.
                load.operands.front() = *other;
                load.uses = {alu.uses.back()};
                input = register_operand(reg);
            } else {
                if (const auto* rhs = std::get_if<machine::RegisterOperand>(&input);
                    rhs && same_storage(function, rhs->value, reg)) continue;
                removed[i] = true;
            }
        } else continue;
        // Only the flags and home survive the update.
        alu.operands = {input, home};
        alu.uses = {previous};
        if (const auto* rhs = std::get_if<machine::RegisterOperand>(&input)) alu.uses.push_back(rhs->value);
        alu.defs = {flags, save.defs.front()};
        alu.ties.clear();
        alu.may_load = true;
        alu.may_store = true;
        removed[i + 2] = true;
    }
    std::size_t index = 0;
    std::erase_if(code, [&](const auto&) { return removed[index++]; });
}

// A register that saved or reloaded a value still holds it until either
// side is written. A later reload then needs at most a register move.
void AssemblyEmitter::reuse_spill_reloads(const machine::Function& function, std::vector<machine::Instruction>& code,
                         std::vector<SpillCopy>& known) const {
    using Copy = SpillCopy;
    const auto overlap = [&](machine::StackSlotId a, machine::StackSlotId b) {
        const auto& x = function.stack_slots[a.value];
        const auto& y = function.stack_slots[b.value];
        return a == b || !x.frame_offset || !y.frame_offset ||
            (std::int64_t{*x.frame_offset} < std::int64_t{*y.frame_offset} + y.size &&
             std::int64_t{*y.frame_offset} < std::int64_t{*x.frame_offset} + x.size);
    };
    const auto stored = [&](machine::StackSlotId slot) {
        std::erase_if(known, [&](const Copy& copy) { return overlap(copy.home.slot, slot); });
    };
    const auto written = [&](machine::Register reg) {
        std::erase_if(known, [&](const Copy& copy) { return same_storage(function, reg, copy.scratch); });
    };
    const auto general = [](machine::Register reg) {
        const auto* view = canonical_storage_view({reg.id});
        return view && view->register_class == RegisterClass::integer;
    };
    // Whether the instruction, a reload, repeats what its register holds.
    const auto repeated = [&](machine::Instruction& op) {
        const bool save = op.opcode == Opcode::SpillSave;
        const bool reload = op.opcode == Opcode::SpillRestore || op.opcode == Opcode::SimdMovq;
        if ((save || reload) && !op.patch && !op.has_side_effects && !op.may_trap && !op.frame_effect &&
            op.clobbers.empty() && op.register_reservations.empty() && op.may_store == save &&
            op.may_load == reload && op.defs.size() == 1 && op.uses.size() == 1 && !op.operands.empty()) {
            const auto value = save ? op.defs.front() : op.uses.front();
            const auto scratch = save ? op.uses.front() : op.defs.front();
            const auto* slot = std::get_if<machine::StackSlotOperand>(&op.operands.front());
            if (slot && scratch.kind == machine::RegisterKind::Physical &&
                value.kind == machine::RegisterKind::Virtual && scratch.mode == slot->mode &&
                value.mode == slot->mode && function.stack_slots[slot->slot.value].spill_for &&
                (slot->mode == machine::i64 || (op.opcode != Opcode::SimdMovq &&
                 (slot->mode == machine::i32 || slot->mode == machine::i16 || slot->mode == machine::i8)))) {
                const auto home = *slot;
                const bool wide = home.mode.bits >= 32;
                const Copy* source = nullptr;
                if (reload) for (const auto& copy : known) {
                    if (!same_spill_home(function, copy.home, home)) continue;
                    // A narrow reload leaves the rest of its register alone.
                    if (copy.scratch == scratch && (copy.extended || (!wide && general(scratch)))) return true;
                    if (wide && !source && general(scratch) && general(copy.scratch)) source = &copy;
                }
                if (source) {
                    op.opcode = home.mode.bits == 64 ? Opcode::SimdMovq : Opcode::SimdMovl;
                    op.uses = {source->scratch};
                    op.operands = {register_operand(source->scratch), register_operand(scratch)};
                    op.spill_value.reset();
                    op.may_load = false;
                }
                if (save) stored(home.slot);
                else written(scratch);
                // An outgoing argument can be loaded directly from a
                // home. Its ABI exception does not cover a later reload.
                if (op.abi_copy_endpoints.empty() || !register_reserved(processor().target(), options_,
                        *abi_model(function.abi), canonical_storage_view({scratch.id})->storage_name))
                    known.push_back({scratch, home, home.mode.bits == 64 || (wide && reload)});
                return false;
            }
        }
        if (known.empty()) return false;
        // Only a direct jump or a branch on already selected flags
        // can pass a cached copy to its successors without extra work.
        if ((op.kind == machine::InstructionKind::Branch ||
             (op.kind == machine::InstructionKind::ConditionalBranch &&
              !flags_condition(op.condition_predicate).empty())) &&
            !op.patch && !op.frame_effect && !op.local_program && !op.may_store &&
            op.defs.empty() && op.clobbers.empty() && op.register_reservations.empty()) return false;
        // Ordinary pointer stores address program objects. A compiler spill
        // has no program-visible address. A frame store or unknown expansion
        // ends the proof, as does any write to a view of the scratch.
        const bool pointer_store = op.opcode == Opcode::ScalarPointerStore || op.opcode == Opcode::ScalarIndexedStore;
        const bool explicit_writes = explicit_simd_form(op.opcode) || op.opcode == Opcode::IntrinsicNoop ||
            op.opcode == Opcode::ScalarPointerLoad || op.opcode == Opcode::ScalarIndexedLoad ||
            op.opcode == Opcode::FrameMovzbl;
        const auto* target = op.may_store && !pointer_store && explicit_writes && !op.operands.empty()
            ? std::get_if<machine::StackSlotOperand>(&op.operands.back()) : nullptr;
        if (op.patch || op.kind != machine::InstructionKind::Target ||
            (!pointer_store && (!explicit_writes || (op.may_store && !target) || op.has_side_effects))) {
            known.clear();
            return false;
        }
        if (target) stored(target->slot);
        for (const auto reg : op.defs) written(reg);
        for (const auto reg : op.clobbers) written(reg);
        for (const auto& reservation : op.register_reservations)
            written(machine::Register::physical_register(reservation.unit, machine::i64));
        return false;
    };
    std::vector<machine::Instruction> kept;
    kept.reserve(code.size());
    for (auto& op : code)
        if (!repeated(op)) kept.push_back(std::move(op));
    code = std::move(kept);
}

void AssemblyEmitter::select_residual_scalars(machine::Function& function) {
    const bool constrained = hir_.function(function.source).naked;
    unsigned next_local_label = 0;
    std::unordered_set<std::uint32_t> zero_extended_dwords;
    const bool inspect_dwords = options_.peephole2;
    for (const auto& block : function.blocks) {
        for (const auto& value : block.instructions) {
            if (constrained && value.opcode == Opcode::LateLabel) {
                const auto label = std::get<machine::ImmediateOperand>(value.operands.front()).value;
                next_local_label = std::max(next_local_label, static_cast<unsigned>(label) + 1);
            }
            if (!inspect_dwords) continue;
            if (writes_selected_dword(value)) {
                for (const auto& def : value.defs)
                    if (def.kind == machine::RegisterKind::Virtual && def.mode.bits == 32)
                        zero_extended_dwords.insert(def.id);
            }
            if (value.opcode == Opcode::Trunc &&
                value.uses.size() == 1 && value.uses[0].mode.bits == 64 && value.defs.size() == 1 &&
                value.defs[0].mode.bits == 32 && value.defs[0].kind == machine::RegisterKind::Virtual) {
                const auto input = register_unit(function, value.uses[0]);
                const auto output = register_unit(function, value.defs[0]);
                if (input && output && *input != *output)
                    zero_extended_dwords.insert(value.defs[0].id);
            }
            if (writes_dword_value(value) &&
                value.defs.front().kind == machine::RegisterKind::Virtual)
                zero_extended_dwords.insert(value.defs.front().id);
        }
    }
    // A PHI of such dwords is one too: its copies move 32 bits.
    for (bool changed = inspect_dwords; changed;) {
        changed = false;
        for (const auto& block : function.blocks) {
            for (const auto& value : block.instructions) {
                if (value.opcode != Opcode::Phi || value.defs.size() != 1 ||
                    value.defs.front().mode.bits != 32 ||
                    zero_extended_dwords.contains(value.defs.front().id) ||
                    !std::all_of(value.uses.begin(), value.uses.end(),
                                 [&](const machine::Register& reg) {
                                     return reg.kind == machine::RegisterKind::Virtual &&
                                            (reg.id == value.defs.front().id ||
                                             zero_extended_dwords.contains(reg.id));
                                 })) {
                    continue;
                }
                zero_extended_dwords.insert(value.defs.front().id);
                changed = true;
            }
        }
    }

    const auto homes = spill_slots(function);
    const auto select = [&](std::vector<machine::Instruction>& body, std::vector<SpillCopy>& known) {
        std::vector<machine::Instruction> code;
        // Leave room for a frame exit and a transfer in prepare_control.
        code.reserve(body.size() + 2);
        native::LiveSet zero_upper;
        for (auto& op : body) {
            bool proven = false;
            if (options_.peephole2 && op.opcode == Opcode::Zext &&
                op.uses.front().mode.bits == 32 &&
                std::holds_alternative<machine::RegisterOperand>(op.operands.front())) {
                const auto input = op.uses.front();
                const auto unit = register_unit(function, input);
                proven = (unit && zero_upper.contains(*unit)) ||
                    (input.kind == machine::RegisterKind::Virtual &&
                     zero_extended_dwords.contains(input.id));
            }
            const auto first = code.size();
            if (!SimdSelection(temps_, function, processor(), options_, homes, op, code,
                               &next_local_label, nullptr, constrained)
                    .residual_scalar(proven, !absolute_data_model(), diagnostics_))
                code.push_back(std::move(op));
            else debug_result(function, op, std::span(code).subspan(first));
            if (!options_.peephole2) continue;
            for (const auto& selected : std::span(code).subspan(first)) {
                if (selected.opcode == Opcode::IntrinsicNoop) continue;
                const bool known_form = writes_selected_dword(selected) ||
                    selected.opcode == Opcode::SpillRestore ||
                    selected.opcode == Opcode::ScalarPointerLoad ||
                    selected.opcode == Opcode::ScalarIndexedLoad;
                // An opaque operation or call may write the upper half
                // even when a value in the low half survives.
                if (!known_form || selected.has_side_effects) {
                    zero_upper = {};
                    continue;
                }
                for (const auto clobber : selected.clobbers)
                    if (const auto unit = register_unit(function, clobber))
                        zero_upper.erase(*unit);
                for (const auto def : selected.defs)
                    if (const auto unit = register_unit(function, def))
                        zero_upper.erase(*unit);
                for (const auto def : selected.defs)
                    if (def.kind == machine::RegisterKind::Physical && def.mode.bits == 32)
                        zero_upper.insert(def.id);
            }
        }
        if (options_.fold_memory_operands &&
            (options_.optimize_for == OptimizationGoal::Speed || optimizing_for_size(options_)))
            fold_spill_updates(function, code);
        if (options_.peephole2 &&
            (options_.optimize_for == OptimizationGoal::Speed || optimizing_for_size(options_)))
            reuse_spill_reloads(function, code, known);
        body = std::move(code);
    };
    // A block inherits only facts proved on every incoming edge. An
    // unvisited predecessor, including a backedge, supplies no facts.
    const bool carry = options_.peephole2 && options_.optimize_for == OptimizationGoal::Speed &&
                       !function.calls_returns_twice && function.labels.empty();
    std::vector<std::vector<SpillCopy>> out(carry ? function.blocks.size() : 0);
    for (auto& block : function.blocks) {
        std::vector<SpillCopy> known;
        if (carry && block.id != function.entry && !block.predecessors.empty()) {
            known = out[block.predecessors.front().value];
            for (const auto pred : block.predecessors) {
                if (known.empty()) break;
                std::erase_if(known, [&](const SpillCopy& copy) {
                    return std::ranges::none_of(out[pred.value], [&](const SpillCopy& other) {
                        return copy.scratch == other.scratch && copy.extended == other.extended &&
                               same_spill_home(function, copy.home, other.home);
                    });
                });
            }
        }
        select(block.instructions, known);
        if (carry && block.edge_programs.empty()) out[block.id.value] = std::move(known);
        for (auto& edge : block.edge_programs) {
            known.clear();
            select(edge.instructions, known);
        }
    }
}

void AssemblyEmitter::select_vector_literals(machine::Function& function) {
    const auto homes = spill_slots(function);
    for (auto& block : function.blocks) {
        if (std::ranges::none_of(block.instructions, [](const auto& op) {
                return op.opcode == Opcode::Vconstant;
            })) continue;
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        for (auto& op : block.instructions) {
            if (op.opcode == Opcode::Vconstant) {
                SimdSelection(temps_, function, processor(), options_, homes, op, code).vector_literal();
            } else {
                code.push_back(std::move(op));
            }
        }
        block.instructions = std::move(code);
    }
}

void AssemblyEmitter::prepare_predicates(machine::Function& function) {
    const auto homes = spill_slots(function);
    for (auto& owner : function.blocks) {
        if (owner.instructions.empty()) continue;
        const auto& branch = owner.instructions.back();
        const auto predicate = branch.condition_predicate;
        if (branch.fixed_form || branch.kind != machine::InstructionKind::ConditionalBranch ||
            (!predicate.empty() && !flags_condition(predicate).empty())) continue;
        auto result = branch;
        std::vector<machine::Instruction> prefix;
        const auto before_branch = std::ranges::find_if(owner.edge_programs, [](const auto& edge) { return !edge.target; });
        if (before_branch != owner.edge_programs.end()) {
            prefix = std::move(before_branch->instructions);
            owner.edge_programs.erase(before_branch);
        }

        const auto spec = speculative_vector_advances_.find(&branch);
        const bool advances = spec != speculative_vector_advances_.end();
        std::optional<machine::Instruction> advance;
        if (advances) {
            const auto truth = std::get<machine::BlockOperand>(branch.operands[1]).target;
            const auto falsity = std::get<machine::BlockOperand>(branch.operands[2]).target;
            const auto& plan = spec->second;
            advance = vector_advance_step(function, branch, plan, false);
            auto restore = vector_advance_step(function, branch, plan, true);
            const auto output = advance->defs.back();
            function.virtual_register_assignments[output.id] =
                machine::PhysicalRegisterId{advance->defs.front().id};

            // The selected add already writes the loop PHI's location.
            // Restore the prior index before the exit edge's other copies.
            erase_if(owner.edge_programs, [&](const auto& program) { return program.target == truth; });
            const auto exit = std::ranges::find_if(owner.edge_programs, [&](const auto& edge) { return edge.target == falsity; });
            if (exit == owner.edge_programs.end()) owner.edge_programs.push_back({falsity, {std::move(restore)}});
            else exit->instructions.insert(exit->instructions.begin(), std::move(restore));
        }

        SimdSelection selection(temps_, function, processor(), options_, homes, branch, prefix);
        auto selected = Opcode::FlagsNe;
        if (predicate.empty()) selection.zero_test();
        else selected = selection.predicate(std::move(advance));
        if (advances) selected = selected == Opcode::FlagsEq ? Opcode::FlagsBackedgeEq : Opcode::FlagsBackedgeUlt;
        const auto flags = machine::Register::physical_register(flags_storage, machine::i64);
        result.condition_predicate = selected;
        result.uses = {flags};
        result.operands.resize(3);
        result.operands.front() = register_operand(flags);
        result.clobbers.clear();
        result.may_load = false;
        result.may_trap = false;
        if (advances) owner.instructions.pop_back();
        owner.instructions.pop_back();
        owner.instructions.insert(owner.instructions.end(),
            std::make_move_iterator(prefix.begin()), std::make_move_iterator(prefix.end()));
        owner.instructions.push_back(std::move(result));
    }
}

void AssemblyEmitter::plan_fused_integer_address_adds(
    const machine::Function& function) {
    fused_integer_adds_.clear();
    fused_integer_add_outputs_.clear();
    if (!options_.peephole2) return;

    const auto uses = allocated_value_reads(function);

    // Selection can read a value by its physical register without
    // retaining its SSA name. Check register liveness as well as SSA uses.
    const auto storage = [&](auto reg) { return register_unit(function, reg); };
    const auto live = native::compute_liveness(
        function, flags_storage.value + 1, storage, phi_instruction);
    for (const auto& block : function.blocks) {
        std::vector<bool> input_live_after(block.instructions.size());
        native::walk_liveness(block, live.blocks[live.index(block.id)],
            storage, phi_instruction, [&](std::size_t index, const auto&, const auto& after) {
                const auto& inst = block.instructions[index];
                if (inst.opcode == Opcode::AddImm && inst.uses.size() == 1) {
                    const auto input = storage(inst.uses.front());
                    input_live_after[index] = input && after.contains(*input);
                }
            });

        std::unordered_map<std::uint32_t,
                           const machine::Instruction*> definitions;
        for (std::size_t index = 0; index < block.instructions.size(); ++index) {
            const auto& second = block.instructions[index];
            const machine::Instruction* first{};
            if (second.opcode == Opcode::AddImm &&
                second.uses.size() == 1 &&
                second.uses.front().kind ==
                    machine::RegisterKind::Virtual) {
                const auto found =
                    definitions.find(second.uses.front().id);
                if (found != definitions.end()) first = found->second;
            }
            const bool register_add = first &&
                first->opcode == Opcode::Add &&
                first->uses.size() == 2;
            const bool scaled_immediate = first &&
                first->opcode == Opcode::MulImm &&
                first->uses.size() == 1 &&
                first->operands.size() >= 2;
            if ((!register_add && !scaled_immediate) ||
                !first->ties.empty() || first->uses.front().kind == machine::RegisterKind::Physical ||
                first->defs.size() != 1 ||
                second.uses.size() != 1 || second.defs.size() != 1 ||
                second.operands.size() < 2 || first->patch ||
                second.patch || first->has_side_effects ||
                second.has_side_effects || defines_arithmetic_flags(*first) ||
                defines_arithmetic_flags(second) ||
                first->defs.front() != second.uses.front()) {
                for (const auto definition : second.defs) {
                    if (definition.kind ==
                        machine::RegisterKind::Virtual) {
                        definitions[definition.id] = &second;
                    }
                }
                continue;
            }
            const auto intermediate = first->defs.front();
            const auto bits = intermediate.mode.bits;
            const auto* immediate = std::get_if<
                machine::ImmediateOperand>(&second.operands[1]);
            const bool same_color = same_physical_assignment(
                function, intermediate, second.defs.front());
            if ((bits != 32 && bits != 64) ||
                intermediate.kind != machine::RegisterKind::Virtual ||
                intermediate.id >= uses.size() ||
                uses[intermediate.id] != 1 || !immediate ||
                immediate->high != 0 ||
                !assigned_integer_register(function, first->uses[0]) ||
                (register_add &&
                 !assigned_integer_register(function, first->uses[1])) ||
                !assigned_integer_register(function,
                                           second.defs.front()) ||
                (!same_color && (first + 1 != &second ||
                    input_live_after[index]))) {
                for (const auto definition : second.defs) {
                    if (definition.kind ==
                        machine::RegisterKind::Virtual) {
                        definitions[definition.id] = &second;
                    }
                }
                continue;
            }
            if (scaled_immediate) {
                const auto* scale = std::get_if<
                    machine::ImmediateOperand>(&first->operands[1]);
                if (!scale || scale->high != 0 ||
                    (scale->value != 3 && scale->value != 5 &&
                     scale->value != 9)) {
                    for (const auto definition : second.defs) {
                        if (definition.kind ==
                            machine::RegisterKind::Virtual) {
                            definitions[definition.id] = &second;
                        }
                    }
                    continue;
                }
            }
            if (bits == 64) {
                const auto displacement =
                    static_cast<std::int64_t>(immediate->value);
                if (displacement <
                        std::numeric_limits<std::int32_t>::min() ||
                    displacement >
                        std::numeric_limits<std::int32_t>::max()) {
                    for (const auto definition : second.defs) {
                        if (definition.kind ==
                            machine::RegisterKind::Virtual) {
                            definitions[definition.id] = &second;
                        }
                    }
                    continue;
                }
            }
            // With a shared color, the fused instruction writes the
            // final value early. Keep intervening readers and writers
            // from observing a different register value.
            const auto unit = storage(intermediate);
            const auto touches = [&](machine::Register reg) { return storage(reg) == unit; };
            if (same_color && std::any_of(first + 1, &second, [&](const auto& inst) {
                    return std::ranges::any_of(inst.uses, touches) ||
                           std::ranges::any_of(inst.defs, touches) ||
                           std::ranges::any_of(inst.clobbers, touches);
                })) {
                definitions[second.defs.front().id] = &second;
                continue;
            }
            fused_integer_adds_.emplace(first, &second);
            fused_integer_add_outputs_.insert(&second);
            for (const auto definition : second.defs) {
                if (definition.kind == machine::RegisterKind::Virtual) {
                    definitions[definition.id] = &second;
                }
            }
        }
    }
}

void AssemblyEmitter::plan_speculative_vector_advances(
    const machine::Function& function) {
    speculative_vector_advances_.clear();
    if (!options_.peephole2 || !options_.vector_combine ||
        !options_.expensive_optimizations ||
        options_.optimize_for != OptimizationGoal::Speed) {
        return;
    }

    const auto uses = allocated_value_reads(function);

    std::unordered_map<std::uint32_t, std::size_t> layout_position;
    for (std::size_t index = 0; index < function.layout.size(); ++index) {
        layout_position.emplace(function.layout[index].value, index);
    }

    std::optional<native::MachineLiveness> live;
    for (const auto& owner : function.blocks) {
        if (owner.instructions.size() < 2) continue;
        const auto& terminator = owner.instructions.back();
        const auto& additive = owner.instructions[
            owner.instructions.size() - 2U];
        if (terminator.kind !=
                machine::InstructionKind::ConditionalBranch ||
            (terminator.condition_predicate != Opcode::VcmpNone &&
             terminator.condition_predicate != Opcode::VtestNone) ||
            terminator.operands.size() < 3 ||
            additive.kind != machine::InstructionKind::Target ||
            additive.opcode != Opcode::AddImm ||
            additive.defs.size() != 1 || additive.uses.size() != 1 ||
            additive.operands.size() < 2 || additive.patch ||
            additive.may_load || additive.may_store ||
            additive.has_side_effects || !additive.clobbers.empty() ||
            fused_integer_add_outputs_.contains(&additive)) {
            continue;
        }

        const auto* truth_operand = std::get_if<machine::BlockOperand>(
            &terminator.operands[1]);
        const auto* false_operand = std::get_if<machine::BlockOperand>(
            &terminator.operands[2]);
        const auto owner_position = layout_position.find(owner.id.value);
        const auto truth_position = truth_operand
            ? layout_position.find(truth_operand->target.value)
            : layout_position.end();
        if (!truth_operand || !false_operand ||
            truth_operand->target == false_operand->target ||
            owner_position == layout_position.end() ||
            truth_position == layout_position.end() ||
            truth_position->second > owner_position->second) {
            continue;
        }

        const auto output = additive.defs.front();
        const auto index = additive.uses.front();
        const auto* input_operand = std::get_if<machine::RegisterOperand>(
            &additive.operands[0]);
        const auto* immediate = std::get_if<machine::ImmediateOperand>(
            &additive.operands[1]);
        if (output.kind != machine::RegisterKind::Virtual ||
            output.id >= uses.size() || uses[output.id] != 1 ||
            index.kind != machine::RegisterKind::Virtual ||
            output.mode != index.mode ||
            (index.mode.bits != 32 && index.mode.bits != 64) ||
            !input_operand || input_operand->value != index ||
            !immediate || immediate->high != 0 ||
            immediate->value == 0 ||
            immediate->value >
                static_cast<std::uint64_t>(
                    std::numeric_limits<std::int32_t>::max()) ||
            !assigned_integer_register(function, index)) {
            continue;
        }

        const machine::Instruction* advance_phi = nullptr;
        bool found_other_copy = false;
        const auto& continuation =
            block(function, truth_operand->target);
        for (const auto& phi : continuation.instructions) {
            if (phi.kind != machine::InstructionKind::Target ||
                (phi.opcode != Opcode::Phi &&
                 phi.opcode != Opcode::Fphi &&
                 phi.opcode != Opcode::Vphi) ||
                phi.defs.size() != 1) {
                continue;
            }
            for (std::size_t operand_index = 0;
                 operand_index + 1 < phi.operands.size();
                 operand_index += 2) {
                const auto* incoming_block =
                    std::get_if<machine::BlockOperand>(
                        &phi.operands[operand_index]);
                if (!incoming_block || incoming_block->target != owner.id) {
                    continue;
                }
                const auto* incoming_value =
                    std::get_if<machine::RegisterOperand>(
                        &phi.operands[operand_index + 1]);
                if (!incoming_value) {
                    found_other_copy = true;
                    break;
                }
                const auto source = incoming_value->value;
                const auto target = phi.defs.front();
                if (source == target || same_physical_assignment(
                                            function, source, target)) {
                    break;
                }
                if (!advance_phi && phi.opcode == Opcode::Phi &&
                    source == output && target == index) {
                    advance_phi = &phi;
                } else {
                    found_other_copy = true;
                }
                break;
            }
        }
        if (!advance_phi || found_other_copy) continue;

        // Speculation replaces the add's destination with the PHI's
        // destination. The old location must have no other physical
        // reader, and the compare must preserve the new location.
        const auto index_unit = *register_unit(function, index);
        if (reads_unit(function, terminator, index_unit) ||
            std::ranges::any_of(terminator.clobbers, [&](auto reg) {
                return register_unit(function, reg) == index_unit;
            })) continue;
        if (const auto unit = register_unit(function, output)) {
            if (!live)
                live = native::unit_liveness(
                    function, flags_storage.value + 1, phi_instruction, true);
            if (reads_unit(function, terminator, *unit) ||
                edge_reads_unit(function, *live, owner.id, continuation, *unit, advance_phi) ||
                edge_reads_unit(function, *live, owner.id,
                                block(function, false_operand->target), *unit)) continue;
        }

        speculative_vector_advances_.emplace(
            &terminator,
            SpeculativeVectorAdvance{
                &additive, index,
                static_cast<std::uint32_t>(immediate->value)});
    }
}

} // namespace cross::x86_64
