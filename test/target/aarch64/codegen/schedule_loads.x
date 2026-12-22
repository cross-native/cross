// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u64 chain(u64 **p, u64 *q) {
    u64 a = **p;
    u64 b = *q;
    return a ^ b ^ (*p)[4];
}

[[noinline, runtime_only]]
global u64 ordered(u64 **p, volatile u64 *q) {
    u64 a = **p;
    u64 b = *q;
    return a ^ b ^ (*p)[4];
}

[[noinline, runtime_only]]
global u64 relaxed(u64 **p, u64 [[atomic]] *q) {
    u64 a = **p;
    u64 b = $::atomic_load(q, $::memory::relaxed);
    return a ^ b ^ (*p)[4];
}

[[noinline, runtime_only]]
global u64 store(u64 **p, u64 *q, u64 *dest) {
    u64 a = **p;
    *dest = a + 1;
    u64 b = *q;
    return a ^ b;
}

global u32 test_main() {
    u64 x[5] = {57, 0, 0, 0, 0};
    u64 y = 12;
    u64 *p = x;
    u64 [[atomic]] cell = 12;
    if (chain(&p, &y) != 53 || chain(&p, x) != 0) return 1;
    if (ordered(&p, &y) != 53) return 2;
    if (store(&p, &y, &y) != 3 || y != 58) return 3;
    if (relaxed(&p, &cell) != 53) return 4;
    return 0;
}
