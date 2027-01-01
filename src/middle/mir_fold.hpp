// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/uint128.hpp"

#include <optional>

namespace cross::mir {

bool fold_literal_cast(ManagedValue& value, const hir::Module& module,
                       CastOperation operation, const ManagedValue& input);

std::optional<UInt128> folded_integer_constant(
    const ManagedFunction& function, const hir::Module& hir_module,
    ValueId id);

bool fold_constant_operation(ManagedValue& value, const ManagedFunction& function,
                                    const hir::Module& hir_module);

bool floating_zero(const ManagedValue& value, unsigned bits);

bool constant_integer(const ManagedValue& value, UInt128 expected);

void make_integer_constant(ManagedValue& value, UInt128 integer);

bool reduce_floating_divisions(ManagedFunction& function,
                               const hir::Module& hir_module);

bool reduce_floating_doublings(ManagedFunction& function, const hir::Module& module);

bool floating_one(const ManagedValue& value, unsigned bits);

bool permits_floating_identity(const ManagedFunction& function, const hir::Module& module,
                               hir::TypeId element, const floating::Environment& environment,
                               const floating::NanEncoding& encoding);

bool floating_identity(BinaryOperation operation, unsigned position,
                       const ManagedValue& constant, unsigned bits);

bool fold_floating_identities(ManagedFunction& function, const hir::Module& module,
                              const floating::Environment& environment,
                              const floating::NanEncoding& encoding);

bool fold_floating_signs(ManagedFunction& function, const hir::Module& module);

void simplify_floating_math(ManagedFunction& function,
                            const hir::Module& hir_module,
                            const CompilerOptions& options,
                            const floating::NanEncoding& encoding);

} // namespace cross::mir
