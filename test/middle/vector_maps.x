// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 mix_bytes(u8 *d, const u8 *a, const u8 *b, i32 end) {
    i32 i;
    for (i = 3; i < end; ++i) d[i] = (u8)(a[i] ^ b[i]);
    return i;
}

[[noinline]] global u8 *guarded_copy(u8 *d, const u8 *s, i32 n) {
    if (n) {
        do *d++ = *s++; while (--n);
    }
    return d;
}

[[noinline]] global u8 *different_guard(u8 *d, const u8 *s, i32 n, bool enable) {
    if (enable) {
        do *d++ = *s++; while (--n);
    }
    return d;
}

[[noinline]] global void guarded_volatile(volatile u8 *d, const u8 *s, i32 n) {
    if (n) {
        do *d++ = *s++; while (--n);
    }
}

[[noinline]] global void products(u32 *d, const u32 *a, const u32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[i] * b[i] + 19u32;
}

[[noinline]] global void ordered(u8 *d, const u8 *a, u32 n) {
    for (u32 i = 0; i < n; ++i) {
        d[i] = 17;
        d[i] = (u8)(a[i] ^ 43);
    }
}

[[noinline]] global void volatile_map(volatile u8 *d, const u8 *a, u32 n) {
    for (u32 i = 0; i < n; ++i) d[i] = (u8)(a[i] ^ 65);
}

static u8 left[128], right[128], output[128];

[[noinline]] global void objects() {
    for (u32 i = 0; i < 128; ++i) output[i] = (u8)(left[i] ^ right[i]);
}

[[noinline]] global void too_short(u8 *d, const u8 *a, u32 n) {
    for (u32 i = 0; i < (n & 7u32); ++i) d[i] = (u8)(a[i] ^ 61);
}

[[noinline]] global u8 *expand_cursor(u8 *d, const u8 *a, i32 last) {
    for (; last >= 0; --last, ++a, d += 2) {
        d[0] = (u8)(*a ^ 61);
        d[1] = 255;
    }
    return d;
}

[[noinline]] global void take_channel(u8 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i, a += 3) d[i] = a[1];
}

[[noinline]] global void combine_bytes(u16 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i, ++d, a += 2)
        *d = (u16)((a[0] << 8) | a[1]);
}

[[noinline]] global void combine_halves(u32 *d, const u16 *a, uptr n) {
    for (uptr i = 0; i < n; ++i, ++d, a += 2)
        *d = (u32)a[0] | ((u32)a[1] << 16);
}

[[noinline]] global void repeat_byte(u16 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i, ++d, a += 2)
        *d = (u16)((a[0] << 8) | a[0]);
}

static i32 check_words() {
    u8 source[211];
    u16 words[106];
    u32 pairs[54];
    for (uptr i = 0; i < 211; ++i) source[i] = (u8)(173*i + 7);
    for (uptr n = 0; n <= 105; ++n) {
        words[n] = 73;
        combine_bytes(words, source+1, n);
        if (words[n] != 73) return 114;
        for (uptr i = 0; i < n; ++i)
            if (words[i] != source[2*i+1]*256 + source[2*i+2]) return 115;
        combine_halves(pairs, words, n/2);
        for (uptr i = 0; i < n/2; ++i)
            if (pairs[i] != (u32)words[2*i] + 65536u32*words[2*i+1]) return 116;
        repeat_byte(words, source, n);
        for (uptr i = 0; i < n; ++i)
            if (words[i] != source[2*i]*257) return 117;
    }
    return 0;
}

static i32 check_cursors() {
    u8 buf[420], channel[110];
    volatile u8 expected[420];
    for (i32 n = -2; n <= 100; ++n) {
        i32 count = n > 0 ? n : 0;
        for (i32 start = 0; start <= 210; start += 70) {
            for (i32 j = 0; j < 420; ++j) expected[j] = buf[j] = (u8)(j*31 + n);
            // The two streams can meet after several complete vectors.
            for (i32 j = 0; j < count; ++j) {
                expected[2*j] = (u8)(expected[start+j] ^ 61);
                expected[2*j+1] = 255;
            }
            if (expand_cursor(buf, buf+start, n-1) != buf+2*count) return 110;
            for (i32 j = 0; j < 420; ++j) if (buf[j] != expected[j]) return 111;
        }
        channel[count] = 99;
        take_channel(channel, buf, (uptr)count);
        if (channel[count] != 99) return 112;
        for (i32 j = 0; j < count; ++j) if (channel[j] != buf[3*j+1]) return 113;
    }
    return 0;
}

[[noinline]] global void short_countdown(u8 *d, const u8 *a, u32 n) {
    u32 left = 4u32 + (n & 3u32);
    while (left != 0) {
        *d = (u8)(*a ^ 61);
        ++a;
        ++d;
        --left;
    }
}

[[noinline]] global void one_group(u8 *restrict d, const u8 *a) {
    for (u32 i = 0; i < 16; ++i) d[i] = (u8)(a[i] ^ 45);
}

[[noinline]] global void three_groups(u32 *restrict d, const u32 *a) {
    for (u32 i = 0; i < 12; ++i) d[i] = a[i] + 1u32;
}

[[noinline]] global void checked_group(u8 *d, const u8 *a) {
    for (uptr i = 0; i < 16; ++i) d[i] = (u8)(a[i] ^ 45);
}

[[noinline]] global u8 *checked_end(u8 *d, const u8 *a) {
    for (uptr i = 0; i < 16; ++i) *d++ = (u8)(a[i] ^ 45);
    return d;
}

[[noinline]] global void cold_map(u32 *d, const u32 *a, uptr n, u32 bad) {
    if ($::expect(bad != 0, 0))
        for (uptr i = 0; i < n; ++i) d[i] = a[i] ^ 43u32;
}

[[noinline]] global void rare_map(u32 *d, const u32 *a, uptr n, u32 bad) {
    if (bad) [[unlikely]]
        for (uptr i = 0; i < n; ++i) d[i] = a[i] ^ 19u32;
}

[[noinline]] global void hot_map(u32 *d, const u32 *a, uptr n, u32 good) {
    if ($::expect(good != 0, 1))
        for (uptr i = 0; i < n; ++i) d[i] = a[i] ^ 17u32;
}

[[noinline]] global void promoted_left(u8 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u8)(a[i] << 1);
}

[[noinline]] global void promoted_word(u16 *d, const u16 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u16)((u32)a[i] << 13);
}

[[noinline]] global void promoted_right(u8 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u8)(((u32)a[i] + 256u32) >> 2);
}

[[noinline]] global void shift_lanes(u32 *d, const u32 *a, const u32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[i] << b[i];
}

[[noinline]] global u16 least(const u16 *a, uptr n, u16 seed) {
    for (uptr i = 0; i < n; ++i) seed = a[i] < seed ? a[i] : seed;
    return seed;
}

[[noinline]] global i32 greatest(const i32 *a, uptr n, i32 seed) {
    for (uptr i = 0; i < n; ++i) seed = seed < a[i] ? a[i] : seed;
    return seed;
}

[[noinline]] global i64 top_block(const i64 *a) {
    i64 m = a[0];
    for (uptr i = 0; i < 512; ++i) m = a[i] > m ? a[i] : m;
    return m;
}

[[noinline]] global i64 greatest64(const i64 *a, uptr n, i64 seed) {
    for (uptr i = 0; i < n; ++i) seed = seed > a[i] ? seed : a[i];
    return seed;
}

[[noinline]] global i32 conditional(const i32 *a, uptr n, i32 seed) {
    for (uptr i = 0; i < n; ++i)
        if (a[i] > 0) seed = (i32)((u32)seed + (u32)a[i]);
    return seed;
}

[[noinline]] global u32 masked_xor(const i32 *a, uptr n, u32 seed) {
    for (uptr i = 0; i < n; ++i) seed ^= a[i] > 1000 ? (u32)a[i] : 0u32;
    return seed;
}

[[noinline]] global u32 masked_and(const i32 *a, uptr n, u32 seed) {
    for (uptr i = 0; i < n; ++i) if (a[i] < -1) seed &= (u32)a[i];
    return seed;
}

[[noinline]] global u32 has_zero(const i32 *a, uptr n, u32 seed) {
    for (uptr i = 0; i < n; ++i) seed |= (u32)(a[i] == 0);
    return seed;
}

[[noinline]] global u32 parity(const i32 *a, uptr n, u32 seed) {
    for (uptr i = 0; i < n; ++i) seed ^= (u32)(a[i] < 0);
    return seed;
}

[[noinline]] global u32 wrapping(const u32 *a, uptr n, u32 seed) {
    for (uptr i = 0; i < n; ++i) seed += a[i];
    return seed;
}

[[noinline]] global u32 depends(const u32 *a, uptr n, u32 seed) {
    for (uptr i = 0; i < n; ++i) seed += a[i] ^ seed;
    return seed;
}

[[noinline]] global void limits(const i32 *a, uptr n, i32 *d, i32 lo, i32 hi) {
    for (uptr i = 0; i < n; ++i) {
        if (a[i] < lo) lo = a[i];
        if (a[i] > hi) hi = a[i];
    }
    d[0] = lo;
    d[1] = hi;
}

[[noinline]] global void moments(const u32 *a, uptr n, u32 *d, u32 s, u32 t) {
    for (uptr i = 0; i < n; ++i) {
        s += a[i];
        t += a[i] * a[i];
    }
    d[0] = s;
    d[1] = t;
}

[[noinline]] global void positive_stats(const i32 *a, uptr n, u32 *d) {
    i32 sum = -7;
    u32 count = 9;
    for (uptr i = 0; i < n; ++i) {
        if (a[i] > 0) {
            sum = (i32)((u32)sum + (u32)a[i]);
            ++count;
        }
    }
    d[0] = (u32)sum;
    d[1] = count;
}

[[noinline]] global void dependent_totals(const u32 *a, uptr n, u32 *d) {
    u32 sum = 0, total = 0;
    for (uptr i = 0; i < n; ++i) {
        sum += a[i];
        total += sum;
    }
    d[0] = sum;
    d[1] = total;
}

[[noinline]] global void keep_larger(i32 *d, const i32 *a, const i32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) if (a[i] > b[i]) d[i] = a[i];
}

[[noinline]] global void keep_negative(f64 *d, const f64 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) if (a[i] < 0.0) d[i] = a[i];
}

[[noinline]] global void conditional_read(i32 *d, const i32 *a, const i32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) if (a[i] > 0) d[i] = b[i];
}

[[noinline]] global void pixels(u8 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        d[3*i] = a[3*i+2];
        d[3*i+1] = a[3*i+1];
        d[3*i+2] = a[3*i];
    }
}

[[noinline]] global void colors(u8 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        d[4*i] = a[4*i+3];
        d[4*i+1] = a[4*i];
        d[4*i+2] = a[4*i+1];
        d[4*i+3] = a[4*i+2];
    }
}

[[noinline]] global void squared_axes(f32 *d, const f32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        d[2*i] = a[2*i] * a[2*i] + (f32)1;
        d[2*i+1] = a[2*i+1] * a[2*i+1] - (f32)2;
    }
}

[[noinline]] global void squared_length(f32 *d, const f32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i)
        d[i] = a[3*i]*a[3*i] + a[3*i+1]*a[3*i+1] + a[3*i+2]*a[3*i+2];
}

[[noinline]] global u32 every_second(const u32 *a, uptr n) {
    u32 sum = 7;
    for (uptr i = 0; i < n; ++i) sum += a[2*i];
    return sum;
}

[[noinline]] global void outer_pair(u32 *d, const u32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[3*i] - a[3*i+2];
}

[[noinline]] global void middle_pair(u32 *d, const u32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[4*i+1] + a[4*i+2];
}

[[noinline]] global void reverse_sequence(u32 *d, const u32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[n-1-i];
}

static i32 check_columns() {
    u32 src[399], result[256];
    volatile u32 expected[399];
    for (uptr i = 0; i < 399; ++i) src[i] = (u32)(i*i + 13*i + 1);
    u32 sum = 7;
    for (uptr n = 0; n <= 100; ++n) {
        if (every_second(src, n) != sum) return 200;
        sum += src[2*n];
        result[n] = 0;
        outer_pair(result, src, n);
        for (uptr j = 0; j < n; ++j)
            if (result[j] != src[3*j] - src[3*j+2]) return 201;
        middle_pair(result, src, n);
        for (uptr j = 0; j < n; ++j)
            if (result[j] != src[4*j+1] + src[4*j+2]) return 202;
        if (result[n]) return 203;
    }
    reverse_sequence(result, src, 256);
    for (i32 i = 0; i < 256; ++i) if (result[i] != src[255-i]) return 204;
    for (uptr i = 0; i < 399; ++i) expected[i] = src[i];
    for (uptr i = 0; i < 100; ++i) expected[86+i] = expected[4*i+1] + expected[4*i+2];
    middle_pair(src+86, src, 100);
    for (uptr i = 0; i < 399; ++i) if (src[i] != expected[i]) return 205;
    return 0;
}

[[noinline]] global void reverse_bytes(u8 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[n - 1 - i];
}

[[noinline]] global void reverse_fixed(u8 *d, const u8 *a) {
    for (uptr i = 0; i < 256; ++i) d[i] = a[255-i];
}

[[noinline]] global void join_bytes(u8 *d, const u8 *a, const u8 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        d[2*i] = a[i];
        d[2*i+1] = b[i];
    }
}

[[noinline]] global void split_bytes(u8 *d, u8 *e, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        d[i] = a[2*i];
        e[i] = a[2*i+1];
    }
}

[[noinline]] global void split_words(u16 *d, u16 *e, const u16 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        e[i] = a[2*i+1];
        d[i] = a[2*i];
    }
}

[[noinline]] global void split_triples(u32 *d, u32 *e, const u32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        u32 x = a[3*i], y = a[3*i+1], z = a[3*i+2];
        d[i] = x + z;
        e[i] = y - x;
    }
}

[[noinline]] global void complex_pairs(f32 *d, const f32 *a, const f32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        f32 r = a[2*i]*b[2*i] - a[2*i+1]*b[2*i+1];
        f32 m = a[2*i]*b[2*i+1] + a[2*i+1]*b[2*i];
        d[2*i] = r;
        d[2*i+1] = m;
    }
}

[[noinline]] global void part(u8 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        d[3*i] = a[3*i+2];
        d[3*i+2] = a[3*i];
    }
}

[[noinline]] global u8 steps(u8 *d, const u8 *a, uptr n, u8 x, u8 step) {
    for (uptr i = 0; i < n; ++i) {
        d[i] = (u8)(a[i]+x);
        x = (u8)(x+step);
    }
    return x;
}

[[noinline]] global u8 mod_sum(const u8 *a, uptr n, u8 seed) {
    for (uptr i = 0; i < n; ++i) seed = (u8)(seed + a[i]);
    return seed;
}

[[noinline]] global u32 promoted_sum(const u16 *a, uptr n, u16 start) {
    u32 s = start;
    for (uptr i = 0; i < n; ++i) s = (u16)(s + a[i]);
    return s;
}

[[noinline]] global u8 least_byte(const u8 *a, uptr n, u8 m) {
    for (uptr i = 0; i < n; ++i) if (a[i] < m) m = a[i];
    return m;
}

[[noinline]] global u32 largest_half(const u16 *a, uptr n, u16 start) {
    u32 m = start;
    for (uptr i = 0; i < n; ++i) if (a[i] > m) m = a[i];
    return m;
}

[[noinline]] global u32 wide_seed(const u8 *a, uptr n, u32 m) {
    for (uptr i = 0; i < n; ++i) if (a[i] > m) m = a[i];
    return m;
}

static i32 check_promotions() {
    u8 a[201], d[201];
    u16 b[201];
    u8 low = 241, sum = 253;
    u16 high = 3, total = 65530;
    for (uptr i = 0; i <= 200; ++i) {
        a[i] = (u8)(241*i+180);
        b[i] = (u16)(49993*i+5);
    }
    for (uptr n = 0; n <= 200; ++n) {
        if (steps(d, a, n, 83, 219) != (u8)(83+219*n)) return 117;
        for (uptr i = 0; i < n; ++i)
            if (d[i] != (u8)(a[i]+83+219*i)) return 118;
        if (mod_sum(a, n, 253) != sum || promoted_sum(b, n, 65530) != total) return 119;
        if (least_byte(a, n, 241) != low || largest_half(b, n, 3) != high) return 120;
        if (wide_seed(a, n, 512) != 512) return 121;
        sum = (u8)(sum+a[n]);
        total = (u16)(total+b[n]);
        if (a[n]<low) low = a[n];
        if (b[n]>high) high = b[n];
    }
    return 0;
}

static i32 check_records() {
    f32 x[604], y[604];
    u8 a[805], d[805], e[201], g[201];
    u16 words[402], low[201], high[201];
    u32 triples[600], sums[200], differences[200];
    for (uptr i = 0; i < 805; ++i) {
        if (i < 604) x[i] = (f32)(i % 97);
        if (i < 600) triples[i] = (u32)(i * i + 17);
        a[i] = (u8)(i * 51 + 11);
        if (i < 402) words[i] = (u16)(i * 53177 + 31);
    }
    reverse_fixed(d, a);
    for (uptr i = 0; i < 256; ++i) if (d[i] != a[255-i]) return 118;
    for (uptr n = 0; n <= 200; ++n) {
        reverse_bytes(d, a, n);
        for (uptr i = 0; i < n; ++i) if (d[i] != a[n-1-i]) return 117;
        split_bytes(e, g, a, n);
        for (uptr i = 0; i < n; ++i) if (e[i] != a[2*i] || g[i] != a[2*i+1]) return 118;
        join_bytes(d, e, g, n);
        for (uptr i = 0; i < 2*n; ++i) if (d[i] != a[i]) return 119;
        split_words(low, high, words, n);
        for (uptr i = 0; i < n; ++i) if (low[i] != words[2*i] || high[i] != words[2*i+1]) return 120;
        split_triples(sums, differences, triples, n);
        for (uptr i = 0; i < n; ++i)
            if (sums[i] != triples[3*i] + triples[3*i+2] ||
                differences[i] != triples[3*i+1] - triples[3*i]) return 127;
        complex_pairs(y, x, x+1, n);
        for (uptr i = 0; i < n; ++i)
            if (y[2*i] != x[2*i]*x[2*i+1]-x[2*i+1]*x[2*i+2] ||
                y[2*i+1] != x[2*i]*x[2*i+2]+x[2*i+1]*x[2*i+1]) return 121;
        d[3*n] = 50;
        pixels(d, a, n);
        if (d[3*n] != 50) return 111;
        for (uptr i = 0; i < n; ++i)
            for (uptr j = 0; j < 3; ++j) if (d[3*i+j] != a[3*i+2-j]) return 112;
        colors(d, a, n);
        for (uptr i = 0; i < n; ++i)
            for (uptr j = 0; j < 4; ++j) if (d[4*i+j] != a[4*i+((j+3)%4)]) return 113;
        squared_axes(y, x, n);
        for (uptr i = 0; i < n; ++i)
            if (y[2*i] != x[2*i]*x[2*i]+(f32)1 || y[2*i+1] != x[2*i+1]*x[2*i+1]-(f32)2) return 114;
        squared_length(y, x, n);
        for (uptr i = 0; i < n; ++i)
            if (y[i] != x[3*i]*x[3*i]+x[3*i+1]*x[3*i+1]+x[3*i+2]*x[3*i+2]) return 115;
    }
    // The two destinations overlap in either order. In the second
    // call an even element overwrites the preceding odd one.
    split_bytes(d+1, d, a, 130);
    for (uptr i = 0; i < 130; ++i) if (d[i] != a[2*i+1]) return 122;
    split_bytes(d, d+1, a, 130);
    for (uptr i = 0; i < 130; ++i) if (d[i] != a[2*i]) return 123;
    // The first store changes the last load when both bases coincide.
    pixels(a, a, 200);
    for (uptr i = 0; i < 200; ++i) if (a[3*i] != a[3*i+2]) return 116;
    return 0;
}

// Sibling loops share the analysis, even when the next preheader
// receives an extra incoming edge or reads a previous scalar exit.
[[noinline]] global u32 siblings(u32 *d, u32 *a, const u32 *b, uptr n) {
    for (uptr i = 0; i < 128; ++i) a[i] = b[i] ^ 17;
    u32 sum = 41;
    for (uptr i = 0; i < n; ++i) sum += a[i];
    for (uptr i = 0; i < n; ++i) d[i] = b[i] ^ sum;
    u32 x = 0;
    for (uptr i = 0; i < n; ++i) x ^= d[i];
    return x;
}

static i32 check_guarded() {
    u32 src[128], dst[128], tmp[128];
    for (uptr i = 0; i < 128; ++i) src[i] = (u32)i * 817;
    for (uptr n = 0; n <= 128; ++n) {
        u32 sum = 41, x = 0;
        for (uptr i = 0; i < n; ++i) sum += src[i] ^ 17;
        for (uptr i = 0; i < n; ++i) x ^= src[i] ^ sum;
        if (siblings(dst, tmp, src, n) != x) return 122;
        for (uptr i = 0; i < n; ++i) if (dst[i] != (src[i] ^ sum)) return 123;
    }
    i32 a[201], b[201], d[201];
    f64 input[201], output[201];
    for (uptr i = 0; i <= 200; ++i) {
        a[i] = (i32)(i % 13) - 6;
        b[i] = (i32)(i % 7) - 3;
        d[i] = 60;
        input[i] = (f64)a[i];
        output[i] = 61.0;
    }
    for (uptr n = 0; n <= 200; ++n) {
        keep_larger(d, a, b, n);
        keep_negative(output, input, n);
        for (uptr i = 0; i <= n; ++i) {
            if (d[i] != (i < n && a[i] > b[i] ? a[i] : 60)) return 108;
            if (output[i] != (i < n && a[i] < 0 ? input[i] : 61.0)) return 109;
        }
    }
    keep_larger((i32*)0, a, a, 200);
    conditional_read(d, b, a, 200);
    for (uptr i = 0; i < 200; ++i) {
        if (d[i] != (b[i] > 0 || a[i] > b[i] ? a[i] : 60)) return 110;
    }
    return 0;
}

static i32 check_joint_folds() {
    i32 a[201], bounds[2];
    u32 b[201], d[2];
    for (u32 i = 0; i <= 200; ++i) {
        a[i] = i == 63 ? (i32)0x80000000u32 : i == 95 ? 2147483647 : (i32)(i * 192639019u32);
        b[i] = (u32)a[i] ^ 0xf00fd00du32;
    }
    i32 lo = 100, hi = -80;
    u32 s = 0, p = 0, squares = 12, pos = (u32)-7, count = 9;
    for (uptr n = 0; n <= 200; ++n) {
        limits(a, n, bounds, 100, -80);
        if (bounds[0] != lo || bounds[1] != hi) return 104;
        moments(b, n, d, 11, 12);
        if (d[0] != s + 11u32 || d[1] != squares) return 105;
        positive_stats(a, n, d);
        if (d[0] != pos || d[1] != count) return 106;
        dependent_totals(b, n, d);
        if (d[0] != s || d[1] != p) return 107;
        if (a[n] < lo) lo = a[n];
        if (a[n] > hi) hi = a[n];
        s += b[n];
        p += s;
        squares += b[n] * b[n];
        if (a[n] > 0) {
            pos += (u32)a[n];
            ++count;
        }
    }
    return 0;
}

static i32 check_reductions() {
    u16 x[201];
    i32 y[201];
    i64 z[512];
    u32 w[201];
    for (u32 i = 0; i < 201; ++i) {
        x[i] = (u16)(65490u32 - i * 321u32);
        y[i] = i == 117 ? 0 : (i32)(i * 29495371u32 + 17719u32);
        z[i] = (i64)y[i] * 4294967296i64 + (i64)i;
        w[i] = 0xfffffffeu32 - i * 1945u32;
    }
    u16 lo = 61234;
    i32 hi = -3;
    i64 wide = -17;
    u32 either = 3, both = 0xaaaaaaaau32, odd = 0xaaaabbbbu32;
    u32 sum = 5, pos = 0x7fffffff, zero = 4, dep = 917;
    for (uptr n = 0; n <= 200; ++n) {
        if (least(x, n, 61234) != lo || greatest(y, n, -3) != hi) return 41;
        if (greatest64(z, n, -17) != wide) return 42;
        if ((u32)conditional(y, n, 0x7fffffff) != pos || wrapping(w, n, 5) != sum) return 43;
        if (parity(y, n, 0xaaaabbbbu32) != odd) return 126;
        odd ^= (u32)(y[n] < 0);
        if (has_zero(y, n, 4) != zero || depends(w, n, 917) != dep) return 44;
        if (masked_xor(y, n, 3) != either || masked_and(y, n, 0xaaaaaaaau32) != both) return 103;
        if (y[n] > 1000) either ^= (u32)y[n];
        if (y[n] < -1) both &= (u32)y[n];
        if (x[n] < lo) lo = x[n];
        if (y[n] > hi) hi = y[n];
        if (z[n] > wide) wide = z[n];
        sum += w[n];
        if (y[n] > 0) pos += (u32)y[n];
        if (y[n] == 0) zero = 5;
        dep += w[n] ^ dep;
    }
    for (u32 i = 201; i < 512; ++i) z[i] = -(i64)i;
    z[377] = 0x7fffffffffffffffi64;
    if (top_block(z) != z[377]) return 125;
    return 0;
}

[[noinline]] global void rounded(u8 *d, const u8 *a, const u8 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u8)(((u32)a[i] + (u32)b[i] + 1) >> 1);
}

[[noinline]] global void floor_mean(u8 *d, const u8 *a, const u8 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u8)(((u32)a[i] + (u32)b[i]) >> 1);
}

[[noinline]] global void saturate(u8 *d, const u8 *a, const u8 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        u32 sum = (u32)b[i] + (u32)a[i];
        d[i] = (u8)(sum > 255 ? 255 : sum);
    }
}

[[noinline]] global void short_cap(u8 *d, const u8 *a, const u8 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        u32 sum = (u32)b[i] + (u32)a[i];
        d[i] = (u8)(sum > 254 ? 254 : sum);
    }
}

[[noinline]] global void distance_bytes(u8 *d, const u8 *a, const u8 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        i32 delta = (i32)b[i] - (i32)a[i];
        d[i] = (u8)(delta >= 0 ? delta : -delta);
    }
}

[[noinline]] global void distance_words(u16 *d, const i16 *a, const i16 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        i32 delta = (i32)a[i] - (i32)b[i];
        d[i] = (u16)(delta < 0 ? -delta : delta);
    }
}

[[noinline]] global void distance_block(u16 *restrict d, const i16 *a, const i16 *b) {
    for (uptr i = 0; i < 128; ++i) {
        i32 delta = (i32)a[i] - (i32)b[i];
        d[i] = (u16)(delta < 0 ? -delta : delta);
    }
}

[[noinline]] global void magnitude_words(u16 *d, const i16 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        i32 v = (i32)a[i];
        d[i] = (u16)(v < 0 ? -v : v);
    }
}

static i32 check_idioms() {
    u8 a[257], b[257], avg[257], down[257], sum[257], cap254[257];
    for (u32 j = 0; j < 256; ++j) {
        for (u32 i = 0; i <= 256; ++i) {
            a[i] = (u8)i;
            b[i] = (u8)j;
        }
        rounded(avg, a, b, 257);
        floor_mean(down, a, b, 257);
        saturate(sum, a, b, 257);
        short_cap(cap254, a, b, 257);
        distance_bytes(b, a, b, 257);
        for (u32 i = 0; i <= 256; ++i) {
            i32 d = (i32)j - (i32)a[i];
            if (b[i] != (u8)(d < 0 ? -d : d)) return 39;
            u32 v = (i & 255u32) + j;
            if (avg[i] != (v+1)/2 || down[i] != v/2) return 35;
            if (sum[i] != (v > 255 ? 255 : v) || cap254[i] != (v > 254 ? 254 : v)) return 36;
        }
    }
    i16 x[131], y[131];
    u16 delta[131], mag[131];
    for (u32 i = 0; i < 131; ++i) {
        x[i] = (i16)(i * 31337u32);
        y[i] = (i16)(i * 7919u32);
    }
    x[0] = y[1] = -32768;
    x[1] = y[0] = 32767;
    distance_words(delta, x, y, 131);
    distance_block(mag, x, y);
    for (u32 i = 0; i < 128; ++i) if (mag[i] != delta[i]) return 124;
    magnitude_words(mag, x, 131);
    for (u32 i = 0; i < 131; ++i) {
        i32 z = (i32)x[i] - (i32)y[i];
        if (delta[i] != (u16)(z < 0 ? -z : z)) return 37;
        if (mag[i] != (u16)(x[i] < 0 ? -(i32)x[i] : x[i])) return 38;
    }
    return 0;
}

[[noinline]] global f32 largest(const f32 *a, uptr n, f32 seed) {
    for (uptr i = 0; i < n; ++i) seed = a[i] > seed ? a[i] : seed;
    return seed;
}

[[noinline]] global f32 accumulate(const f32 *a, uptr n, f32 seed) {
    for (uptr i = 0; i < n; ++i) seed += a[i];
    return seed;
}

[[noinline]] global f64 fold_products(const f64 *a, const f64 *b, uptr n, f64 seed) {
    for (uptr i = 0; i < n; ++i) seed = a[i] * b[i] + seed;
    return seed;
}

static i32 check_folds() {
    f32 v[201];
    f64 a[201], b[201];
    for (u32 i = 0; i < 201; ++i) {
        v[i] = i % 3 == 0 ? 1.0e20f32 : i % 3 == 1 ? 3.0f32 : -1.0e20f32;
        a[i] = (f64)v[i];
        b[i] = 0.5;
    }
    f32 sum = 19.0f32, high = -7.0f32;
    f64 dot = 5.0;
    for (uptr n = 0; n <= 200; ++n) {
        if (accumulate(v, n, 19.0f32) != sum) return 47;
        if (fold_products(a, b, n, 5.0) != dot) return 48;
        if (largest(v, n, -7.0f32) != high) return 49;
        sum += v[n];
        dot = a[n] * b[n] + dot;
        if (v[n] > high) high = v[n];
    }
    return 0;
}

[[noinline]] global u32 affine_sum(const u32 *a, u32 n, u32 x, u32 stride) {
    u32 s = 7;
    for (u32 i = 3; i < n; ++i) {
        s += a[i] ^ x;
        x += stride;
    }
    return s ^ x;
}

[[noinline]] global u32 scaled_sum(const u32 *a, u32 n, u32 scale) {
    u32 s = 9;
    for (u32 i = 3; i < n; ++i) s ^= a[i] + scale*i;
    return s;
}

[[noinline]] global u32 indirect_sum(const u32 *a, u32 n, u32 skip) {
    u32 s = 1, j = 2;
    for (u32 i = 0; i < n; ++i) {
        s += a[j];
        j += skip;
    }
    return s;
}

[[noinline]] global void profiled(u8 *restrict d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i)
        d[i] = (u8)(a[i] ^ 45);
}

[[noinline]] global u32 twelve_words(const u32 *a) {
    u32 s = 7;
    for (uptr i = 0; i < 12; ++i) s += a[i];
    return s;
}

[[noinline]] global void larger(u16 *d, const u8 *a, const u8 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u16)((u32)a[i]*(u32)b[i]);
}

[[noinline]] global void signed_pairs(i16 *restrict d, const i8 *a, const i8 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (i16)(a[i]*b[i]);
}

[[noinline]] global i64 extended_sum(const i32 *a, uptr n, i64 start) {
    for (uptr i = 0; i < n; ++i) start += (i64)a[i];
    return start;
}

[[noinline]] global u64 positive_sum(const u32 *a, uptr n, u64 start) {
    for (uptr i = 0; i < n; ++i) start += (u64)a[i];
    return start;
}

static i32 check_wide() {
    u8 a[201], b[201];
    u16 d[201];
    i16 e[201];
    i32 w[201];
    for (u32 i = 0; i < 201; ++i) {
        a[i] = (u8)(i*39u32 + 255u32);
        b[i] = (u8)(i*73u32 + 127u32);
        w[i] = (i32)(0x80000000u32 + i*313337991u32);
    }
    volatile i64 total = -737;
    volatile u64 positive = 0xffffffffffffffffu64;
    for (uptr n = 0; n <= 200; ++n) {
        if (extended_sum(w, n, -737) != total) return 65;
        if (positive_sum((const u32 *)w, n, 0xffffffffffffffffu64) != positive) return 66;
        total += w[n];
        positive += (u32)w[n];
        d[n] = 127;
        e[n] = -1;
        larger(d, a, b, n);
        signed_pairs(e, (const i8 *)a, (const i8 *)b, n);
        if (d[n] != 127 || e[n] != -1) return 67;
        for (uptr i = 0; i < n; ++i) {
            if (d[i] != a[i]*b[i]) return 68;
            if (e[i] != (i8)a[i]*(i8)b[i]) return 69;
        }
    }
    // Different strides collide only after several complete groups.
    volatile u16 expected[201];
    for (u32 i = 0; i < 201; ++i) expected[i] = d[i] = (u16)(i*715u32);
    for (u32 i = 0; i < 160; ++i)
        expected[i] = (u16)(((volatile u8 *)expected)[79+i]*b[i]);
    larger(d, (const u8 *)d+79, b, 160);
    for (u32 i = 0; i < 201; ++i) if (d[i] != expected[i]) return 70;
    return 0;
}

[[noinline]] global void fractional(i16 *d, const i16 *a, const i16 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (i16)(((i32)a[i]*(i32)b[i]) >> 15);
}

[[noinline]] global void other_scale(i16 *d, const i16 *a, const i16 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (i16)(((i32)a[i]*(i32)b[i]) >> 14);
}

static i32 check_fractional() {
    i16 a[201], b[201], d[201];
    for (i32 i = 0; i <= 200; ++i) {
        a[i] = (i16)(i*9571 - 32768);
        b[i] = (i16)(i*11113 - 32768);
    }
    for (i32 n = 0; n <= 200; ++n) {
        d[n] = 122;
        fractional(d, a, b, (uptr)n);
        if (d[n] != 122) return 71;
        for (i32 i = 0; i < n; ++i) {
            volatile i32 p = a[i]*b[i];
            if (d[i] != (i16)(p >> 15)) return 72;
        }
    }
    return 0;
}

[[noinline]] global u32 sum_bytes(const u8 *a, uptr n, u32 s) {
    for (uptr i = 0; i < n; ++i) s += a[i];
    return s;
}

[[noinline]] global u32 sum_distances(const u8 *a, const u8 *b, uptr n, u32 s) {
    for (uptr i = 0; i < n; ++i) {
        i32 v = (i32)b[i] - (i32)a[i];
        s += (u32)(v < 0 ? -v : v);
    }
    return s;
}

[[noinline]] global u32 matches(const u8 *a, const u8 *b, uptr n, u32 s) {
    for (uptr i = 0; i < n; ++i) s += (u32)(a[i] == b[i]);
    return s;
}

[[noinline]] global u32 signed_dot(const i16 *a, const i16 *b, uptr n, u32 s) {
    for (uptr i = 0; i < n; ++i) s += (u32)((i32)a[i] * (i32)b[i]);
    return s;
}

[[noinline]] global u32 unsigned_dot(const u16 *a, const u16 *b, uptr n, u32 s) {
    for (uptr i = 0; i < n; ++i) s += (u32)a[i] * (u32)b[i];
    return s;
}

static i32 check_partials() {
    u8 a[201], b[201];
    i16 x[201], y[201];
    for (u32 i = 0; i <= 200; ++i) {
        a[i] = (u8)(255u32 - i);
        b[i] = (i%3u32 == 1u32) ? a[i] : (u8)(i*77u32);
        x[i] = (i < 65u32) ? -32768 : (i16)(i*2347u32);
        y[i] = (i < 65u32) ? -32768 : (i16)(i*3577u32);
    }
    u32 seed = 0xfffffffdu32;
    volatile u32 sum = seed, sad = seed, eq = seed, dot = seed, udot = seed;
    for (uptr n = 0; n <= 200; ++n) {
        if (sum_bytes(a, n, seed) != sum) return 73;
        if (sum_distances(a, b, n, seed) != sad) return 74;
        if (matches(a, b, n, seed) != eq) return 75;
        if (signed_dot(x, y, n, seed) != dot) return 76;
        if (unsigned_dot((const u16 *)x, (const u16 *)y, n, seed) != udot) return 77;
        sum += a[n];
        i32 v = a[n] - b[n];
        sad += (u32)(v < 0 ? -v : v);
        eq += (u32)(a[n] == b[n]);
        dot += (u32)(x[n]*y[n]);
        udot += (u32)(u16)x[n]*(u32)(u16)y[n];
    }
    static u8 hi[32777], lo[32777];
    for (u32 i = 0; i < 32777; ++i) hi[i] = 255;
    if (sum_distances(hi, lo, 32777, seed) != seed + 32777u32*255u32) return 78;
    if (matches(hi, hi, 32777, seed) != seed + 32777u32) return 79;
    return 0;
}

[[noinline]] global u64 long_products(const u32 *a, const u32 *b, uptr n, u64 s) {
    for (uptr i = 0; i < n; ++i) s += (u64)a[i] * (u64)b[i];
    return s;
}

[[noinline]] global void wide_map(u64 *restrict d, const u32 *a, const u32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u64)a[i] * (u64)b[i];
}

[[noinline]] global void signed_wide_map(i64 *restrict d, const i32 *a, const i32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (i64)a[i] * (i64)b[i];
}

[[noinline]] global void mixed_wide_map(i64 *restrict d, const i32 *a, const u32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (i64)a[i] * (i64)b[i];
}

[[noinline]] global u32 shared_input(const u16 *a, const u16 *b, uptr n, u32 s) {
    for (uptr i = 0; i < n; ++i) {
        u32 term = a[i];
        s ^= term * (u32)b[i] + term;
    }
    return s;
}

static i32 check_products() {
    u32 a[201], b[201];
    i32 c[201], d[201];
    u64 u[201];
    i64 s[201], t[201];
    u16 x[201], y[201];
    for (u32 i = 0; i <= 200; ++i) {
        a[i] = 0xffffffffu32 - i*46684119u32;
        b[i] = 0xffffffffu32 - i*24171717u32;
        c[i] = i == 1 ? (i32)0x80000000u32 : (i32)a[i];
        d[i] = i == 1 ? (i32)0x80000000u32 : (i32)b[i];
        x[i] = (u16)a[i];
        y[i] = (u16)b[i];
    }
    volatile u64 wide = 3;
    volatile u32 shared = 17;
    for (uptr n = 0; n <= 200; ++n) {
        u[n] = 55;
        s[n] = 66;
        t[n] = 77;
        wide_map(u, a, b, n);
        signed_wide_map(s, c, d, n);
        mixed_wide_map(t, c, b, n);
        if (u[n] != 55 || s[n] != 66 || t[n] != 77) return 101;
        for (uptr i = 0; i < n; ++i) {
            if (u[i] != (u64)a[i] * (u64)b[i] || s[i] != (i64)c[i] * (i64)d[i] ||
                t[i] != (i64)c[i] * (i64)b[i]) return 102;
        }
        if (long_products(a, b, n, 3) != wide) return 82;
        if (shared_input(x, y, n, 17) != shared) return 83;
        wide += (u64)a[n] * (u64)b[n];
        shared ^= (u32)x[n] * (u32)y[n] + (u32)x[n];
    }
    return 0;
}

[[noinline]] global u16 peak(const u16 *a, uptr n, u16 seed) {
    for (uptr i = 0; i < n; ++i) seed = a[i] > seed ? a[i] : seed;
    return seed;
}

[[noinline]] global u16 keep_lane(const u16 *a) {
    u16 s = a[0];
    for (uptr i = 1; i < 64; ++i) s = s < a[i] ? a[i] : s;
    return s ^ a[31];
}

// Early returns are no evidence that the loop after them is rare. An
// explicit expectation is.
#define PROBE_FLAG(k) if (flags[k]) return (k) + 1;
#define PROBE_FLAGS(k) PROBE_FLAG(k) PROBE_FLAG(k+1) PROBE_FLAG(k+2) PROBE_FLAG(k+3)
[[noinline]] global u32 tiles(u32 *d, const u32 *a, const volatile u32 *flags, u32 n) {
    if (flags[0]) return 1;
    PROBE_FLAGS(1)
    PROBE_FLAGS(5)
    PROBE_FLAGS(9)
    PROBE_FLAGS(13)
    PROBE_FLAGS(17)
    PROBE_FLAGS(21)
    PROBE_FLAGS(25)
    for (u32 r = 0; r < n; ++r) {
        for (u32 i = 0; i < 32; ++i) d[i] ^= a[i];
        d += 32;
    }
    return 0;
}

[[noinline]] global u32 rare_tiles(u32 *d, const u32 *a, const volatile u32 *flags, u32 n) {
    if ($::expect(flags[0] != 0, 1)) return 1;
    PROBE_FLAGS(1)
    PROBE_FLAGS(5)
    PROBE_FLAGS(9)
    PROBE_FLAGS(13)
    PROBE_FLAGS(17)
    PROBE_FLAGS(21)
    PROBE_FLAGS(25)
    for (u32 r = 0; r < n; ++r) {
        for (u32 i = 0; i < 32; ++i) d[i] ^= a[i];
        d += 32;
    }
    return 0;
}
#undef PROBE_FLAGS
#undef PROBE_FLAG

[[noinline]] global void bounded(u8 *restrict d, const u8 *a, u32 n) {
    for (u32 i = 0; i < 16u32 + (n & 15u32); ++i) d[i] = (u8)(a[i] ^ 45);
}

[[noinline]] global void may_wrap(u8 *restrict d, const u8 *a, u32 n) {
    for (u32 i = 0; i < n + 32u32; ++i) d[i] = (u8)(a[i] ^ 61);
}

[[noinline]] global void distinct(u32 *restrict d, const u32 *a, const u32 *b) {
    for (uptr i = 0; i < 128; ++i) d[i] = a[i] ^ b[i];
}

[[noinline]] global u32 *copy_end(u32 *d, const u32 *a, const u32 *end) {
    while (a != end) { *d = *a; ++d; ++a; }
    return d;
}

[[noinline]] global u32 *count_down(u32 *d, const u32 *a, u32 n) {
    while (n != 0) { *d = *a + 3u32; ++d; ++a; --n; }
    return d;
}

[[noinline]] global uptr two_indices(u32 *d, const u32 *a, uptr n) {
    uptr j = 0;
    for (uptr i = 3; i < n; ++i, ++j) d[j] = a[i] ^ 17u32;
    return j;
}

[[noinline]] global void same_root(u32 *restrict d) {
    u32 *dest = d + 1;
    for (uptr i = 0; i < 128; ++i) dest[i] = d[i] + 1u32;
}

[[noinline]] global void stencil(f32 *d, const f32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i)
        d[i] = (f32)0.25 * a[i] + (f32)0.5 * a[i+1] + (f32)0.25 * a[i+2];
}

[[noinline]] global void condition(i32 *d, const i32 *a, const i32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[i] > b[i] ? a[i] : 7;
}

[[noinline]] global void index_choice(u32 *d, const u32 *a, u32 n, u32 cutoff) {
    for (u32 i = 3; i < n; ++i) d[i] = a[i] < cutoff ? i : a[i];
}

[[noinline]] global void index_mask(u32 *d, u32 cutoff) {
    for (u32 i = 0; i < 101; ++i) d[i] = i < cutoff ? ~i : 3u32 * i;
}

[[noinline]] global void ordered_min(f32 *d, const f32 *a, const f32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[i] < b[i] ? a[i] : b[i];
}

union repr { f32 f; u32 bits; };
static u32 raw(f32 x) { union repr a; a.f = x; return a.bits; }
static f32 as_float(u32 x) { union repr a; a.bits = x; return a.f; }

typedef f32 ByteAligned [[aligned(1)]];

[[noinline]] global void cap(ByteAligned *d, const ByteAligned *a, u32 n) {
    for (u32 i = 0; i < n; ++i) d[i] = a[i] > (f32)0.375 ? (f32)0.375 : a[i];
}

[[noinline]] global void replace_negative(i32 *d, const i32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        i32 v = a[i];
        if (v < 0) v = 7;
        d[i] = v;
    }
}

// The starts of stepped lanes, at each width.
[[noinline]] global void scaled_bytes(u8 *restrict d, u32 n, u32 start, u32 step) {
    for (u32 i = 0; i < n; ++i) d[i] = (u8)(step * i + start);
}

[[noinline]] global void stepped_words(u32 *restrict d, u32 n, u32 start, u32 step) {
    u32 x = start;
    for (u32 i = 0; i < n; ++i) {
        d[i] = x;
        x += step;
    }
}

[[noinline]] global void fixed_steps(u16 *restrict d, u32 n, u32 start) {
    for (u32 i = 0; i < n; ++i) d[i] = (u16)(1300u32 * i + start);
}

[[noinline]] global void scaled_wide(u64 *restrict d, uptr n, u64 start, u64 step) {
    for (uptr i = 0; i < n; ++i) d[i] = step * (u64)i + start;
}

static i32 check_steps() {
    u8 bytes[201];
    u16 words[201];
    u32 dwords[201];
    u64 wide[201];
    for (u32 n = 0; n <= 200; ++n) {
        const u32 start = n * 23421u32, step = n * 77773u32 + 5u32;
        for (u32 i = 0; i <= 200; ++i) {
            bytes[i] = 99;
            words[i] = 99;
            wide[i] = 99;
        }
        volatile u32 x = start;
        scaled_bytes(bytes, n, start, step);
        fixed_steps(words, n, start);
        scaled_wide(wide, n, start, (u64)step << 30);
        for (u32 i = 0; i < n; ++i) {
            if (bytes[i] != (u8)x) return 90;
            if (words[i] != (u16)(1300u32 * i + start)) return 91;
            if (wide[i] != (u64)start + (u64)i * ((u64)step << 30)) return 92;
            x += step;
        }
        if (bytes[n] != 99 || words[n] != 99 || wide[n] != 99) return 93;
        x = start;
        stepped_words(dwords, n, start, step);
        for (u32 i = 0; i < n; ++i) {
            if (dwords[i] != x) return 94;
            x += step;
        }
    }
    return 0;
}

// The value of an enclosing loop is an invariant of the inner one.
[[noinline]] global u64 outer_value(const u64 *a, uptr n, u64 rounds) {
    u64 sum = 0;
    for (u64 r = 0; r < rounds; ++r) {
        for (uptr i = 0; i < n; ++i) {
            const u64 v = a[i] + r;
            sum += v < 0x8000000000000000u64 ? v * 5u64 : v ^ 0x9e3779b97f4a7c15u64;
        }
    }
    return sum;
}

[[noinline]] global void clamp_wide(u64 *restrict d, const u64 *a, u64 low, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        u64 v = a[i];
        if (v < low) v = low;
        if (v > 0xbfffffffffffffffu64) v = 0xbfffffffffffffffu64;
        d[i] = v;
    }
}

// The counter of the outer loop shares a constant with a lane number.
[[noinline]] global u32 keyed_rows(const u32 *a, uptr rows, u32 key) {
    u32 sum = key;
    for (uptr r = 0; r < rows; ++r)
        for (uptr i = 0; i < 32; ++i) sum += a[i] ^ (u32)r;
    return sum;
}

// Constants extend from the lanes of a promoted comparison too.
[[noinline]] global void bright(u8 *restrict d, const u8 *a, u8 x, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[i] < 200u8 ? (u8)(a[i] + x) : (u8)(a[i] ^ x);
}

[[noinline]] global void below(i16 *restrict d, const i16 *a, i16 x, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[i] > -7i16 ? (i16)(a[i] - x) : x;
}

// Extracting lanes must not disturb the other values of a known count.
[[noinline]] global u32 known_count(const u32 *a) {
    u32 x = 625175845u32, sum = 3133584888u32;
    for (u64 i = 0; i < 94; ++i) {
        sum += a[i] ^ x;
        x += 2931156861u32;
    }
    return sum;
}

static i32 check_orders() {
    u64 wide[131], clamped[131];
    u8 bytes[131], lit[131];
    i16 words[131], low[131];
    u32 dwords[94];
    for (u32 i = 0; i < 131; ++i) {
        const u64 x = (u64)i * 0x9e3779b97f4a7c15u64;
        wide[i] = i % 5u32 == 0 ? 0x7fffffffffffffffu64 + (u64)(i % 3u32) : x;
        bytes[i] = (u8)(i * 37u32);
        words[i] = (i16)((i32)(i % 40u32) - 26);
    }
    for (u32 i = 0; i < 94; ++i) dwords[i] = i * 827453u32 + 151u32;
    volatile u32 x = 625175845u32, known = 3133584888u32;
    for (u32 i = 0; i < 94; ++i) {
        known += dwords[i] ^ x;
        x += 2931156861u32;
    }
    if (known_count(dwords) != known) return 95;
    volatile u32 keyed = 77;
    for (u32 i = 0; i < 160; ++i) keyed += dwords[i % 32u32] ^ (i / 32u32);
    if (keyed_rows(dwords, 5, 77) != keyed) return 101;
    for (uptr n = 0; n <= 130; ++n) {
        volatile u64 sum = 0;
        for (u64 r = 0; r < 3; ++r)
            for (uptr i = 0; i < n; ++i) {
                const u64 v = wide[i] + r;
                if ((v >> 63) == 0) sum += v * 5u64;
                else sum += v ^ 0x9e3779b97f4a7c15u64;
            }
        if (outer_value(wide, n, 3) != sum) return 96;
        clamped[n] = 1;
        lit[n] = 1;
        low[n] = 1;
        const u64 floor = 0x4000000000000000u64 + (u64)n;
        clamp_wide(clamped, wide, floor, n);
        bright(lit, bytes, (u8)n, n);
        below(low, words, (i16)n, n);
        for (uptr i = 0; i < n; ++i) {
            const u64 high = 0xbfffffffffffffffu64;
            if (clamped[i] != (wide[i] < floor ? floor : wide[i] > high ? high : wide[i])) return 97;
            if (lit[i] != (u8)(bytes[i] < 200 ? bytes[i] + (u8)n : bytes[i] ^ (u8)n)) return 98;
            if (low[i] != (words[i] > -7 ? (i16)(words[i] - (i16)n) : (i16)n)) return 99;
        }
        if (clamped[n] != 1 || lit[n] != 1 || low[n] != 1) return 100;
    }
    return 0;
}

// Rows of two-dimensional arrays: a part of each subscript is fixed.
[[noinline]] global u32 sum_rows(const u32 *a, uptr rows, uptr width) {
    u32 sum = 0;
    for (uptr y = 0; y < rows; ++y)
        for (uptr x = 0; x < width; ++x) sum += a[y * width + x];
    return sum;
}

[[noinline]] global void blur_row(u16 *restrict d, const u16 *a, u32 y, u32 width) {
    for (u32 x = 1; x + 1u32 < width; ++x)
        d[y * width + x] = (u16)(a[(y - 1u32) * width + x] + a[y * width + x - 1u32] +
                                 a[y * width + x + 1u32]);
}

[[noinline]] global void move_window(u8 *d, i32 to, i32 from, i32 n) {
    for (i32 i = 0; i < n; ++i) d[to + i] = (u8)(d[from + i] ^ 0x5au8);
}

[[noinline]] global void add_row(f32 *d, uptr to, const f32 *a, uptr from, f32 k, uptr n) {
    for (uptr i = 0; i < n; ++i) d[to + i] += k * a[from + i];
}

static i32 check_rows() {
    u32 cells[256];
    u16 image[256], blurred[256];
    u8 bytes[256];
    volatile u8 wanted[256];
    f32 x[96], y[96];
    for (u32 i = 0; i < 256; ++i) {
        cells[i] = i * 827453u32 + 151u32;
        image[i] = (u16)(i * 911u32);
    }
    for (uptr width = 0; width < 64; ++width) {
        volatile u32 sum = 0;
        for (uptr i = 0; i < 4 * width; ++i) sum += cells[i];
        if (sum_rows(cells, 4, width) != sum) return 102;
        for (u32 i = 0; i < 256; ++i) blurred[i] = 7;
        const u32 w = (u32)width;
        blur_row(blurred, image, 2, w);
        for (u32 i = 0; i < 256; ++i) {
            const bool inner = i > 2u32 * w && i + 1u32 < 3u32 * w;
            const u16 want = inner ? (u16)(image[i - w] + image[i - 1u32] + image[i + 1u32]) : 7;
            if (blurred[i] != want) return 103;
        }
        for (i32 to = 60; to < 100; ++to) {
            for (u32 i = 0; i < 256; ++i) bytes[i] = wanted[i] = (u8)(i * 37u32);
            for (i32 i = 0; i < (i32)w; ++i) wanted[to + i] = (u8)(wanted[80 + i] ^ 0x5au8);
            move_window(bytes, to, 80, (i32)w);
            for (u32 i = 0; i < 256; ++i) if (bytes[i] != wanted[i]) return 104;
        }
    }
    for (uptr i = 0; i < 96; ++i) {
        x[i] = (f32)i;
        y[i] = (f32)(i * 3);
    }
    add_row(x, 5, y, 17, (f32)0.5, 70);
    for (uptr i = 0; i < 96; ++i)
        if (x[i] != (i < 5 || i >= 75 ? (f32)i : (f32)i + (f32)0.5 * (f32)((i + 12) * 3))) return 105;
    return 0;
}

#include "vector_widths.x"
#include "vector_conversions.x"
#include "vector_bits.x"
#include "vector_flat.x"
#include "vector_search.x"

// A variable first index, a live output position and two independent
// planes. The input step can be negative and the last column repeats.
[[noinline]] global i32 tile_planes(f32 *restrict a, f32 *restrict b, const u8 *x, const u8 *y,
                             i32 start, i32 end, i32 stride, i32 pos) {
    for (i32 i = start; i < start + 16; ++i, ++pos) {
        iptr at = (i < end ? i : end - 1) * stride;
        f32 p = x[at], q = y[at];
        a[pos] = 2.5f32 * p + 3.5f32 * q;
        b[pos] = 4.5f32 * p - 5.5f32 * q;
    }
    return pos;
}

// The operands share a clamped subscript, but need different numbers
// of low extensions. Neither reading a full vector nor widening the
// unused high lanes is necessary.
[[noinline]] global void tile_mixed(f32 *restrict a, f32 *restrict b, const i16 *x, const u8 *y,
                                   i32 end, i32 stride) {
    for (i32 i = 0; i < 16; ++i) {
        iptr at = (i < end ? i : end - 1) * stride;
        f32 p = x[at], q = y[at];
        a[i] = p * 5 + q * 3;
        b[i] = p * 2 - q * 7;
    }
}

// Nested subscripts into incoming channels, with local output planes
// previously passed to a helper in another row.
[[noinline]] global f32 tile_total(const f32 *a, const f32 *b, i32 n) {
    return a[0] + b[n-1];
}

[[noinline]] global f32 tile_channels(const u8 *x, i32 channel, i32 width, i32 stride, i32 rows) {
    f32 a[16], b[16], sum = 0;
    const u8 *y = x + channel;
    for (i32 row = 0; row < rows; ++row) {
        i32 pos = 0;
        for (i32 i = row; i < row + 16; ++i, ++pos) {
            iptr at = (i < width ? i : width - 1) * stride;
            f32 p = x[at], q = y[at];
            a[pos] = 2.5f32 * p + 3.5f32 * q;
            b[pos] = 4.5f32 * p - 5.5f32 * q;
        }
        sum += tile_total(a, b, pos);
    }
    return sum;
}

[[noinline]] global void tile_overlap(f32 *a, i32 end) {
    for (i32 i = 0; i < 16; ++i)
        a[i+1] = 2.5f32 * a[i < end ? i : end-1];
}

static i32 check_tiles() {
    u8 x[128], y[128];
    i16 words[128];
    f32 a[32], b[32];
    for (i32 i = 0; i < 128; ++i) {
        x[i] = (u8)(i * 9);
        y[i] = (u8)(i * 5);
        words[i] = (i16)(i * 503 - 32000);
    }
    for (i32 end = -3; end <= 13; ++end)
        for (i32 step = -3; step <= 3; ++step) {
            if (tile_planes(a+4, b+4, x+64, y+64, -4, end, step, -2) != 14) return 211;
            for (i32 i = 0; i < 16; ++i) {
                i32 at = 64 + (i-4 < end ? i-4 : end-1) * step;
                if (a[i+2] != x[at] * 2.5f32 + y[at] * 3.5f32 ||
                    b[i+2] != x[at] * 4.5f32 - y[at] * 5.5f32) return 212;
            }
            tile_mixed(a, b, words+64, y+64, end, step);
            for (i32 i = 0; i < 16; ++i) {
                i32 at = 64 + (i < end ? i : end-1) * step;
                if (a[i] != words[at] * 5 + y[at] * 3 ||
                    b[i] != words[at] * 2 - y[at] * 7) return 215;
            }
        }
    for (i32 c = 0; c < 3; ++c) {
        f32 total = 0;
        for (i32 row = 0; row < 4; ++row) {
            total += (2.5f32 * x[row*3] + 3.5f32 * x[row*3+c]) +
                     (4.5f32 * x[33] - 5.5f32 * x[33+c]);
        }
        if (tile_channels(x, c, 12, 3, 4) != total) return 214;
    }
    a[0] = 1;
    tile_overlap(a, 2);
    if (a[16] != 6.25f32) return 213;
    return 0;
}

[[noinline]] global i64 dot64(const i16 *x, const i16 *y, uptr n, i64 start) {
    for (uptr j = 0; j < n; ++j) start += x[j] * y[j];
    return start;
}

[[noinline]] global void dot_rows(const i16 *x, const i16 *y, i64 *results) {
    for (i32 i = 0; i < 9; ++i) {
        i64 sum = 0;
        for (i32 j = 0; j < 50; ++j)
            sum += x[i + j] * y[j];
        results[i] = sum;
    }
}

static i32 check_wide_products() {
    i16 x[137], y[137];
    i64 results[9];
    for (uptr i = 0; i < 137; ++i) {
        x[i] = (i16)-32768;
        y[i] = (i16)-32768;
    }
    dot_rows(x, y, results);
    for (uptr i = 0; i < 9; ++i)
        if (results[i] != 53687091200i64) return 221;
    // Both ends of the interval of a pair sum, and every tail.
    for (uptr n = 0; n <= 137; ++n)
        if (dot64(x, y, n, -91) != 1073741824i64 * (i64)n - 91) return 222;
    for (uptr i = 0; i < 137; ++i) y[i] = 32767;
    for (uptr n = 0; n <= 137; ++n)
        if (dot64(x, y, n, 49) != -1073709056i64 * (i64)n + 49) return 223;
    i64 expected = 532;
    for (uptr i = 0; i < 137; ++i) {
        x[i] = (i16)(i * 53077);
        y[i] = (i16)(i * 173 + 8934);
        expected += x[i] * y[i];
        if (dot64(x, y, i + 1, 532) != expected) return 224;
    }
    return 0;
}

static i16 words_in[256];
static u8 rising[256], falling[256];

static u8 bounded_byte(i16 x) {
    return (u8)((u16)x > 255u32 ? (x < 0 ? 0 : 255) : x);
}

[[noinline]] global void update_planes(u8 n) {
    i16 *p = words_in;
    u8 *a = rising, *b = falling;
    for (; n > 0; --n) {
        u8 t = (u8)*p++;
        i16 v = (i16)((t * 219u32) >> 8);
        *a = bounded_byte((i16)(*a + v));
        ++a;
        *b = bounded_byte((i16)(*b - v));
        ++b;
    }
}

[[noinline]] global void aliased_update(u8 *a, u8 *b, u8 n) {
    for (; n; --n) {
        *a = (u8)(*a + 1);
        *b = (u8)(*b + 2);
        ++a;
        ++b;
    }
}

[[noinline]] global void wrong_sign(u8 *d, const i16 *p, u8 n) {
    for (; n; --n) {
        i16 x = *p++;
        *d++ = (u16)x > 255u32 ? (x < 0 ? 255 : 0) : (u8)x;
    }
}

static i32 check_planes() {
    for (i32 n = 0; n < 256; n += 17) {
        for (i32 i = 0; i < 256; ++i) {
            words_in[i] = (i16)(i * 257 - 32000);
            rising[i] = (u8)i;
            falling[i] = (u8)(255 - i);
        }
        update_planes((u8)n);
        for (i32 i = 0; i < 256; ++i) {
            i32 v = i < n ? ((i32)(u8)words_in[i] * 219) / 256 : 0;
            if (rising[i] != (i + v > 255 ? 255 : i + v)) return 214;
            if (falling[i] != (i + v > 255 ? 0 : 255 - i - v)) return 215;
        }
        for (i32 i = 0; i < 256; ++i) rising[i] = (u8)i;
        aliased_update(rising, rising, (u8)n);
        for (i32 i = 0; i < 256; ++i)
            if (rising[i] != (u8)(i + (i < n ? 3 : 0))) return 216;
        wrong_sign(falling, words_in, (u8)n);
        for (i32 i = 0; i < n; ++i) {
            i32 x = words_in[i];
            if (falling[i] != (x < 0 ? 255 : x > 255 ? 0 : x)) return 217;
        }
    }
    return 0;
}

// Separate reads fill a register at the output's width. The arithmetic
// in words needs both of its halves.
[[noinline]] global void half_reads(u16 *restrict to, const u16 *restrict from) {
    for (i32 i = 0; i < 19; ++i) to[i] = (u16)(from[i * 2] >> 2);
}

[[noinline]] global void half_reads_signed(i16 *restrict to, const i16 *restrict from) {
    for (i32 i = 0; i < 16; ++i) to[i] = (i16)((from[i * 3 + 1] >> 3) - 5);
}

static i32 check_wide_reads() {
    u16 from[48], to[20];
    i16 signed_from[52], signed_to[17];
    for (i32 i = 0; i < 48; ++i) from[i] = (u16)(i * 4099 + 7);
    for (i32 i = 0; i < 52; ++i) signed_from[i] = (i16)(i * 4099 - 30000);
    to[19] = 1;
    signed_to[16] = 1;
    half_reads(to, from);
    half_reads_signed(signed_to, signed_from);
    for (i32 i = 0; i < 19; ++i) if (to[i] != (u16)(i * 8198 + 7) >> 2) return 221;
    for (i32 i = 0; i < 16; ++i)
        if (signed_to[i] != ((i16)(i * 12297 - 25901) >> 3) - 5) return 222;
    return to[19] == 1 && signed_to[16] == 1 ? 0 : 223;
}

global i32 test_main() {
    i32 wide_reads = check_wide_reads();
    if (wide_reads) return wide_reads;
    i32 planes = check_planes();
    if (planes) return planes;
    i32 wide_products = check_wide_products();
    if (wide_products) return wide_products;
    i32 joined = check_words();
    if (joined) return joined;
    i32 cursors = check_cursors();
    if (cursors) return cursors;
    i32 columns_status = check_columns();
    if (columns_status) return columns_status;
    i32 tiles_result = check_tiles();
    if (tiles_result) return tiles_result;
    i32 widths = check_widths();
    if (widths) return widths;
    i32 conversions = check_conversions();
    if (conversions) return conversions;
    i32 bits = check_bits();
    if (bits) return bits;
    i32 flat = check_flat();
    if (flat) return flat;
    i32 search = check_search();
    if (search) return search;
    u8 actual[344];
    volatile u8 reference[344];
    u32 a[201], b[201], d[201];
    for (i32 i = 0; i < 201; ++i) {
        a[i] = (u32)i * 21323213u32;
        b[i] = (u32)i * 827453u32 + 151u32;
        d[i] = 0;
    }
    if (guarded_copy(actual, actual, 0) != actual) return 130;
    if (different_guard(actual, actual, 17, 0) != actual) return 131;
    for (i32 offset = -64; offset <= 64; ++offset) {
        for (i32 i = 0; i < 344; ++i)
            actual[i] = reference[i] = (u8)(i*131 + offset);
        i32 n = (offset * 27 + 4096) % 201;
        for (i32 j = 3; j < n+3; ++j)
            reference[64+offset+j] = (u8)(reference[64+j] ^ reference[33+j]);
        if (mix_bytes(actual+64+offset, actual+64, actual+33, n+3) != n+3) return 1;
        for (i32 j = 0; j < 344; ++j)
            if (actual[j] != reference[j]) return 2;
        // Test forward propagation even when the distance is shorter
        // than a vector. Check the cursor at the loop exit as well.
        for (i32 j = 0; j < n; ++j)
            reference[64+offset+j] = reference[64+j];
        if (guarded_copy(actual+64+offset, actual+64, n) != actual+64+offset+n) return 132;
        for (i32 j = 0; j < 344; ++j)
            if (actual[j] != reference[j]) return 133;
        for (i32 j = 0; j < n; ++j) {
            reference[64+offset+j] = 17;
            reference[64+offset+j] = (u8)(reference[64+j] ^ 43);
        }
        ordered(actual+64+offset, actual+64, (u32)n);
        for (i32 j = 0; j < 344; ++j)
            if (actual[j] != reference[j]) return 3;
    }
    if (mix_bytes(actual, actual, actual, -2) != 3) return 4;
    for (uptr n = 0; n <= 200; ++n) {
        products(d, a, b, n);
        for (uptr i = 0; i < n; ++i)
            if (d[i] != a[i]*b[i]+19u32) return 5;
        if (d[n] != 0) return 6;
    }
    for (u32 i = 0; i < 128; ++i) {
        left[i] = (u8)i;
        right[i] = (u8)(i * 17u32);
    }
    objects();
    for (u32 i = 0; i < 128; ++i) if (output[i] != (u8)(left[i] ^ right[i])) return 18;
    distinct(d, a, b);
    for (uptr i = 0; i < 128; ++i) if (d[i] != (a[i] ^ b[i])) return 7;
    same_root(d);
    for (uptr i = 0; i <= 128; ++i) if (d[i] != (u32)i + d[0]) return 8;
    for (uptr n = 0; n <= 200; ++n) {
        if (copy_end(d, a, a + n) != d + n) return 9;
        for (uptr i = 0; i < n; ++i) if (d[i] != a[i]) return 10;
        if (count_down(d, a, (u32)n) != d + n) return 11;
        for (uptr i = 0; i < n; ++i) if (d[i] != a[i] + 3u32) return 12;
        if (two_indices(d, b, n) != (n <= 3 ? 0 : n - 3)) return 13;
        for (uptr i = 3; i < n; ++i) if (d[i-3] != (b[i] ^ 17u32)) return 14;
    }
    f32 x[160], y[160], z[160];
    volatile f32 r[160];
    for (uptr offset = 0; offset < 24; ++offset) {
        for (uptr i = 0; i < 160; ++i) x[i] = r[i] = (f32)(i * i % 197);
        stencil(x + offset, x + 8, 131);
        for (uptr i = 0; i < 131; ++i)
            r[i+offset] = (f32)0.25 * r[i+8] + (f32)0.5 * r[i+9] + (f32)0.25 * r[i+10];
        for (uptr i = 0; i < 160; ++i) if (r[i] != x[i]) return 15;
    }
    for (uptr i = 0; i < 160; ++i) {
        x[i] = i % 2 == 0 ? (f32)0.0 : (f32)-0.0;
        y[i] = i % 2 == 0 ? (f32)-0.0 : (f32)0.0;
    }
    x[13] = as_float(0x7fc00012u32);
    y[14] = as_float(0xffc00033u32);
    ordered_min(z, x, y, 160);
    for (uptr i = 0; i < 160; ++i)
        if (raw(z[i]) != raw(y[i])) return 16;
    i32 src[128], rhs[128], dst[128];
    for (i32 i = 0; i < 128; ++i) {
        src[i] = i - 70;
        rhs[i] = 30 - i;
    }
    condition(dst, src, rhs, 128);
    for (i32 i = 0; i < 128; ++i)
        if (dst[i] != (i > 50 ? i - 70 : 7)) return 17;
    cap((ByteAligned *)z, (const ByteAligned *)x, 160);
    for (uptr i = 0; i < 160; ++i) if (raw(z[i]) != raw(x[i])) return 20;
    replace_negative(dst, src, 128);
    for (i32 i = 0; i < 128; ++i)
        if (dst[i] != (i >= 70 ? i - 70 : 7)) return 19;
    d[12] = 123;
    three_groups(d, a);
    for (u32 i = 0; i < 12; ++i) if (d[i] != a[i] + 1u32) return 25;
    if (d[12] != 123) return 26;
    checked_group(actual, left);
    for (u32 i = 0; i < 16; ++i) if (actual[i] != (u8)(left[i] ^ 45)) return 27;
    checked_group(actual + 1, actual);
    for (u32 i = 1; i <= 16; ++i) if (actual[i] != (u8)(actual[i-1] ^ 45)) return 28;
    if (checked_end(actual, left) != actual + 16 ||
        checked_end(actual + 1, actual) != actual + 17) return 29;
    rare_map(d, a, 101, 1);
    for (u32 i = 0; i < 101; ++i) if (d[i] != (a[i] ^ 19u32)) return 100;
    cold_map(d, a, 101, 1);
    hot_map(d, a, 55, 1);
    cold_map(d, a, 101, 0);
    for (u32 i = 0; i < 101; ++i) if (d[i] != (a[i] ^ (i < 55 ? 17u32 : 43u32))) return 30;
    u16 words[128], shifted[128];
    for (u32 i = 0; i < 128; ++i) words[i] = (u16)(i * 273u32);
    promoted_left(actual, left, 127);
    promoted_word(shifted, words, 127);
    for (u32 i = 0; i < 127; ++i) {
        if (actual[i] != (u8)(left[i] << 1)) return 31;
        if (shifted[i] != (u16)((u32)words[i] << 13)) return 32;
    }
    promoted_right(actual, left, 127);
    for (u32 i = 0; i < 127; ++i) if (actual[i] != (u8)((left[i]+256) >> 2)) return 33;
    for (u32 i = 0; i < 128; ++i) b[i] = (31u32 - i) & 31u32;
    shift_lanes(d, a, b, 125);
    for (u32 i = 0; i < 125; ++i) if (d[i] != (a[i] << b[i])) return 34;
    i32 promo_status = check_promotions();
    if (promo_status) return promo_status;
    i32 records_status = check_records();
    if (records_status) return records_status;
    i32 guarded_status = check_guarded();
    if (guarded_status) return guarded_status;
    i32 pair_status = check_joint_folds();
    if (pair_status) return pair_status;
    i32 reduction_status = check_reductions();
    if (reduction_status) return reduction_status;
    i32 idiom_status = check_idioms();
    if (idiom_status) return idiom_status;
    i32 float_status = check_folds();
    if (float_status) return float_status;
    for (u32 n = 0; n <= 200; ++n) {
        u32 x = 0xfffffffau32, stride = 0xb1234567u32 + n;
        volatile u32 p = 7, q = 9;
        for (u32 i = 3; i < n; ++i) {
            p += a[i] ^ x;
            q ^= a[i] + stride*i;
            x += stride;
        }
        if (affine_sum(a, n, 0xfffffffau32, stride) != (p ^ x)) return 61;
        if (scaled_sum(a, n, stride) != q) return 62;
        if (indirect_sum(a, n, 0) != 1u32 + n*a[2]) return 63;
    }
    volatile u32 twelve = 7;
    for (u32 i = 0; i < 12; ++i) twelve += a[i];
    if (twelve_words(a) != twelve) return 64;
    i32 wide_status = check_wide();
    if (wide_status) return wide_status;
    i32 fraction_status = check_fractional();
    if (fraction_status) return fraction_status;
    i32 partial_status = check_partials();
    if (partial_status) return partial_status;
    i32 step_status = check_steps();
    if (step_status) return step_status;
    i32 order_status = check_orders();
    if (order_status) return order_status;
    i32 row_status = check_rows();
    if (row_status) return row_status;
    i32 product_status = check_products();
    if (product_status) return product_status;
    u16 extrema[201];
    for (u32 i = 0; i < 201; ++i) extrema[i] = (u16)(i * 19771u32 + 1u32);
    volatile u16 high = 0;
    for (u32 n = 0; n <= 200; ++n) {
        if (peak(extrema, n, 0) != high) return 80;
        if (extrema[n] > high) high = extrema[n];
        if (n == 63 && keep_lane(extrema) != (high ^ extrema[31])) return 81;
    }
    u32 row[96], mask[32], flags[29] = {};
    for (u32 i = 0; i < 96; ++i) row[i] = 7u32 + i;
    for (u32 i = 0; i < 32; ++i) mask[i] = i + 42u32;
    if (tiles(row, mask, flags, 3)) return 84;
    for (u32 i = 0; i < 96; ++i)
        if (row[i] != ((7u32 + i) ^ mask[i % 32])) return 85;
    if (rare_tiles(row, mask, flags, 3)) return 86;
    flags[7] = 1;
    if (tiles(row, mask, flags, 3) != 8) return 87;
    for (u32 i = 0; i < 96; ++i)
        if (row[i] != 7u32 + i) return 88;
    one_group(actual, left);
    short_countdown(actual, left, 11);
    for (i32 i = 0; i < 16; ++i)
        if (actual[i] != (u8)(left[i] ^ (i < 7 ? 61 : 45))) return 21;
    for (u32 n = 0; n < 16; ++n) {
        for (u32 i = 0; i < 32; ++i) actual[i] = 0;
        bounded(actual, left, n);
        may_wrap(actual, left, 0xffffffe0u32 + n);
        for (u32 i = 0; i < 32; ++i) {
            u8 want = i < 16 + n ? (u8)(left[i] ^ (i < n ? 61 : 45)) : 0;
            if (actual[i] != want) return 22;
        }
    }
    for (u32 n = 0; n <= 200; ++n) {
        index_choice(d, a, n, 0x80000000u32);
        for (u32 i = 3; i < n; ++i)
            if (d[i] != (a[i] < 0x80000000u32 ? i : a[i])) return 23;
        index_mask(d, n);
        for (u32 i = 0; i < 101; ++i)
            if (d[i] != (i < n ? ~i : 3u32 * i)) return 24;
    }
    return 0;
}

global i32 test_entry() { return test_main(); }
