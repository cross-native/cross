// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"

#include <string_view>

namespace cross::x86_64 {

bool safe_assembly_text(std::string_view text);

char suffix(unsigned bits);

} // namespace cross::x86_64
