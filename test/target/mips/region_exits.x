// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls on two of the paths, each group of them in its own frame: record
// leaves the caller's values in their volatile registers.
static i32 last;
[[noinline]] global i32 record(in i32 value) {
    last = value;
    return value ^ 5;
}

[[noinline]] global i32 outcomes(in i32 first, in i32 second) {
    i32 sum = 0;
    if (first == 31) { sum += record(30); sum += record(32); }
    if (second == 31) { sum += record(first); sum = sum == 31 ? 37 : sum + 31; }
    return sum;
}
