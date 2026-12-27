// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A register can hold a value and copies of it at once. An operation that
// borrows the register for a spilled operand brings all of them back.
struct Point { f32 x; i32 count; i16 kind; f32 at[9]; i8 mark; };
struct Outer { struct Point point; i32 rest; };
struct Wide { i32 first; u32 words[2]; struct Point point; };

static struct Point points[4];
static struct Outer outers[4];
static struct Wide wides[4];

[[noinline]] static u32 hash(const struct Point* point) {
    u32 sum = (u32)point->count * 31 + (u32)(i32)point->kind + (u32)(i32)point->mark;
    for (u32 i = 0; i < 9; i++) sum = sum * 31 + (u32)(i32)point->at[i];
    return sum * 31 + (u32)(i32)point->x;
}
[[noinline]] static struct Outer make(u32 seed) {
    struct Outer outer;
    outer.point.x = (f32)(i32)(seed & 1);
    outer.point.count = (i32)seed * 7;
    outer.point.kind = (i16)(seed * 3);
    for (u32 i = 0; i < 9; i++) outer.point.at[i] = (f32)(i32)(seed * i + 1);
    outer.point.mark = (i8)seed;
    outer.rest = (i32)seed;
    return outer;
}
[[noinline]] static u32 turn(u32 seed) {
    u32 sum = 1;
    for (u32 i = 0; i < 4; i++) outers[i] = make(seed + i);
    struct Point a = points[0];
    struct Outer whole = outers[3];
    struct Point b = whole.point;
    if (whole.point.at[1]) {
        points[0] = whole.point;
        wides[0] = wides[3];
    }
    for (u32 i = 0; i < 3; i++) {
        whole.point.at[6] = 11;
        sum = sum * 13 + hash(&b);
        struct Point held = a;
        a = b.x ? b : a;
        b = held;
    }
    sum = sum * 7 + hash(&a);
    return sum * 7 + hash(&whole.point) + (u32)whole.rest;
}
global u32 test_entry() {
    u32 sum = 0;
    for (u32 i = 0; i < 6; i++) sum = sum * 17 + turn(i);
    return sum != 4058185800;
}
