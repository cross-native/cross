// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if !$::has_intrinsic($::memcpy) || !$::has_intrinsic($::memmove) || !$::has_builtin($::memset)
#error memory intrinsics must be available
#endif

#include "memory_intrinsics_eval.x"
#include "memory_intrinsics_profile.x"

typedef u64 unaligned_word [[aligned(1)]];
typedef u8 raised_byte [[aligned(8)]];

// The counts around each unit, group, and loop boundary through 70 bytes.
#define COUNTS(M,D,S,DT,ST) \
 M(D,S,DT,ST,0) M(D,S,DT,ST,1) M(D,S,DT,ST,2) M(D,S,DT,ST,3) M(D,S,DT,ST,4) M(D,S,DT,ST,5) M(D,S,DT,ST,6) M(D,S,DT,ST,7) \
 M(D,S,DT,ST,8) M(D,S,DT,ST,9) M(D,S,DT,ST,11) M(D,S,DT,ST,15) M(D,S,DT,ST,16) M(D,S,DT,ST,17) M(D,S,DT,ST,23) M(D,S,DT,ST,24) \
 M(D,S,DT,ST,25) M(D,S,DT,ST,31) M(D,S,DT,ST,32) M(D,S,DT,ST,33) M(D,S,DT,ST,47) M(D,S,DT,ST,48) M(D,S,DT,ST,49) M(D,S,DT,ST,63) \
 M(D,S,DT,ST,64) M(D,S,DT,ST,65) M(D,S,DT,ST,70)

#define COPY_CASE(D,S,DT,ST,N) case N: return constant_##D##_##S##_##N(to, from, move);
#define SET_CASE(D,S,DT,ST,N) case N: return fill_##D##_##N(to, value);
#ifdef CONSTANT_COUNTS
#define COPY_CONSTANT(D,S,DT,ST,N) \
 [[noinline]] static void *constant_##D##_##S##_##N(in DT *to, in const ST *from, in bool move) { \
 return move ? (void *)$::memmove(to, from, N) : (void *)$::memcpy(to, from, N); }
#define SET_CONSTANT(D,S,DT,ST,N) \
 [[noinline]] static void *fill_##D##_##N(in DT *to, in i32 value) { return (void *)$::memset(to, value, N); }
#define COPY_BODY(D,S,DT,ST) switch (count) { COUNTS(COPY_CASE,D,S,DT,ST) } return (void *)0;
#define SET_BODY(D,DT) switch (count) { COUNTS(SET_CASE,D,0,DT,void) } return (void *)0;
#else
#define COPY_CONSTANT(D,S,DT,ST,N)
#define SET_CONSTANT(D,S,DT,ST,N)
#define COPY_BODY(D,S,DT,ST) return move ? (void *)$::memmove(to, from, count) : (void *)$::memcpy(to, from, count);
#define SET_BODY(D,DT) return (void *)$::memset(to, value, count);
#endif

#define PAIR(D, S, DT, ST) \
 COUNTS(COPY_CONSTANT,D,S,DT,ST) \
 [[noinline]] static void *copy_##D##_##S(in DT *to, in const ST *from, in uptr count, in bool move) { COPY_BODY(D,S,DT,ST) }

#define SOURCES(D, DT) PAIR(D,0,DT,void) PAIR(D,1,DT,u8) PAIR(D,2,DT,u16) \
 PAIR(D,3,DT,u32) PAIR(D,4,DT,u64) PAIR(D,5,DT,unaligned_word)
SOURCES(0,void) SOURCES(1,u8) SOURCES(2,u16) SOURCES(3,u32) SOURCES(4,u64) SOURCES(5,unaligned_word)
#define FILL(D, DT) \
 COUNTS(SET_CONSTANT,D,0,DT,void) \
 [[noinline]] static void *set_##D(in DT *to, in i32 value, in uptr count) { SET_BODY(D,DT) }
FILL(0,void) FILL(1,u8) FILL(2,u16) FILL(3,u32) FILL(4,u64) FILL(5,unaligned_word)

#define SOURCE_CASE(D, S, DT, ST) case S: return copy_##D##_##S((DT *)to, (const ST *)from, count, move);
#define DEST_CASE(D, DT) case D: switch (s) { \
 SOURCE_CASE(D,0,DT,void) SOURCE_CASE(D,1,DT,u8) SOURCE_CASE(D,2,DT,u16) \
 SOURCE_CASE(D,3,DT,u32) SOURCE_CASE(D,4,DT,u64) SOURCE_CASE(D,5,DT,unaligned_word) } break;
[[noinline]] static void *copy(in u32 d, in u32 s, in u8 *to, in const u8 *from, in uptr count, in bool move) {
    switch (d) { DEST_CASE(0,void) DEST_CASE(1,u8) DEST_CASE(2,u16)
                 DEST_CASE(3,u32) DEST_CASE(4,u64) DEST_CASE(5,unaligned_word) }
    return (void *)0;
}
#define FILL_CASE(D, DT) case D: return set_##D((DT *)to, value, count);
[[noinline]] static void *fill(in u32 d, in u8 *to, in i32 value, in uptr count) {
    switch (d) { FILL_CASE(0,void) FILL_CASE(1,u8) FILL_CASE(2,u16)
                 FILL_CASE(3,u32) FILL_CASE(4,u64) FILL_CASE(5,unaligned_word) }
    return (void *)0;
}

static uptr alignment(in u32 type) {
    return type == 2 ? $::alignof(u16) : type == 3 ? $::alignof(u32) : type == 4 ? $::alignof(u64) : 1uptr;
}

global const uptr counts[27] = {0uptr, 1uptr, 2uptr, 3uptr, 4uptr, 5uptr, 6uptr, 7uptr,
    8uptr, 9uptr, 11uptr, 15uptr, 16uptr, 17uptr, 23uptr, 24uptr, 25uptr, 31uptr, 32uptr,
    33uptr, 47uptr, 48uptr, 49uptr, 63uptr, 64uptr, 65uptr, 70uptr};

static u8 original(in uptr index) { return (u8)(index * 37uptr + 11uptr); }
global u8 source[128] [[aligned(16)]];
global u8 actual[128] [[aligned(16)]];

[[always_inline]] static void put(in void *to, in const void *from, in uptr n) {
    $::memcpy(to, from, n);
}
[[always_inline]] static void move(in void *to, in const void *from, in uptr n) {
    $::memmove(to, from, n);
}
[[always_inline]] static void set(in void *to, in i32 byte, in uptr n) {
    $::memset(to, byte, n);
}
[[noinline]] global void copy_raised(in raised_byte *to, in const raised_byte *from, in uptr n) {
    $::memcpy(to, from, n);
}

[[noinline]] static i32 check_inlined(in u8 *to, in const u8 *from) {
    uptr count = 32;
    count *= 2;
    put(to + 1, from + 3, count);
    move(to + 5, to + 1, count - 4);
    set(to + 1, 255, 4);
    if (to[0] != original(0) || to[65] != original(65)) return 14;
    for (uptr i = 1; i < 5; ++i)
        if (to[i] != 255u8) return 15;
    for (uptr i = 5; i < 65; ++i)
        if (to[i] != original(i - 2)) return 16;
    return 0;
}

// Each expected byte comes from the original sequence, independent of copy
// direction, access width, and the implementation's loops.
[[noinline]] static i32 check_copy(in u32 d, in u32 s, in uptr di, in uptr si, in uptr n) {
    for (u32 op = 0u32; op < 2u32; ++op) {
        for (uptr i = 0uptr; i < 128uptr; ++i) actual[i] = original(i);
        const u8 *from = op == 0u32 ? source + 16uptr + si : actual + 16uptr + si;
        if (copy(d, s, actual + 16uptr + di, from, n, (bool)op) != (void *)(actual + 16uptr + di)) return 1;
        for (uptr i = 0uptr; i < 128uptr; ++i) {
            const u8 wanted = i >= 16uptr + di && i < 16uptr + di + n
                ? original(i - di + si) : original(i);
            if (actual[i] != wanted) return 2;
        }
    }
    return 0;
}

[[noinline]] static i32 check_pair(in u32 d, in u32 s) {
    for (uptr di = 0uptr; di <= 8uptr; di += alignment(d))
        for (uptr si = 0uptr; si <= 8uptr; si += alignment(s))
            for (uptr k = 0uptr; k < 27uptr; ++k) {
                const i32 status = check_copy(d, s, di, si, counts[k]);
                if (status) return status;
            }
    return 0;
}

[[noinline]] static i32 check_fill(in u32 d) {
    for (uptr di = 0uptr; di <= 8uptr; di += alignment(d)) {
        for (uptr k = 0uptr; k < 27uptr; ++k) {
            const uptr n = counts[k];
            for (i32 v = -1; v <= 769; v += 257) {
                for (uptr i = 0uptr; i < 128uptr; ++i) actual[i] = original(i);
                if (fill(d, actual + 16uptr + di, v, n) != (void *)(actual + 16uptr + di)) return 3;
                for (uptr i = 0uptr; i < 128uptr; ++i) {
                    const u8 wanted = i >= 16uptr + di && i < 16uptr + di + n ? (u8)v : original(i);
                    if (actual[i] != wanted) return 4;
                }
            }
        }
    }
    return 0;
}

[[noinline]] static i32 check_objects() {
    f32 from[4][4];
    f32 to[4][4];
    u8 *src = (u8 *)&from;
    u8 *dst = (u8 *)&to;
    for (uptr i = 0uptr; i < 64uptr; ++i) src[i] = original(i);
    $::memcpy(&to, &from, sizeof(to));
    for (uptr i = 0uptr; i < 64uptr; ++i)
        if (dst[i] != original(i)) return 6;
    $::memmove(to + 1, to, 48);
    for (uptr i = 0uptr; i < 64uptr; ++i)
        if (dst[i] != original(i < 16uptr ? i : i - 16uptr)) return 7;
    $::memset(&to, 511, sizeof(to));
    for (uptr i = 0uptr; i < 64uptr; ++i)
        if (dst[i] != 255u8) return 8;
    u8 *next_destination = actual;
    const u8 *next_source = source;
    uptr next_count = 0uptr;
    if ($::memcpy(next_destination++, next_source++, next_count++) != actual ||
        next_destination != actual + 1 || next_source != source + 1 || next_count != 1uptr) return 9;
    return 0;
}

[[noinline]] static i32 check_large() {
    u64 a[512];
    u64 b[512];
    u8 *src = (u8 *)a;
    u8 *dst = (u8 *)b;
    for (uptr i = 0uptr; i < sizeof(a); ++i) src[i] = original(i);
    $::memcpy(b, a, sizeof(a));
    for (uptr i = 0uptr; i < sizeof(a); ++i)
        if (dst[i] != original(i)) return 10;
    $::memmove(dst + 16, dst, 4079);
    for (uptr i = 0uptr; i < sizeof(a); ++i)
        if (dst[i] != original(i >= 16uptr && i < 4095uptr ? i - 16uptr : i)) return 11;
    $::memmove(src, src + 16, 4079);
    for (uptr i = 0uptr; i < sizeof(a); ++i)
        if (src[i] != original(i < 4079uptr ? i + 16uptr : i)) return 12;
    $::memset(b, 0x1234, sizeof(b) - 1uptr);
    for (uptr i = 0uptr; i < sizeof(b) - 1uptr; ++i)
        if (dst[i] != 0x34u8) return 13;
    return 0;
}

global i32 test_entry() {
    const i32 large_status = check_large();
    if (large_status) return large_status;
    const i32 object_status = check_objects();
    if (object_status) return object_status;
    for (uptr i = 0uptr; i < 128uptr; ++i) {
        source[i] = original(i);
        actual[i] = original(i);
    }
    const i32 inline_status = check_inlined(actual, source);
    if (inline_status) return inline_status;
    copy_raised((raised_byte *)(actual + 1), (const raised_byte *)(source + 3), 64);
    for (uptr i = 1; i < 65; ++i)
        if (actual[i] != original(i + 2)) return 17;
    attributed_copy((u64 *)actual, (const u64 *)source);
    for (uptr i = 0; i < sizeof(actual); ++i)
        if (actual[i] != original(i)) return 18;
    for (u32 d = 0u32; d < 6u32; ++d) {
        for (u32 s = 0u32; s < 6u32; ++s) {
            const i32 status = check_pair(d, s);
            if (status) return status;
        }
        const i32 status = check_fill(d);
        if (status) return status;
    }
    if ($::memcpy((void *)0, (const void *)0, 0) != (void *)0 ||
        $::memmove((u32 *)0, (const u32 *)0, 0) != (u32 *)0 ||
        $::memset((u64 *)0, 513, 0) != (u64 *)0) return 5;
    return 0;
}

global u32 test_main() { return (u32)test_entry(); }
