// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The dirty callback can change both the bound and the flag. A read of
// the indexed word is legal only on the arm that consumes it.
global u32 words[4];
global i32 enabled;
global void (*revise)(i32 *, u32);
global volatile i32 visits;

u32 device_flag [[address(0x40400000)]];
[[weakref("unprovided_flag")]] u32 optional_flag;

[[noinline, runtime_only]]
global u32 guarded_storage(in const u8 *tags, in const u32 *pointer, in u32 n) {
    u32 sum = 5;
    for (u32 i = 0; i < n; ++i) {
        if (tags[i] == 1) sum += device_flag;
        if (tags[i] == 2) sum ^= optional_flag;
        if (tags[i] == 3) sum += *pointer;
    }
    return sum;
}

[[noinline]]
static void shorten(in i32 *bound, in u32 value) {
    ++visits;
    *bound = 3;
    enabled = 1;
    words[2] = value;
}

[[noinline, runtime_only]]
global u32 guarded_index(in u32 index, in const u8 *tags, in i32 *bound) {
    u32 sum = 9u32;
    for (i32 i = 0; i < *bound; ++i) {
        if (!tags[i]) continue;
        if (tags[i] == 2) revise(bound, sum);
        if (enabled) sum += words[index];
    }
    return sum;
}

[[noinline, runtime_only]]
global u32 flag_alias(in i32 *bound, in const u8 *tags, in u8 *flag_byte) {
    u32 bits = 0;
    for (i32 i = 0; i < *bound; ++i) {
        if (tags[i] == 1) *flag_byte = 0;
        else if (tags[i] == 2) revise(bound, 0u32);
        if (enabled) bits |= 1u32 << (u32)i;
    }
    return bits;
}

global i32 test_entry() {
    const u8 skip[4] = {0, 1, 0, 1};
    const u8 change[4] = {0, 2, 1, 1};
    i32 bound = 0;
    revise = &shorten;
    if (guarded_index(0x10000000u32, (const u8 *)1uptr, &bound) != 9u32) return 1;
    bound = 4;
    enabled = 0;
    if (guarded_index(0x10000000u32, skip, &bound) != 9u32) return 2;
    visits = 0;
    if (guarded_index(2u32, change, &bound) != 27u32 || bound != 3 || visits != 1) return 3;
    i32 one = 1;
    u32 low = ((u8 *)&one)[0] ? 0u32 : 3u32;
    bound = 4;
    enabled = 1;
    if (flag_alias(&bound, change, (u8 *)&enabled + low) != 3u32 ||
        bound != 3 || enabled != 0 || visits != 2) return 4;
    const u8 none[3] = {0, 0, 0};
    const u8 ordinary[3] = {3, 0, 3};
    u32 value = 17;
    if (guarded_storage(none, (const u32 *)1uptr, 3) != 5 ||
        guarded_storage(ordinary, &value, 3) != 39) return 5;
    return 0;
}
