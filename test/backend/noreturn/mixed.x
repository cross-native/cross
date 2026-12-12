// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("ms_abi"), noreturn, clobber("r12", "r13")]]
global void never(u64 value, u64 pad1, u64 pad2, u64 pad3, u64 tail);

[[abi("ms_abi")]] global u64 choose(u64 value, u64 tail) {
    if (tail != 0u64) never(value, 1u64, 2u64, 3u64, tail);
    return value + 1u64;
}
