// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Generic calls deduce from arrays whose bounds their initializers give.
struct Point { i32 x; i32 y; };
enum { FIRST, LAST = 6 };
typedef i32 Open[];

[[noinline]] static u32 size<T>(const T *place) { return (u32)sizeof(*place); }
[[eval_only]] static u32 measured<T>(const T *place) { return (u32)sizeof(*place); }
static i32 same(i32 x) { return x; }

global const i32 open[] = { 1, 2, 3 };
global const i32 named[] = { [LAST] = 1, [2] = 5, 6 };
global const i32 ranged[] = { [1 ... (8)] = 1 };
global const struct Point points[] = { { 1, 2 }, { .y = 3 } };
global const u8 *const names[] = { "abc", "d", "ef" };
global const u8 text[] = { "ab" "cd" };
global const i32 based[] = { open, [1] = 9 };
global i32 (*const calls[])(i32) = { same, &same };
global Open first = { 1, 2 };
global Open second = { 1, 2, 3 };
global const u32 sizes[] = { measured(&open), measured(&second), measured(&text) };

static u32 globals() {
    if (size(&open) != 12) return 1;
    if (size(&named) != 28) return 2;
    if (size(&ranged) != 36) return 3;
    if (size(&points) != 2 * sizeof(struct Point)) return 4;
    if (size(&names) != 3 * sizeof(uptr)) return 5;
    if (size(&text) != 5) return 6;
    if (size(&calls) != 2 * sizeof(uptr)) return 7;
    if (size(&first) != 8 || size(&second) != 12) return 8;
    if (size(&sizes) != 12 || sizes[0] != 12 || sizes[1] != 12 || sizes[2] != 5) return 9;
    return based[2] != 3 || sizeof(based) != 12;
}

[[noinline]] static u32 locals(i32 x) {
    i32 a[] = { x, 2, 3 };
    static const i32 b[] = { 1, 2, 3, 4 };
    const u8 *c[] = { "a", "b" };
    Open d = { x, 1 }, e = { 1, 2, x };
    u8 f[] = "abc";
    i32 g[] = { [LAST] = x };
    struct Point h[] = { { x, 1 } };
    if (size(&a) != 12 || size(&b) != 16) return 11;
    if (size(&c) != 2 * sizeof(uptr)) return 12;
    if (size(&d) != 8 || size(&e) != 12) return 13;
    if (size(&f) != 4 || size(&g) != 28) return 14;
    return size(&h) != sizeof(struct Point);
}

global i32 test_entry() {
    const u32 result = globals();
    return (i32)(result ? result : locals(5));
}
global i32 test_main() { return test_entry(); }
