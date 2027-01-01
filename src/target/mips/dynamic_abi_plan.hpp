// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/native_backend.hpp"
#include "backend/native/register_file.hpp"
#include "target/mips/function_plan.hpp"

namespace cross::mips {

namespace detail {

void unpreserve_planned(const hir::Function& entity, const native::RegisterFile& file,
                        const machine::Function& function, native::CallPreservation& own,
                        bool word_addresses);

} // namespace detail

} // namespace cross::mips
