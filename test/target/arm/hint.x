// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 bump(u32 x) { return x + 1; }

[[noinline]] global u32 on_nonzero(u32 x) {
    if ($::expect(x != 0, 0)) return bump(x);
    return x;
}

[[noinline]] global u32 below(u32 x, u32 y) {
    if ($::expect(x < y, 1)) return bump(x);
    return y;
}

[[noinline]] global i32 negative(i32 x) {
    if (!$::expect(x < 0, 0)) return x;
    return (i32)bump((u32)x);
}

[[noinline]] global u32 keep(u32 x, u32 y) {
    u32 flag = x == y;
    if ($::expect(flag, 0)) x = bump(x);
    return x + flag;
}

global i32 test_main() {
    if (on_nonzero(0) != 0 || on_nonzero(3) != 4) return 1;
    if (below(1, 5) != 2 || below(5, 5) != 5 || below(0xffffffffu32, 1) != 1) return 2;
    if (negative(-5) != -4 || negative(3) != 3) return 3;
    return keep(7, 7) != 9 || keep(4, 5) != 4;
}
