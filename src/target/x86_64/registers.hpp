// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "target/abi_lowering.hpp"
#include "target/x86_64/instructions.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cross::x86_64 {

const RegisterView* canonical_storage_view(
    machine::PhysicalRegisterId physical);

PreservedRegisterRange preserved_register_range(
    const hir::Module& module, const DynamicAbiPlans& dynamic_plans,
    std::optional<hir::FunctionId> direct,
    std::optional<hir::TypeId> signature, const RegisterView& candidate);

bool boundary_may_clobber(const hir::Module& module,
                          const DynamicAbiPlans& dynamic_plans,
                          hir::FunctionId function,
                          const RegisterView& candidate);

const std::vector<const RegisterView*>& canonical_register_views();

PreservedRegisterRanges call_preserved_ranges(
    const hir::Module& module, const DynamicAbiPlans& dynamic_plans,
    const machine::Instruction& call);

bool register_feature_available(const RegisterView& view,
                                 const Subtarget& subtarget);

const RegisterView* machine_register_view(
    machine::TargetRegisterViewId id);

std::optional<machine::TargetRegisterViewId> machine_register_view_id(
    const RegisterView* sought);

std::uint32_t high_byte_storages(const machine::Function& function);

std::string register_name(std::string_view storage, unsigned bits);

} // namespace cross::x86_64
