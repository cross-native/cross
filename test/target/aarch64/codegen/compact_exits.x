// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

i32 noted[8] = { 0 };
i32 count = 0;

[[noinline, runtime_only]] static i32 note(i32 who, i32 what) {
    noted[count & 7] = who + what;
    count += 1;
    return count + what;
}

// Four exits under one frame, each with a result of its own.
[[noinline, runtime_only]] global i32 exits(i32 a, i32 b) {
    i32 x = note(a, 1);
    if (x == b) return note(x, 2) + a;
    i32 y = note(b, 3);
    if (y == a) return note(y, 4) ^ b;
    i32 z = note(a, 5) + note(b, 6);
    if (z == x) return z - y;
    return note(z, 7) + x + y;
}

// The path that returns early never sets up the frame.
[[noinline, runtime_only]] global i32 early(i32 a, i32 b) {
    if (a < 0) return b;
    i32 x = note(a, 1);
    if (x == b) return note(x, 2) + a + b;
    return note(b, 3) ^ a ^ x;
}

// The constant one is an argument, a result, and an incoming value of a join.
[[noinline, runtime_only]] global i32 constants(i32 a) {
    i32 kind = 1;
    (void)note(a, 1);
    if (a > 4) {
        (void)note(a, 2);
        kind = note(a, 1);
    }
    (void)note(kind, 3);
    (void)note(a, kind);
    return 1;
}

[[noinline, runtime_only]] global i32 unless(i32 a) {
    if ($::expect(!note(a, -1), 0)) (void)note(a, 9);
    return a;
}

// Neither failure is expected, so they share their exit for speed too.
[[noinline, runtime_only]] global i32 checked(i32 a, i32 b) {
    i32 x = note(a, 1);
    if ($::expect(a < 0, 0)) return note(b, 2) + x;
    i32 y = note(b, x);
    if ($::expect(y < 0, 0)) return note(a, 2) + x;
    return note(y, 3) - x;
}

global u32 test_main() {
    if (exits(10, 2) != 14) return 1;
    count = 0;
    if (exits(5, 9) != 14) return 2;
    count = -16;
    if (exits(100, 100) != -3) return 10;
    count = 0;
    if (exits(7, 1) != 19) return 11;
    count = 0;
    if (early(-1, 7) != 7 || count != 0) return 3;
    if (early(3, 2) != 9 || count != 2) return 4;
    count = 0;
    if (early(6, 1) != 1 || count != 2) return 5;
    count = 0;
    if (constants(3) != 1 || count != 3 || noted[0] != 4 || noted[1] != 4 || noted[2] != 4) return 6;
    count = 0;
    if (constants(6) != 1 || count != 5 || noted[1] != 8 || noted[3] != 7 || noted[4] != 10) return 7;
    count = 0;
    if (unless(4) != 4 || count != 2 || noted[1] != 13) return 8;
    if (unless(4) != 4 || count != 3) return 9;
    count = 0;
    if (checked(-1, 2) != 6 || checked(1, 2) != 4 || count != 5) return 12;
    count = -20;
    if (checked(1, 2) != -33 || count != -17) return 13;
    return 0;
}
