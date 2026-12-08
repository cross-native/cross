// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct pair { u64 a; u64 b; };

[[abi("aapcs64")]] {
    global u32 c_vcheck(in u32 count, in void *arguments);
    global u32 c_check(in u32 count, ...);
    global u32 c_calls();
    typedef u32 (*walker)(in u32 count, ...);

    [[noinline, variadic(void *arguments "va_list")]]
    global u32 cross_forward(in u32 count, ...) {
        return c_vcheck(count, arguments);
    }

    [[noinline, variadic(void *arguments "va_list")]]
    global u32 cross_stack(in u64 a, in u64 b, in u64 c, in u64 d,
                          in u64 e, in u64 f, in u64 g, in u64 h, in u64 i, ...) {
        if (a + b + c + d + e + f + g + h + i != 45u64) return 91u32;
        return c_vcheck(3u32, arguments);
    }

    // Two va_list bindings are two records, both at the first unnamed argument.
    [[noinline, variadic(void *first "va_list", void *second "va_list")]]
    global u32 cross_twice(in u32 count, ...) {
        const u32 status = c_vcheck(count, first);
        return status != 0u32 ? status : c_vcheck(count, second);
    }

    // $::variadic_start rebuilds the record on each pass.
    [[noinline, variadic(void *arguments "va_list")]]
    global u32 cross_passes(in u32 passes, in u32 count, ...) {
        for (u32 pass = 0u32; pass < passes; pass++) {
            $::variadic_start(arguments);
            const u32 status = c_vcheck(count, arguments);
            if (status != 0u32) return status;
        }
        return 0u32;
    }

    [[noinline, variadic(void *overflow "__stack", void *top "__gr_top", i32 offset "__gr_offs")]]
    global u64 cross_first(in u32 named, ...) {
        if (named != 71u32 || offset != -56i32) return 0u64;
        return *(u64 *)((u8 *)top + offset);
    }

    [[noinline, variadic(void *arguments "va_list")]]
    global u32 cross_pair(in struct pair named, in u32 count, ...) {
        if (named.a != 12u64 || named.b != 34u64) return 92u32;
        return c_vcheck(count, arguments);
    }
}

volatile u32 selector = 0u32;
global u32 test_main() {
    if (c_calls() != 0u32) return 1u32;
    if (c_check(3u32, -77i32, 0xfedcba9876543210u64, (i128)-123456789i64) != 0u32) return 2u32;
    if (cross_forward(3u32, -77i32, 0xfedcba9876543210u64, (i128)-123456789i64) != 0u32) return 3u32;
    if (c_check(10u32, 1u64, 2u64, 3u64, 4u64, 5u64, 6u64, 7u64, 8u64, 9u64, 10u64) != 0u32) return 4u32;
    if (cross_forward(10u32, 1u64, 2u64, 3u64, 4u64, 5u64, 6u64, 7u64, 8u64, 9u64, 10u64) != 0u32) return 5u32;
    walker target = cross_forward;
    if (selector != 0u32) target = c_check;
    if (target(10u32, 1u64, 2u64, 3u64, 4u64, 5u64, 6u64, 7u64, 8u64, 9u64, 10u64) != 0u32) return 6u32;
    if (cross_first(71u32, 0x87654321abcdef01u64) != 0x87654321abcdef01u64) return 7u32;
    if (cross_twice(10u32, 1u64, 2u64, 3u64, 4u64, 5u64, 6u64, 7u64, 8u64, 9u64, 10u64) != 0u32) return 8u32;
    if (cross_passes(3u32, 10u32, 1u64, 2u64, 3u64, 4u64, 5u64, 6u64, 7u64, 8u64, 9u64, 10u64) != 0u32) return 9u32;
    return 0u32;
}
