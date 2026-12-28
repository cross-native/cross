// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[runtime_only, noinline]] global u32 word_dot(in const u32* left, in const u32* right,
                                in u32 n, in u32 sum) {
    for (u32 i = 0; i < n; ++i) sum += left[i] * right[i];
    return sum;
}

[[runtime_only, noinline]] global i32 word_subdot(in const i32* left, in const i32* right,
                                  in u32 n, in i32 sum) {
    for (u32 i = 0; i < n; ++i) sum -= left[i] * right[i];
    return sum;
}

[[runtime_only, noinline]] global u32 quotient(in u32 value, in u32 divisor) {
    return value / divisor + value % divisor;
}

[[runtime_only, noinline]] global u32 mixed_quotient(in const u32* left, in const u32* right,
                                     in u32 n, in u32 sum) {
    for (u32 i = 0; i < n; ++i) {
        const u32 divisor = right[i] | 1u32;
        sum += (left[i] / divisor) * right[i];
    }
    return sum;
}

[[runtime_only, noinline]] global u32 mixed_call(in const u32* left, in const u32* right,
                                 in u32 n, in u32 sum) {
    for (u32 i = 0; i < n; ++i) {
        sum += quotient(left[i], right[i] | 1u32) * right[i];
    }
    return sum;
}

[[runtime_only, noinline]] global f32 strided_dot(in const f32* left, in const f32* right,
                                    in u32 n, in u32 column) {
    f32 sum = 0.0f32;
    for (u32 i = 0; i < n; ++i) {
        sum += left[i] * right[i * 24u32 + column];
    }
    return sum;
}

[[runtime_only, noinline]] global f32 strided_base_dot(in const f32* left,
                                                       in const f32* right, in u32 n) {
    f32 sum = 0.0f32;
    for (u32 i = 0; i < n; ++i) {
        sum += left[i] * right[i * 24u32];
    }
    return sum;
}

[[runtime_only, noinline]] global u32 visit_links(in const u16* early, in const u16* late,
                                                 in u16 node, in u32 mask) {
    u32 total = 0u32;
    while (node != 0u16) {
        total += (u32)node;
        if (((u32)node & mask) != 0u32) node = early[node];
        else node = late[node];
    }
    return total;
}

[[runtime_only, noinline]] global u32 merge_halfword(in const i16* negative,
                                                     in const u16* positive,
                                                     in u32 choose_negative) {
    u16 value;
    if (choose_negative) value = (u16)*negative;
    else value = *positive;
    return (u32)value + 1u32;
}

static const f32 fleft[3] = {2.0f32, -3.0f32, 7.0f32};
static const u32 lhs[5] = {0xffffffffu32, 0x7fffffffu32, 0xdeadbeefu32, 17u32, 0x80000000u32};
static const u32 rhs[5] = {3u32, 0xfffffffdu32, 0x80000001u32, 19u32, 0xffffffffu32};
static const i32 slhs[5] = {-1, 0x7fffffff, (i32)0xdeadbeefu32, 17, (i32)0x80000000u32};
static const i32 srhs[5] = {3, -3, (i32)0x80000001u32, 19, -1};

[[runtime_only, noinline]] global i64 signed_pair(i32 a, i32 b, i32 c, i32 d) {
    return (i64)a * b + (i64)c * d;
}

[[runtime_only, noinline]] global u64 unsigned_pair(u32 a, u32 b, u32 c, u32 d) {
    return (u64)a * b + (u64)c * d;
}

global u32 test_entry() {
    if (signed_pair(3, -17, -2147483647, 5) != -10737418286i64) return 16;
    if (unsigned_pair(0xffffffffu32, 3, 0xfffffffeu32, 5) != 0x7fffffff3u64) return 17;
    if (word_dot(lhs, rhs, 0, 0x80000000u32) != 0x80000000u32) return 1;
    if (word_dot(lhs, rhs, 1, 1u32) != 0xfffffffeu32) return 2;
    if (word_dot(lhs, rhs, 5, 0x12345678u32) != 0x70e216aau32) return 3;
    if ((u32)word_subdot(slhs, srhs, 5, -7) != 0xa1523fc7u32) return 4;
    if (mixed_quotient(lhs, rhs, 5, 0x12345678u32) != 0x92345678u32) return 5;
    if (mixed_call(lhs, rhs, 5, 0x12345678u32) != 0xf0e216acu32) return 6;
    if (quotient(0xa3u32, 16u32) != 13u32) return 7;
    f32 fright[50] = {};
    fright[1] = 5.0f32;
    fright[25] = 2.0f32;
    fright[49] = -3.0f32;
    if (strided_dot(fleft, fright, 0, 1) != 0.0f32) return 8;
    if (strided_dot(fleft, fright, 3, 1) != -17.0f32) return 9;
    if (strided_base_dot(fleft, fright + 1, 0) != 0.0f32) return 10;
    if (strided_base_dot(fleft, fright + 1, 3) != -17.0f32) return 11;
    u16 early[3] = {0u16, 2u16, 0u16};
    u16 late[3] = {0u16, 0u16, 0u16};
    if (visit_links(early, late, 1u16, 1u32) != 3u32) return 12;
    if (visit_links(early, late, 0u16, 1u32) != 0u32) return 13;
    i16 negative = -2i16;
    if (merge_halfword(&negative, early + 1, 1u32) != 65535u32) return 14;
    if (merge_halfword(&negative, early + 1, 0u32) != 3u32) return 15;
    return 0;
}

global u32 test_main() { return test_entry(); }
