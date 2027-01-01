// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/native_backend.hpp"
#include "target/mips/function_plan.hpp"

#include <cstdint>

namespace cross::mips {

namespace detail {

// The cycles a preserved register costs a call: its save and its restore.
constexpr std::uint64_t preserved_register_cycles = 2;

// The cycles a frame access of a value without a color costs: the access
// and, for a reload, its reader's load delay.
constexpr std::uint64_t frame_access_cycles = 2;

} // namespace detail

} // namespace cross::mips
