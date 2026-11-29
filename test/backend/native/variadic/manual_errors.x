// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if CASE == 0
[[abi("sysv_abi")]] global u64 overlap(in u64 seed "rsi", ...) { return seed; }
#elif CASE == 1
[[abi("sysv_abi")]] global u64 overlap(in u64 seed "rax", ...) { return seed; }
#elif CASE == 2
[[abi("sysv_abi")]] global u64 overlap(in u64 seed "stack", ...) { return seed; }
#elif CASE == 3
typedef u64 (*Overlap)(in u64 seed "rsi", ...) [[abi("sysv_abi")]];
global u64 invalid(in Overlap reader) { return reader(1u64, 2u64); }
#else
[[abi("ms_abi")]]
global u64 overlap(in f64 first, in u64 seed "rcx", ...) { return seed; }
#endif
