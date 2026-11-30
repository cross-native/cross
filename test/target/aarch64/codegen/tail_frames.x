// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct triple { u64 a; u64 b; u64 c; };
[[abi("aapcs64")]] {
    [[noinline]] global u64 combine(in u64 a,in u64 b,in u64 c,in u64 d,in u64 e,
                                    in u64 f,in u64 g,in u64 h,in u64 i,in u64 j) {
        return a + 2u64*i + 3u64*j;
    }
    [[noinline]] global u64 swap(in u64 a,in u64 b,in u64 c,in u64 d,in u64 e,
                                 in u64 f,in u64 g,in u64 h,in u64 i,in u64 j) {
        [[musttail]] return combine(a,b,c,d,e,f,g,h,j,i);
    }
    [[noinline]] global struct triple mix(in struct triple x, in struct triple y) {
        x.c = x.a + y.b;
        return x;
    }
    [[noinline]] global struct triple forward(in struct triple a, in struct triple b) {
        b.a += 1u64;
        [[musttail]] return mix(b, a);
    }
}
[[noinline]] global u64 last(in u64 a0, in u64 a1, in u64 a2, in u64 a3, in u64 a4, in u64 a5, in u64 a6, in u64 a7, in u64 a8, in u64 a9, in u64 a10, in u64 a11, in u64 a12, in u64 a13, in u64 a14, in u64 a15, in u64 a16, in u64 a17) { return a0 + a16 + a17; }
[[noinline]] global u64 pass(in u64 a0, in u64 a1, in u64 a2, in u64 a3, in u64 a4, in u64 a5, in u64 a6, in u64 a7, in u64 a8, in u64 a9, in u64 a10, in u64 a11, in u64 a12, in u64 a13, in u64 a14, in u64 a15, in u64 a16, in u64 a17) {
    [[musttail]] return last(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17);
}
global i32 test_main() {
    if (swap(1,2,3,4,5,6,7,8,9,10) != 48u64) return 1;
    struct triple a = {1, 17, 3};
    struct triple b = {19, 23, 29};
    struct triple c = forward(a, b);
    if (c.a != 20u64 || c.b != 23u64 || c.c != 37u64 || b.a != 19u64) return 2;
    if (pass(1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18) != 36u64) return 3;
    return 0;
}
