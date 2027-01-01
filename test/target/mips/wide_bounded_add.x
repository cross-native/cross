// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("o32"), noinline]]
static u64 mix(in u64 x, in u32 y) {
    return (x ^ (u64)y) * 0x9e3779b97f4a7c15u64;
}

[[noinline]]
global u32 checksum(in u32 a, in u32 b, in u32 c) {
    u64 upper = ((u64)a << 32) | (u64)(b ^ 0x9e3779b9u32);
    u64 bits = ((u64)c << 29) ^ (u64)b ^ 0x0123456789abcdefu64;
    u64 count = (u64)$::ctz((~bits) << 36);
    u64 field = ($::rotl((u64)b, a) / 0x200u64) % 0x1000000000u64;
    field = field ^ (((upper ^ count) + 0xa0fac2ec4f3fb12eu64) == 0u64
                     ? 0xffffffffffffffffu64 : 0u64);
    u64 mixed = (u64)(u16)count;
    mixed = mixed ^ mix(count, (u32)mixed ^ 0x7fffffu32);
    return (u32)(count ^ (count >> 32)) ^ (u32)(field ^ (field >> 32)) ^
           (u32)(mixed ^ (mixed >> 32));
}

// Replacing this choice with a shift and an addition after wide
// arithmetic expansion would leave a 64-bit sum on a 32-bit target.
[[noinline, runtime_only]]
global u64 choose(in u32 bits) {
    if (bits & 1u32) return 5u64;
    return 1u64;
}

global u32 test_entry() {
    if (choose(0u32) != 1u64 || choose(3u32) != 5u64) return 5u32;
    if (checksum(1, 3, 5) != 0xb5bda86fu32) return 1u32;
    if (checksum(63, 0x76543210u32, 0) != 0xb5a03d63u32) return 2u32;
    if (checksum(32, 0xffffffffu32, 16) != 0x4a3da860u32) return 3u32;
    if (checksum(29, 0x12345670u32, 7) != 0xd2bda86au32) return 4u32;
    return 0u32;
}
