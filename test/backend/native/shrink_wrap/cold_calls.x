// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 adjust(i32 *p, i32 delta) {
    *p += delta;
    return *p + 3;
}

[[noinline]] global i32 guarded(i32 *p, i32 limit, i32 left, i32 right) {
    if ($::expect(*p < limit, 0))
        adjust(p, limit);
    p[1] = left;
    p[2] = right;
    return p[3] + limit + left - right;
}

[[noinline]] global f64 mix(f64 a, f64 b, f64 c) {
    return a * b - c;
}

[[noinline]] global f64 scaled(f64 x, f64 y, f64 factor) {
    if ($::expect(factor < 0.0, 0))
        factor = mix(x, y, factor);
    return (x + factor) * y;
}

// Both calls rejoin the loop. A final call can reuse the return address.
[[noinline]] global i32 repeat(i32 *p, i32 count) {
    i32 sum = 0;
    for (i32 i = 0; i < count; ++i) {
        if ($::expect(i == 2, 0)) adjust(p, i);
        sum += *p;
        if ($::expect(i == 5, 0)) adjust(p, sum);
    }
    return adjust(p, sum);
}

[[noinline, noreturn]] global void stop() { $::trap(); }

[[noinline]] global i32 checked(i32 *p, i32 code) {
    if ($::expect(code != 0, 0)) {
        adjust(p, code);
        if (code < 0) stop();
        if (code == 1) $::trap();
    }
    return *p + code;
}

// Each cold path must restore before the next test. Both can run.
[[noinline]] global i32 disjoint(i32 *p, i32 a, i32 b) {
    if ($::expect(a != 0, 0)) adjust(p, a);
    p[1] = *p;
    if ($::expect(b != 0, 0)) adjust(p, b);
    return *p;
}

global volatile i32 trips;
global volatile i32 visits;

[[noinline]] global void tick() { visits += 1; }

// No value needs a preserved register. Both transfers can leave the
// frame before the next test, including on a loop backedge.
[[noinline]] global i32 revisit() {
    if ($::expect(trips < 0, 0)) {
        tick();
        if (visits == -1) stop();
        if (visits == -2) $::trap();
        trips = -trips;
    }
    while (trips > 0) {
        trips -= 1;
        if ($::expect((trips & 1) != 0, 0)) tick();
    }
    return visits;
}

// Dispatch to two handlers and a call-free arm. Only the fallback
// calls and retries the dispatch.
[[noinline]] global i32 retry(i32 *p, i32 x, i32 y, i32 z) {
    for (;;) {
        if (*p == 1) return adjust(p, x) - y;
        if (*p == 2) return adjust(p, y) + x;
        if (*p == 3) {
            if ($::expect(p[1] < 0, 0)) adjust(p, y);
            if (p[2] == 0) adjust(p, x);
            return *p + x + y + z;
        }
        adjust(p, 1);
    }
}

// The two predecessors of a shared MIPS call prepare different
// arguments on the stack. Both need the frame before the stores.
[[noinline]] global i32 many(i32 a, i32 b, i32 c, i32 d, i32 e, i32 f) {
    return a * b + c * d + e * f;
}

[[noinline]] global i32 share(i32 x, i32 y) {
    if ($::expect(x == 1, 0)) return many(2, 3, 4, 5, 6, x) + 1;
    if ($::expect(x == 2, 0)) return many(2, 3, 4, 5, 6, y) + 1;
    if ($::expect(x == 3, 0)) return many(2, 3, 4, 5, 6, x) + 1;
    return x + y;
}

global i32 test_entry() {
    i32 data[4] = {9, 0, 0, 9};
    if (guarded(data, 4, 21, 2) != 32 || data[1] != 21 || data[2] != 2) return 1;
    if (guarded(data, 10, 6, 7) != 18 || data[1] != 6 || data[2] != 7) return 2;
    if (scaled(4.0, 5.0, 2.0) != 30.0 || scaled(4.0, 5.0, -2.0) != 130.0) return 3;
    data[0] = 1;
    if (repeat(data, 8) != 68 || data[0] != 65) return 4;
    if (checked(data, 0) != 65 || checked(data, 5) != 75) return 5;
    data[0] = 3;
    if (disjoint(data, 0, 0) != 3 || data[1] != 3) return 6;
    if (disjoint(data, 1, 0) != 4 || data[1] != 4) return 7;
    if (disjoint(data, 0, 2) != 6 || data[1] != 4) return 8;
    if (disjoint(data, 2, 3) != 11 || data[1] != 8) return 9;
    visits = 0;
    trips = -10;
    if (revisit() != 6 || trips != 0) return 10;
    trips = 5;
    if (revisit() != 8 || trips != 0) return 11;
    data[0] = 0;
    if (retry(data, 7, 4, 6) != 7 || data[0] != 8) return 12;
    data[0] = 3;
    if (retry(data, 7, 4, 6) != 20) return 13;
    data[1] = -1;
    data[2] = 0;
    if (retry(data, 7, 4, 6) != 31 || data[0] != 14) return 14;
    if (share(1, 7) != 33 || share(2, 7) != 69 || share(3, 7) != 45 || share(4, 7) != 11) return 15;
    return 0;
}

global i32 test_main() { return test_entry(); }
