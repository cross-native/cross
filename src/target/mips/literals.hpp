// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/native_backend.hpp"
#include "target/mips/function_plan.hpp"

#include <cstdint>

namespace cross::mips {

namespace detail {

bool single_instruction_constant(std::uint64_t low, std::uint64_t high, unsigned bits);

} // namespace detail

} // namespace cross::mips
