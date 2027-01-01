// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/native_backend.hpp"
#include "target/mips/function_plan.hpp"

#include <array>
#include <optional>
#include <string_view>

namespace cross::mips {

namespace detail {

constexpr std::array<std::string_view, 4> scratch_register_names{"t0", "t1", "t2", "t3"};

using ScratchNames = decltype(scratch_register_names);

bool is_scalar_staging(const machine::Function& function, machine::PhysicalRegisterId reg);

bool interface_uses_gpr(const ManagedSignatureLayout& layout, std::string_view name);

bool variadic_saves_bank(const AbiEntry& abi, const AbiRegisterBank& bank);

machine::Instruction interface_call(const mir::ManagedValue& value);

std::optional<std::string_view> result_register(const ManagedSignatureLayout& layout);

unsigned own_scratch_mask(const hir::Module& module, const hir::Function& entity,
                          const Subtarget& subtarget, const CompilerOptions& options,
                          const ScratchNames& names = scratch_register_names, bool results = true);

unsigned call_scratch_mask(const hir::Module& module, const Subtarget& subtarget,
                           const CompilerOptions& options, const machine::Instruction& call,
                           const ScratchNames& names = scratch_register_names, bool results = true);

} // namespace detail

} // namespace cross::mips
