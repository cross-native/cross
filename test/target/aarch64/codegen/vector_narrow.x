// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u8 bytes [[vector_size(16)]];
typedef i8 mask [[vector_size(16)]];
typedef i16 shorts [[vector_size(16)]];

[[noinline]] global bytes byte_sum(in bytes a, in bytes b) { return a + b; }
[[noinline]] global bytes blend(in bytes a, in bytes b, in bytes m) { return (a & m) | (b & ~m); }
[[noinline]] global shorts product(in shorts a, in shorts b) { return a * b; }
[[noinline]] global mask less(in bytes a, in bytes b) { return a < b; }
[[noinline]] global bytes shifted(in bytes a, in bytes b) { return a << b; }

#ifdef ARM_ENTRY
[[abi("aapcs64")]]
#endif
global u32 test_main() {
    bytes a = 131, b = 212, m = 0xa5, count = 3;
    b[0] = 7;
    count[1] = 8;
    count[2] = 16;
    bytes s = byte_sum(a, b);
    bytes v = blend(a, b, m);
    shorts p = product((shorts)-321, (shorts)273);
    mask cmp = less(a, b);
    bytes sh = shifted(a, count);
    for (u32 i = 0; i < 16; ++i) {
        if (s[i] != (u8)(a[i] + b[i])) return 1;
        if (v[i] != (u8)((a[i] & m[i]) | (b[i] & ~m[i]))) return 2;
        if (cmp[i] != (a[i] < b[i] ? -1 : 0)) return 3;
        if (sh[i] != (u8)((u32)a[i] << count[i])) return 4;
    }
    if (p[7] != (i16)(-321 * 273)) return 5;
    return 0;
}
