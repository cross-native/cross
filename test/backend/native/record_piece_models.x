// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct words { u32 a; u32 b; };
struct quad { u64 a; u64 b; u64 c; u64 d; };

#ifdef CUSTOM_X86
[[abi("go_internal"), noinline]]
global struct words make_registers(u32 seed) {
    struct words result;
    result.a = seed + 17u32;
    result.b = seed * 17u32;
    return result;
}

[[abi("stack_result_abi"), noinline]]
global struct words make_stack(u32 seed) {
    struct words result;
    result.a = seed + 57u32;
    result.b = seed * 57u32;
    return result;
}
#endif

[[noinline]] global struct quad make_cross(u64 seed) {
    struct quad result;
    result.a = seed + 1u64;
    result.b = seed ^ 0xfedcba0987654321u64;
    result.c = seed << 7u32;
    result.d = seed - 3u64;
    return result;
}

[[noinline]] static struct words choose(u32 seed) {
    struct words result;
    if (seed & 1u32) {
        result.a = seed + 2u32;
        result.b = seed << 4u32;
    } else {
        result.a = seed + 3u32;
        result.b = seed << 5u32;
    }
    return result;
}

volatile global u32 input = 0x87654321u32;

global u32 test_entry() {
    const u32 seed = input;
    const u64 wide = 0x1234560000000000u64 | (u64)seed;
    struct quad cross = make_cross(wide);
    if (cross.a != wide + 1u64 || cross.b != (wide ^ 0xfedcba0987654321u64) ||
        cross.c != wide << 7u32 || cross.d != wide - 3u64) return 1u32;
    struct words chosen = choose(seed);
    if (chosen.a != seed + 2u32 || chosen.b != seed << 4u32) return 2u32;
    chosen = choose(seed + 1u32);
    if (chosen.a != seed + 4u32 || chosen.b != (seed + 1u32) << 5u32) return 3u32;
#ifdef CUSTOM_X86
    struct words regs = make_registers(seed);
    if (regs.a != seed + 17u32 || regs.b != seed * 17u32) return 4u32;
    struct words stacked = make_stack(seed);
    if (stacked.a != seed + 57u32 || stacked.b != seed * 57u32) return 5u32;
#endif
    return 0u32;
}

global u32 test_main() { return test_entry(); }
