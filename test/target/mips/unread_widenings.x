// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A comparison takes over the one widening of its result that is read. The
// widenings that nothing reads leave with the value they read.
struct Packet { u32 ready : 29; u64 words[3]; i32 inverse; i64 order; u8 bytes[16]; u8 tail[4]; };

static u32 table[12] = { 5 };
static u64 cells[32] = { 7 };
static struct Packet packet;

[[noinline]] static u32 fill(u32 x, i32 y) {
    u8 local[8] = { 9 };
    u32 step = 0;
    packet = (struct Packet){
        .ready = (bool)cells[0], .words = { local[0] }, .inverse = (i32)~x, .order = 1,
        .bytes = { (u8)(bool)x, (u8)y, (u8)(x | x), (u8)(x * x), 10, (u8)step, (u8)(0x80000000 - x), 1,
                   (u8)table[0], (u8)(step + (u32)y), (u8)y, (u8)packet.words[0], (u8)(step * 2147483647), 3, 1 },
        .tail = { local[0] },
    };
    for (u32 i = 0; i < 20; i++) cells[0]++;
    return x ^ (u32)y;
}
global u32 test_entry() {
    packet.words[0] = 21;
    if (fill(6, 3) != 5 || packet.ready != 1 || packet.words[0] != 9 || packet.inverse != -7) return 1;
    const u8 expected[16] = { 1, 3, 6, 36, 10, 0, 250, 1, 5, 3, 3, 21, 0, 3, 1, 0 };
    for (u32 i = 0; i < 16; i++) if (packet.bytes[i] != expected[i]) return i + 2;
    return cells[0] == 27 && packet.tail[0] == 9 ? 0 : 20;
}
