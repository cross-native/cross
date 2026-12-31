// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/subtarget.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/lane_width.hpp"

#include <vector>

namespace cross::x86_64 {

inline bool selected_vector_width(std::uint64_t bits) {
    return bits == 16 || bits == 32 || bits == 64 || bits == 128 || bits == 256 || bits == 512;
}

inline bool widening_dword_product(const Subtarget& subtarget, unsigned width, bool sign) {
    return (!sign || subtarget.has_feature(Feature::Sse41)) &&
           (width == 128 || (width == 256 && subtarget.has_feature(Feature::Avx2)));
}

// Whether x86-64 has a packed integer form of an operation at one width:
// SSE2, SSE4.1 PMULLD, SSE4.2/AVX2 64-bit comparisons, AVX2 variable shifts
// and 256-bit forms, and AVX-512F/BW/DQ 512-bit forms. A uniform shift
// takes an immediate count.
inline bool packed_integer_operation(const Subtarget& subtarget,
                                     CostedVectorOperation operation,
                                     unsigned element_bits, unsigned width,
                                     bool uniform_shift) {
    using O = CostedVectorOperation;
    const bool add_sub = operation == O::Add || operation == O::Subtract;
    const bool bitwise = operation == O::BitAnd || operation == O::BitOr ||
                         operation == O::BitXor;
    const bool multiply = operation == O::Multiply;
    const bool shift = operation == O::ShiftLeft ||
                       operation == O::ShiftRightArithmetic ||
                       operation == O::ShiftRightLogical;
    const bool arithmetic_shift = operation == O::ShiftRightArithmetic;
    const bool comparison = operation == O::Compare;
    if (!add_sub && !bitwise && !multiply && !shift && !comparison) {
        return false;
    }
    if (width == 512) {
        if (!subtarget.has_feature(Feature::Avx512f)) return false;
        if (comparison) {
            return element_bits >= 32 ||
                   subtarget.has_feature(Feature::Avx512bw);
        }
        if (shift) {
            return element_bits >= 32 ||
                   (element_bits == 16 &&
                    subtarget.has_feature(Feature::Avx512bw));
        }
        if (bitwise) return true;
        if (element_bits == 8 || element_bits == 16) {
            return subtarget.has_feature(Feature::Avx512bw) &&
                   (add_sub || (multiply && element_bits == 16));
        }
        return add_sub ||
               (multiply && element_bits == 32) ||
               (multiply && element_bits == 64 &&
                subtarget.has_feature(Feature::Avx512dq));
    }
    if (width == 256) {
        const bool packed_shift = shift &&
            ((uniform_shift && element_bits == 16) ||
             element_bits == 32 ||
              (element_bits == 64 && !arithmetic_shift));
        return subtarget.has_feature(Feature::Avx2) &&
               (add_sub || bitwise || comparison || packed_shift ||
               (multiply && (element_bits == 16 ||
                              element_bits == 32 ||
                              element_bits == 64)));
    }
    if (comparison) return element_bits <= 64;
    if (shift) {
        if (uniform_shift) {
            return element_bits == 16 || element_bits == 32 ||
                   (element_bits == 64 && !arithmetic_shift);
        }
        return subtarget.has_feature(Feature::Avx2) &&
               (element_bits == 32 ||
                (element_bits == 64 && !arithmetic_shift));
    }
    return add_sub || bitwise ||
           (multiply && element_bits == 16) ||
           (multiply && element_bits == 32) ||
           (multiply && element_bits == 64 &&
            subtarget.has_feature(Feature::Avx2));
}

// The instructions of a packed operation, or none where selection computes
// the lanes one at a time: an integer operation without a packed form at
// any width up to the vector's (wider vectors are issued in pieces), and
// every integer division. A 64-bit multiply without AVX-512DQ is a sequence
// of PMULUDQ partial products.
inline std::vector<InstructionCostId> vector_operation_instructions(
    const Subtarget& subtarget, const VectorOperationCostQuery& query) {
    using I = Instruction;
    using O = CostedVectorOperation;
    if (query.operation >= O::SignExtendLow && query.operation <= O::LaneRotateRight) {
        std::vector<InstructionCostId> result;
        if (const auto plan = lane_width_steps(subtarget, query))
            for (const auto& step : plan->steps) result.push_back(step.instruction);
        return result;
    }
    if (query.floating && query.element_bits == 32 &&
        (query.vector_bits == 128 || (query.vector_bits == 256 && subtarget.has_feature(Feature::Avx)))) {
        const bool vex = subtarget.has_feature(Feature::Avx);
        if (query.operation == O::SignedLanesToFloat) return {vex ? I::Vcvtdq2ps : I::Cvtdq2ps};
        if (query.operation == O::BoundedFloatToSigned) return {vex ? I::Vcvttps2dq : I::Cvttps2dq};
    }
    if (query.operation == O::InsertFloatLoad) {
        if (query.floating && query.element_bits == 32 && query.vector_bits == 128 &&
            subtarget.has_feature(Feature::Avx)) return {I::Vinsertps};
        return {};
    }
    if (query.operation == O::AlternatingSubtractAdd) {
        if (!query.floating || query.element_bits != 32 || !subtarget.has_feature(Feature::Sse3) ||
            (query.vector_bits != 128 && query.vector_bits != 256)) return {};
        return {subtarget.has_feature(Feature::Avx) ? I::Vaddsubps : I::Addsubps};
    }
    if (query.operation == O::MaskedStore) {
        if (!subtarget.has_feature(Feature::Avx) ||
            (query.vector_bits != 128 && query.vector_bits != 256)) return {};
        if (query.element_bits == 32) return {I::Vmaskmovps};
        if (query.element_bits == 64) return {I::Vmaskmovpd};
        return {};
    }
    if (!query.floating && query.element_bits == 32 &&
        (query.vector_bits == 128 || (query.vector_bits == 256 && subtarget.has_feature(Feature::Avx2)))) {
        switch (query.operation) {
        case O::ByteSum: return {I::Pxor, I::Psadbw};
        case O::ByteDistanceSum: return {I::Psadbw};
        case O::EqualByteCount: return {I::Pcmpeqb, I::Pxor, I::Psubb, I::Pxor, I::Psadbw};
        case O::SignedPairProducts: return {I::Pmaddwd};
        default: break;
        }
    }
    if (!query.floating && (query.element_bits == 8 || query.element_bits == 16) &&
        (query.vector_bits == 128 || (query.vector_bits == 256 && subtarget.has_feature(Feature::Avx2)))) {
        const bool bytes = query.element_bits == 8;
        switch (query.operation) {
        case O::UnsignedRoundedAverage: return {bytes ? I::Pavgb : I::Pavgw};
        case O::UnsignedSaturatingAdd: return {bytes ? I::Paddusb : I::Paddusw};
        case O::SignedFractionalMultiply:
            if (!bytes) return {I::Pmullw, I::Pmulhw, I::Psllw, I::Psrlw, I::Por};
            return {};
        case O::SignedAbsoluteDifference:
            if (!bytes) return {I::Pmaxsw, I::Pminsw, I::Psubw};
            return {};
        case O::UnsignedAbsoluteDifference:
            if (bytes) return {I::Pmaxub, I::Pminub, I::Psubb};
            return {};
        default: break;
        }
    }
    if (!query.floating && query.vector_bits == 128 && query.element_bits == 16) {
        switch (query.operation) {
        case O::ZeroExtendHalfWidth: return {I::Punpcklbw, I::Psrlw};
        case O::SignExtendHalfWidth: return {I::Punpcklbw, I::Psraw};
        case O::BroadcastWord: return {I::Movd, I::Pshuflw, I::Punpcklqdq};
        case O::SplicePrevious: return {I::Movdqa, I::Psrldq, I::Movdqa, I::Pslldq, I::Por};
        case O::PackBytePairs: return {I::Pand, I::Psllw, I::Por};
        case O::Add: return {I::Paddw};
        case O::Subtract: return {I::Psubw};
        case O::ShiftLeft: if (query.uniform_shift) return {I::Psllw}; break;
        case O::ShiftRightArithmetic: if (query.uniform_shift) return {I::Psraw}; break;
        case O::ShiftRightLogical: if (query.uniform_shift) return {I::Psrlw}; break;
        default: break;
        }
    }
    if (query.vector_bits == 128 && query.element_bits == 32) {
        if (!query.floating) {
            switch (query.operation) {
            case O::BroadcastWord: return {I::Movd, I::Pshufd};
            case O::ClampWordToByte:
                // The sign shift must leave the input for the comparison.
                if (!subtarget.has_feature(Feature::Avx))
                    return {I::Movdqa, I::Psrad, I::Pandn, I::Pcmpgtd, I::Por, I::Pand};
                return {I::Psrad, I::Pandn, I::Pcmpgtd, I::Por, I::Pand};
            case O::PackFourBytes: return {I::Pslld, I::Por, I::Pslld, I::Por, I::Pslld, I::Por};
            case O::ExtractWordPairs: {
                std::vector<InstructionCostId> code(6, I::Pshufd);
                for (unsigned i = 0; i < 4; ++i)
                    code.insert(code.end(), {I::Movd, I::Movd, I::Shlq, I::Addq});
                return code;
            }
            default: break;
            }
        }
        if (query.floating && query.operation == O::PackSignedToFloat)
            return {I::Movd, I::Movd, I::Punpckldq, I::Movd, I::Movd, I::Punpckldq, I::Punpcklqdq, I::Cvtdq2ps};
    }
    using Extension = VectorOperationCostQuery::Extension;
    if (query.operation == O::Multiply && !query.floating && query.element_bits == 64 &&
        query.factors != Extension::None &&
        widening_dword_product(subtarget, query.vector_bits, query.factors == Extension::Sign))
        return {I::Pmuludq};
    if (query.operation == O::PairedWideningMultiply && !query.floating && query.element_bits == 32 &&
        query.vector_bits == 128 && !subtarget.has_feature(Feature::Sse41))
        return {I::Movdqa, I::Pmullw, I::Pmulhw, I::Movdqa, I::Punpcklwd, I::Punpckhwd};
    if (query.operation == O::WideningMultiply && !query.floating && query.element_bits == 32 &&
        query.vector_bits == 128 && !subtarget.has_feature(Feature::Sse41))
        return {I::Movdqa, I::Pmullw, I::Movdqa, I::Pmulhw, I::Punpcklwd};
    if (query.operation == O::SignExtendQuarterWidth || query.operation == O::ZeroExtendQuarterWidth) {
        if (query.floating || query.element_bits != 32 || query.vector_bits != 256 ||
            !subtarget.has_feature(Feature::Avx2)) return {};
        return {query.operation == O::SignExtendQuarterWidth ? I::Vpmovsxbd : I::Vpmovzxbd};
    }
    if (query.operation == O::SignExtendHalfWidth || query.operation == O::ZeroExtendHalfWidth) {
        if (query.floating) return {};
        const bool sign = query.operation == O::SignExtendHalfWidth;
        if (query.vector_bits == 128) {
            if (query.element_bits == 32) return {I::Punpcklwd, sign ? I::Psrad : I::Psrld};
            if (query.element_bits == 64) return {I::Movdqa, sign ? I::Psrad : I::Pxor, I::Punpckldq};
            return {};
        }
        if (query.vector_bits != 256 || !subtarget.has_feature(Feature::Avx2)) return {};
        if (query.element_bits == 16) return {sign ? I::Vpmovsxbw : I::Vpmovzxbw};
        if (query.element_bits == 32) return {sign ? I::Vpmovsxwd : I::Vpmovzxwd};
        if (query.element_bits == 64) return {sign ? I::Vpmovsxdq : I::Vpmovzxdq};
        return {};
    }
    if (query.operation == O::ExtractOrdered) {
        // An ordered low pair needs both scalars simultaneously. The
        // low half stays live while a shuffle selects the second lane.
        if (query.floating && query.element_bits == 32 && query.vector_bits == 64)
            return {I::Movdqa, I::Pshufd};
        const auto lanes = query.vector_bits / query.element_bits;
        const auto lanes_per_chunk = 128U / query.element_bits;
        const auto chunks = query.vector_bits / 128U;
        const bool avx = subtarget.has_feature(Feature::Avx);
        const bool combined = query.ordered_chain && (avx || query.element_bits == 64);
        // The fused chain extracts each 128-bit chunk once. Independent
        // extracts can repeat that work for each lane of the upper chunks.
        const auto moves = (combined ? chunks - 1 : lanes - lanes_per_chunk + chunks) +
            (avx ? 0U : lanes - chunks);
        std::vector<InstructionCostId> cost(lanes - chunks, I::Pshufd);
        cost.insert(cost.end(), moves, I::Movdqa);
        return cost;
    }
    if (query.operation == O::Extremum) {
        // SSE2 has PMINUB, PMINSW and their maxima, and takes a saturated
        // difference of unsigned words off, or adds it.
        const bool sse41 = subtarget.has_feature(Feature::Sse41);
        const bool narrow = query.element_bits == 16 || (query.unsigned_order && query.element_bits == 8);
        if (query.floating || query.element_bits > 32 || !(narrow || sse41) ||
            query.vector_bits > (subtarget.has_feature(Feature::Avx2) ? 256U : 128U)) return {};
        if (query.unsigned_order && query.element_bits == 16 && !sse41) return {I::Paddusw, I::Psubw};
        return {I::Pminub};
    }
    if (query.operation == O::Select) {
        // VBLENDV (VPBLENDVB for narrow lanes, which needs AVX2), else the
        // SSE mask logic.
        if (subtarget.has_feature(Feature::Avx) &&
            (query.element_bits >= 32 || subtarget.has_feature(Feature::Avx2))) {
            return {I::Vblendvps};
        }
        return {I::Andps, I::Andnps, I::Orps};
    }
    if (query.floating) {
        switch (query.operation) {
        case O::Add:
        case O::Subtract: return {I::Addps};
        case O::Multiply: return {query.vector_bits == 32 ? I::Mulss : I::Mulps};
        case O::BroadcastFloat:
        case O::ExtractFloat: return {I::Shufps};
        case O::JoinFloatPair: return {I::Punpckldq};
        case O::InsertFloat: return {I::Shufps, I::Shufps};
        case O::Divide: return {I::Divps};
        case O::Compare: return {I::Cmpps};
        case O::BitAnd:
        case O::BitOr:
        case O::BitXor: return {I::Andps};
        default: return {};
        }
    }
    if (query.operation == O::InsertInteger) {
        // PINSRW moves a general register into its lane, as PINSRB, PINSRD
        // and PINSRQ do from SSE4.1 on. SSE2 rotates the lane to the front,
        // replaces it with MOVSS, and rotates it back.
        if (query.element_bits == 16 || subtarget.has_feature(Feature::Sse41)) return {I::Movd};
        if (query.element_bits == 64) return {I::Movd, I::Shufps};
        return {I::Movd, I::Shufps, I::Shufps, I::Shufps};
    }
    // Bytes shift in words, whose other byte a mask clears.
    if (query.element_bits == 8 && query.uniform_shift &&
        packed_integer_operation(subtarget, query.operation, 16, query.vector_bits, true)) {
        if (query.operation == O::ShiftRightArithmetic) return {I::Psrlw, I::Pand, I::Pxor, I::Psubb};
        return {query.operation == O::ShiftLeft ? I::Psllw : I::Psrlw, I::Pand};
    }
    if (query.element_bits == 8 && query.vector_bits == 128 &&
        (query.operation == O::ShiftLeft || query.operation == O::ShiftRightLogical)) {
        const auto shift = query.operation == O::ShiftLeft ? I::Psllw : I::Psrlw;
        std::vector<InstructionCostId> sequence;
        for (unsigned step = 0; step < 3; ++step) {
            sequence.insert(sequence.end(), {I::Movdqa, shift, I::Pand, I::Movdqa,
                                             I::Pand, I::Pcmpeqb, I::Pand, I::Pandn, I::Por});
        }
        sequence.insert(sequence.end(), {I::Pxor, I::Pand, I::Pcmpeqb, I::Pand});
        return sequence;
    }
    bool packed = false;
    for (const unsigned width : {512U, 256U, 128U}) {
        if (width <= query.vector_bits &&
            packed_integer_operation(subtarget, query.operation,
                                     query.element_bits, width,
                                     query.uniform_shift)) {
            packed = true;
            break;
        }
    }
    if (!packed) return {};
    const bool wide = query.element_bits == 64;
    switch (query.operation) {
    case O::Add:
    case O::Subtract: return {wide ? I::Paddq : I::Paddd};
    case O::BitAnd:
    case O::BitOr:
    case O::BitXor: return {I::Pand};
    case O::Compare:
        // SSE2 can recover the order from the sign of a subtraction.
        // Both domains cost the same. PADDQ stands in for PSUBQ.
        if (wide && query.vector_bits == 128 && !subtarget.has_feature(Feature::Sse42) &&
            !subtarget.has_feature(Feature::Avx2))
            return {I::Paddq, I::Pxor, I::Pxor, I::Pand, I::Pxor, I::Psrad, I::Pshufd};
        // Below AVX-512 the packed order is signed, after flipping signs.
        if (query.unsigned_order && query.vector_bits < 512) return {I::Pxor, I::Pxor, I::Pcmpgtd};
        return {I::Pcmpgtd};
    case O::ShiftLeft:
    case O::ShiftRightArithmetic:
    case O::ShiftRightLogical:
        if (!query.uniform_shift) return {I::Psllvd};
        return {wide ? I::Psllq : I::Pslld};
    case O::Multiply:
        if (query.element_bits == 16) return {I::Pmullw};
        if (query.element_bits == 32) {
            if (subtarget.has_feature(Feature::Sse41)) return {I::Pmulld};
            return {I::Movdqa, I::Pmuludq, I::Pshufd, I::Pshufd,
                    I::Pmuludq, I::Pshufd, I::Pshufd, I::Punpckldq};
        }
        if (subtarget.has_feature(Feature::Avx512dq)) return {I::Vpmullq};
        return {I::Pmuludq, I::Pmuludq, I::Pmuludq, I::Psrlq, I::Psrlq,
                I::Paddq, I::Paddq, I::Psllq};
    default: return {};
    }
}

} // namespace cross::x86_64
