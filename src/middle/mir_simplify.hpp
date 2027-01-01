// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/uint128.hpp"

#include <optional>

namespace cross::mir {

bool simplify_demanded_bits(ManagedFunction& function, const hir::Module& hir_module,
                            const Subtarget* native = nullptr);

std::optional<ValueId> kept_integer(const ManagedFunction& function,
                                    const hir::Module& hir_module, ValueId id);

void fold_sign_tests(ManagedFunction& function, const hir::Module& module);

struct FactoredBitwiseConstant {
    BinaryOperation operation;
    ValueId variable;
    UInt128 constant;
};

std::optional<FactoredBitwiseConstant> factored_bitwise_constant(
    const ManagedFunction& function, const hir::Module& module,
    BinaryOperation operation, ValueId left_id, ValueId right_id);

const ManagedValue& scalar_or_splat_lane(const ManagedFunction& function,
                                         const ManagedValue& value);

bool keep_packed_byte_division(ManagedFunction& function, const hir::Module& module,
                               const Subtarget& subtarget);

bool fold_affine_integer_chains(ManagedFunction& function,
                                const hir::Module& hir_module);

void fold_constant_additions(ManagedFunction& function, const hir::Module& module,
                             const Subtarget& subtarget, const CompilerOptions& options,
                             unsigned minimum_bits = 0);

void simplify_integer_operations(ManagedFunction& function,
                                 const hir::Module& hir_module,
                                 const Subtarget& subtarget,
                                 const CompilerOptions& options, bool size_goal);

} // namespace cross::mir
