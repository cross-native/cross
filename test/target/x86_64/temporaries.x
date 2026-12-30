// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#define PROGRAM(name, convention) \
[[abi(convention), noinline]] \
global u64 name(in u64 *cells, in u64 i, in u64 n, in u64 a, in u64 b, in u64 c, \
                in f64 x, in f64 y) { \
    u128 p = (u128)a * (u128)b + (u128)c; \
    cells[i] = (u64)(p / n); \
    return cells[i] + (u64)(x * y); \
}

PROGRAM(x_call, "x")
PROGRAM(unix_call, "sysv_abi")
PROGRAM(windows_call, "ms_abi")

#define CHECK(name) \
    cells[1] = 0; \
    if (name(cells, 1, 7, 11, 12, 8, 3.0, 4.0) != 32 || cells[1] != 20) return 1;

[[noinline, abi("sysv_abi")]]
global void transfer(in u8 *dst, in u8 *src, in uptr length) {
    $::memset(src, 13, length);
    $::memcpy(dst, src, length);
}

[[abi("sysv_abi"), link_name("main")]]
global i32 run() {
    u64 cells[3];
    CHECK(x_call)
    CHECK(unix_call)
    CHECK(windows_call)
    u8 src[17], dst[17];
    transfer(dst, src, 17);
    transfer(dst, src, 0);
    for (uptr j = 0; j < 17; ++j) {
        if (dst[j] != 13) return 2;
    }
    return 0;
}
