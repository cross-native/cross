// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/hir.hpp"
#include "target/abi_lowering.hpp"

namespace cross::hir {

[[nodiscard]] AbiValue abi_value_for(const hir::Module& module, hir::TypeId id,
                                     const TargetInfo& target, const AbiEntry& abi,
                                     ValueTransport transport = ValueTransport::Direct);

} // namespace cross::hir
