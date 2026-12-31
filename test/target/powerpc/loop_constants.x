// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The second loop forms constants in two steps. When one moves in front of
// the loop, its high half has to be in a register that can be a base, which
// r0 is not, even if no reader of the whole constant asks for one. That the
// function compiles is the test.
struct record { u64 pair[2]; u8 low[8]; u8 tag; u8 high[16]; u32 last; };
static u16 first[12];
static u16 joined[32];
static u64 masks[33] = { 0 };
static u16 chosen;
static struct record records[3][2];
static const u64 table[16] = { 0 };
static const u32 counts[16] = { 0x85e5c1e3, 2, 3, 2, 170, 0, 3, 0, 2, 3, 1012346346, 2, 646805561, 3, 3, 1 };
static volatile u32 seen;

static struct record passed(struct record r, u32 x) {
    const i64 n = first[4];
    for (i64 i = 0; i < n; i++) {
    }
    return r;
}

[[abi("sysv_ppc"), noinline]] global u32 run(u32 a, u32 b, u32 c) {
    u64 wide[24] = { 0 };
    u32 narrow[24] = { 0 };
    for (u64 i = 2; i < 8; i++) {
        for (u64 j = 10; j-- > 2;) {
            first[0] = 11;
            masks[10 - i] &= (table[1] < 1);
            records[i & 1][1] = passed(records[0][0], 1);
        }
    }
    const u64 n = counts[12];
    u64 at = 0;
    while (at < n) {
        c = chosen ? seen : at ? at : table[at];
        joined[at] = narrow[at] | joined[0];
        ++at;
    }
    return c ^ wide[15] ^ narrow[18];
}

[[noinline]] global void choose(u32 a) {
    if (a > 7) chosen ^= 1;
}

global i32 test_main() { return seen ? (i32)run(1, 2, 3) : 0; }
