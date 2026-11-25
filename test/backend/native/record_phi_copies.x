// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Ticket { u32 code; f32 rate; u32 stamp; };

[[noinline]] global void issue(in struct Ticket *p) {
    p->code = 4;
    p->rate = 1.5f32;
    p->stamp = 0x2468ace1u32;
}

[[noinline]] global void choose(in struct Ticket *outp,
                                in const struct Ticket *saved, in i32 use_saved) {
    struct Ticket value;
    if (use_saved) value = *saved;
    else issue(&value);
    *outp = value;
}

// The conditional expression joins record values even with SRA enabled.
[[noinline]] global void pick(in struct Ticket *outp, in const struct Ticket *a,
                              in const struct Ticket *b, in i32 which) {
    *outp = which ? *a : *b;
}

// Swapping whole records on a backedge also exercises the parallel-copy
// temporary. Check the bytes adjacent to each destination as well.
struct Bytes<uptr N> { u8 data[N]; };
struct Guarded<uptr N> { u8 before; struct Bytes<N> value; u8 after; };

[[noinline]] global void rotate<T>(in T *left, in T *right, in u32 turns) {
    T a = *left;
    T b = *right;
    for (u32 i = 0; i < turns; ++i) {
        T saved = a;
        a = b;
        b = saved;
    }
    *left = a;
    *right = b;
}

global i32 check_swap<uptr N>() {
    struct Guarded<N> left;
    struct Guarded<N> right;
    left.before = 0xa1; left.after = 0xb2;
    right.before = 0xc3; right.after = 0xd4;
    for (uptr i = 0; i < N; ++i) {
        left.value.data[i] = (u8)(11 + i);
        right.value.data[i] = (u8)(97 - i);
    }
    rotate(&left.value, &right.value, 3);
    for (uptr i = 0; i < N; ++i) {
        if (left.value.data[i] != (u8)(97 - i) ||
            right.value.data[i] != (u8)(11 + i)) return 1;
    }
    return left.before != 0xa1 || left.after != 0xb2 ||
           right.before != 0xc3 || right.after != 0xd4;
}

global i32 test_entry() {
    struct Ticket saved = {9, -2.0f32, 0x13579bdfu32};
    struct Ticket result;
    choose(&result, &saved, 1);
    if (result.code != 9 || result.rate != -2.0f32 ||
        result.stamp != 0x13579bdfu32) return 1;
    choose(&result, &saved, 0);
    if (result.code != 4 || result.rate != 1.5f32 ||
        result.stamp != 0x2468ace1u32) return 2;
    struct Ticket selected;
    pick(&selected, &result, &saved, 1);
    if (selected.stamp != 0x2468ace1u32) return 3;
    pick(&selected, &result, &saved, 0);
    if (selected.stamp != 0x13579bdfu32) return 4;
    if (check_swap<3>()) return 5;
    if (check_swap<10>()) return 6;
    if (check_swap<19>()) return 7;
    return 0;
}

global i32 test_main() { return test_entry(); }
