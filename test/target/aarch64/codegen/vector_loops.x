// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops that the MIR vectorizers turn into Advanced SIMD code: sums,
// products, and bitwise reductions of 8- to 64-bit lanes, conditional sums
// and counts by signed, unsigned, and floating comparisons, loops that
// store, shifts by lanes, strict and reassociated floating sums, searches
// that leave early, and straight-line floating expressions (SLP). Each is
// checked against a reference whose volatile reads keep it scalar, over
// counts with and without a tail and at offsets that overlap. Arrays are
// 16-byte aligned: the virt machine with its MMU off faults on unaligned
// accesses, which -mstrict-align avoids. test_main returns 0, or the
// number of the failed check.

global u64 data64[96] [[aligned(16)]];
global u32 data32[96] [[aligned(16)]];
global u16 data16[96] [[aligned(16)]];
global u8 data8[192] [[aligned(16)]];
global f32 f32s[96] [[aligned(16)]];
global f32 exact32[96] [[aligned(16)]];
global f64 f64s[96] [[aligned(16)]];
global f64 exact64[96] [[aligned(16)]];
global u64 out64[96] [[aligned(16)]];
global u32 out32[96] [[aligned(16)]];
global f64 outf[8] [[aligned(16)]];

volatile u32 v_seed = 12345u32;
volatile u32 v_counts[6] = {64u32, 37u32, 1u32, 0u32, 7u32, 79u32};

// --- Vectorized loops ---

[[noinline]] static u64 sum64(in const u64 *p, in uptr n) {
    u64 s = 0u64;
    for (uptr i = 0; i < n; ++i) s = s + p[i];
    return s;
}
[[noinline]] static u32 sum32(in const u32 *p, in uptr n) {
    u32 s = 0u32;
    for (uptr i = 0; i < n; ++i) s = s + p[i];
    return s;
}
[[noinline]] static u32 sum32_from(in const u32 *p, in u32 n, in u32 start) {
    u32 s = start;
    for (u32 i = 0u32; i < n; ++i) s = s + p[i];
    return s;
}
[[noinline]] static u16 sum16(in const u16 *p, in uptr n) {
    u16 s = 0u16;
    for (uptr i = 0; i < n; ++i) s = (u16)(s + p[i]);
    return s;
}
[[noinline]] static u8 sum8(in const u8 *p, in uptr n) {
    u8 s = 0u8;
    for (uptr i = 0; i < n; ++i) s = (u8)(s + p[i]);
    return s;
}
[[noinline]] static u64 xor64(in const u64 *p, in uptr n) {
    u64 s = 0x5555u64;
    for (uptr i = 0; i < n; ++i) s = s ^ p[i];
    return s;
}
[[noinline]] static u32 and32(in const u32 *p, in uptr n) {
    u32 s = 0xffffffffu32;
    for (uptr i = 0; i < n; ++i) s = s & (p[i] | 0x10101010u32);
    return s;
}
[[noinline]] static u16 or16(in const u16 *p, in uptr n) {
    u16 s = 0u16;
    for (uptr i = 0; i < n; ++i) s = s | (u16)(p[i] & 0x1111u16);
    return s;
}
[[noinline]] static u32 product32(in const u32 *p, in uptr n) {
    u32 s = 1u32;
    for (uptr i = 0; i < n; ++i) s = s * (p[i] | 1u32);
    return s;
}
[[noinline]] static u32 above32(in const u32 *p, in uptr n, in u32 t) {
    u32 s = 0u32;
    for (uptr i = 0; i < n; ++i) {
        if (p[i] > t) s = s + p[i];
    }
    return s;
}
[[noinline]] static u32 count32(in const u32 *p, in uptr n, in u32 k) {
    u32 c = 0u32;
    for (uptr i = 0; i < n; ++i) {
        if ((p[i] & 7u32) == k) c = c + 1u32;
    }
    return c;
}
[[noinline]] static u32 negatives(in const u32 *p, in uptr n) {
    u32 c = 0u32;
    for (uptr i = 0; i < n; ++i) {
        if ((i32)p[i] < 0) c = c + 3u32;
    }
    return c;
}
[[noinline]] static u64 low_half(in const u64 *p, in uptr n) {
    u64 s = 0u64;
    for (uptr i = 0; i < n; ++i) {
        const u64 value = p[i] + 17u64;
        if (value < 9223372036854775808u64) {
            s = s + value;
        } else {
            s = s + (value ^ 0x00ff00ff00ff00ffu64);
        }
    }
    return s;
}
[[noinline]] static u64 clamp64(in const u64 *p, in uptr n) {
    u64 s = 0u64;
    for (uptr i = 0; i < n; ++i) {
        u64 value = p[i];
        if (value < 4611686018427387904u64) value = 4611686018427387904u64;
        if (value > 13835058055282163711u64) value = 13835058055282163711u64;
        s = s + (value ^ i);
    }
    return s;
}
[[noinline]] static u32 below_index(in const u32 *p, in uptr k) {
    u32 s = 0u32;
    for (uptr i = 0; i < 64; ++i) {
        if (i < k) s = s + p[i];
    }
    return s;
}
[[noinline]] static u32 float_above(in const f32 *p, in uptr n) {
    u32 c = 0u32;
    for (uptr i = 0; i < n; ++i) {
        if (p[i] > 0.25f32) c = c + 1u32;
    }
    return c;
}
[[noinline]] static u64 blend(in const u64 *source, in u64 *destination, in uptr n, in u64 add) {
    u64 result = 0u64;
    for (uptr i = 0; i < n; ++i) {
        const u64 value = source[i];
        u64 mixed = ((value & 71777214294589695u64) << 8) | ((value & 18374966859414961920u64) >> 8);
        mixed = mixed + add;
        destination[i] = mixed;
        result = result ^ (mixed + i);
    }
    return result;
}
[[noinline]] static void scale32(in const u32 *source, in u32 *destination, in uptr n, in u32 k) {
    for (uptr i = 0; i < n; ++i) destination[i] = source[i] * 3u32 + k;
}
[[noinline]] static u32 shifted32(in const u32 *p, in const u32 *amounts, in uptr n) {
    u32 s = 0u32;
    for (uptr i = 0; i < n; ++i) {
        s = s + ((p[i] << (amounts[i] & 31u32)) ^ (p[i] >> (amounts[i] & 15u32)));
    }
    return s;
}
[[noinline]] static u32 arithmetic32(in const u32 *p, in uptr n) {
    u32 s = 0u32;
    for (uptr i = 0; i < n; ++i) s = s + (u32)((i32)p[i] >> 5);
    return s;
}
[[noinline]] static f64 polynomial(in const f64 *p, in uptr n) {
    f64 s = 0.0f64;
    for (uptr i = 0; i < n; ++i) {
        const f64 x = p[i];
        s = s + ((x * 0.5f64 + 1.25f64) * x - 0.75f64);
    }
    return s;
}
[[noinline]] static f32 polynomial32(in const f32 *p, in uptr n) {
    f32 s = 1.0f32;
    for (uptr i = 0; i < n; ++i) {
        const f32 x = p[i];
        s = s + (x * x - x * 0.5f32);
    }
    return s;
}
[[noinline]] static f64 dot(in const f64 *a, in const f64 *b, in uptr n) {
    f64 s = 0.0f64;
    for (uptr i = 0; i < n; ++i) s = s + a[i] * b[i];
    return s;
}
[[noinline]] static uptr find8(in const u8 *p, in uptr n, in u8 key) {
    uptr i = 0;
    while (i < n && p[i] != key) i = i + 1;
    return i;
}
[[noinline]] static uptr find16(in const u16 *p, in uptr n, in u16 key) {
    uptr i = 0;
    while (i < n && p[i] != key) i = i + 1;
    return i;
}
[[noinline]] static uptr find32(in const u32 *p, in uptr n, in u32 key) {
    uptr i = 0;
    while (i < n && p[i] != key) i = i + 1;
    return i;
}
[[noinline]] static uptr search64(in const u64 *p, in uptr n, in u64 limit) {
    uptr i = 0;
    while (i < n && p[i] < limit) i = i + 1;
    return i;
}
[[noinline]] static void slp64(in const f64 *a, in f64 *r) {
    const f64 x0 = a[0];
    const f64 x1 = a[1];
    r[0] = ((x0 * 2.0f64 + 1.0f64) * x0 - 3.0f64) * x0;
    r[1] = ((x1 * 2.0f64 + 1.0f64) * x1 - 3.0f64) * x1;
}
[[noinline]] static void slp32(in const f32 *a, in f32 *r) {
    const f32 x0 = a[0];
    const f32 x1 = a[1];
    const f32 x2 = a[2];
    const f32 x3 = a[3];
    r[0] = ((x0 * 0.5f32 + 1.5f32) * x0 + 2.0f32) / x0;
    r[1] = ((x1 * 0.5f32 + 1.5f32) * x1 + 2.0f32) / x1;
    r[2] = ((x2 * 0.5f32 + 1.5f32) * x2 + 2.0f32) / x2;
    r[3] = ((x3 * 0.5f32 + 1.5f32) * x3 + 2.0f32) / x3;
}

// --- References: volatile reads keep them scalar ---

[[noinline]] static u64 ref64(in const volatile u64 *p, in uptr n, in u32 which, in u64 t) {
    u64 s = which == 1u32 ? 0x5555u64 : 0u64;
    for (uptr i = 0; i < n; ++i) {
        const u64 x = p[i];
        if (which == 0u32) s = s + x;
        else if (which == 1u32) s = s ^ x;
        else if (which == 2u32) {
            const u64 value = x + 17u64;
            s = s + (value < 9223372036854775808u64 ? value : value ^ 0x00ff00ff00ff00ffu64);
        } else if (which == 3u32) {
            u64 value = x;
            if (value < 4611686018427387904u64) value = 4611686018427387904u64;
            if (value > 13835058055282163711u64) value = 13835058055282163711u64;
            s = s + (value ^ i);
        } else {
            const u64 mixed = (((x & 71777214294589695u64) << 8) | ((x & 18374966859414961920u64) >> 8)) + t;
            s = s ^ (mixed + i);
        }
    }
    return s;
}
[[noinline]] static u32 ref32(in const volatile u32 *p, in const volatile u32 *q, in uptr n, in u32 which,
                              in u32 t) {
    u32 s = which == 2u32 ? 0xffffffffu32 : which == 3u32 ? 1u32 : which == 9u32 ? t : 0u32;
    for (uptr i = 0; i < n; ++i) {
        const u32 x = p[i];
        switch (which) {
        case 0u32: s = s + x; break;
        case 2u32: s = s & (x | 0x10101010u32); break;
        case 3u32: s = s * (x | 1u32); break;
        case 4u32: if (x > t) s = s + x; break;
        case 5u32: if ((x & 7u32) == t) s = s + 1u32; break;
        case 6u32: if ((i32)x < 0) s = s + 3u32; break;
        case 7u32: s = s + ((x << (q[i] & 31u32)) ^ (x >> (q[i] & 15u32))); break;
        case 8u32: s = s + (u32)((i32)x >> 5); break;
        case 9u32: s = s + x; break;
        default: if (i < t) s = s + x; break;
        }
    }
    return s;
}
[[noinline]] static f64 ref_polynomial(in const volatile f64 *p, in uptr n) {
    f64 s = 0.0f64;
    for (uptr i = 0; i < n; ++i) {
        const f64 x = p[i];
        s = s + ((x * 0.5f64 + 1.25f64) * x - 0.75f64);
    }
    return s;
}
[[noinline]] static f32 ref_polynomial32(in const volatile f32 *p, in uptr n) {
    f32 s = 1.0f32;
    for (uptr i = 0; i < n; ++i) {
        const f32 x = p[i];
        s = s + (x * x - x * 0.5f32);
    }
    return s;
}

static u32 next(in u32 state) { return state * 1664525u32 + 1013904223u32; }

global i32 test_main() {
    u32 state = v_seed;
    for (u32 i = 0u32; i < 96u32; ++i) {
        state = next(state);
        const u32 a = state;
        state = next(state);
        data64[i] = ((u64)a << 32) | (u64)state;
        data32[i] = state ^ (a >> 7);
        data16[i] = (u16)(state >> 9);
        data8[2u32 * i] = (u8)(a >> 13);
        data8[2u32 * i + 1u32] = (u8)(state >> 21);
        f32s[i] = (f32)(i32)(state >> 20) / 1024.0f32 - 1.0f32;
        f64s[i] = (f64)(i32)(a >> 12) / 65536.0f64 - 2.0f64;
        exact32[i] = (f32)(state % 9u32) - 4.0f32;
        exact64[i] = (f64)(a % 13u32) - 6.0f64;
    }
    data64[5] = 0u64;
    data64[6] = 0xffffffffffffffffu64;
    data32[3] = 0x80000000u32;
    data32[4] = 0x7fffffffu32;
    for (u32 c = 0u32; c < 6u32; ++c) {
        const uptr n = v_counts[c];
        const i32 base = (i32)c * 64;
        if (sum64(&data64[0], n) != ref64(&data64[0], n, 0u32, 0u64)) return base + 1;
        if (sum32(&data32[0], n) != ref32(&data32[0], &data32[0], n, 0u32, 0u32)) return base + 2;
        if (sum32_from(&data32[0], (u32)n, 99u32) != ref32(&data32[0], &data32[0], n, 9u32, 99u32)) return base + 3;
        u16 s16 = 0u16;
        u8 s8 = 0u8;
        u16 o16 = 0u16;
        for (uptr i = 0; i < n; ++i) {
            s16 = (u16)(s16 + ((volatile u16 *)&data16[0])[i]);
            o16 = o16 | (u16)(((volatile u16 *)&data16[0])[i] & 0x1111u16);
        }
        for (uptr i = 0; i < 2 * n; ++i) s8 = (u8)(s8 + ((volatile u8 *)&data8[0])[i]);
        if (sum16(&data16[0], n) != s16) return base + 4;
        if (sum8(&data8[0], 2 * n) != s8) return base + 5;
        if (xor64(&data64[0], n) != ref64(&data64[0], n, 1u32, 0u64)) return base + 6;
        if (and32(&data32[0], n) != ref32(&data32[0], &data32[0], n, 2u32, 0u32)) return base + 7;
        if (or16(&data16[0], n) != o16) return base + 8;
        if (product32(&data32[0], n) != ref32(&data32[0], &data32[0], n, 3u32, 0u32)) return base + 9;
        if (above32(&data32[0], n, 0x9000000u32) != ref32(&data32[0], &data32[0], n, 4u32, 0x9000000u32))
            return base + 10;
        if (count32(&data32[0], n, 5u32) != ref32(&data32[0], &data32[0], n, 5u32, 5u32)) return base + 11;
        if (negatives(&data32[0], n) != ref32(&data32[0], &data32[0], n, 6u32, 0u32)) return base + 12;
        if (low_half(&data64[0], n) != ref64(&data64[0], n, 2u32, 0u64)) return base + 13;
        if (clamp64(&data64[0], n) != ref64(&data64[0], n, 3u32, 0u64)) return base + 14;
        if (below_index(&data32[0], n) != ref32(&data32[0], &data32[0], 64, 10u32, (u32)n)) return base + 15;
        u32 above = 0u32;
        for (uptr i = 0; i < n; ++i) {
            if (((volatile f32 *)&f32s[0])[i] > 0.25f32) above = above + 1u32;
        }
        if (float_above(&f32s[0], n) != above) return base + 16;
        if (blend(&data64[0], &out64[0], n, 0x1234u64) != ref64(&data64[0], n, 4u32, 0x1234u64)) return base + 17;
        for (uptr i = 0; i < n; ++i) {
            const u64 x = data64[i];
            if (out64[i] != ((((x & 71777214294589695u64) << 8) | ((x & 18374966859414961920u64) >> 8)) +
                             0x1234u64)) {
                return base + 18;
            }
        }
        scale32(&data32[0], &out32[0], n, 11u32);
        for (uptr i = 0; i < n; ++i) {
            if (out32[i] != data32[i] * 3u32 + 11u32) return base + 19;
        }
        if (shifted32(&data32[0], &data32[4], n) != ref32(&data32[0], &data32[4], n, 7u32, 0u32)) return base + 20;
        if (arithmetic32(&data32[0], n) != ref32(&data32[0], &data32[0], n, 8u32, 0u32)) return base + 21;
#if defined(REASSOCIATE)
        // Reassociated sums round in another order: these lanes hold small
        // integers, whose sums are exact in any order.
        const volatile f64 *e64 = &exact64[0];
        const volatile f32 *e32 = &exact32[0];
        f64 d = 0.0f64;
        f64 q = 0.0f64;
        f32 q32 = 1.0f32;
        for (uptr i = 0; i < n; ++i) {
            d = d + e64[i] * e64[i + 8];
            q = q + ((e64[i] * 0.5f64 + 1.25f64) * e64[i] - 0.75f64);
            q32 = q32 + (e32[i] * e32[i] - e32[i] * 0.5f32);
        }
        if (polynomial(&exact64[0], n) != q) return base + 22;
        if (polynomial32(&exact32[0], n) != q32) return base + 23;
        if (dot(&exact64[0], &exact64[8], n) != d) return base + 24;
#else
        if (polynomial(&f64s[0], n) != ref_polynomial(&f64s[0], n)) return base + 22;
        if (polynomial32(&f32s[0], n) != ref_polynomial32(&f32s[0], n)) return base + 23;
        f64 d = 0.0f64;
        for (uptr i = 0; i < n; ++i) d = d + ((volatile f64 *)&f64s[0])[i] * ((volatile f64 *)&f64s[8])[i];
        if (dot(&f64s[0], &f64s[8], n) != d) return base + 24;
#endif
        // Searches: a key in the data, one past it, and a bound.
        if (n != 0) {
            const uptr at = n / 2;
            if (find8(&data8[0], n, data8[at]) > at || data8[find8(&data8[0], n, data8[at])] != data8[at]) return base + 25;
            if (find16(&data16[0], n, data16[at]) > at || data16[find16(&data16[0], n, data16[at])] != data16[at]) return base + 26;
            if (find32(&data32[0], n, data32[at]) > at || data32[find32(&data32[0], n, data32[at])] != data32[at]) return base + 27;
        }
        if (find32(&data32[0], n, 0x55555555u32) != n) return base + 28;
        uptr bound = 0;
        while (bound < n && ((volatile u64 *)&data64[0])[bound] < 0xc000000000000000u64) bound = bound + 1;
        if (search64(&data64[0], n, 0xc000000000000000u64) != bound) return base + 29;
    }
    // Overlapping stores: the loop must store each element before it reads
    // the next.
    for (u32 i = 0u32; i < 40u32; ++i) out32[i] = i;
    scale32(&out32[0], &out32[1], 39, 1u32);
    u32 expected = 0u32;
    for (u32 i = 1u32; i < 40u32; ++i) {
        expected = expected * 3u32 + 1u32;
        if (out32[i] != expected) return 400;
    }
#if !defined(REASSOCIATE)
    // Straight-line floating expressions, against volatile lanes.
    f64 a[2];
    f32 b[4];
    f32 r32[4];
    a[0] = f64s[3];
    a[1] = f64s[9];
    for (u32 i = 0u32; i < 4u32; ++i) b[i] = f32s[5u32 * i + 1u32] + 3.0f32;
    slp64(&a[0], &outf[0]);
    slp32(&b[0], &r32[0]);
    const volatile f64 *va = &a[0];
    const volatile f32 *vb = &b[0];
    for (u32 i = 0u32; i < 2u32; ++i) {
        const f64 x = va[i];
        if (outf[i] != ((x * 2.0f64 + 1.0f64) * x - 3.0f64) * x) return 401 + (i32)i;
    }
    for (u32 i = 0u32; i < 4u32; ++i) {
        const f32 x = vb[i];
        if (r32[i] != ((x * 0.5f32 + 1.5f32) * x + 2.0f32) / x) return 403 + (i32)i;
    }
#endif
    return 0;
}
