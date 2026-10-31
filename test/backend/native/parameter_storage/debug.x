// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
struct pair { u32 first; u32 second; };
struct big { u32 v[16]; };
[[abi("sysv_abi"), noinline]] global u32 dbg_pair(in struct pair p, in u32 k) {
    u32 r = p.first * k;
    return r + p.second;
}
[[abi("ms_abi"), noinline]] global u32 dbg_owned(in struct big b) {
    b.v[3] = 5;
    return b.v[0] + b.v[3];
}
[[abi("sysv_abi")]] global i32 test_entry() {
    struct pair p = { 11, 22 };
    struct big b;
    for (u32 i = 0; i < 16; i += 1) b.v[i] = i + 1;
    return dbg_pair(p, 3) == 55 && dbg_owned(b) == 6 ? 0 : 1;
}
