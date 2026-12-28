// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef i32 (*Operation)(i32);
struct Action { Operation run; };
[[noinline]] static i32 increment(i32 n) { return n + 1; }
[[noinline]] static i32 advance(i32 x) { return x + 1; }
[[noinline]] static i32 left(i32 n) { return n - 1; }
[[noinline]] static i32 right(i32 x) { return x - 1; }
[[unique_address, noinline]] static i32 separate(i32 x) { return x + 1; }
static struct Action actions[] = { { increment }, { advance }, { separate } };
static struct Action others[] = { { left }, { right } };
[[noinline]] static i32 same(Operation a, Operation b) { return a == b; }
[[noinline, export]] global i32 run(i32 i, i32 n) {
    if (same(others[i & 1].run, others[(i ^ 1) & 1].run)) return -1;
    return actions[i].run(n);
}
[[noinline, export]] global i32 empty_result() { return 0; }
[[noinline, export]] global void empty_action() {}
[[noinline, export]] global i32 duplicate() { return 0; }
[[noinline, export]] global i32 distinct() { return 1; }

global volatile u32 memo;
[[noinline, export]] global u32 first(u32 x) {
    x += 27;
    memo = x;
    x ^= x << 5;
    memo = x;
    x += x >> 4;
    memo = x;
    return x * 37;
}
[[noinline, export]] global u32 second(u32 x) {
    x ^= 29;
    memo = x;
    x ^= x << 5;
    memo = x;
    x += x >> 4;
    memo = x;
    return x * 37;
}
[[noinline, export]] global i32 host(i32 x) { memo = (u32)x; return 0; }

[[export]] global i32 test_main() {
    empty_action();
    if (first(2) != second(0) || !memo || host(5) != 0 || memo != 5) return 1;
    return run(0, 2) + run(1, 3) + run(2, 5) + empty_result() + duplicate() + distinct() - 14;
}
