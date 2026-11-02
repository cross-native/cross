// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Absolute values, minimums, maximums, and selects of variables and against
// zero, signed and unsigned, of 32 and 64 bits, with operands at the limits
// (an absolute value only where it does not overflow), and a list walk that
// keeps a minimum distance. test_entry returns zero when every result
// matches; it runs with -fno-eval-calls.

[[noinline, runtime_only]] global i32 abs32(in i32 x) {
    return x < 0 ? -x : x;
}
[[noinline, runtime_only]] global i32 abs32_if(in i32 x) {
    i32 r = x;
    if (r < 0) {
        r = -r;
    }
    return r;
}
[[noinline, runtime_only]] global i32 abs32_ge(in i32 x) {
    return x >= 0 ? x : -x;
}
[[noinline, runtime_only]] global i64 abs64(in i64 x) {
    return x <= 0 ? -x : x;
}
[[noinline, runtime_only]] global i32 min32(in i32 a, in i32 b) {
    return a < b ? a : b;
}
[[noinline, runtime_only]] global i32 max32(in i32 a, in i32 b) {
    return a > b ? a : b;
}
[[noinline, runtime_only]] global u32 minu32(in u32 a, in u32 b) {
    return a < b ? a : b;
}
[[noinline, runtime_only]] global u32 maxu32(in u32 a, in u32 b) {
    u32 r = a;
    if (b > r) {
        r = b;
    }
    return r;
}
[[noinline, runtime_only]] global i64 min64(in i64 a, in i64 b) {
    return a < b ? a : b;
}
[[noinline, runtime_only]] global u64 maxu64(in u64 a, in u64 b) {
    return a > b ? a : b;
}
[[noinline, runtime_only]] global u32 pick(in u32 c, in u32 a, in u32 b) {
    return c != 0u32 ? a : b;
}
[[noinline, runtime_only]] global i32 pick_less(in i32 x, in i32 y, in i32 a,
                                                in i32 b) {
    return x < y ? a : b;
}
[[noinline, runtime_only]] global u32 keep_if(in u32 c, in u32 a) {
    return c > 7u32 ? a : 0u32;
}
[[noinline, runtime_only]] global u32 keep_unless(in u32 c, in u32 a) {
    return c > 7u32 ? 0u32 : a;
}
[[noinline, runtime_only]] global u64 pick64(in u32 c, in u64 a, in u64 b) {
    return c == 0u32 ? b : a;
}
// Two selects of one condition.
[[noinline, runtime_only]] global u32 pick_two(in i32 x, in u32 a, in u32 b,
                                               in u32 c, in u32 d) {
    const u32 p = x < 0 ? a : b;
    const u32 q = x < 0 ? c : d;
    return p * 3u32 + q;
}

struct node {
    struct node *next;
    i16 x;
    i16 y;
};

// The nearest distance from px, while every x steps one way.
[[noinline, runtime_only]] global u32 walk(in struct node *head, in u32 frame,
                                           in i32 px) {
    u32 best = 0x7fffffffu32;
    for (struct node *n = head; n != 0; n = n->next) {
        i32 dx = n->x - px;
        if (dx < 0) {
            dx = -dx;
        }
        if ((u32)dx < best) {
            best = (u32)dx;
        }
        n->x = (i16)(n->x + ((frame & 4u32) != 0u32 ? 1 : -1));
    }
    return best;
}

global u32 test_entry() {
    const i32 min_i32 = -2147483647 - 1;
    const i64 min_i64 = -9223372036854775807i64 - 1i64;
    const u32 max_u32 = 0xffffffffu32;
    const u64 max_u64 = 0xffffffffffffffffu64;

    if (abs32(0) != 0 || abs32(-1) != 1 || abs32(1) != 1) return 1u32;
    if (abs32(min_i32 + 1) != 2147483647 || abs32(2147483647) != 2147483647) {
        return 2u32;
    }
    if (abs32_if(-5) != 5 || abs32_if(7) != 7 || abs32_if(-2147483647) != 2147483647) {
        return 3u32;
    }
    if (abs32_ge(0) != 0 || abs32_ge(-9) != 9 || abs32_ge(9) != 9) return 4u32;
    if (abs64(0i64) != 0i64 || abs64(-1i64) != 1i64 ||
        abs64(min_i64 + 1i64) != 9223372036854775807i64 ||
        abs64(-4294967296i64) != 4294967296i64 || abs64(3i64) != 3i64) {
        return 5u32;
    }
    if (min32(-1, 0) != -1 || min32(min_i32, 2147483647) != min_i32 ||
        min32(5, 5) != 5 || min32(7, -7) != -7) {
        return 6u32;
    }
    if (max32(-1, 0) != 0 || max32(min_i32, 2147483647) != 2147483647 ||
        max32(-3, -2) != -2) {
        return 7u32;
    }
    if (minu32(max_u32, 0u32) != 0u32 || minu32(1u32, max_u32) != 1u32 ||
        minu32(0x80000000u32, 0x7fffffffu32) != 0x7fffffffu32) {
        return 8u32;
    }
    if (maxu32(max_u32, 0u32) != max_u32 || maxu32(0u32, 0u32) != 0u32 ||
        maxu32(0x80000000u32, 0x7fffffffu32) != 0x80000000u32) {
        return 9u32;
    }
    if (min64(min_i64, -1i64) != min_i64 || min64(-1i64, 0i64) != -1i64 ||
        min64(4294967296i64, 4294967295i64) != 4294967295i64) {
        return 10u32;
    }
    if (maxu64(max_u64, 0u64) != max_u64 || maxu64(1u64, 0x100000000u64) != 0x100000000u64) {
        return 11u32;
    }
    if (pick(0u32, 1u32, 2u32) != 2u32 || pick(max_u32, 1u32, 2u32) != 1u32 ||
        pick(0x80000000u32, max_u32, 0u32) != max_u32) {
        return 12u32;
    }
    if (pick_less(min_i32, 0, -1, 1) != -1 || pick_less(0, min_i32, -1, 1) != 1 ||
        pick_less(3, 3, 10, 20) != 20) {
        return 13u32;
    }
    if (keep_if(8u32, 0x12345678u32) != 0x12345678u32 || keep_if(7u32, max_u32) != 0u32 ||
        keep_if(max_u32, max_u32) != max_u32) {
        return 14u32;
    }
    if (keep_unless(8u32, 0x12345678u32) != 0u32 || keep_unless(0u32, max_u32) != max_u32 ||
        keep_unless(7u32, 99u32) != 99u32) {
        return 15u32;
    }
    if (pick64(1u32, max_u64, 0u64) != max_u64 || pick64(0u32, max_u64, 0x100000000u64) != 0x100000000u64) {
        return 16u32;
    }
    if (pick_two(-1, 1u32, 2u32, 3u32, 4u32) != 6u32 ||
        pick_two(0, 1u32, 2u32, 3u32, 4u32) != 10u32 ||
        pick_two(min_i32, max_u32, 0u32, max_u32, 0u32) != 0xfffffffcu32) {
        return 17u32;
    }

    struct node nodes[4];
    nodes[0].next = &nodes[1];
    nodes[1].next = &nodes[2];
    nodes[2].next = &nodes[3];
    nodes[3].next = 0;
    nodes[0].x = (i16)-32768;
    nodes[1].x = (i16)100;
    nodes[2].x = (i16)-7;
    nodes[3].x = (i16)32767;
    if (walk(&nodes[0], 4u32, 10) != 17u32) return 18u32;
    if (nodes[0].x != (i16)-32767 || nodes[3].x != (i16)-32768) return 19u32;
    if (walk(&nodes[0], 0u32, -32768) != 0u32) return 20u32;
    if (nodes[1].x != (i16)100 || walk(0, 0u32, 0) != 0x7fffffffu32) return 21u32;
    return 0u32;
}
