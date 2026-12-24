// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "loop_edge_probes.x"

[[noinline]] global void file_record(struct Batch *r, i32 k) {
    r->checksum += k + 1;
}

[[noinline]] global i32 mark(u32 *p, i32 count, u32 *preferred) {
    i32 total = 0;
    for (i32 i = 0; i < count; ++i) {
        if (p && (p == preferred || p[i] != 0)) {
            p[i] += 3;
            if (p[i] & 1) continue;
        }
        total += i + 1;
    }
    return total;
}

// The store changes the pointer tested on the next pass.
[[noinline]] global i32 clear_link(i32 **link, i32 **dest, i32 count) {
    i32 total = 0;
    for (i32 i = 0; i < count; ++i) {
        if (*link && **link == i) {
            *dest = (i32 *)0;
            continue;
        }
        total += *link ? **link : 5;
    }
    return total;
}

// A store between windows changes both the next load and its subtraction.
[[noinline]] global f32 advance(f32 *v, f32 *write, f32 base, f32 stop) {
    f32 sum = 0.0f32;
    for (i32 i = 0; i < 2; ++i) {
        f32 score = (v[i] - base) * (v[i+1] - base);
        if (score > stop) break;
        *write += 1.0f32;
        sum += score;
    }
    return sum;
}

global i32 test_entry() {
    struct Batch r = { 4, 0 };
    u32 flags[4] = { 32, 0, 32, 0 };
    u32 *nil = (u32 *)0;
    logger = 0;
    if (review_batch(&r, flags, nil) != 8 || r.checksum != 6) return 1;
    if (review_batch(&r, flags, flags) != 0 || r.checksum != 6) return 2;
    r.checksum = 0;
    if (review_batch(&r, nil, nil) != 20 || r.checksum != 10) return 3;
    logger = 1;
    r.checksum = 0;
    if (review_batch(&r, flags, flags) != 20 || r.checksum != 10) return 4;
    logger = 0;
    r.checksum = 0;
    if (sweep(&r, flags, nil, 32) != 8 || r.checksum != 6) return 15;
    if (sweep(&r, flags, flags, 32) != 0 || r.checksum != 6) return 16;
    if (sweep(&r, flags, nil, 64) != 44 || r.checksum != 16) return 17;
    r.checksum = 0;
    if (sweep(&r, nil, nil, 32) != 20 || sweep(&r, nil, flags, 32) != 60) return 18;
    struct Batch none = { 0, 5 };
    if (sweep(&none, flags, nil, 64) != 0 || none.checksum != 5) return 19;
    if (mark(flags, 4, nil) != 6 || flags[0] != 35 || flags[2] != 35) return 5;
    if (mark(flags, 4, flags) != 4 || flags[1] != 3 || flags[3] != 3) return 6;
    if (mark(nil, 4, nil) != 10 || mark(nil, 0, nil) != 0) return 7;
    i32 zero = 0;
    i32 *link = &zero;
    if (clear_link(&link, &link, 3) != 10 || link) return 8;

    struct Level v[3] = { {2.0f32, 3.0f32}, {4.0f32, 5.0f32}, {6.0f32, 7.0f32} };
    // Relative endpoints (1,2), (3,4), (5,6) give scores 11 and 39.
    if (limiter(v, 1.0f32, 10.0f32) != 3.0f32) return 9;
    if (limiter(v, 1.0f32, 11.0f32) != 14.0f32) return 10;
    if (limiter(v, 1.0f32, 39.0f32) != 53.0f32) return 11;
    f32 points[3] = { 2.0f32, 3.0f32, 4.0f32 };
    if (advance(points, &points[1], 1.0f32, 8.0f32) != 2.0f32 ||
        points[1] != 4.0f32) return 12;
    if (advance(points, &points[1], 1.0f32, 30.0f32) != 15.0f32 ||
        points[1] != 6.0f32) return 13;
    // The first product rounds to one before the subtraction of one.
    // Fusing it with the addition would instead leave -2^-46.
    struct Level rounded[3] = {
        { 0x1.000002p0f32, -1.0f32 },
        { 0x1.fffffcp-1f32, 1.0f32 },
        { 0.0f32, 0.0f32 }
    };
    if (limiter(rounded, 0.0f32, -0x1p-47f32) != 0x1p-23f32) return 14;
    return 0;
}

global i32 test_main() { return test_entry(); }
