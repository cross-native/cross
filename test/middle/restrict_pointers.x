// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// What a restrict parameter tells about memory. Each function reads an
// integer, stores to another pointer and reads the integer again. In the
// `*_apart` functions the store cannot reach it, so one load serves both.
// In the `*_meet` functions it may, and test_main lets it.

struct Holder { i32 *at; u32 count; };

[[noinline]] global i32 read_apart(const i32 *restrict p, i32 *q) {
    const i32 first = *p;
    *q = 5;
    return first + *p;
}

[[noinline]] global i32 write_apart(const i32 *p, i32 *restrict q) {
    const i32 first = *p;
    *q = 5;
    return first + *p;
}

// The pointer is based on `p` either way.
[[noinline]] global i32 choice_apart(const i32 *restrict p, i32 *q, bool second) {
    const i32 *const r = second ? p + 2 : p;
    const i32 first = *r;
    *q = 5;
    return first + *r;
}

// So is one that walks: the loop reads each element once.
[[noinline]] global i32 walk_apart(const i32 *restrict p, i32 *q, u32 n) {
    i32 sum = 0;
    do {
        sum += *p;
        *q = sum;
        sum ^= *p++;
    } while (--n);
    return sum;
}

// A vector that the loop cannot change is loaded in front of it.
typedef f32 Four [[ext_vector_type(4)]];
[[noinline]] global void gain(Four *restrict p, const Four *k, u32 n) {
    do {
        *p = *p * *k;
        p++;
    } while (--n);
}

[[noinline]] global i32 plain_meet(const i32 *p, i32 *q) {
    const i32 first = *p;
    *q = 5;
    return first + *p;
}

[[noinline]] global i32 element_meet(i32 *restrict p, u32 at) {
    i32 *const q = p + at;
    const i32 first = *p;
    *q = 5;
    return first + *p;
}

[[noinline]] global i32 number_meet(i32 *restrict p, uptr at) {
    i32 *const q = (i32 *)((uptr)p + at);
    const i32 first = *p;
    *q = 5;
    return first + *p;
}

// The pointer may be either.
[[noinline]] global i32 choice_meet(const i32 *restrict p, i32 *q, bool other) {
    const i32 *const r = other ? q : p;
    const i32 first = *r;
    *q = 5;
    return first + *r;
}

// A copy of `p` comes back from memory,
[[noinline]] global i32 memory_meet(i32 *restrict p, i32 **to, i32 **from) {
    *to = p;
    i32 *const q = *from;
    const i32 first = *p;
    *q = 5;
    return first + *p;
}

// from a function,
[[noinline]] global i32 *same(i32 *p) { return p; }
[[noinline]] global i32 call_meet(i32 *restrict p) {
    i32 *const q = same(p);
    const i32 first = *p;
    *q = 5;
    return first + *p;
}

// and from a record.
[[noinline]] global struct Holder hold(i32 *p) { return (struct Holder){p, 1}; }
[[noinline]] global i32 record_meet(i32 *restrict p) {
    const struct Holder h = hold(p);
    const i32 first = *p;
    *h.at = 5;
    return first + *p;
}

// The contract ends with the call, which is part of its caller here.
static inline i32 take(i32 *restrict p) { return *p += 1; }
[[noinline]] global i32 inline_meet(i32 *p, i32 *q) {
    const i32 first = take(p);
    *q = 5;
    return first + *p;
}

global i32 test_main() {
    i32 a[4] = {1, 2, 3, 4}, b = 0;
    i32 *home = &b;
    if (read_apart(a, &b) != 2 || b != 5) return 1;
    b = 0;
    if (write_apart(a, &b) != 2 || b != 5) return 2;
    if (choice_apart(a, &b, true) != 6 || choice_apart(a, &b, false) != 2) return 3;
    if (walk_apart(a, &b, 4) != 0 || b != 4) return 4;
    Four four[3] = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}}, twice = 2;
    gain(four, &twice, 3);
    if (four[0][0] != 2 || four[1][2] != 14 || four[2][3] != 24) return 13;
    if (plain_meet(a, a) != 6) return 5;
    a[0] = 1;
    if (element_meet(a, 0) != 6 || element_meet(a, 1) != 10 || a[1] != 5) return 6;
    a[0] = 1;
    if (number_meet(a, 0) != 6) return 7;
    a[0] = 1;
    if (choice_meet(&b, a, true) != 6) return 8;
    a[0] = 1;
    if (memory_meet(a, &home, &home) != 6) return 9;
    a[0] = 1;
    if (call_meet(a) != 6) return 10;
    a[0] = 1;
    if (record_meet(a) != 6) return 11;
    a[0] = 1;
    return inline_meet(a, a) == 7 ? 0 : 12;
}

global i32 test_entry() { return test_main(); }
