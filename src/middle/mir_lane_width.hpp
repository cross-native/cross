// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_loop_builder.hpp"

namespace cross::mir {

inline CostedVectorOperation lane_cost(IntrinsicOperation op) {
    using I = IntrinsicOperation;
    using O = CostedVectorOperation;
    switch (op) {
    case I::SignExtendLow: return O::SignExtendLow;
    case I::SignExtendHigh: return O::SignExtendHigh;
    case I::ZeroExtendLow: return O::ZeroExtendLow;
    case I::ZeroExtendHigh: return O::ZeroExtendHigh;
    case I::TruncateLanes: return O::TruncateLanes;
    case I::SaturateSigned: return O::SaturateSigned;
    case I::SaturateSignedToUnsigned: return O::SaturateSignedToUnsigned;
    case I::SaturateUnsigned: return O::SaturateUnsigned;
    case I::ShiftNarrow: return O::ShiftNarrow;
    case I::RoundShiftNarrow: return O::RoundShiftNarrow;
    case I::SignedMultiplyHigh: return O::SignedMultiplyHigh;
    case I::UnsignedMultiplyHigh: return O::UnsignedMultiplyHigh;
    case I::SignedPairSum: return O::SignedPairSum;
    case I::UnsignedPairSum: return O::UnsignedPairSum;
    case I::LaneClz: return O::LaneClz;
    case I::LaneCtz: return O::LaneCtz;
    case I::LanePopcount: return O::LanePopcount;
    case I::LaneBswap: return O::LaneBswap;
    case I::LaneRotateLeft: return O::LaneRotateLeft;
    case I::LaneRotateRight: return O::LaneRotateRight;
    default: std::abort();
    }
}

inline bool valid_lane_width(const ManagedFunction& f, const hir::Module& m, const ManagedValue& v) {
    using I = IntrinsicOperation;
    const auto op = v.intrinsic;
    const auto& result = m.type(v.type);
    if (result.kind != hir::Type::Kind::Vector || result.scalable || !result.element) return false;
    const auto bits = detail::integer_bits(m, *result.element);
    if (op >= I::LaneClz && op <= I::LaneRotateRight) {
        const bool rotate = op == I::LaneRotateLeft || op == I::LaneRotateRight;
        return (bits == 8 || bits == 16 || bits == 32 || bits == 64) && result.lanes &&
               v.operands.size() == 1 && v.operands[0].value < f.values.size() &&
               f.values[v.operands[0].value].type == v.type && !v.integer_high &&
               (rotate ? v.integer && v.integer < bits : !v.integer);
    }
    const bool widen = op <= I::ZeroExtendHigh || op >= I::SignedPairSum;
    const bool product = op == I::SignedMultiplyHigh || op == I::UnsignedMultiplyHigh;
    const bool shift = op == I::ShiftNarrow || op == I::RoundShiftNarrow;
    if (!bits || !result.lanes || v.operands.size() != (widen ? 1U : 2U) ||
        (shift ? (!v.integer || v.integer > bits) : v.integer != 0) || v.integer_high) return false;
    const auto from = product ? bits : widen ? bits / 2 : bits * 2;
    for (auto id : v.operands) {
        if (id.value >= f.values.size()) return false;
        const auto& input = m.type(f.values[id.value].type);
        if (input.kind != hir::Type::Kind::Vector || !input.element || input.scalable ||
            detail::integer_bits(m, *input.element) != from || input.lanes * from != result.lanes * bits)
            return false;
    }
    return true;
}

} // namespace cross::mir
