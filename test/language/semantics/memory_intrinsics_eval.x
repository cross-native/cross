// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static i32 evaluate_bytes() {
    u8 a[8] = {1,2,3,4,5,6,7,8};
    u8 b[8] = {};
    if ($::memcpy(b, a, 8) != b) return 1;
    if ($::memmove(b + 1, b, 7) != b + 1) return 2;
    if (b[0] != 1 || b[1] != 1 || b[7] != 7) return 3;
    $::memmove(b, b + 1, 7);
    if (b[0] != 1 || b[6] != 7) return 4;
    $::memset((void *)a, 259, 3);
    if (a[0] != 3 || a[2] != 3 || a[3] != 4) return 5;
    u32 x = 0x12345678u32;
    u32 y = 0u32;
    $::memcpy(&y, &x, sizeof(x));
    if (x != y) return 6;
    $::memset(&y, 0, sizeof(y));
    if (y != 0u32) return 7;
    $::memcpy((void *)0, (const void *)0, 0);
    $::memmove((void *)0, (const void *)0, 0);
    $::memset((void *)0, -1, 0);
    u8 text[4] = {};
    $::memcpy(text, "abc", 4);
    if (text[0] != 97 || text[3] != 0) return 8;
    return 0;
}
$::static_assert(evaluate_bytes() == 0, "translation-time byte operations");
global const i32 evaluated = $::eval(evaluate_bytes());
