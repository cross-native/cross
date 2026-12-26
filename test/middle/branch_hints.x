// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void record(u32 *p, u32 x) {
    p[0] += x * 5;
    p[1] ^= x << 3;
}

[[noinline]] global void explicit_hint(u32 *p, u32 x) {
    if ($::expect(x == 2, 0)) record(p, x);
}

[[noinline]] global void arm(u32 *p, u32 x) {
    if (x == 2) [[unlikely]] record(p, x);
}

[[noinline]] global void other(u32 *p, u32 x) {
    if (x != 2) [[likely]] return;
    else { [[unlikely]] record(p, x); }
}

[[noinline]] global void repeat(u32 *p, u32 x) {
    while (x) [[unlikely]] {
        record(p, x);
        --x;
    }
}

[[noinline]] global void jump(u32 *p, u32 x) {
    if (x == 2) goto change;
    return;
    [[unlikely]] change: record(p, x);
}

[[noinline]] global void choose(u32 *p, u32 x) {
    switch (x) {
    [[likely]] case 3: return;
    case 2: record(p, x); break;
    [[unlikely]] default: p[0] = 0;
    }
}

[[noinline]] global void shared(u32 *p, u32 x) {
    switch (x) {
    case 1: [[fallthrough]];
    [[unlikely]] case 2: record(p, x); break;
    }
}

global u32 test_entry() {
    u32 p[2] = {0, 0};
    explicit_hint(p, 2);
    arm(p, 2);
    other(p, 2);
    repeat(p, 2);
    jump(p, 2);
    choose(p, 3);
    choose(p, 2);
    shared(p, 1);
    shared(p, 2);
    return p[0] != 80 || p[1] != 16;
}

global u32 test_main() { return test_entry(); }
