// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct packet [[packed]] { u8 prefix:3; u128 value:128; u8 suffix:5; };
struct signed_packet [[packed]] { u8 prefix:6; i128 value:125; u8 suffix:5; };

$::static_assert(sizeof(struct packet) == 17, "no padding");
global struct packet image = { 5, 0xFEDCBA98765432100123456789ABCDEFu128, 21 };
global struct signed_packet negative = { 49, -3i128, 15 };

static i32 check(u64 hi, u64 lo) {
    u128 value = ((u128)hi << 64) | lo;
    struct packet p = { 2, value, 17 };
    if (p.value != value || p.prefix != 2 || p.suffix != 17) return 1;
    p.value ^= ~0u128;
    if (p.value != ~value || p.prefix != 2 || p.suffix != 17) return 2;
    struct signed_packet q = { 49, -3i128, 15 };
    if (q.value != -3i128) return 3;
    q.value = (i128)(1u128 << 124);
    if (q.value != -(1i128 << 124) || q.prefix != 49 || q.suffix != 15) return 4;
    return 0;
}

$::static_assert(check(0xFEDCBA9876543210u64, 0x0123456789ABCDEFu64) == 0, "field projection");

global i32 test_entry() {
    if (image.prefix != 5 || image.suffix != 21 ||
        image.value != 0xFEDCBA98765432100123456789ABCDEFu128) return 5;
    if (negative.value != -3i128 || negative.prefix != 49 || negative.suffix != 15) return 6;
    return check((u64)(image.value >> 64), (u64)image.value);
}
global i32 test_main() { return test_entry(); }
