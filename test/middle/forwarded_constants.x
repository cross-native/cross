// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Constants that pass through memory and make later operations constant.
// test_main returns zero when the values and the final memory agree.

struct Pair { i32 first, second; };
static i32 one;
static i32 four[4];
static struct Pair pair;

static u32 failures;
static void expect(bool holds) { failures += holds ? 0u32 : 1u32; }

[[noinline]] global void add_twice() { one = 7; one += 3; }
[[noinline]] global void add_through(i32 *p) { *p = 7; *p += 3; }
[[noinline]] global i32 members() { pair.first = 5; pair.second = pair.first * 4; return pair.second - pair.first; }
[[noinline]] global i32 around_branch(i32 c) { four[1] = 6; if (c) four[2] = 9; return four[1] * 7; }
[[noinline]] global i32 decides(i32 c) { four[0] = 3; if (four[0] > 2) return c; return four[3]; }
// The loop writes what the first store set.
[[noinline]] global i32 changed_in_loop(i32 n) {
    one = 2;
    for (i32 i = 0; i < n; ++i) one += four[i & 3] + one * 8;
    return one << 3;
}

global u32 test_main() {
    add_twice();
    expect(one == 10);
    i32 local = 0;
    add_through(&local);
    add_through(&four[3]);
    expect(local == 10 && four[3] == 10 && members() == 15 && pair.first == 5 && pair.second == 20);
    expect(around_branch(0) == 42 && four[2] == 0 && around_branch(1) == 42 && four[2] == 9);
    expect(decides(77) == 77 && four[0] == 3);
    // 2 -> 18 + 3 = 21 -> 189 + 6 = 195
    expect(changed_in_loop(0) == 16 && changed_in_loop(2) == 1560);
    return failures;
}

global u32 test_entry() { return test_main(); }
