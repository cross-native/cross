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
    return *p + limit + left - right;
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

global i32 test_entry() {
    i32 data[3] = {9, 0, 0};
    if (guarded(data, 4, 21, 2) != 32 || data[1] != 21 || data[2] != 2) return 1;
    if (guarded(data, 10, 6, 7) != 28 || data[1] != 6 || data[2] != 7) return 2;
    if (scaled(4.0, 5.0, 2.0) != 30.0 || scaled(4.0, 5.0, -2.0) != 130.0) return 3;
    data[0] = 1;
    if (repeat(data, 8) != 68 || data[0] != 65) return 4;
    if (checked(data, 0) != 65 || checked(data, 5) != 75) return 5;
    return 0;
}

global i32 test_main() { return test_entry(); }
