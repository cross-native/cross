// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef f32 f32x2 [[vector_size(8)]];
typedef i32 i32x2 [[vector_size(8)]];

#define PAIR(V, name, i, j) V name = (V)p[i]; name[1] = p[j];
#define TWO(V) PAIR(V, a, 0, 2) PAIR(V, b, 1, 3)
#define THREE(V) PAIR(V, a, 0, 3) PAIR(V, b, 1, 4) PAIR(V, c, 2, 5)
#define FOUR(V) PAIR(V, a, 0, 4) PAIR(V, b, 1, 5) PAIR(V, c, 2, 6) PAIR(V, d, 3, 7)

#define COLUMNS(T, V, two, three, four, five) \
    [[noinline]] global V T##_direct2(in const T *p) { TWO(V) return b - a; } \
    [[noinline]] global V T##_direct3(in const T *p) { THREE(V) return c - b + a; } \
    [[noinline]] global V T##_direct4(in const T *p) { FOUR(V) return d - c + b - a; } \
    [[noinline]] global V T##_mixed2(in const T *p) { TWO(V) return a + b * (V)two; } \
    [[noinline]] global V T##_mixed3(in const T *p) { THREE(V) return a + b * (V)two - c; } \
    [[noinline]] global V T##_mixed4(in const T *p) { FOUR(V) return a + b * (V)two - c + d * (V)three; } \
    [[noinline]] global V T##_scaled2(in const T *p) { TWO(V) return a * (V)two + b * (V)three; } \
    [[noinline]] global V T##_scaled3(in const T *p) { \
        THREE(V) return a * (V)two + b * (V)three + c * (V)four; \
    } \
    [[noinline]] global V T##_scaled4(in const T *p) { \
        FOUR(V) return a * (V)two + b * (V)three + c * (V)four + d * (V)five; \
    }

COLUMNS(f32, f32x2, 2.0f32, 3.0f32, 4.0f32, 5.0f32)
COLUMNS(i32, i32x2, 2i32, 3i32, 4i32, 5i32)

// Scalar readers can dispense with the other two words.
[[noinline]] global i32 diagonal(in const i32 *p) {
    TWO(i32x2)
    return a[0] - b[1];
}

[[noinline]] global f32 first_row(in const f32 *p) {
    TWO(f32x2)
    return a[0] - b[0];
}

// Keep a full column when the other only feeds an indexed multiply.
[[noinline]] global f32x2 one_lane(in const f32 *p) {
    TWO(f32x2)
    return a * (f32x2)b[1];
}

[[noinline]] global i32x2 ordered_reads(in const volatile i32 *p) {
    TWO(i32x2)
    return b - a;
}

// A missing field and an intervening write both prohibit LD3.
[[noinline]] global i32x2 incomplete(in const i32 *p) {
    PAIR(i32x2, a, 0, 3)
    PAIR(i32x2, b, 1, 4)
    return a + b;
}

[[noinline]] global f32x2 overwritten(in const f32 *p, in f32 *q) {
    PAIR(f32x2, a, 0, 3)
    q[4] = 42.0f32;
    PAIR(f32x2, b, 1, 4)
    PAIR(f32x2, c, 2, 5)
    return a + b + c;
}

#define CHECK(T, V, data, name, low, high, error) { \
    V result = T##_##name(data); \
    if (result[0] != (T)low || result[1] != (T)high) return error; \
}
#define CHECK_ALL(T, V, data) \
    CHECK(T, V, data, direct2, 1, 4, 1) \
    CHECK(T, V, data, direct3, 3, 24, 2) \
    CHECK(T, V, data, direct4, 5, 80, 3) \
    CHECK(T, V, data, mixed2, 5, 20, 4) \
    CHECK(T, V, data, mixed3, 1, 8, 5) \
    CHECK(T, V, data, mixed4, 25, 400, 6) \
    CHECK(T, V, data, scaled2, 8, 32, 7) \
    CHECK(T, V, data, scaled3, 24, 192, 8) \
    CHECK(T, V, data, scaled4, 64, 1024, 9)

global i32 test_main() {
    f32 floats[8] = {1, 2, 4, 8, 16, 32, 64, 128};
    i32 words[8] = {1, 2, 4, 8, 16, 32, 64, 128};
    CHECK_ALL(f32, f32x2, floats)
    CHECK_ALL(i32, i32x2, words)
    if (diagonal(words) != -7 || first_row(floats) != -1.0f32) return 10;
    i32x2 part = incomplete(words);
    if (part[0] != 3 || part[1] != 24) return 11;
    f32x2 product = one_lane(floats);
    if (product[0] != 8.0f32 || product[1] != 32.0f32) return 13;
    i32x2 ordered = ordered_reads(words);
    if (ordered[0] != 1 || ordered[1] != 4) return 14;
    f32x2 after = overwritten(floats, floats);
    if (after[0] != 7.0f32 || after[1] != 82.0f32 || floats[4] != 42.0f32) return 12;
    return 0;
}
