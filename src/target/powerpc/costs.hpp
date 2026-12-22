// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/subtarget.hpp"
#include "target/target.hpp"

namespace cross::powerpc {

inline std::vector<InstructionCostId> integer_operation(const Subtarget& subtarget, CostedIntegerOperation op,
                                                       const IntegerOperationCostQuery& query) {
    using O = CostedIntegerOperation;
    if (query.bits != 32 && op != O::Load) return {};
    std::string_view name;
    switch (op) {
    case O::Load:
        if (query.bits > 32) return {};
        name = query.bits == 8 ? "lbz" : query.bits == 16 ? "lhz" : "lwz";
        break;
    case O::Add: name = "add"; break;
    case O::Subtract: name = "subf"; break;
    case O::Negate: name = "neg"; break;
    case O::ShiftLeft: name = query.immediate ? "rlwinm" : "slw"; break;
    case O::Multiply: name = "mullw"; break;
    case O::MultiplyHigh: name = query.is_signed ? "mulhw" : "mulhwu"; break;
    case O::Divide: name = query.is_signed ? "divw" : "divwu"; break;
    case O::CompareLess: name = query.is_signed ? "cmpw" : "cmplw"; break;
    default: return {};
    }
    return {*find_instruction_cost(subtarget.target(), name)};
}

inline std::vector<InstructionCostId> bit_operation(const Subtarget& subtarget, CostedBitOperation op, unsigned bits) {
    const auto cost = [&](std::string_view name) { return *find_instruction_cost(subtarget.target(), name); };
    if (op == CostedBitOperation::ByteSwap && bits == 16) return {cost("rlwinm"), cost("rlwimi")};
    if (bits != 32) return {};
    switch (op) {
    case CostedBitOperation::ByteSwap: return {cost("rlwinm"), cost("rlwimi"), cost("rlwimi")};
    case CostedBitOperation::CountLeadingZeros: return {cost("cntlzw")};
    case CostedBitOperation::RotateLeft: return {cost("rlwnm")};
    case CostedBitOperation::RotateRight: return {cost("neg"), cost("rlwnm")};
    default: return {};
    }
}

} // namespace cross::powerpc
