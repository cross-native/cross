// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/subtarget.hpp"
#include "target/permutation.hpp"
#include "target/target.hpp"
#include "target/powerpc/machine.hpp"

#include <bit>
#include <cstdint>
#include <utility>

namespace cross::powerpc {

inline std::vector<InstructionCostId> select(const Subtarget& target, const SelectCostQuery& query) {
    if (!query.floating || !query.floating_comparison || !target.has_feature("fp-graphics") ||
        target.vector_widths().empty()) return {};
    return {*find_instruction_cost(target.target(), "fsel")};
}

inline unsigned memory_access(const Subtarget& target, const CompilerOptions&, const MemoryAccessCostQuery& query) {
    if (query.vector)
        return !target.vector_widths().empty() && query.bytes == 8 && query.alignment >= 4 ? query.count : 0;
    // The integer unit accesses words at any alignment.
    return query.bytes <= 4 ? query.count : 0;
}

inline std::optional<PermutationRecipe> lane_permutation(const Subtarget& target, const LanePermutation& q) {
    if (target.vector_widths().empty() || !q.floating || q.element_bits != 32 || q.count() != 2) return {};
    constexpr std::string_view names[] = {"ps_merge00", "ps_merge01", "ps_merge10", "ps_merge11"};
    const unsigned a = q.lanes[0], b = q.lanes[1], control = 2 * (a % 2) + b % 2;
    PermutationChoice choice{target};
    if (const auto op = find_instruction_cost(target.target(), names[control]))
        choice.offer({{*op, a / 2, b / 2, control}});
    return choice.best;
}

inline std::vector<InstructionCostId> vector_operation(const Subtarget& target, const VectorOperationCostQuery& query) {
    if (target.vector_widths().empty() || !query.floating || (query.vector_bits != 64 && query.vector_bits != 32))
        return {};
    using O = CostedVectorOperation;
    const bool pair = query.vector_bits == 64;
    const auto cost = [&](std::string_view name) { return *find_instruction_cost(target.target(), name); };
    if (query.operation >= O::LoadSignedToFloat && query.operation <= O::StoreFloatToUnsigned) {
        const bool read = query.operation == O::LoadSignedToFloat || query.operation == O::LoadUnsignedToFloat;
        const bool sign = query.operation == O::LoadSignedToFloat || query.operation == O::StoreFloatToSigned;
        if (pair && integer_gqr(target, read, query.element_bits, sign)) return {cost(read ? "psq_l" : "psq_st")};
        return {};
    }
    if (query.element_bits != 32) return {};
    switch (query.operation) {
    case O::Add: return {cost(pair ? "ps_add" : "fadds")};
    case O::Subtract: return {cost(pair ? "ps_sub" : "fsubs")};
    case O::Multiply: return {cost(pair ? "ps_mul" : "fmuls")};
    case O::Divide: return {cost(pair ? "ps_div" : "fdivs")};
    case O::BitXor: return {cost(pair ? "ps_neg" : "fneg")};
    case O::MultiplyByElement: return {cost("ps_muls0")};
    case O::JoinFloatPair:
    case O::BroadcastFloat:
    case O::InsertFloat: return {cost("ps_merge00")};
    case O::ExtractFloat:
    case O::ExtractOrdered: return {cost("ps_merge11")};
    case O::AddOrdered: return {cost("fadds"), cost("ps_sum0")};
    case O::SelectNonnegative: return {cost("ps_sel")};
    default: return {};
    }
}

inline std::vector<InstructionCostId> integer_operation(const Subtarget& subtarget, CostedIntegerOperation op,
                                                       const IntegerOperationCostQuery& query) {
    using O = CostedIntegerOperation;
    if (query.bits == 64 && !query.native_only && op == O::MultiplyHigh) {
        // The low-low product contributes only its high word.
        const auto high = *find_instruction_cost(subtarget.target(), "mulhwu");
        const auto low = *find_instruction_cost(subtarget.target(), "mullw");
        return {high, low, high, low, high, low, high};
    }
    if (op == O::SignExtend && (query.bits == 8 || query.bits == 16))
        return {*find_instruction_cost(subtarget.target(), query.bits == 8 ? "extsb" : "extsh")};
    if (query.bits != 32 && op != O::Load) return {};
    std::string_view name;
    switch (op) {
    case O::Load:
        if (query.bits > 32) return {};
        if (query.is_signed && query.bits == 8) return {};
        name = query.bits == 8 ? "lbz" : query.bits == 16 ? (query.is_signed ? "lha" : "lhz") : "lwz";
        break;
    case O::Add: name = "add"; break;
    case O::Subtract: name = "subf"; break;
    case O::Negate: name = "neg"; break;
    case O::ShiftLeft: name = query.immediate ? "rlwinm" : "slw"; break;
    case O::Multiply:
        name = query.immediate && fits(static_cast<std::int32_t>(*query.immediate)) ? "mulli" : "mullw";
        break;
    case O::MultiplyHigh: name = query.is_signed ? "mulhw" : "mulhwu"; break;
    case O::Divide: name = query.is_signed ? "divw" : "divwu"; break;
    case O::CompareLess:
        if (query.immediate && (query.is_signed
                ? !std::in_range<std::int16_t>(static_cast<std::int32_t>(*query.immediate))
                : *query.immediate > UINT16_MAX)) return {};
        name = query.is_signed ? "cmpw" : "cmplw";
        break;
    default: return {};
    }
    return {*find_instruction_cost(subtarget.target(), name)};
}

// RLWINM keeps any run of bits, which may wrap around; ANDI. and ANDIS. take
// a halfword.
inline unsigned shifted_mask(const Subtarget& subtarget, unsigned bits, int left, std::uint64_t mask) {
    const auto run = [](std::uint32_t value) {
        const auto field = value >> std::countr_zero(value);
        return (field & (field + 1)) == 0;
    };
    const auto word = static_cast<std::uint32_t>(mask);
    if (word == UINT32_MAX) return left != 0;
    if (run(word) || run(~word)) return 1;
    return (left != 0) + 1U + (word <= UINT16_MAX || !(word & UINT16_MAX)
        ? 0U : subtarget.integer_constant_materialization_cost({bits, word, 0, false}));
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
