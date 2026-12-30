// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union image { f32 value; u32 bits; };

static u32 bits(f32 x) {
    union image u;
    u.value = x;
    return u.bits;
}

// Two callers with different trip counts share a pointwise transform.
static void mix(f32 *a, f32 *b, f32 *c, f32 *d, f32 *e) {
    f32 x = *a, y = *b, z = *c, w = *d, v = *e;
    f32 sum = x+y, diff = x-y, hi = z+w, lo = z-w;
    f32 s = sum * 0.25f32 + hi * 0.75f32;
    f32 t = diff * 1.25f32 - lo * 0.5f32;
    f32 u = v-s + t;
    f32 r = v+t - s;
    f32 m = (sum+hi) * 0.5f32;
    f32 n = (diff-lo) * 0.25f32;
    *b = s+u + m;
    *d = t-r - n;
    *a = (u+r)*0.5f32 - m;
    *c = u-r + n;
    *e = (s-t) + (m+n);
}

[[noinline]] global void columns(f32 *p, i32 step) {
    for (i32 i = 0; i < 19; ++i)
        mix(&p[i], &p[i+step], &p[i+step*2], &p[i+step*3], &p[i+step*4]);
}

[[noinline]] global void pair(f32 *p, u32 step) {
    for (u32 i = 0; i < 2; ++i)
        mix(&p[i], &p[i+step], &p[i+step*2], &p[i+step*3], &p[i+step*4]);
}

[[noinline]] global void independent(f32 *p, u32 step) {
    for (u32 i = 0; i < 17; ++i) {
        f32 x = p[i], y = p[i+step];
        p[i] = (x+y)*0.5f32;
        p[i+step] = x-y;
    }
}

[[noinline]] global void wrapped(f32 *p, u32 pitch) {
    for (u32 i = 0; i < 17; ++i) {
        f32 x = p[i], y = p[i+pitch*3];
        p[i] = (x+y)*0.5f32;
        p[i+pitch*3] = x-y;
    }
}

[[noinline]] global void signed_columns(i32 *p, i32 step) {
    for (i32 i = 0; i < 19; ++i) {
        i32 x = p[i], y = p[i+step];
        p[i] = x+y;
        p[i+step] = x-y;
    }
}

[[noinline]] global void unsigned_columns(u32 *p, u32 step) {
    for (u32 i = 0; i < 19; ++i) {
        u32 x = p[i], y = p[i+step];
        p[i] = (x+y) >> 3;
        p[i+step] = x-y;
    }
}

// Pass scalars and return a word. The helper exceeds the O2 inline
// limit, but after substitution both sites have profitable packs.
static u32 advance(u32 a, u32 b) {
    a += (a >> 1) + b;
    a += (a >> 2) + b;
    a += (a >> 3) + b;
    a += (a >> 4) + b;
    a += (a >> 5) + b;
    a += (a >> 6) + b;
    a += (a >> 7) + b;
    a += (a >> 1) + b;
    a += (a >> 2) + b;
    a += (a >> 3) + b;
    a += (a >> 4) + b;
    a += (a >> 5) + b;
    a += (a >> 6) + b;
    return a;
}

[[noinline]] global void update(u32 *p, u32 step) {
    for (u32 i = 0; i < 19; ++i)
        p[i] = advance(p[i], p[i+step]);
}

[[noinline]] global void transpose(u32 *p, u32 step) {
    for (u32 i = 0; i < 23; ++i)
        p[i+step] = advance(p[i+step], p[i]);
}

[[noinline]] global void dependent(f32 *p, i32 step, f32 seed) {
    for (i32 i = 0; i < 19; ++i) {
        f32 next = p[i+step];
        p[i] = seed + next;
        seed = next;
    }
}

[[noinline]] global void small(f32 *p, i32 step, i32 n) {
    for (i32 i = 0; i < n; ++i) p[i+step] = p[i]+p[i+step];
}

[[noinline]] global void separate(f32 *dst, f32 *src, i32 step) {
    for (i32 i = 0; i < 19; ++i) dst[i] = src[i]+src[i+step];
}

[[noinline]] global void after_store(f32 *p, i32 step) {
    for (i32 i = 0; i < 19; ++i) {
        p[i+step] = p[i] + 1.0f32;
        p[i] = p[i+step*2] - 1.0f32;
    }
}

static void reference(volatile f32 *b, i32 k, i32 ncols) {
    for (i32 i = 0; i < ncols; ++i) {
        f32 x = b[i], y = b[i+k], z = b[i+2*k], w = b[i+3*k], v = b[i+4*k];
        f32 sum = x+y, diff = x-y, hi = z+w, lo = z-w;
        f32 s = sum * 0.25f32 + hi * 0.75f32;
        f32 t = diff * 1.25f32 - lo * 0.5f32;
        f32 u = v-s + t;
        f32 r = v+t - s;
        f32 m = (sum+hi) * 0.5f32;
        f32 n = (diff-lo) * 0.25f32;
        b[i+k] = s+u + m;
        b[i+3*k] = t-r - n;
        b[i] = (u+r)*0.5f32 - m;
        b[i+2*k] = u-r + n;
        b[i+4*k] = (s-t) + (m+n);
    }
}

// Narrow integer carries must not enter a floating column map.
[[noinline]] global void carries(i8 *p, u8 *q, i32 step, i8 a, u8 b) {
    for (i32 i = 0; i < 19; ++i) {
        i8 x = p[i+step];
        u8 y = q[i+step];
        p[i] = (i8)(x+a);
        q[i] = (u8)(y-b);
        a = x;
        b = y;
    }
}

// A helper above the O2 limit contributes just one of the operations
// in a pack. The other division and both products come from its callers.
static f64 ratio(f64 a, f64 b, u32 *state) {
    u32 x = *state;
    x += (x >> 1) + 1;
    x += (x >> 2) + 1;
    x += (x >> 3) + 1;
    x += (x >> 4) + 1;
    x += (x >> 5) + 1;
    x += (x >> 6) + 1;
    x += (x >> 7) + 1;
    x += (x >> 8) + 1;
    x += (x >> 9) + 1;
    x += (x >> 10) + 1;
    x += (x >> 11) + 1;
    x += (x >> 12) + 1;
    *state = x;
    return a / b;
}
[[noinline]] global f64 pair_sum(f64 a, f64 b, f64 c, u32 *p) {
    f64 x = ratio(a*2.0, c, p);
    f64 y = (b*2.0) / c;
    return x + y;
}
[[noinline]] global f64 pair_diff(f64 a, f64 b, f64 c, u32 *p) {
    f64 x = ratio(a*2.0, c, p);
    f64 y = (b*2.0) / c;
    return x - y;
}

[[noinline]] global void tile(f32 *p, i32 pitch) {
    for (i32 i = 0; i < pitch*9; i += pitch) {
        f32 a = p[i], b = p[i+1], c = p[i+2], d = p[i+3];
        f32 e = p[i+4], f = p[i+5], g = p[i+6], h = p[i+7];
        f32 x = (a+h) + (b+g), y = (c+f) + (d+e);
        f32 z = (a-h) - (b-g), w = (c-f) - (d-e);
        p[i+3] = x + y;
        p[i+4] = x - y;
        p[i+1] = a - w;
        p[i+2] = b + w;
        p[i+5] = c - z;
        p[i+6] = d + z;
        p[i] = x + w*2;
        p[i+7] = y - z*2;
    }
}

[[noinline]] global void tile_fixed(u32 *p) {
    for (u32 i = 0; i < 64; i += 8) {
        u32 a = p[i], b = p[i+1], c = p[i+2], d = p[i+3];
        p[i+1] = (a+b) * 5 + (c-d);
        p[i+2] = (a-b) - (c+d);
        p[i] = (b+d) + (a+c)*3;
        p[i+3] = (a-d) - (b+c);
    }
}

// Repeated destinations do not cover the last field.
[[noinline]] global void tile_sparse(f32 *p, i32 pitch) {
    for (i32 i = 0; i < pitch*8; i += pitch) {
        f32 a = p[i], b = p[i+1], c = p[i+2], d = p[i+3];
        p[i] = a + b;
        p[i+1] = a + c;
        p[i+2] = b + c;
        p[i+1] = d + c;
    }
}

static i32 check_tiles() {
    f32 a[161];
    volatile f32 b[161];
    for (i32 pitch = -2; pitch <= 18; ++pitch) {
        for (i32 i = 0; i < 161; ++i) a[i] = b[i] = (f32)(i*3 - 53);
        tile(a, pitch);
        for (i32 i = 0; i < pitch*9; i += pitch) {
            f32 x = (b[i]+b[i+7]) + (b[i+1]+b[i+6]);
            f32 y = (b[i+2]+b[i+5]) + (b[i+3]+b[i+4]);
            f32 z = (b[i]-b[i+7]) - (b[i+1]-b[i+6]);
            f32 w = (b[i+2]-b[i+5]) - (b[i+3]-b[i+4]);
            b[i+5] = b[i+2] - z;
            b[i+6] = b[i+3] + z;
            b[i+2] = b[i+1] + w;
            b[i+1] = b[i] - w;
            b[i+3] = x + y;
            b[i+4] = x - y;
            b[i] = x + w*2;
            b[i+7] = y - z*2;
        }
        for (i32 i = 0; i < 161; ++i) if (a[i] != b[i]) return 1;
    }
    u32 p[64];
    for (u32 i = 0; i < 64; ++i) p[i] = i;
    tile_fixed(p);
    for (u32 i = 0; i < 64; i += 8) {
        if (p[i] != 8*i+10 || p[i+1] != 10*i+4 || p[i+2] != 0u32-2*i-6 ||
            p[i+3] != 0u32-2*i-6 || p[i+4] != i+4) return 2;
    }
    return 0;
}

global i32 test_main() {
    if (check_tiles()) return 43;
    u32 state = 43, expected_state = state;
    if (pair_sum(8.0, 2.0, 4.0, &state) != 5.0) return 8;
    if (pair_diff(8.0, 2.0, 4.0, &state) != 3.0) return 9;
    for (u32 pass = 0; pass < 2; ++pass)
        for (u32 shift = 1; shift <= 12; ++shift)
            expected_state += (expected_state >> shift) + 1;
    if (state != expected_state) return 10;
    f32 actual[240], expected[240];
    f32 *a = actual + 101;
    volatile f32 *b = expected + 101;
    for (i32 k = -24; k <= 24; ++k) {
        for (i32 j = 0; j < 240; ++j) {
            i32 v = (k*117+j*7)%67;
            actual[j] = expected[j] = (f32)v * 0.017f32;
        }
        columns(a,k);
        reference(b,k,19);
        for (i32 j = 0; j < 240; ++j) if (bits(actual[j]) != bits(expected[j])) return 1;
        if (k >= 0) {
            independent(a,(u32)k);
            for (i32 i = 0; i < 17; ++i) {
                f32 x = b[i], y = b[i+k];
                b[i] = (x+y)*0.5f32;
                b[i+k] = x-y;
            }
            pair(a,(u32)k);
            reference(b,k,2);
        }
        for (i32 j = 0; j < 240; ++j) if (bits(actual[j]) != bits(expected[j])) return 2;
        f32 seed = (f32)k;
        dependent(a,k,seed);
        for (i32 i = 0; i < 19; ++i) {
            f32 next = b[i+k];
            b[i] = seed + next;
            seed = next;
        }
        for (i32 n = 0; n < 4; ++n) {
            small(a,k,n);
            for (i32 i = 0; i < n; ++i) b[i+k] = b[i]+b[i+k];
        }
        separate(a+1,a,k);
        for (i32 i = 0; i < 19; ++i) b[i+1] = b[i]+b[i+k];
        after_store(a,k);
        for (i32 i = 0; i < 19; ++i) {
            b[i+k] = b[i]+1.0f32;
            b[i] = b[i+2*k]-1.0f32;
        }
        for (i32 j = 0; j < 240; ++j) if (bits(actual[j]) != bits(expected[j])) return 3;
    }
    for (i32 k = 0; k <= 20; ++k) {
        i8 x[40];
        u8 y[40];
        for (i32 i = 0; i < 40; ++i) {
            x[i] = (i8)(17*i-119);
            y[i] = (u8)(47*i+19);
        }
        i8 prev = (i8)(k-128);
        u8 last = (u8)(255-k);
        carries(x,y,k,prev,last);
        for (i32 i = 0; i < 19; ++i) {
            i8 next = (i8)(17*(i+k)-119);
            u8 byte = (u8)(47*(i+k)+19);
            if (x[i] != (i8)(next+prev) || y[i] != (u8)(byte-last)) return 4;
            prev = next;
            last = byte;
        }
    }
    for (i32 k = -24; k <= 24; ++k) {
        i32 sx[72], sy[72];
        u32 ux[72], uy[72];
        volatile i32 *s = sy + 24;
        volatile u32 *u = uy + 24;
        for (i32 i = 0; i < 72; ++i) {
            sx[i] = sy[i] = i - 36;
            ux[i] = uy[i] = (u32)(i - 36) * 1234567u32;
        }
        signed_columns(sx+24,k);
        if (k >= 0) unsigned_columns(ux+24,(u32)k);
        for (i32 i = 0; i < 19; ++i) {
            i32 x = s[i], y = s[i+k];
            s[i] = x+y;
            s[i+k] = x-y;
            if (k >= 0) {
                u32 a = u[i], b = u[i+k];
                u[i] = (a+b) >> 3;
                u[i+k] = a-b;
            }
        }
        for (i32 i = 0; i < 72; ++i)
            if (sx[i] != sy[i] || ux[i] != uy[i]) return 6;
    }
    for (u32 k = 0; k <= 24; ++k) {
        u32 words[48];
        volatile u32 expected[48];
        for (u32 i = 0; i < 48; ++i)
            words[i] = expected[i] = (i-31u32) * 34567891u32;
        update(words,k);
        transpose(words,k);
        for (u32 pass = 0; pass < 2; ++pass) {
            for (u32 i = 0; i < (pass ? 23u32 : 19u32); ++i) {
                u32 ix = pass ? i+k : i;
                u32 a = expected[ix], b = expected[pass ? i : i+k];
                for (u32 j = 0; j < 13; ++j)
                    a += (a >> (j%7+1)) + b;
                expected[ix] = a;
            }
        }
        for (u32 i = 0; i < 48; ++i)
            if (words[i] != expected[i]) return 7;
    }
    // Three times this unsigned pitch wraps to 2 + 3*k. The first
    // iteration can write an input of a later lane in the same group.
    for (u32 k = 0; k < 16; ++k) {
        f32 p[70], q[70];
        volatile f32 *r = q;
        for (u32 i = 0; i < 70; ++i) p[i] = q[i] = (f32)((i*31)%17)-7.25f32;
        wrapped(p,(u32)0x55555556+k);
        for (u32 j = 0; j < 17; ++j) {
            f32 x = r[j], y = r[j+2+3*k];
            r[j] = (x+y)*0.5f32;
            r[j+2+3*k] = x-y;
        }
        for (u32 i = 0; i < 70; ++i) if (bits(p[i]) != bits(r[i])) return 5;
    }
    return 0;
}

global i32 test_entry() { return test_main(); }
