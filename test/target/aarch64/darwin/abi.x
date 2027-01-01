// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 words [[vector_size(16)]];
typedef u8 bytes [[vector_size(2)]];
struct pair { f64 a, b; };
struct vector_record { words v; };
struct block { i64 a, b, c, d; };

global struct block c_fixed(i8 tag, i128 key, struct block data, words lanes,
                            struct pair p, i64 a, i64 b, i64 c, i64 d,
                            i8 low, u16 mid, i8 high, i32 last);
global bytes c_pair(bytes input);
global i32 c_count(i32 tag, ...);
global i32 c_record(i32 tag, ...);

global struct block x_fixed(i8 tag, i128 key, struct block data, words lanes,
                            struct pair p, i64 a, i64 b, i64 c, i64 d,
                            i8 low, u16 mid, i8 high, i32 last) {
    data.a += tag + low + high + mid + last;
    data.b += (i64)(key >> 80) + (i64)lanes[3];
    data.c += (i64)(p.a + p.b);
    data.d += a + b + c + d;
    return c_fixed(tag, key, data, lanes, p, a, b, c, d, low, mid, high, last);
}

global bytes x_pair(bytes input) {
    bytes result = c_pair(input);
    result[0] += 1u8;
    return result;
}

global i8 x_narrow(i32 value) { return (i8)value; }

[[variadic(void *ap "va_list")]]
global i32 x_count(i32 tag, ...) {
    i32 n = $::variadic_next(ap, i32);
    f64 f = $::variadic_next(ap, f64);
    i128 key = $::variadic_next(ap, i128);
    words lanes = $::variadic_next(ap, words);
    struct block data = $::variadic_next(ap, struct block);
    if (tag != 3 || n != 27 || f != 3.5 || (key >> 80) != 21 ||
        lanes[2] != 9u32 || data.b != 40) return 1;
    struct vector_record record = {lanes};
    if (c_record(tag, n, record, 72)) return 2;
    return c_count(tag + 1, n + 1, f + 1.0, key + 1, lanes, data);
}
