// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i64 touch(i64 *p, i32 i) {
    p[i] += 2;
    return p[i];
}

[[noinline]] global i64 local(i64 x, i32 i) {
    i64 a[4];
    a[i] = x;
    return touch(a, i);
}

[[noinline]] global i64 large(i64 x, i32 i) {
    i64 a[60];
    a[i] = x;
    return touch(a, i) + x;
}

[[noinline]] global i64 outside(i64 x, i32 i) {
    i64 a[62];
    a[i] = x;
    return touch(a, i) + x;
}

[[noinline]] global f64 bank(f64 x, f64 y, i32 i) {
    i64 a[52];
    a[i] = 5;
    return touch(a, i) + x + y;
}

global i32 test_main() {
    if (local(4, 3) != 6) return 1;
    if (large(7, 59) != 16 || outside(3, 61) != 8) return 2;
    if (bank(2.0, 3.0, 51) != 12.0) return 3;
    return 0;
}
