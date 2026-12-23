// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Constants that a register may still hold where they are read again, and
// ones that calls, other values, or another path take away.
struct Item { i32 kind, level, state, count; f32 speed; };
static i32 noted[4];
static i32 notes;

[[noinline]] global i32 note(in i32 value) {
    noted[notes & 3] = value;
    notes++;
    return value ^ 5;
}
[[noinline]] global i32 compare(in const struct Item* a, in const struct Item* b, in const struct Item* c) {
    if (a->kind == 12345) return 1;
    if (b->kind == 12345) return 2;
    if (c->kind == 12345) return 3;
    return 0;
}
[[noinline]] global void fill(inout struct Item item, in i32 which) {
    if (which == 3) item.state = 3;
    else item.state = 9;
    if (item.level == 3) item.count = 3;
    item.speed = 1.0f32;
}
// The constant is formed on one path only.
[[noinline]] global i32 one_path(in i32 a, inout i32 b) {
    if (a > 0) b = 4321;
    return b == 4321 ? a : 4321;
}
// A call may change the register, and passes the constant.
[[noinline]] global i32 across(in i32 a, in i32 b) {
    i32 sum = 0;
    if (a == 31) { sum += note(31); sum += note(31); }
    if (b == 31) { sum += note(a); sum = sum == 31 ? 31 : sum + 31; }
    return sum;
}
[[noinline]] global i32 looped(in const struct Item* items, in i32 n) {
    i32 found = 0;
    for (i32 i = 0; i < n; i++) {
        if (items[i].kind == 700) found += items[i].level;
        else if (items[i].state == 700) found -= items[i].count;
        else if (items[i].count == 700) found ^= items[i].level;
        if ((found & 3) == 3) found += note(700);
    }
    return found;
}
[[noinline]] global f32 floating(in f32 x, in f32 y, in i32 k) {
    f32 r = x;
    if (k > 4) r = r * 0.75f32 + y;
    if (y > 0.75f32) r = r - 0.75f32;
    return r * 0.75f32 + (f32)k;
}
// The counter starts at the constant and leaves it.
[[noinline]] global u32 counted(in u32 n, in u32 limit) {
    u32 i = 600u32, sum = 0u32;
    while (i < 600u32 + n) { sum += i ^ limit; i++; }
    return limit == 600u32 ? sum : i == 600u32 ? 600u32 : sum + 600u32;
}

global i32 test_entry() {
    struct Item items[4] = {
        { .kind = 700, .level = 3, .state = 1, .count = 2, .speed = 0.0f32 },
        { .kind = 1, .level = 5, .state = 700, .count = 9, .speed = 0.0f32 },
        { .kind = 12345, .level = 6, .state = 2, .count = 700, .speed = 0.0f32 },
        { .kind = 3, .level = 8, .state = 4, .count = 5, .speed = 0.0f32 },
    };
    if (compare(&items[2], &items[0], &items[1]) != 1 || compare(&items[0], &items[2], &items[1]) != 2 ||
        compare(&items[0], &items[1], &items[2]) != 3 || compare(&items[0], &items[1], &items[3]) != 0) return 1;
    if (looped(items, 4) != 1386 || noted[0] != 700 || noted[1] != 700 || notes != 2) return 2;
    fill(items[0], 3);
    fill(items[1], 4);
    if (items[0].state != 3 || items[0].count != 3 || items[1].state != 9 || items[1].count != 9 ||
        items[0].speed != 1.0f32) return 3;
    i32 b = 7;
    if (one_path(-2, b) != 4321 || b != 7 || one_path(2, b) != 2 || b != 4321 || one_path(-3, b) != -3) return 4;
    if (across(31, 31) != 3 * (31 ^ 5) + 31 || across(31, 2) != 2 * (31 ^ 5) || across(26, 31) != 31 ||
        across(1, 2) != 0) return 5;
    if (floating(2.0f32, 1.0f32, 5) != (2.5f32 - 0.75f32) * 0.75f32 + 5.0f32 ||
        floating(4.0f32, 0.5f32, 4) != 7.0f32) return 6;
    if (counted(3u32, 600u32) != 3u32 || counted(0u32, 1u32) != 600u32 || counted(2u32, 0u32) != 1801u32) return 7;
    return 0;
}
global i32 test_main() { return test_entry(); }
