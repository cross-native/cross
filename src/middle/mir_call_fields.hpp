// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_analysis.hpp"

#include <array>
#include <functional>

namespace cross::mir {

// Free registers before each operation, or across it for calls.
struct FieldRegisterRoom {
    std::vector<std::array<unsigned, 2>> free;
    std::function<std::array<unsigned, 2>(ValueId)> weight;
};
[[nodiscard]] FieldRegisterRoom field_register_room(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options);

struct BorrowedRange {
    std::int64_t offset;
    std::uint64_t size;
    bool store;
};
// Function, parameter and the direct accesses through it, if known.
struct BorrowedFields {
    using Parameter = std::optional<std::vector<BorrowedRange>>;
    std::vector<std::vector<Parameter>> functions;
};
[[nodiscard]] BorrowedFields borrowed_fields(
    const ManagedModule& managed, const hir::Module& module,
    const Subtarget& subtarget, const GroupEffects& effects);

// Promote the fields of an automatic object observed by a call.
bool promote_call_fields(ManagedFunction& function, const ManagedModule& managed,
                         const hir::Module& module, const Subtarget& subtarget,
                         const CompilerOptions& options, const GroupEffects& effects,
                         const BorrowedFields& fields);

} // namespace cross::mir
