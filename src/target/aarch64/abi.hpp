// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/interfaces.hpp"

namespace cross::aarch64 {

using namespace native::interfaces;

// The AArch64 ABI model entry `id` names, or none.
[[nodiscard]] const AbiEntry* abi_model(AbiId id);

std::vector<std::uint32_t> result_registers(const SignatureLayout& layout);

} // namespace cross::aarch64
