// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A sum that a loop carries across a call and the function returns. Its last
// value would fit the result's register, but then each pass copies it back.

global uptr seen;
global i32 inputs[8] = {1, 2, 3, 4, 5, 6, 7, 8};
[[noinline]] global uptr step(uptr x) { seen = seen + 1; return x * 3; }

[[noinline]] global uptr total(uptr n) {
    uptr sum = step(n);
    const i32 *p = inputs;
    for (; n != 0; --n) { sum += step((uptr)*p); ++p; }
    return sum;
}

global i32 test_entry() { return total(3) != 27 || seen != 4; }
global i32 test_main() { return test_entry(); }
