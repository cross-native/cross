// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 adjacent(in u8 *dst, in const i8 *a, in const u8 *b, in i32 end, in i32 seed) {
    i32 state = seed;
    for (i32 i = 1; i < end; ++i) {
        i32 old = state;
        state = a[i]*5 - b[i]*7;
        dst[2*i-1] = (u8)((old + state*2 + 13) >> 3);
        dst[2*i] = (u8)((state - old*9) >> 5);
    }
    return state;
}

[[noinline]] global i32 neighbors(in u8 *dst, in const u8 *src, in i32 end) {
    i32 i;
    for (i = 1; i < end; ++i) {
        i32 x = src[i]*13;
        dst[2*i+1] = (u8)((x - src[i-1]) >> 1);
        dst[2*i] = (u8)((src[i+1] + x) >> 2);
    }
    return i;
}

[[noinline]] global i32 differences(in i8 *dst, in const u8 *src, in u32 count, in i32 seed) {
    i32 previous = seed;
    for (u32 i = 0; i < count; ++i) {
        i32 now = src[i]*37;
        dst[i*2] = (i8)((now - previous) >> 8);
        dst[i*2+1] = (i8)(now ^ previous);
        previous = now;
    }
    return previous;
}

[[noinline]] global i32 running(in u8 *dst, in const u8 *src, in i32 n) {
    i32 state = 0;
    for (i32 i = 0; i < n; ++i) {
        state += src[i];
        dst[i*2] = (u8)(state >> 1);
        dst[i*2+1] = (u8)(state >> 3);
    }
    return state;
}

[[noinline]] global void wide(in u8 *dst, in const u8 *src, in i32 n) {
    for (i32 i = 0; i < n; ++i) {
        i32 x = src[i]*12345;
        dst[2*i] = (u8)(x >> 10);
        dst[2*i+1] = (u8)(x >> 2);
    }
}

[[noinline]] global i32 wide_state(in u8 *dst, in const u8 *src, in i32 n) {
    i32 previous = 0;
    for (i32 i = 0; i < n; ++i) {
        i32 next = 512 * src[i];
        dst[2*i] = (u8)((next + previous) >> 1);
        dst[2*i+1] = (u8)((next - previous) >> 2);
        previous = next;
    }
    return previous;
}

[[noinline]] global u32 delta(u32 *dst, const u32 *src, uptr count, u32 previous) {
    for (uptr i=0; i<count; ++i) {
        u32 x = src[i];
        dst[i] = x - previous;
        previous = x;
    }
    return previous;
}

[[noinline]] global f32 filtered(f32 *dst, const f32 *src, uptr count, f32 previous) {
    for (uptr i=0; i<count; ++i) {
        f32 x = src[i] + 2;
        dst[i] = previous * 3 + x;
        previous = x;
    }
    return previous;
}

[[noinline]] global u32 difference_pair(u32 *dst, const u32 *src, uptr count, u32 previous) {
    for (uptr i=0; i<count; ++i) {
        u32 x = src[i] * 3 + 7;
        dst[2*i] = x + previous;
        dst[2*i+1] = x - previous;
        previous = x;
    }
    return previous;
}

[[noinline]] global u32 dependent(u32 *dst, const u32 *src, uptr count, u32 previous) {
    for (uptr i=0; i<count; ++i) {
        u32 x = src[i] + 2 * previous;
        dst[i] = previous ^ x;
        previous = x;
    }
    return previous;
}

// A carry can cross a vector boundary and then a scalar tail. A store
// into the unread portion of the source must keep the original order.
static i32 check_previous() {
    u32 a[220];
    volatile u32 ref[220];
    f32 indata[72], result[72];
    for (uptr n = 0; n <= 70; ++n) {
        f32 last = -4;
        for (uptr i = 0; i < n; ++i) indata[i] = (f32)i;
        f32 end = filtered(result, indata, n, last);
        for (uptr i = 0; i < n; ++i) {
            f32 next = indata[i] + 2;
            if (result[i] != last*3 + next) return 7;
            last = next;
        }
        if (last != end) return 8;
        for (uptr d = 0; d <= 78; d += 3) {
            for (uptr i = 0; i < 220; ++i) {
                a[i] = (u32)(17*i + 9);
                ref[i] = a[i];
            }
            u32 state = 0xf3572c14u32;
            u32 got = delta(a+d, a+48, n, state);
            for (uptr i = 0; i < n; ++i) {
                u32 x = ref[48+i];
                ref[d+i] = x-state;
                state = x;
            }
            if (got != state) return 9;
            for (uptr i = 0; i < 220; ++i)
                if (a[i] != ref[i]) return 10;
            got = difference_pair(a+d, a+48, n, state);
            for (uptr i = 0; i < n; ++i) {
                u32 x = ref[48+i]*3 + 7;
                ref[d+2*i] = x+state;
                ref[d+2*i+1] = x-state;
                state = x;
            }
            if (got != state) return 11;
            for (uptr i = 0; i < 220; ++i)
                if (a[i] != ref[i]) return 12;
        }
    }
    return 0;
}

global i32 test_main() {
    i32 status = check_previous();
    if (status) return status;
    u8 actual[240];
    volatile u8 expected[240];
    for (i32 n = -2; n <= 35; ++n) {
        for (i32 d = 0; d <= 150; ++d) {
            for (i32 k = 0; k < 240; ++k)
                actual[k] = expected[k] = (u8)(k*89 + 31*n);
            i32 seed = n*11227 - d*139;
            i32 last = seed;
            for (i32 j = 0; j < n; ++j) {
                i32 next = (i8)expected[18+j]*5 - expected[77+j]*7;
                expected[d+j+j+1] = (u8)((last + next*2 + 13) >> 3);
                expected[d+j+j+2] = (u8)((next - last*9) >> 5);
                last = next;
            }
            i32 got = adjacent(actual+d, (i8 *)(actual+17), actual+76, n+1, seed);
            if (got != last) return 1;
            for (i32 k = 0; k < 240; ++k)
                if (actual[k] != expected[k]) return 2;
            for (i32 j = 0; j < n; ++j) {
                i32 x = expected[43+j]*13;
                expected[d+2*j+3] = (u8)((x - expected[42+j]) >> 1);
                expected[d+2*j+2] = (u8)((expected[44+j] + x) >> 2);
            }
            if (neighbors(actual+d, actual+42, n+1) != (n > 0 ? n+1 : 1)) return 3;
            for (i32 k = 0; k < 240; ++k)
                if (actual[k] != expected[k]) return 4;
            if (n < 0) continue;
            last = seed;
            for (i32 j = 0; j < n; ++j) {
                i32 x = expected[51+j]*37;
                expected[d+2*j] = (u8)((x - last) >> 8);
                expected[d+2*j+1] = (u8)(x ^ last);
                last = x;
            }
            if (differences((i8 *)(actual+d), actual+51, (u32)n, seed) != last) return 5;
            for (i32 k = 0; k < 240; ++k)
                if (actual[k] != expected[k]) return 6;
        }
    }
    return 0;
}

global i32 test_entry() { return test_main(); }
