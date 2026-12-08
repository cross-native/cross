// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Cross definitions forward their unnamed arguments through the va_list
// state of sysv_abi and ms_abi to C functions that take a va_list: glibc's
// vsnprintf and the GCC-compiled walkers of va_list_driver.c, which check
// unnamed argument k of each format (1-based) against its known value.

[[abi("sysv_abi")]] {
    i32 vsnprintf(in u8 *buffer, in uptr size, in const u8 *format, in void *arguments);
    u32 sysv_vcheck(in const u8 *format, in void *arguments);
}
[[abi("ms_abi")]] u32 ms_vcheck(in const u8 *format, in void *arguments);

[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global i32 cross_format(in u8 *buffer, in uptr size, in const u8 *format, ...) {
    return vsnprintf(buffer, size, format, arguments);
}

[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global u32 cross_sysv_forward(in const u8 *format, ...) {
    return sysv_vcheck(format, arguments);
}

// The named arguments use a floating register and every integer register,
// so the unnamed ones start in floating registers and on the stack.
[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global u32 cross_sysv_after(in f64 first, in i64 a, in i64 b, in i64 c,
                            in i64 d, in i64 e, in const u8 *format, ...) {
    if (first != 2.25 || a + b + c + d + e != 15i64) return 500u32;
    return sysv_vcheck(format, arguments);
}

// Each binding is built at entry, so two va_list bindings read the unnamed
// arguments independently, like two va_start calls in C.
[[abi("sysv_abi"), variadic(void *first "va_list", void *second "va_list")]]
global u32 cross_sysv_twice(in const u8 *format, ...) {
    const u32 status = sysv_vcheck(format, first);
    return status != 0u32 ? status : sysv_vcheck(format, second);
}

// Measures, then writes only when the whole text fits.
[[abi("sysv_abi"), variadic(void *measure "va_list", void *write "va_list")]]
global i32 cross_whole_format(in u8 *buffer, in uptr size, in const u8 *format, ...) {
    const i32 length = vsnprintf((u8 *)0, 0, format, measure);
    if (length < 0i32 || (uptr)length >= size) return -1i32;
    return vsnprintf(buffer, size, format, write);
}

[[abi("ms_abi"), variadic(void *first "va_list", void *second "va_list")]]
global u32 cross_ms_twice(in const u8 *format, ...) {
    const u32 status = ms_vcheck(format, first);
    return status != 0u32 ? status : ms_vcheck(format, second);
}

// $::variadic_start rebuilds a binding on each pass, like va_start inside a
// loop in C: formats into a size that doubles until the text fits, and
// returns 1000 * passes + the length.
[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global i32 cross_grow_format(in u8 *buffer, in const u8 *format, ...) {
    uptr size = 1;
    for (i32 passes = 1i32;; passes++) {
        $::variadic_start(arguments);
        const i32 length = vsnprintf(buffer, size, format, arguments);
        if (length < 0i32 || (uptr)length < size) return 1000i32 * passes + length;
        size *= 2;
    }
}

// Walks the unnamed arguments `passes` times through one binding.
[[abi("sysv_abi"), variadic(void *arguments "va_list")]]
global u32 cross_sysv_passes(in u32 passes, in const u8 *format, ...) {
    for (u32 pass = 0u32; pass < passes; pass++) {
        $::variadic_start(arguments);
        const u32 status = sysv_vcheck(format, arguments);
        if (status != 0u32) return status;
    }
    return 0u32;
}

[[abi("ms_abi"), variadic(void *arguments "va_list")]]
global u32 cross_ms_passes(in u32 passes, in const u8 *format, ...) {
    for (u32 pass = 0u32; pass < passes; pass++) {
        $::variadic_start(arguments);
        const u32 status = ms_vcheck(format, arguments);
        if (status != 0u32) return status;
    }
    return 0u32;
}

// A scalar state starts again at its entry value: after one named integer
// argument, gp_offset is 8.
[[abi("sysv_abi"), variadic(u32 offset "gp_offset")]]
global u32 cross_gp_restart(in const u8 *format, ...) {
    const u32 entry = offset;
    offset = 48u32;
    $::variadic_start(offset);
    return offset == entry && entry == 8u32 ? 0u32 : 600u32 + offset;
}

[[abi("ms_abi"), variadic(void *arguments "va_list")]]
global u32 cross_ms_forward(in const u8 *format, ...) {
    return ms_vcheck(format, arguments);
}

// Three named arguments leave one register position for the unnamed ones.
[[abi("ms_abi"), variadic(void *arguments "va_list")]]
global u32 cross_ms_after(in f64 first, in i64 a, in const u8 *format, ...) {
    if (first != 2.25 || a != 7i64) return 500u32;
    return ms_vcheck(format, arguments);
}

[[runtime_only, noinline]]
static i32 int_value(in u32 k) {
    return 1000i32 * (i32)k - 7777i32;
}

[[runtime_only, noinline]]
static i64 long_value(in u32 k) {
    return ((i64)k << 33) - (i64)k * 12345i64 - 1i64;
}

[[runtime_only, noinline]]
static f64 double_value(in u32 k) {
    return (f64)k + 0.5;
}

#define EXPECT(site, call) status = (call); if (status != 0u32) return (site) * 1000u32 + status

// Cross calls of the forwarders: 0, or 1000 * site + the failing code.
[[abi("sysv_abi")]]
global u32 cross_calls() {
    u32 status = 0u32;
    EXPECT(1u32, cross_sysv_forward(""));
    EXPECT(2u32, cross_sysv_forward("ildidl", int_value(1u32), long_value(2u32), double_value(3u32), int_value(4u32), double_value(5u32), long_value(6u32)));
    EXPECT(3u32, cross_sysv_forward("iiiiiiiiii", int_value(1u32), int_value(2u32), int_value(3u32), int_value(4u32), int_value(5u32), int_value(6u32), int_value(7u32), int_value(8u32), int_value(9u32), int_value(10u32)));
    EXPECT(4u32, cross_sysv_forward("dddddddddd", double_value(1u32), double_value(2u32), double_value(3u32), double_value(4u32), double_value(5u32), double_value(6u32), double_value(7u32), double_value(8u32), double_value(9u32), double_value(10u32)));
    EXPECT(5u32, cross_sysv_after(2.25, 1i64, 2i64, 3i64, 4i64, 5i64, "ldidld", long_value(1u32), double_value(2u32), int_value(3u32), double_value(4u32), long_value(5u32), double_value(6u32)));
    EXPECT(6u32, cross_ms_forward("ildi", int_value(1u32), long_value(2u32), double_value(3u32), int_value(4u32)));
    EXPECT(7u32, cross_ms_after(2.25, 7i64, "dlid", double_value(1u32), long_value(2u32), int_value(3u32), double_value(4u32)));
    EXPECT(8u32, cross_sysv_twice("ildidlii", int_value(1u32), long_value(2u32), double_value(3u32), int_value(4u32), double_value(5u32), long_value(6u32), int_value(7u32), int_value(8u32)));
    EXPECT(9u32, cross_ms_twice("ildil", int_value(1u32), long_value(2u32), double_value(3u32), int_value(4u32), long_value(5u32)));
    EXPECT(10u32, cross_sysv_passes(3u32, "ildidlii", int_value(1u32), long_value(2u32), double_value(3u32), int_value(4u32), double_value(5u32), long_value(6u32), int_value(7u32), int_value(8u32)));
    EXPECT(11u32, cross_ms_passes(3u32, "ildil", int_value(1u32), long_value(2u32), double_value(3u32), int_value(4u32), long_value(5u32)));
    return 0u32;
}
