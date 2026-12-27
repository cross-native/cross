// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/permutation.hpp"

#include <bit>

namespace cross::x86_64 {

// A literal operand is zero, or the repeated low-half mask of element_bits.
inline constexpr unsigned literal_operand = ~0U;

// Literal steps use the immediate for the kind of constant and
// element_bits for its parameter. A zero kind retains the default
// widening or narrowing mask.
enum class LaneLiteral : unsigned {
    Default, RepeatByte, Reverse, RotateLeft, RotateRight,
    Ones, HighClz, LowClz, HighCtz, LowCtz, LeadingBias, TrailingBias, LowByte, UnitWords
};

inline bool lookup_table(LaneLiteral kind) {
    return kind >= LaneLiteral::Ones && kind <= LaneLiteral::LowCtz;
}

inline unsigned lane_byte(LaneLiteral kind, unsigned parameter, unsigned i, unsigned shift) {
    switch (kind) {
    case LaneLiteral::RepeatByte: return parameter;
    case LaneLiteral::UnitWords: return i % 2 == 0;
    case LaneLiteral::LowByte: return i % (parameter / 8) ? 0 : 255;
    case LaneLiteral::LeadingBias: return parameter - 8 - (8 * i % parameter);
    case LaneLiteral::TrailingBias: return 8 * i % parameter;
    case LaneLiteral::Ones: return static_cast<unsigned>(std::popcount(i % 16));
    case LaneLiteral::HighClz: case LaneLiteral::LowClz:
        if (i % 16 == 0) return parameter;
        return (kind == LaneLiteral::LowClz ? 8U : 4U) - static_cast<unsigned>(std::bit_width(i % 16));
    case LaneLiteral::HighCtz: case LaneLiteral::LowCtz:
        if (i % 16 == 0) return parameter;
        return (kind == LaneLiteral::HighCtz ? 4U : 0U) + static_cast<unsigned>(std::countr_zero(i % 16));
    case LaneLiteral::Reverse: return (i % 16) ^ (parameter / 8 - 1);
    case LaneLiteral::RotateLeft: case LaneLiteral::RotateRight: {
        // A right rotation reads bytes at positive offsets, wrapping
        // within each little-endian lane and each PSHUFB half.
        const auto mask = parameter / 8 - 1;
        const auto right = kind == LaneLiteral::RotateRight ? shift : parameter - shift;
        return ((i % 16) & ~mask) | ((i + right / 8) & mask);
    }
    default: std::abort();
    }
}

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
    const auto literal = [&](I code, unsigned x, LaneLiteral kind, unsigned param) {
        return emit(code, x, literal_operand, static_cast<unsigned>(kind), param);
    };
    const auto shuf = vex ? I::Vpshufb : I::Pshufb;
    const auto byte_mask = [&](unsigned x, unsigned mask) {
        return literal(vex ? I::Vpand : I::Pand, x, LaneLiteral::RepeatByte, mask);
    };
    if (op == O::LaneBswap || op == O::LaneRotateLeft || op == O::LaneRotateRight) {
        if (bits != 8 && bits != 16 && bits != 32 && bits != 64) return {};
        const bool reverse = op == O::LaneBswap;
        if (reverse ? bits == 8 : !q.lane_shift || q.lane_shift >= bits) return {};
        const auto right = reverse ? 8U : op == O::LaneRotateRight ? q.lane_shift : bits - q.lane_shift;
        if (right % 8 == 0 && target.has_feature(Feature::Ssse3)) {
            if (reverse) literal(shuf, 0, LaneLiteral::Reverse, bits);
            else literal(shuf, 0, op == O::LaneRotateLeft ? LaneLiteral::RotateLeft : LaneLiteral::RotateRight, bits);
        } else {
            // Reverse the bytes in each word first, then reverse
            // the words of each wider lane with two SSE2 shuffles.
            const auto width = reverse ? 16U : std::max(bits, 16U);
            const auto left = (reverse ? 16U : bits) - right;
            const auto l = width == 16 ? (vex ? I::Vpsllw : I::Psllw) :
                           width == 32 ? (vex ? I::Vpslld : I::Pslld) : (vex ? I::Vpsllq : I::Psllq);
            const auto r = width == 16 ? (vex ? I::Vpsrlw : I::Psrlw) :
                           width == 32 ? (vex ? I::Vpsrld : I::Psrld) : (vex ? I::Vpsrlq : I::Psrlq);
            auto low = emit(l, 0, 0, left);
            auto high = emit(r, 0, 0, right);
            if (bits == 8) {
                low = byte_mask(low, 255U << left);
                high = byte_mask(high, 255U >> right);
            }
            const auto joined = emit(I::Por, low, high);
            if (reverse && bits > 16) {
                if (vex) return {};
                const auto order = bits == 32 ? 0xb1U : 0x1bU;
                const auto half = emit(I::Pshuflw, joined, joined, order);
                emit(I::Pshufhw, half, half, order);
            }
        }
    } else if (op == O::LanePopcount || op == O::LaneClz || op == O::LaneCtz) {
        if (bits != 8 && bits != 16 && bits != 32 && bits != 64) return {};
        const auto add = vex ? I::Vpaddb : I::Paddb;
        const auto right = vex ? I::Vpsrlw : I::Psrlw;
        const auto minimum = vex ? I::Vpminub : I::Pminub;
        const bool table = target.has_feature(Feature::Ssse3);
        const bool ones = op == O::LanePopcount;
        const bool leading = op == O::LaneClz;
        unsigned counts;
        if (table) {
            // Look up both nibbles in parallel. For a zero count,
            // an empty nibble contributes the full width so that it
            // can never beat a set bit in the other nibble.
            const auto low = byte_mask(0, 15);
            const auto high = byte_mask(emit(right, 0, 0, 4), 15);
            const auto l = literal(shuf, low, ones ? LaneLiteral::Ones :
                                   leading ? LaneLiteral::LowClz : LaneLiteral::LowCtz, bits);
            const auto h = literal(shuf, high, ones ? LaneLiteral::Ones :
                                   leading ? LaneLiteral::HighClz : LaneLiteral::HighCtz, bits);
            counts = emit(ones ? add : minimum, l, h);
        } else if (ones) {
            // SSE2 shifts words. Discard the bits that crossed the
            // byte boundary at every stage of the parallel sum.
            const auto odds = byte_mask(emit(right, 0, 0, 1), 0x55);
            const auto pairs = emit(vex ? I::Vpsubb : I::Psubb, 0, odds);
            const auto l = byte_mask(pairs, 0x33);
            const auto h = byte_mask(emit(right, pairs, pairs, 2), 0x33);
            const auto nibbles = emit(add, l, h);
            const auto upper = emit(right, nibbles, nibbles, 4);
            counts = byte_mask(emit(add, nibbles, upper), 15);
        } else return {};
        if (ones && bits == 64) {
            emit(vex ? I::Vpsadbw : I::Psadbw, counts, literal_operand);
        } else if (ones && bits > 8) {
            // Adjacent byte counts sum to at most 16, so the signed
            // saturation of PMADDUBSW cannot change the result.
            if (table)
                counts = literal(vex ? I::Vpmaddubsw : I::Pmaddubsw, counts, LaneLiteral::RepeatByte, 1);
            else {
                if (vex) return {};
                const auto pairs = literal(I::Pmullw, counts, LaneLiteral::RepeatByte, 1);
                counts = emit(right, pairs, pairs, 8);
            }
            if (bits == 32)
                literal(vex ? I::Vpmaddwd : I::Pmaddwd, counts, LaneLiteral::UnitWords, bits);
        } else if (!ones && bits > 8) {
            // Add each byte's distance from the counted end, then
            // reduce adjacent minima into the low byte of each lane.
            counts = literal(add, counts, leading ? LaneLiteral::LeadingBias : LaneLiteral::TrailingBias, bits);
            for (unsigned n = 8; n < bits; n *= 2) {
                const auto shift = n == 8 ? right : n == 16 ? (vex ? I::Vpsrld : I::Psrld)
                                                            : (vex ? I::Vpsrlq : I::Psrlq);
                const auto next = emit(shift, counts, counts, n);
                counts = emit(minimum, counts, next);
            }
            literal(vex ? I::Vpand : I::Pand, counts, LaneLiteral::LowByte, bits);
        }
    } else if (op >= O::SignExtendLow && op <= O::ZeroExtendHigh) {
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
                const auto shift = q.lane_shift;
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
