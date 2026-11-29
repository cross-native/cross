// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u64 (*Reader)(in u64 seed "rdi", in f64 first, ...) -> "r10"
    [[abi("sysv_abi")]];

[[abi("sysv_abi"), noinline,
  variadic(u32 gp "gp_offset", u32 fp "fp_offset",
           void *saved "reg_save_area", void *overflow "overflow_arg_area")]]
global u64 take(in u64 seed "rdi", in f64 first, ...) -> "r10" {
    const u64 *integers = (const u64 *)((const u8 *)saved + gp);
    f64 sample = *(const f64 *)((const u8 *)saved + fp);
    return seed + (u64)first + (u64)sample +
           integers[0] + integers[4] + *(const u64 *)overflow;
}

[[noinline]] u64 through(in Reader reader, in u64 seed) {
    return reader(seed, 3.5, 1u64, 2u64, 3u64, 4u64, 5u64, 6u64, 7.5);
}

[[abi("record-test"), noinline, variadic(u64 *saved "saved")]]
global u64 custom(in u64 seed "*r10", ...) -> "*r11" {
    return seed + saved[0] * 5u64 + saved[1] * 7u64;
}

// The seventh automatic integer input reserves the first stack slot.
// Overlay its location in the same slot so unnamed overflow begins at 8.
[[abi("sysv_abi"), noinline, variadic(void *overflow "overflow_arg_area")]]
global u64 stack_prefix(in u64 a, in u64 b, in u64 c, in u64 d,
                        in u64 e, in u64 f, in u64 g "stack", ...) {
    return a + b + c + d + e + f + g * 3u64 + *(const u64 *)overflow;
}

[[abi("sysv_abi"), noinline,
  variadic(u32 gp "gp_offset", void *saved "reg_save_area")]]
global f64 legacy_float(in f64 a "st0", in f64 b "st1", ...) -> "st0" {
    return a * 2.0 + b + (f64)*(const u64 *)((const u8 *)saved + gp);
}

global u32 manual_variadic_entry() {
    if (take(8u64, 3.5, 1u64, 2u64, 3u64, 4u64, 5u64, 6u64, 7.5) != 30u64)
        return 1u32;
    if (through(take, 9u64) != 31u64) return 2u32;
    if (custom(2u64, 3u64, 4u64) != 45u64) return 3u32;
    if (stack_prefix(1u64, 2u64, 3u64, 4u64, 5u64, 6u64, 7u64, 8u64) != 50u64)
        return 4u32;
    if (legacy_float(1.5, 2.25, 3u64) != 8.25) return 5u32;
    return 0u32;
}

#ifdef REGISTER_ONLY
[[abi("register-only"), noinline, variadic(u64 *saved "saved")]]
global u64 register_only(in u64 seed "stack", ...) {
    return seed + *saved;
}

global u32 register_only_entry() {
    return register_only(3u64, 5u64) == 8u64 ? 0u32 : 1u32;
}
#endif
