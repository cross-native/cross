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

static const f32 fleft[3] = {2.0f32, -3.0f32, 7.0f32};
static const u32 lhs[5] = {0xffffffffu32, 0x7fffffffu32, 0xdeadbeefu32, 17u32, 0x80000000u32};
static const u32 rhs[5] = {3u32, 0xfffffffdu32, 0x80000001u32, 19u32, 0xffffffffu32};
static const i32 slhs[5] = {-1, 0x7fffffff, (i32)0xdeadbeefu32, 17, (i32)0x80000000u32};
static const i32 srhs[5] = {3, -3, (i32)0x80000001u32, 19, -1};

global u32 test_entry() {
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
    return 0;
}

global u32 test_main() { return test_entry(); }
