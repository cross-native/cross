// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The const of a parameter's own cell is no part of a function's type.
typedef u32 (*Callback)(const u32 *, u32, u32);

static u32 scaled(const u32 *const at, const u32 index, u32 factor) { return at[index] * factor; }
static u32 shifted(const u32 *at, u32 index, const u32 count) { return at[index] << count; }
static u32 plain(const u32 *at, u32 index, u32 more) { return at[index] + more; }

static const Callback table[3] = { scaled, shifted, plain };
static Callback chosen = shifted;

[[noinline]] static Callback pick(u32 index) { return index == 0 ? scaled : index == 1 ? shifted : plain; }
[[noinline]] static u32 through(Callback call, const u32 *at, u32 index) { return call(at, index, 3); }
[[noinline]] static u32 other(u32 (*call)(const u32 *const, const u32, const u32), const u32 *at) { return call(at, 1, 2); }

global i32 test_main() {
    const u32 values[3] = { 5, 7, 11 };
    if (through(scaled, values, 0) != 15 || through(shifted, values, 1) != 56 || through(plain, values, 2) != 14) return 1;
    for (u32 i = 0; i < 3; i++) {
        if (pick(i) != table[i]) return 2;
        if (pick(i)(values, 2, 1) != table[i](values, 2, 1)) return 3;
    }
    if (chosen(values, 0, 4) != 80) return 4;
    chosen = pick(2);
    if (chosen(values, 0, 4) != 9 || other(chosen, values) != 9 || other(scaled, values) != 14) return 5;
    return 0;
}

global u32 test_entry() { return (u32)test_main(); }
