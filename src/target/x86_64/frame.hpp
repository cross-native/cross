// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"

#include <cstdint>

namespace cross::x86_64 {

bool has_dynamic_stack(const machine::Function& function);

constexpr std::uint32_t max_unprobed_frame_storage = 4088;

bool has_over_aligned_slot(const machine::Function& function);

} // namespace cross::x86_64
