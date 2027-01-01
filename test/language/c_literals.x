// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// C's `u` and `f` suffixes, `{0}`, and the predeclared `true` and `false`.
#if !true || false || 3u < 2u || 0xffffffffffffffffu < 1u
#error wrong condition
#endif
#define true_or(x) (true || (x))

static u32 width<T>(T value) { return (u32)sizeof(value); }
$::static_assert(sizeof(1u) == 4 && sizeof(4294967295u) == 4, "first fits u32");
$::static_assert(sizeof(4294967296u) == 8 && sizeof(0xffffffffffffffffU) == 8, "then u64");
$::static_assert(sizeof(0x10000000000000000u) == 16 && 0b11u == 3 && 017u == 15 && 1_000u == 1000, "then u128");
$::static_assert(0u - 1u == 4294967295u && 2654435761u * 3u == 3668339987u, "wraps as u32");
$::static_assert(sizeof(0.5f) == 4 && 0x1p3f == 8.0f && 1e2F == 100.0f && 0x1f == 31, "f32");
$::static_assert(0x1.8f == 1.55859375 && sizeof(0x1.8f) == 8, "f is a digit before the exponent");
$::static_assert(true && !false && sizeof(true) == 1 && true + true == 2, "constants");
enum flags { set = true, clear = false };
$::static_assert(set == 1 && clear == 0, "enumerators");
[[noinline]] static u32 selected(bool which) { switch (which) { case true: return 3u; default: return 4u; } }

struct point { i32 x; i32 y; };
struct line { struct point a; struct point b; };
struct table { i32 cells[65]; struct line edge; u32 used; };
typedef f32 f32x4 [[vector_size(16)]];
struct lanes { f32x4 v; u32 n; };
union either { struct point p; u64 raw; };

static struct table empty = {0};
static struct line lines[3] = {0};
static i32 grid[2][3] = {0};
static i32 open[][4] = {0};
$::static_assert(sizeof(open) == 16, "one row");
static const bool table_of[3] = { true, false, true };
static bool flag = true;
static struct point plain = {0};

namespace own {
    static const i32 true = 7;
    [[noinline]] static i32 get() { return true; }
}
[[noinline]] static i32 hidden(i32 false) { return false; }
[[noinline]] static bool negate(bool value) { return value == false; }
[[noinline]] static i32 loop(i32 n) {
    while (true) {
        if (n > 100) return n;
        n += n + 1;
    }
}
[[noinline]] static i32 locals(i32 seed) {
    struct table t = {0};
    struct line l = {0};
    struct lanes v = {0};
    union either u = {0};
    i32 m[2][2] = {0};
    t.cells[3] = seed;
    i32 sum = 0;
    for (u32 i = 0u; i < 65u; i++) sum += t.cells[i];
    bool done = false;
    if (!done) done = true_or(seed == 0);
    return sum + l.b.y + (i32)v.v[2] + (i32)v.n + (i32)u.raw + m[1][1] + (done ? 1 : 0);
}
global i32 test_main() {
    if (own::get() != 7 || hidden(5) != 5) return 1;
    if (negate(true) || !negate(false)) return 2;
    if (loop(3) != 127) return 3;
    if (locals(40) != 41) return 4;
    if (empty.cells[64] || empty.edge.b.y || empty.used || lines[2].b.y || grid[1][2] || open[0][3] || plain.y) return 5;
    if (!flag || !table_of[0] || table_of[1]) return 6;
    u32 hash = 12345u;
    if ((hash * 2654435761u) >> 26 != 30u && (hash * 2654435761u) >> 26 == 64u) return 7;
    f32 half = 0.5f;
    if (half * 4.0f != 2.0f) return 8;
    if (width(true) != 1 || width(1u) != 4) return 9;
    if (selected(true) != 3 || selected(false) != 4) return 10;
    return 0;
}
global i32 test_entry() { return test_main(); }
