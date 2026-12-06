// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("aapcs64"), noinline, runtime_only]]
global u32 adjust_word(in u32 value) {
    return (value * 13u32) ^ (value >> 5);
}

[[abi("aapcs64"), noinline, runtime_only]]
global u32 join_after_call(in u32 left, in u32 right, in u32 limit) {
    u32 result = left + right + adjust_word(left);
    if (result > limit) {
        result += adjust_word(right);
    }
    return result ^ (left & right);
}

[[abi("aapcs64"), noinline, runtime_only]]
global u32 live_after_call(in u32 left, in u32 right, in u32 limit) {
    u32 result = left + right + adjust_word(left);
    if (result > limit) {
        result += adjust_word(left + 7u32);
    }
    return result ^ (left & right);
}

global u32 test_main() {
    for (u32 left = 1; left < 400; left += 11) {
        u32 right = left * 41u32;
        u32 base = left + right + ((left * 13u32) ^ (left >> 5));
        u32 mix = left & right;
        if (join_after_call(left, right, base) != (base ^ mix)) return 1;
        if (join_after_call(left, right, base - 1) !=
            ((base + ((right * 13u32) ^ (right >> 5))) ^ mix)) return 2;
        if (live_after_call(left, right, base) != (base ^ mix)) return 3;
        u32 later = left + 7u32;
        if (live_after_call(left, right, base - 1) !=
            ((base + ((later * 13u32) ^ (later >> 5))) ^ mix)) return 4;
    }
    return 0;
}
