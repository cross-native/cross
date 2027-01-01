// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The registers that functions and calls preserve, from the ABI models, the
// clobbers and outputs that interfaces declare, and naked bodies.

#include "backend/native/register_file.hpp"
#include "backend/native/target_facts.hpp"
#include "middle/hir.hpp"

#include <cstdint>
#include <span>

namespace cross { class Subtarget; }

namespace cross::native {

// What calls under `abi` preserve.
[[nodiscard]] CallPreservation preserved_by_calls(const RegisterFile& file, const Subtarget& subtarget,
                                                  const CompilerOptions& options, const AbiEntry& abi,
                                                  const TargetFacts& facts);
// What the definition `entity` preserves.
[[nodiscard]] CallPreservation preserved_by_function(const RegisterFile& file, const Subtarget& subtarget,
                                                     const CompilerOptions& options, const hir::Module& module,
                                                     const hir::Function& entity, const TargetFacts& facts);

// A naked body can write its declared registers and the stack pointer.
// The latter remains unavailable for automatic allocation.
[[nodiscard]] bool naked_writable(const hir::Function& entity, std::span<const std::uint32_t> results,
                                  std::uint32_t unit, const TargetFacts& facts);
void constrain_naked_registers(RegisterFile& file, const hir::Function& entity,
                               std::span<const std::uint32_t> results, const TargetFacts& facts);

} // namespace cross::native
