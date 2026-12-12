// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "unnamed.xh"

#if SYSV
global i32 vector_count(...);
#endif
#if O32
global void err(...);
#endif

[[noinline]]
global i32 indirect(in reader read) {
    struct pair p = {11, 17};
    return read(1.5f32, p, -9i16, 2.5, 3.5, 4.5, 5.5, 6.5, 7.5, 8.5, 9.5);
}

#if WIN_HOST
[[abi("ms_abi")]]
#elif X86_HOST
[[abi("sysv_abi")]]
#endif
#if AARCH64
global i32 test_main() {
#else
global i32 variadic_entry() {
#endif
    if (ignore() != 7 || count(0) != 0) return 1;
    // Longer than even the largest general register bank.
    if (count(1i8, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17,
              18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 0) != 27) return 2;
    if (indirect(sum) != 171) return 3;
    struct large result = pack(73);
    if (result.a != 73 || result.e != 74) return 4;
#if SYSV
    if (vector_count() != 0 || vector_count(1.0f32, 2, 3.0) != 2 ||
        vector_count(1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0) != 8) return 5;
#endif
#if O32
    err();
    err(1, 2, 3, 4, 5);
#endif
    return 0;
}
