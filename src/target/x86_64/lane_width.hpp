// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/permutation.hpp"

namespace cross::x86_64 {

// A literal operand is zero, or the repeated low-half mask of element_bits.
inline constexpr unsigned literal_operand = ~0U;

inline std::optional<PermutationRecipe> lane_width_steps(const Subtarget& target,
                                                         const VectorOperationCostQuery& q,
                                                         bool local = false) {
    using O = CostedVectorOperation;
    using I = Instruction;
    const auto op = q.operation;
    const unsigned bits = q.element_bits;
    const bool wide = q.vector_bits == 256, vex = target.has_feature(Feature::Avx);
    if (q.floating || (q.vector_bits != 128 && !(wide && target.has_feature(Feature::Avx2)))) return {};
    PermutationChoice choice{target};
    if (op == O::TruncateLanes && bits <= 16) {
        subword_pack(choice, wide && !local, vex, bits, false, 0, 1);
        return choice.best;
    }
    std::vector<PermutationStep> steps;
    const auto emit = [&](I code, unsigned a, unsigned b = 0, unsigned imm = 0, unsigned mask = 0) {
        steps.push_back({code, a, b, imm, mask});
        return 1U + static_cast<unsigned>(steps.size());
    };
    const auto shuffle = vex ? I::Vshufps : I::Shufps;
    if (op >= O::SignExtendLow && op <= O::ZeroExtendHigh) {
        const bool high = op == O::ZeroExtendHigh || op == O::SignExtendHigh;
        const bool sign = op == O::SignExtendLow || op == O::SignExtendHigh;
        // Unpacks operate on independent 128-bit lanes.
        const auto x = wide && !local ? emit(I::Vpermq, 0, 0, 0xd8) : 0U;
        const auto unpack = bits == 16 ? (vex ? (high ? I::Vpunpckhbw : I::Vpunpcklbw)
                                                : (high ? I::Punpckhbw : I::Punpcklbw)) :
                            bits == 32 ? (vex ? (high ? I::Vpunpckhwd : I::Vpunpcklwd)
                                                : (high ? I::Punpckhwd : I::Punpcklwd)) :
                                         (vex ? (high ? I::Vpunpckhdq : I::Vpunpckldq)
                                              : (high ? I::Punpckhdq : I::Punpckldq));
        if (!sign) emit(unpack, x, literal_operand);
        else if (bits == 64) {
            const auto signs = emit(vex ? I::Vpsrad : I::Psrad, x, x, 31);
            emit(unpack, x, signs);
        } else {
            const auto dup = emit(unpack, x, x);
            emit(bits == 16 ? (vex ? I::Vpsraw : I::Psraw) : (vex ? I::Vpsrad : I::Psrad), dup, dup, bits / 2);
        }
    } else if (op == O::SignedMultiplyHigh || op == O::UnsignedMultiplyHigh) {
        const bool sign = op == O::SignedMultiplyHigh;
        if (bits == 16) {
            emit(sign ? (vex ? I::Vpmulhw : I::Pmulhw) : (vex ? I::Vpmulhuw : I::Pmulhuw), 0, 1);
        } else if (bits == 32 && (!sign || target.has_feature(Feature::Sse41))) {
            const auto mul = sign ? (vex ? I::Vpmuldq : I::Pmuldq) : (vex ? I::Vpmuludq : I::Pmuludq);
            const auto swap = vex ? I::Vpermilps : I::Pshufd;
            const auto a = emit(swap, 0, 0, 0xf5);
            const auto b = q.constant_multiplier ? 1U : emit(swap, 1, 1, 0xf5);
            const auto even = emit(mul, 0, 1);
            const auto odd = emit(mul, a, b);
            if (vex) {
                // The odd high words are already in their final slots.
                const auto low = emit(I::Vpsrlq, even, even, 32);
                emit(I::Vblendps, low, odd, 0xaa);
            } else {
                const auto joined = emit(shuffle, even, odd, 0xdd);
                emit(swap, joined, joined, 0xd8);
            }
        } else return {};
    } else {
        unsigned a = 0, b = 1;
        if (op == O::TruncateLanes && bits == 32) {
            emit(shuffle, a, b, 0x88);
        } else {
            if (bits > 16) return {};
            if (op == O::ShiftNarrow) {
                const auto shift = q.narrow_shift;
                if (shift != bits || bits != 8) return {};
                const auto right = vex ? I::Vpsrlw : I::Psrlw;
                a = emit(right, a, a, bits);
                b = emit(right, b, b, bits);
            } else if (op == O::SaturateUnsigned) {
                if (bits == 16 && !target.has_feature(Feature::Sse41)) return {};
                const auto limit = [&](unsigned x) {
                    if (bits == 16) return emit(vex ? I::Vpminud : I::Pminud, x, literal_operand, 0, bits);
                    const auto excess = emit(vex ? I::Vpsubusw : I::Psubusw, x, literal_operand, 0, bits);
                    return emit(vex ? I::Vpsubw : I::Psubw, x, excess);
                };
                a = limit(a);
                b = limit(b);
            } else if (op != O::SaturateSigned && op != O::SaturateSignedToUnsigned) return {};
            if (op == O::SaturateSigned)
                emit(bits == 8 ? (vex ? I::Vpacksswb : I::Packsswb) : (vex ? I::Vpackssdw : I::Packssdw), a, b);
            else if (bits == 8) emit(vex ? I::Vpackuswb : I::Packuswb, a, b);
            else if (target.has_feature(Feature::Sse41)) emit(vex ? I::Vpackusdw : I::Packusdw, a, b);
            else return {};
        }
        if (wide && !local) emit(I::Vpermq, 1U + static_cast<unsigned>(steps.size()), 0, 0xd8);
    }
    choice.offer(steps);
    return choice.best;
}

} // namespace cross::x86_64
