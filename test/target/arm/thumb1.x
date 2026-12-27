// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 (*Operation)(u32);

[[naked]] global u32 identity(u32 x) {
    $::_ret();
}

[[noinline]] global u32 leading(u32 x) {
    return $::clz(x);
}
global Operation volatile callbacks[2] = {leading, identity};

[[noinline]] global u32 jump(u32 x) {
    [[musttail]] return leading(x);
}

[[noinline]] global u32 through(Operation f, u32 x) {
    [[musttail]] return f(x);
}

[[noinline]] global u64 frame(u64 a, u64 b, u64 c, u64 d) {
    volatile u64 slots[300];
    slots[0] = a + b;
    slots[299] = c - d;
    return (slots[0] ^ slots[299]) + callbacks[1](5);
}

[[noinline]] global f64 scaled(f64 x) {
    return (x - 2.0) * 7.5;
}

// At -O0 the incoming link goes to a frame slot.
[[noinline]] global uptr site(i16 key, u32 x) {
    return (uptr)$::return_address() + (uptr)(u32)key * x;
}

global i32 test_main() {
    if (jump(4) != 29 || through(callbacks[0], 0) != 32) return 1;
    if (callbacks[1] != identity || callbacks[1](15) != 15) return 2;
    if (frame(0xffffffffu64, 1, 0x100000001u64, 2) != 0x200000004u64) return 3;
    if (scaled(-1.0) != -22.5) return 4;
    uptr first = site(3, 0), second = site(0, 7);
    if (first == 0 || first == second) return 5;
    return 0;
}
