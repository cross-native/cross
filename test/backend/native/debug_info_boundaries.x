// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 count_bits(i64 mask, u32 total, const u8 *flags, u32 n) {
    for (u32 i = 0; i < n; i++) {
        if (flags[i] != 0) {
            total += (u32)(mask != 0) + total;
        } else {
            total ^= flags[i + 1];
        }
    }
    return total;
}

global u32 combine(u32 x, u32 y);
global u32 endings(u32 x, u32 y, u32 a) {
    u32 v = 0;
    if (a != 0) {
        v = combine(x, y);
        x += (v & 255); // First arm
        y = v ^ y;
    } else {
        v = combine(y, x);
        x += (v & 255); // Second arm
        y = v + y;
    }
    return x * y;
}

struct Pair { u32 x, y; };
static struct Pair pair(u32 x, u32 y) {
    struct Pair p = {x, y};
    return p;
}
global u32 consume(struct Pair p);
global u32 sample(u32 arg);
static u32 (*slot)(u32) = sample;
global u32 pass_record(u32 value, u32 count) {
    value = 41;
    u32 first = consume(pair(count, value));
    value = 37;
    u32 second = slot(first + count);
    return first ^ second;
}

global u32 through_stub(u32 (*callee)(u32), u32 n) {
    return callee(n) ^ 7;
}

global u32 check(u32 x);
global u32 scale_word(u32 h, u32 b) {
    u32 v = check(b);
    h = h * 31;
    b = 23;
    return check(h + b + v);
}

global u32 write_pair(u32 *dst, u32 first_word, u32 y) {
    dst[0] = first_word;
    dst[1] = y;
    first_word = 0;
    return y + first_word;
}
