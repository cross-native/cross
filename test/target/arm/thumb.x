// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 (*Operation)(u32);
[[noinline]] global u32 mask(u32 n) { return (n & 0x55555555u32) + 2345; }
[[naked, clobber("r1", "r2", "r3")]]
global u32 reverse_bytes(u32 n) {
    $::_rev(n, n);
    $::_ret();
}

global Operation volatile handlers[2] = {mask, reverse_bytes};

[[noinline]] global u32 tail(Operation f, u32 x) {
    [[musttail]] return f(x);
}

struct Cell { u32 key, x, y, z; };
[[noinline]] global u32 lookup(struct Cell *cells, u16 *base, u32 k) {
    return cells[k].key + base[1500] + base[-128];
}

[[noinline]] global u32 choose(u32 k) {
    static const label paths[2] = {choose::first, choose::second};
    goto paths[k];
    first: return 17;
    second: return 21;
}

[[noinline]] global u32 three(u32 a, u32 b) { return a * 3 + b; }
[[noinline]] global u32 seven(u32 a) { return a * 7; }

global i32 test_main() {
    if (handlers[0] != mask || handlers[1] != reverse_bytes) return 1;
    if (tail(handlers[1], 0x12345678u32) != 0x78563412u32) return 2;
    if (handlers[0](0xaaaaaaaau32) != 2345) return 3;
    struct Cell cells[2];
    u16 data[1629];
    cells[1].key = 8;
    data[1628] = 7;
    data[0] = 2;
    if (lookup(cells, &data[128], 1) != 17) return 4;
    if (choose(0) + choose(1) != 38) return 5;
    if (three(5, 0xfffffff0u32) != 0xffffffffu32 || seven(0x30000001u32) != 0x50000007u32) return 6;
    return 0;
}
