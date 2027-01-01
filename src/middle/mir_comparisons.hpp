// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/uint128.hpp"

#include <optional>
#include <vector>

namespace cross::mir {

bool comparison(BinaryOperation operation);

void fold_range_tests(ManagedFunction& function, const hir::Module& hir_module,
                      const Subtarget& subtarget);

void fold_quotient_comparisons(ManagedFunction& function,
                               const hir::Module& hir_module, bool size_goal,
                               const Subtarget& subtarget, const CompilerOptions& options);

std::optional<BinaryOperation> negated_integer_comparison(BinaryOperation operation);

// The values for which a test of an integer holds, as the circular range
// [low, low + length) of BITS-bit unsigned integers; a length of zero is
// no value and 2^BITS every value.
struct IntegerRange {
    ValueId tested;
    unsigned bits{};
    UInt128 low;
    UInt128 length;
};

UInt128 range_modulus(unsigned bits);

std::optional<IntegerRange> comparison_range(const ManagedFunction& function,
                                             const hir::Module& hir_module,
                                             ValueId id);

std::optional<IntegerRange> combined_range(const ManagedFunction& function,
                                           const hir::Module& hir_module,
                                           ValueId left, ValueId right,
                                           bool conjunction);

struct RangeComparison {
    BinaryOperation operation{};
    ValueId offset;
    ValueId span;
};

// The comparison `(tested JOIN operand) OPERATION expected`.
struct MaskedComparison {
    ValueId tested;
    BinaryOperation join;
    UInt128 operand;
    UInt128 expected;
    BinaryOperation operation;
};

std::optional<MaskedComparison> masked_comparison(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, ValueId left, ValueId right, bool conjunction);

RangeComparison emit_masked_comparison(
    ManagedFunction& function, const hir::Module& module, const MaskedComparison& test,
    SourceLocation location, std::optional<InlineSiteId> inline_site, std::vector<ValueId>& values);

bool tests_equality(const ManagedFunction& function, const hir::Module& hir_module, BlockId block,
                    ValueId tested);

bool continues_equality_test(const ManagedFunction& function, const hir::Module& hir_module, BlockId block,
                             ValueId tested);

bool keep_equality_tests(const ManagedFunction& function, const hir::Module& hir_module, BlockId owner,
                         BlockId inner, BlockId target, BlockId common, bool size);

std::optional<RangeComparison> emit_range_comparison(
    ManagedFunction& function, const hir::Module& hir_module,
    IntegerRange range, SourceLocation location,
    std::optional<InlineSiteId> inline_site, std::vector<ValueId>& values);

bool replace_conditional_constants(ManagedFunction& function,
                                   const hir::Module& hir_module,
                                   const Subtarget& subtarget,
                                   const CompilerOptions& options, bool scaled);

} // namespace cross::mir
