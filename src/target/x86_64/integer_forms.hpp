// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"

#include <cstdint>

namespace cross::x86_64 {

bool scaled_by_lea(std::uint64_t scale, const CompilerOptions& options, const Subtarget& subtarget);

} // namespace cross::x86_64
