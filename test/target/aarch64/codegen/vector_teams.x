// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Packed loops of several vectors per iteration, whose arithmetic is
// interleaved for in-order CPUs. A reference with volatile reads stays
// scalar. The loops carry an index, sum in order, store twice, read
// records and narrow products. test_main returns 0 or the failed check.

global f32 af[128] [[aligned(16)]];
global f32 bf[128] [[aligned(16)]];
global f32 outf[136] [[aligned(16)]];
global f32 twice[136] [[aligned(16)]];
global u32 au[128] [[aligned(16)]];
global u32 outu[136] [[aligned(16)]];
global u8 ab[384] [[aligned(16)]];
global u8 outb[136] [[aligned(16)]];
volatile u32 v_counts[7] = {128u32, 100u32, 64u32, 33u32, 7u32, 1u32, 0u32};

[[noinline]] global void polynomial(in f32 *d, in const f32 *a, in uptr n) {
    for (uptr i = 0; i < n; ++i) {
        const f32 x = a[i] * 0.125f32;
        d[i] = (((0.25f32 * x + 0.5f32) * x + 0.75f32) * x + 1.5f32) * x + 2.0f32;
    }
}
[[noinline]] global void blend(in u8 *d, in const u8 *a, in const u8 *b, in uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u8)(((u32)a[i] * 90u32 + (u32)b[i] * 166u32 + 128u32) >> 8);
}
[[noinline]] global void blend_block(in u8 *d, in const u8 *a, in const u8 *b) {
    for (uptr i = 0; i < 128; ++i) d[i] = (u8)(((u32)a[i] * 90u32 + (u32)b[i] * 166u32 + 128u32) >> 8);
}
[[noinline]] global u32 scaled_index(in u32 *d, in const u32 *a, in u32 n) {
    u32 i = 0u32;
    for (; i < n; ++i) d[i] = (a[i] ^ i) * i + 7u32;
    return i;
}
[[noinline]] global void two_outputs(in f32 *d, in f32 *e, in const f32 *a, in const f32 *b, in uptr n) {
    for (uptr i = 0; i < n; ++i) {
        d[i] = (a[i] + b[i]) * b[i];
        e[i] = (a[i] - b[i]) * a[i];
    }
}
[[noinline]] global f32 ordered(in const f32 *a, in const f32 *b, in uptr n) {
    f32 s = 1.0f32;
    for (uptr i = 0; i < n; ++i) s = s + a[i] * b[i];
    return s;
}
[[noinline]] global void gray(in u8 *d, in const u8 *a, in uptr n) {
    for (uptr i = 0; i < n; ++i)
        d[i] = (u8)(((u32)a[3 * i] * 77u32 + (u32)a[3 * i + 1] * 150u32 + (u32)a[3 * i + 2] * 29u32 + 128u32) >> 8);
}

static f32 readf(in const f32 *p) { return *(const volatile f32 *)p; }
static u32 readu(in const u32 *p) { return *(const volatile u32 *)p; }
static u32 readb(in const u8 *p) { return *(const volatile u8 *)p; }

[[abi("aapcs64")]] global i32 test_main() {
    u32 state = 12345u32;
    for (u32 i = 0u32; i < 128u32; ++i) {
        state = state * 1664525u32 + 1013904223u32;
        af[i] = (f32)(i32)(state >> 24) - 100.0f32;
        bf[i] = (f32)(i32)((state >> 12) & 63u32) * 0.5f32;
        au[i] = state;
        ab[3u32 * i] = (u8)(state >> 9);
        ab[3u32 * i + 1u32] = (u8)(state >> 17);
        ab[3u32 * i + 2u32] = (u8)(state >> 23);
    }
    for (u32 c = 0u32; c < 7u32; ++c) {
        const u32 n = v_counts[c];
        const i32 base = (i32)c * 16;
        outf[n] = 9.0f32; twice[n] = 9.0f32; outu[n] = 9u32; outb[n] = 9u8;
        polynomial(&outf[0], &af[0], n);
        for (u32 i = 0u32; i < n; ++i) {
            const f32 x = readf(&af[i]) * 0.125f32;
            if (outf[i] != (((0.25f32 * x + 0.5f32) * x + 0.75f32) * x + 1.5f32) * x + 2.0f32) return base + 1;
        }
        two_outputs(&outf[0], &twice[0], &af[0], &bf[0], n);
        f32 sum = 1.0f32;
        for (u32 i = 0u32; i < n; ++i) {
            const f32 x = readf(&af[i]);
            const f32 y = readf(&bf[i]);
            if (outf[i] != (x + y) * y || twice[i] != (x - y) * x) return base + 2;
            sum = sum + x * y;
        }
        if (ordered(&af[0], &bf[0], n) != sum) return base + 3;
        if (scaled_index(&outu[0], &au[0], n) != n) return base + 4;
        for (u32 i = 0u32; i < n; ++i)
            if (outu[i] != (readu(&au[i]) ^ i) * i + 7u32) return base + 5;
        blend(&outb[0], &ab[0], &ab[200], n);
        for (u32 i = 0u32; i < n; ++i)
            if (outb[i] != (u8)((readb(&ab[i]) * 90u32 + readb(&ab[200u32 + i]) * 166u32 + 128u32) >> 8)) return base + 6;
        if (n == 128u32) {
            for (u32 i = 0u32; i < n; ++i) outb[i] = 0u8;
            blend_block(&outb[0], &ab[0], &ab[200]);
            for (u32 i = 0u32; i < n; ++i)
                if (outb[i] != (u8)((readb(&ab[i]) * 90u32 + readb(&ab[200u32 + i]) * 166u32 + 128u32) >> 8)) return base + 10;
        }
        gray(&outb[0], &ab[0], n);
        for (u32 i = 0u32; i < n; ++i)
            if (outb[i] != (u8)((readb(&ab[3u32 * i]) * 77u32 + readb(&ab[3u32 * i + 1u32]) * 150u32 +
                                 readb(&ab[3u32 * i + 2u32]) * 29u32 + 128u32) >> 8)) return base + 7;
        // One element behind, so that the loop has to notice the overlap.
        for (u32 i = 0u32; i < 128u32; ++i) outf[i] = readf(&af[i]);
        polynomial(&outf[1], &outf[0], n);
        f32 last = readf(&af[0]);
        for (u32 i = 0u32; i < n; ++i) {
            const f32 x = last * 0.125f32;
            last = (((0.25f32 * x + 0.5f32) * x + 0.75f32) * x + 1.5f32) * x + 2.0f32;
            const bool same = outf[i + 1u32] == last || (last != last && outf[i + 1u32] != outf[i + 1u32]);
            if (!same) return base + 8;
        }
        if (outf[n + 1u32] == 77.0f32 || twice[n] != 9.0f32 || outu[n] != 9u32 || outb[n] != 9u8) return base + 9;
    }
    return 0;
}
