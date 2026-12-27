// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 check_pair(u64 a, u64 b, u64 q, u64 r) {
    return a / b != q || a % b != r;
}

[[noinline]] global i32 check_signed(i64 a, i64 b, i64 q, i64 r) {
    return a / b != q || a % b != r;
}

global i32 test_main() {
    u64 last = 0xffffffffffffffffu64;
    if (check_pair(0, last, 0, 0) || check_pair(7, 8, 0, 7)) return 1;
    if (check_pair(last, 1, last, 0) || check_pair(last, last, 1, 0)) return 2;
    if (check_pair(last, 0x100000001u64, 0xffffffffu64, 0)) return 3;
    if (check_pair(0x8000000000000001u64, 0x80000000u64, 0x100000000u64, 1)) return 4;
    if (check_signed(-0x100000002i64, 3, -1431655766, 0)) return 5;
    if (check_signed(-17, 3, -5, -2) || check_signed(17, -3, -5, 2)) return 6;
    return 0;
}
