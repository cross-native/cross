// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void record(u32 *p, u32 x) {
    p[0] += x * 5;
    p[1] ^= x << 3;
}

[[noinline]] global void explicit_hint(u32 *p, u32 x) {
    if ($::expect(x == 2, 0)) record(p, x + (p[0] & 1));
}

[[noinline]] global void arm(u32 *p, u32 x) {
    if (x == 2) [[unlikely]] record(p, x + (p[0] & 1));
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

[[noinline, cold]] global void alert(u32 *p, u32 x) { p[0] ^= x; }
[[noinline]] static void leaf(u32 *p, u32 x) { p[1] += x; }
[[noinline]] static void private_path(u32 *p, u32 x) { leaf(p, x); }
[[noinline]] static void shared_path(u32 *p, u32 x) { p[1] += x * 2; }
[[noinline, hot]] static void kept_hot(u32 *p, u32 x) { p[0] += x; }

[[noinline]] global void indirect_error(u32 *p, u32 x) {
    if (x > 4) {
        record(p, x);
        if (x & 1) p[0] += 1;
        else p[1] += 1;
        private_path(p, x);
        shared_path(p, x);
        kept_hot(p, x);
        alert(p, x);
    }
    shared_path(p, x);
}

[[noinline]] global void ordinary(u32 *p, u32 x) {
    if (x > 4) {
        record(p, x);
        if (x & 1) alert(p, x);
    }
}

[[noreturn, noinline]] global void stop() { $::trap(); }

[[noinline]] global void ends(u32 *p, u32 x) {
    if (x > 9) {
        record(p, x);
        if (x & 1) ++p[0];
        else ++p[1];
        stop();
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
    if (p[0] != 80 || p[1] != 16) return 1;
    p[0] = p[1] = 0;
    indirect_error(p, 5);
    ordinary(p, 0);
    ends(p, 0);
    return p[0] != (31 ^ 5) || p[1] != 65;
}

global u32 test_main() { return test_entry(); }
