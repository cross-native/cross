// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile i32 word = 10;
[[noinline]] global i32 pick(i32 a, i32 b, i32 c) { return a != 0 ? b : c; }
[[noinline]] global i32 change(i32 n) {
    word = pick(n, word, 9);
    return word + n + 1;
}
global i32 test_main() {
    if (change(1) != 12) return 1;
    return change(0) != 10;
}
