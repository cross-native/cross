// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/instructions.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace cross::x86_64 {

void check_naked_transfers(const mir::ManagedFunction&, const hir::Module&, const Subtarget&, Diagnostics&);

bool returns_twice_or_interrupt(const hir::Function& entity);

std::optional<std::vector<std::size_t>> sibling_stack_stores(
    const std::vector<machine::Instruction>& code, std::size_t call,
    std::vector<std::uint64_t> offsets);

std::size_t manual_caller_offset(const ManualAbiPlan&, const ManualBoundary&);

std::vector<const RegisterView*> manual_tail_inputs(const ManualAbiPlan&);

const RegisterView* manual_tail_jump_register(
    const machine::Function&, const ManualAbiPlan&, const ManualAbiPlan&, std::span<const machine::Register> = {});

std::string_view tail_call_failure(
    const hir::Module&, const ManualAbiPlans&, const DynamicAbiPlans&,
    const Subtarget&, const CompilerOptions&, bool, const machine::Function&,
    const std::vector<machine::Instruction>&, std::size_t);

} // namespace cross::x86_64
