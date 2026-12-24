// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Calls through pointers that a profile shows to reach one function mostly.
// usual_targets.prof counts lines from each function's first one.

typedef i32 (*Operation)(i32);
struct Range { i32 low; i32 high; };
typedef struct Range (*Bounds)(i32, out i32);
typedef void (*Update)(i32 *, i32);

global i32 thrice(i32 x) { return x * 3; }
global i32 quarter(i32 x) { return x >> 2; }
global struct Range around(i32 x, out i32 width) {
    struct Range r = { x - 2, x + 3 };
    width = 5;
    return r;
}
global struct Range below(i32 x, out i32 width) {
    struct Range r = { 0, x };
    width = x;
    return r;
}
global void advance(i32 *p, i32 x) { *p += x; }
global void retreat(i32 *p, i32 x) { *p -= x; }

[[noinline]] global i32 total(const Operation *f, i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i)
        sum += f[i & 7](i);
    return sum;
}

[[noinline]] global i32 spread(const Bounds *f, i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i) {
        i32 width;
        struct Range r = f[i & 7](i, width);
        sum += r.high * 2 - r.low + width;
    }
    return sum;
}

[[noinline]] global i32 update(const Update *f, i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i)
        f[i & 7](&sum, i);
    return sum;
}

// No function reaches half of these calls.
[[noinline]] global i32 even(const Operation *f, i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i)
        sum += f[i & 1](i);
    return sum;
}

global i32 test_entry() {
    Operation operations[8];
    Bounds bounds[8];
    Update updates[8];
    i32 sum = 0, spreads = 0, updated = 0, halves = 0;
    for (i32 i = 0; i < 8; ++i) {
        const bool rare = i == 5;
        operations[i] = rare ? quarter : thrice;
        bounds[i] = rare ? below : around;
        updates[i] = rare ? retreat : advance;
    }
    for (i32 i = 0; i < 40; ++i) {
        const i32 usual = i & 7;
        sum += usual == 5 ? i >> 2 : i * 3;
        spreads += usual == 5 ? i * 3 : (i + 3) * 2 - (i - 2) + 5;
        updated += usual == 5 ? -i : i;
    }
    if (total(operations, 40) != sum) return 1;
    if (spread(bounds, 40) != spreads) return 2;
    if (update(updates, 40) != updated) return 3;
    const Operation both[2] = { thrice, quarter };
    for (i32 i = 0; i < 20; ++i) halves += i & 1 ? i >> 2 : i * 3;
    if (even(both, 20) != halves) return 4;
    return 0;
}

global i32 test_main() { return test_entry(); }
