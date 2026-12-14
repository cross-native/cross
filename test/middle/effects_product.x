// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static i32 setting;
static i32 sample;
static i32 other;

[[effects(writes(arguments)), noinline]]
global void fill(i32 *p, i32 value) { *p = value; }

[[effects(reads, writes(arguments)), noinline]]
global void configure(i32 *p) { *p = setting + 3; }

[[effects(reads(arguments)), noinline]]
global i32 lookup(i32 *p) { return *p; }

[[effects(reads), noinline]]
global i32 current() { return setting; }

[[noinline]]
global i32 path(i32 *p, i32 *q, i32 change) {
    i32 first = lookup(p);
    if (change) fill(q, 41);
    return first + lookup(p);
}

[[noinline]]
global i32 series(i32 *p, i32 n) {
    i32 sum = lookup(p);
    for (i32 i = 1; i < n; ++i) {
        sum += lookup(p);
        fill(p, i);
    }
    return sum;
}

[[noinline]]
global i32 setup(i32 value) {
    setting = value;
    i32 before = current();
    configure(&sample);
    if (sample != value + 3) return -1;
    setting = 19;
    return current() + before;
}

global u32 test_entry() {
    sample = 7;
    if (path(&sample, &sample, 0) != 14) return 1;
    if (path(&sample, &other, 1) != 14 || other != 41) return 2;
    if (path(&sample, &sample, 1) != 48 || sample != 41) return 3;
    if (series(&sample, 5) != 88 || sample != 4) return 4;
    if (setup(14) != 33 || sample != 17) return 5;
    return 0;
}

global u32 test_main() { return test_entry(); }
