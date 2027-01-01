// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/uint128.hpp"
#include "middle/mir_analysis.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::mir {

bool fold_divisibility(ManagedFunction& function, const hir::Module& module,
                       const Subtarget& subtarget, const CompilerOptions& options,
                       const UseLists& uses, const ManagedValue& compare,
                       ValueId remainder, std::uint64_t divisor, unsigned bits,
                       std::uint64_t expected, std::vector<ValueId>& inserted);

std::optional<hir::TypeId> modular_multiply_type(const hir::Module& module,
                                                 hir::TypeId id);

std::unordered_set<std::uint32_t> recurrence_path_values(
    const ManagedFunction& function, const CanonicalLoop& loop, ValueId phi,
    ValueId update, const UseLists& uses);

// The shifted terms of a multiplication by a constant, the first negated
// when no term adds.
struct MultiplyExpansion {
    struct Digit {
        unsigned shift{};
        bool subtract{};
    };
    std::vector<Digit> digits;
    bool negated{};
    unsigned operations{};
};

std::optional<MultiplyExpansion> plan_constant_multiplication(
    const Subtarget& subtarget, const CompilerOptions& options, unsigned bits,
    bool is_signed, std::uint64_t multiplier, bool carried);

// Emits the shifts, the negation, and the additions of an expansion of
// `operand` in order and returns the product: `emit` places an operation,
// told whether it is the last one, and `amount` makes a shift amount.
template <typename Emit, typename Amount>
ValueId emit_multiply_expansion(const MultiplyExpansion& expansion,
                                ValueId operand, Emit&& emit,
                                Amount&& amount) {
    const auto binary = [](BinaryOperation operation, ValueId first,
                           ValueId second) {
        ManagedValue value;
        value.kind = ValueKind::Binary;
        value.binary = operation;
        value.operands = {first, second};
        return value;
    };
    const auto& digits = expansion.digits;
    const bool lone_shift = digits.size() == 1 && !expansion.negated;
    std::vector<ValueId> terms;
    terms.reserve(digits.size());
    for (const auto digit : digits) {
        if (digit.shift == 0) {
            terms.push_back(operand);
            continue;
        }
        const auto amount_id = amount(digit.shift);
        terms.push_back(emit(
            binary(BinaryOperation::ShiftLeft, operand, amount_id),
            lone_shift));
    }
    auto combined = terms.front();
    if (expansion.negated) {
        ManagedValue negation;
        negation.kind = ValueKind::Unary;
        negation.unary = UnaryOperation::Negate;
        negation.operands = {combined};
        combined = emit(std::move(negation), terms.size() == 1);
    }
    for (std::size_t index = 1; index < terms.size(); ++index) {
        combined = emit(binary(digits[index].subtract
                                   ? BinaryOperation::Subtract
                                   : BinaryOperation::Add,
                               combined, terms[index]),
                        index + 1U == terms.size());
    }
    return combined;
}

bool fold_constant_factors(ManagedFunction& function, const hir::Module& module,
                           const Subtarget& subtarget, const CompilerOptions& options,
                           unsigned minimum_bits = 0);

bool reduce_constant_multiplications(ManagedFunction& function,
                                     const hir::Module& hir_module,
                                     const Subtarget& subtarget,
                                     const CompilerOptions& options,
                                     std::span<const CanonicalLoop> loops,
                                     const UseLists& uses);

bool power_of_two(UInt128 value);

bool reduce_constant_divisions(ManagedFunction& function,
                               const hir::Module& hir_module,
                               const Subtarget& subtarget,
                               const CompilerOptions& options,
                               unsigned minimum_bits = 32);

} // namespace cross::mir
