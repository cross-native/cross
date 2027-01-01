// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The stack pointer moves when the scope of an array of run-time length
// begins or ends. Arguments on the stack follow it: an address formed for
// one call must not serve another call behind such a move.
struct Small { u32 a, b, c, d, e, f, g, h; };
struct Large { u32 words[72]; };

global volatile u32 seed = 3;

static u32 use_bytes(in const u8* p, u32 n) {
    u32 sum = 0;
    for (u32 i = 0; i < n; i++) sum += p[i];
    return sum;
}
[[noinline]] static u32 small(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, struct Small s) {
    return a + b + c + d + e + f + g + h + i + s.a + s.b * 3 + s.c * 5 + s.d * 7 + s.e * 11 + s.f * 13 + s.g * 17 + s.h * 19;
}
[[noinline]] static u32 large(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, struct Large s) {
    u32 sum = a + b + c + d + e + f + g + h + i;
    for (u32 k = 0; k < 72; k++) sum = sum * 3 + s.words[k];
    return sum;
}
static struct Small make_small(u32 x) {
    struct Small s = { x, x + 1, x + 2, x + 3, x + 4, x + 5, x + 6, x + 7 };
    return s;
}

// Two calls in one block, the array's scope ends between them.
[[noinline]] static u32 small_after(u32 x) {
    u32 sum = 0;
    {
        u8 bytes[x * 40 + 1];
        for (u32 i = 0; i <= x * 40; i++) bytes[i] = (u8)i;
        sum += use_bytes(bytes, x * 40 + 1);
        sum += small(1, 2, 3, 4, 5, 6, 7, 8, 9, make_small(x));
    }
    sum = sum * 31 + small(9, 8, 7, 6, 5, 4, 3, 2, 1, make_small(x + 100));
    return sum;
}
// The scope begins between them.
[[noinline]] static u32 small_before(u32 x) {
    u32 sum = small(1, 2, 3, 4, 5, 6, 7, 8, 9, make_small(x));
    u8 bytes[x * 40 + 1];
    for (u32 i = 0; i <= x * 40; i++) bytes[i] = (u8)i;
    sum = sum * 31 + small(9, 8, 7, 6, 5, 4, 3, 2, 1, make_small(x + 100));
    return sum + use_bytes(bytes, x * 40 + 1);
}
// Every pass of a loop moves the pointer by another distance.
[[noinline]] static u32 small_loop(u32 x, u32 n) {
    u32 sum = 0;
    for (u32 k = 1; k <= n; k++) {
        u8 bytes[k * 24];
        for (u32 i = 0; i < k * 24; i++) bytes[i] = (u8)(i + k);
        sum = sum * 31 + small(k, 2, 3, 4, 5, 6, 7, 8, 9, make_small(x + k));
        sum += use_bytes(bytes, k * 24);
    }
    return sum;
}
[[noinline]] static u32 large_after(in const struct Large* p, u32 x) {
    u32 sum = 0;
    {
        u8 bytes[x * 40 + 1];
        for (u32 i = 0; i <= x * 40; i++) bytes[i] = (u8)i;
        sum += use_bytes(bytes, x * 40 + 1);
        sum += large(1, 2, 3, 4, 5, 6, 7, 8, 9, p[0]);
    }
    return sum * 31 + large(9, 8, 7, 6, 5, 4, 3, 2, 1, p[1]);
}
[[noinline]] static u32 copied_after(in const struct Small* p, u32 x) {
    u32 sum = 0;
    {
        u8 bytes[x * 40 + 1];
        sum += (u32)((uptr)&bytes[0] & 0);
        sum += small(1, 2, 3, 4, 5, 6, 7, 8, 9, p[0]);
    }
    return sum * 31 + small(9, 8, 7, 6, 5, 4, 3, 2, 1, p[1]);
}
[[noinline]] static u32 copied_before(in const struct Small* p, u32 x) {
    u32 sum = small(1, 2, 3, 4, 5, 6, 7, 8, 9, p[0]);
    u8 bytes[x * 40 + 1];
    sum += (u32)((uptr)&bytes[0] & 0);
    return sum * 31 + small(9, 8, 7, 6, 5, 4, 3, 2, 1, p[1]);
}
static u32 expect_small(u32 first, u32 x) {
    return 45 + x + (x + 1) * 3 + (x + 2) * 5 + (x + 3) * 7 + (x + 4) * 11 + (x + 5) * 13 + (x + 6) * 17 + (x + 7) * 19 + first;
}
static u32 expect_large(in const struct Large* p) {
    u32 sum = 45;
    for (u32 k = 0; k < 72; k++) sum = sum * 3 + p->words[k];
    return sum;
}

static struct Large pair[2];
static struct Small short_pair[2];

global i32 test_entry() {
    const u32 x = seed;
    u32 bytes = 0;
    for (u32 i = 0; i <= x * 40; i++) bytes += (u8)i;
    if (small_after(x) != (bytes + expect_small(0, x)) * 31 + expect_small(0, x + 100)) return 1;
    if (small_before(x) != expect_small(0, x) * 31 + expect_small(0, x + 100) + bytes) return 2;
    u32 sum = 0;
    for (u32 k = 1; k <= 4; k++) {
        sum = sum * 31 + expect_small(k - 1, x + k);
        for (u32 i = 0; i < k * 24; i++) sum += (u8)(i + k);
    }
    if (small_loop(x, 4) != sum) return 3;
    for (u32 k = 0; k < 72; k++) { pair[0].words[k] = k * x; pair[1].words[k] = 1000 - k; }
    if (large_after(pair, x) != (bytes + expect_large(&pair[0])) * 31 + expect_large(&pair[1])) return 4;
    short_pair[0] = make_small(x);
    short_pair[1] = make_small(x + 50);
    if (copied_after(short_pair, x) != expect_small(0, x) * 31 + expect_small(0, x + 50)) return 5;
    if (copied_before(short_pair, x) != expect_small(0, x) * 31 + expect_small(0, x + 50)) return 6;
    return 0;
}

global i32 test_main() { return test_entry(); }
