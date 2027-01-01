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

// Physical GPR identities use the architectural register numbers.  Machine
// IR keeps them numeric; this table is the single target-local conversion to
// assembly names and model ABI resources.
constexpr std::array<std::string_view, 32> gpr_names{
    "zero", "at", "v0", "v1", "a0", "a1", "a2", "a3",
    "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
    "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7",
    "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra"};

constexpr std::array<std::string_view, 32> fpr_names{
    "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7",
    "f8", "f9", "f10", "f11", "f12", "f13", "f14", "f15",
    "f16", "f17", "f18", "f19", "f20", "f21", "f22", "f23",
    "f24", "f25", "f26", "f27", "f28", "f29", "f30", "f31"};

std::optional<machine::PhysicalRegisterId> fpr_id(std::string_view name);

bool colorable_floating(const Subtarget& subtarget, unsigned bits);

bool writes_release6_condition(const Subtarget& subtarget,
                               const machine::Function& function);

bool paired_fprs(const Subtarget& subtarget);

} // namespace detail

} // namespace cross::mips
