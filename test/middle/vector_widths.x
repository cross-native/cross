// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void clip_words(u8 *d, const i32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        i32 v = a[i] >> 12;
        d[i] = (u8)(v > 255 ? 255 : v < 0 ? 0 : v);
    }
}

[[noinline]] global void clip_signed(i8 *d, const i16 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        i16 x = a[i];
        d[i] = (i8)(x < -128 ? -128 : x > 127 ? 127 : x);
    }
}

[[noinline]] global void clip_unsigned(u8 *d, const u16 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u8)(a[i] > 255 ? 255 : a[i]);
}

[[noinline]] global void truncate_words(u8 *d, const i32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u8)a[i];
}

[[noinline]] global void long_bytes(i32 *d, const i8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (i32)a[i] + 419;
}

[[noinline]] global void mix_three(u8 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i)
        d[i] = (u8)(((u32)a[3*i] * 151 + (u32)a[3*i+1] * 213 + (u32)a[3*i+2] * 93 + 128) >> 8);
}

[[noinline]] global void round_byte_products(u8 *d, const u8 *a, const u8 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u8)(((u32)a[i] * b[i] + 16) >> 5);
}

[[noinline]] global void scale_down(u32 *d, const u32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[i] / 13u32;
}

[[noinline]] global i64 long_total(const i32 *a, uptr n) {
    i64 sum = -19;
    for (uptr i = 0; i < n; ++i) sum += (i64)a[i];
    return sum;
}

[[noinline]] global void bias_half(i32 *d, const i16 *a, i16 k, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (i32)a[i] + (i32)k;
}

[[noinline]] global void byte_delta(i16 *d, const i8 *a, const i8 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (i16)((i16)a[i] - (i16)b[i]);
}

[[noinline]] global void middle_byte(u32 *d, const u32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u32)(u8)(a[i] >> 7);
}

// The same definition feeds a low-byte sum and a shifted halfword.
[[noinline]] global void two_widths(u8 *d, const u16 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        u32 x = (u32)a[i] + 13u32;
        d[i] = (u8)(x ^ (x >> 5));
    }
}

static i32 check_widths() {
    i32 a[132], expanded[132];
    i16 h[132], diff[132];
    u16 w[132];
    u32 src[132], dst[132];
    i8 small[132];
    u8 rgb[396], d[132];
    for (u32 i = 0; i < 132; ++i) {
        src[i] = i * 2654435761u32;
        a[i] = i < 64 ? ((i32)i * 5 - 17) * 4096 : (i32)src[i];
        h[i] = i < 64 ? (i16)((i32)i * 5 - 151) : (i16)src[i];
        w[i] = i < 64 ? (u16)(i + 223) : (u16)src[i];
        rgb[3*i] = (u8)src[i];
        rgb[3*i+1] = (u8)(src[i] >> 8);
        rgb[3*i+2] = (u8)(src[i] >> 16);
    }
    for (uptr n = 0; n <= 130; ++n) {
        d[n] = 73;
        clip_words(d, a, n);
        if (d[n] != 73) return 61;
        i64 total = -19;
        for (uptr i = 0; i < n; ++i) {
            i32 v = a[i] >> 12;
            if (d[i] != (v < 0 ? 0 : v > 255 ? 255 : v)) return 62;
            total += (i64)a[i];
        }
        if (long_total(a, n) != total) return 63;
        clip_signed(small, h, n);
        long_bytes(expanded, small, n);
        clip_unsigned(d, w, n);
        scale_down(dst, src, n);
        for (uptr i = 0; i < n; ++i) {
            if (small[i] != (h[i] > 127 ? 127 : h[i] < -128 ? -128 : h[i])) return 64;
            if (expanded[i] != 419 + (i32)small[i]) return 65;
            if (d[i] != (w[i] > 255 ? 255 : w[i])) return 66;
            if (dst[i] != src[i] / 13u32) return 67;
        }
        bias_half(expanded, h, -413, n);
        for (uptr i = 0; i < n; ++i) if (expanded[i] != (i32)h[i] - 413) return 71;
        byte_delta(diff, small, (const i8 *)rgb, n);
        for (uptr i = 0; i < n; ++i) if (diff[i] != (i32)small[i] - (i32)(i8)rgb[i]) return 72;
        middle_byte(dst, src, n);
        for (uptr i = 0; i < n; ++i) if (dst[i] != ((src[i] >> 7) & 255u32)) return 73;
        two_widths(d, w, n);
        for (uptr i = 0; i < n; ++i) {
            u32 x = (u32)w[i] + 13u32;
            if (d[i] != (u8)(x ^ (x >> 5))) return 74;
        }
        truncate_words(d, a, n);
        for (uptr i = 0; i < n; ++i) if (d[i] != (u8)a[i]) return 68;
        mix_three(d, rgb, n);
        for (uptr i = 0; i < n; ++i) {
            u32 t = 151u32 * rgb[3*i] + 213u32 * rgb[3*i+1] + 93u32 * rgb[3*i+2];
            if (d[i] != (u8)((t + 128) / 256)) return 69;
        }
        round_byte_products(d, rgb, rgb + 132, n);
        for (uptr i = 0; i < n; ++i)
            if (d[i] != (u8)(((u32)rgb[i] * rgb[i+132] + 16) >> 5)) return 70;
    }
    return 0;
}
