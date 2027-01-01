// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"

namespace cross::x86_64 {

bool absolute_indexed_address(const Subtarget& subtarget, const CompilerOptions& options);

// Offsets from the table work in every code model. A static image in the low
// 2 GiB can hold addresses: qwords that the jump itself reads, or dwords.
enum class JumpTableForm { Relative, Dword, Qword };

JumpTableForm jump_table_form(const Subtarget& subtarget, const CompilerOptions& options);

// The registers that a dispatch takes beside its selector, in this order:
// the table's address or a wide bias, and a copy of a selector that other
// code still reads where the dispatch would overwrite it.
struct DispatchScratch {
    bool base, copy;
};

DispatchScratch dispatch_scratch(JumpTableForm form, const machine::JumpTable& table, unsigned bits, bool shared);

} // namespace cross::x86_64
