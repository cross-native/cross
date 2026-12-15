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

// The intermediate contract must include both a declared clobber
// and the implicit high-half write of division.
[[noinline]] static u64 adjust(u64 x, u64 d) {
    return quotient(x, d) + 5u64;
}

[[noinline]] static u64 advance(u64 x, u64 d) {
    return adjust(x + 3u64, d);
}

[[noinline]] global u64 chain(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f) {
    u64 h = a;
    for (u64 i = 0; i < 9u64; ++i) {
        u64 q = advance(h + b, c);
        h = (i & 1u64) ? q + d : q + e;
    }
    return h + b + c + d + e + f;
}

[[noinline]] static u64 left_step(u64 n, u64 a);

[[noinline]] static u64 right_step(u64 n, u64 a) {
    if (!n) return a;
    return n + left_step(n - 1u64, a * 3u64);
}

[[noinline]] static u64 left_step(u64 n, u64 a) {
    if (!n) return a;
    return n + right_step(n - 1u64, a + 2u64);
}

[[noinline]] static u64 divide(u64 a, u64 b) { return a / b; }
global u64 (*operation)(u64, u64) = &divide;

[[noinline]] static u64 callback(u64 a, u64 b) {
    return operation(a, b) + a;
}

[[noinline]] global u64 cycles(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f) {
    u64 h = a;
    for (u64 i = 1; i < 6u64; ++i)
        h = callback(h + b, c) + left_step(i, d) + e;
    return h + a + b + c + d + e + f;
}

[[noinline]] static u64 narrow(u64 a) {
    return a * 3u64 + 1u64;
}

[[noinline]] static u64 broad(u64 *a) {
    return sum(*a, 2, 3, 4, 5, 6);
}

[[noinline]] static u64 guarded(u64 a) {
    if ($::expect(a < 100u64, 1)) return narrow(a);
    u64 cell = a + 1u64;
    return broad(&cell);
}

[[noinline]] global u64 iterate(u64 x, u64 y, u64 z, u64 w) {
    for (u64 i = 0; i < 5u64; ++i) {
        u64 result = guarded(x);
        x = result + y + i;
    }
    return x + z + w;
}

[[noinline]] global u64 infrequent(u64 a, u64 b, u64 c, u64 d) {
    if ($::expect(a == 0u64, 0)) {
        a = sum(a, b, c, d, 5, 6);
    }
    return a + b + c + d;
}

struct Row { u64 a, b, c; };

[[noinline]] global u64 walk(struct Row *p, u64 i) {
    if ($::expect(i != 0u64, 1))
        return p[i].a + 3u64;
    return 7u64;
}

[[noinline]] global u64 constant(u8 *p) {
    if ($::expect(*p == 0u8, 1)) return 42u64;
    return 17u64;
}

global u32 test_entry() {
    u8 flags[2] = {0, 1};
    if (constant(&flags[0]) != 42 || constant(&flags[1]) != 17) return 12;
    struct Row rows[2] = {{1, 2, 3}, {8, 5, 6}};
    if (walk(rows, 1) != 11 || walk(rows, 0) != 7) return 11;
    if (iterate(1, 2, 3, 4) != 253 || iterate(101, 2, 3, 4) != 233) return 10;
    if (infrequent(0, 2, 3, 4) != 29 || infrequent(1, 2, 3, 4) != 10) return 9;
    if (chain(42, 10, 3, 7, 20, 30) != 109) return 6;
    if (chain(42, 10, 99, 7, 20, 30) != 280) return 7;
    if (cycles(42, 10, 3, 7, 20, 30) != 1005) return 8;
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
