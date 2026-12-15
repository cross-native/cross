// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 read_cells(u64 *a, u64 *b, u64 *c, u64 *d, u64 *e, u64 *f, u64 *g) {
    return *a + *b + *c + *d + *e + *f + *g;
}

[[noinline]] global u64 cells(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g) {
    u64 first = read_cells(&a, &b, &c, &d, &e, &f, &g);
    u64 second = read_cells(&a, &b, &c, &d, &e, &f, &g);
    return first + second + a + b + c + d + e + f + g;
}

[[noinline]] global u64 sum(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f) {
    return a + b + c + d + e + f;
}

[[noinline]] global u64 constants(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f) {
    u64 first = sum(0x123456789abcd0u64, 0x123456789abcd1u64, 0x123456789abcd2u64,
                    0x123456789abcd3u64, 0x123456789abcd4u64, 0x123456789abcd5u64);
    u64 second = sum(0x123456789abcd0u64, 0x123456789abcd1u64, 0x123456789abcd2u64,
                     0x123456789abcd3u64, 0x123456789abcd4u64, 0x123456789abcd5u64);
    return first + second + a + b + c + d + e + f;
}

#ifdef CHECK_CLOBBER
[[clobber("r9")]]
#endif
[[noinline]] static u64 quotient(u64 v, u64 d) {
    if (v < d) return v;
    return v / d;
}

[[noinline]] global u64 step(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f) {
    u64 h = a;
    for (u64 i = 0; i < 9u64; ++i) {
        u64 q = quotient(h + b, c);
        h = (i & 1u64) ? q + d : q + e;
    }
    return h + b + c + d + e + f;
}

// With forced spills, the first byte load can still use the saved
// pointer. Its low-dword result must invalidate that scratch.
[[noinline]] global u64 bytes(u8 **p) {
    u8 *q = *p;
    u64 a = q[3];
    u64 b = q[5];
    u64 c = sum(a, b, 1, 2, 3, 4);
    return c + a + b + q[6];
}

global u32 test_entry() {
    u8 data[7] = {1, 2, 3, 4, 5, 6, 7};
    u8 *p = &data[0];
    if (bytes(&p) != 37) return 5;
    if (step(42, 10, 3, 7, 20, 30) != 100) return 3;
    if (step(42, 10, 29, 7, 20, 30) != 134) return 4;
    if (cells(1, 2, 3, 4, 5, 6, 7) != 84u64) return 1;
    if (constants(1, 2, 3, 4, 5, 6) != 0x123456789abcd0u64 * 12u64 + 51u64) return 2;
    return 0;
}

global u32 test_main() { return test_entry(); }
