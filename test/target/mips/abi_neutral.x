// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Use an explicit ABI inside a translation unit whose default is a platform
// ABI. The startup and the outer entry use the platform ABI.
[[abi(ORDER_ABI), noinline, runtime_only]]
global u32 ordered(in u32 a, in u32 b, in u32 c, in u32 d,
                   in u32 e, in u32 f, in u32 g, in u32 h, in u32 i) {
    return a + 3u32 * b + 5u32 * c + 7u32 * d + 11u32 * e +
           13u32 * f + 17u32 * g + 19u32 * h + 23u32 * i;
}

[[abi(ORDER_ABI), noinline, runtime_only]]
global u32 constants() {
    const u32 value = ordered(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32, 9u32);
    return value + 1u32;
}

[[abi(ORDER_ABI), noinline, runtime_only]]
global u64 wide_result(in u32 value) {
    return ((u64)(value + 1u32) << 32u32) | (u64)(value - 1u32);
}

[[abi(ORDER_ABI), noinline, runtime_only]]
global f64 pair_result(in f64 a, in f64 b) { return a - b; }

[[abi(FREE_ABI), noinline, runtime_only]]
global f64 free_fp(in f64 value) {
    // Exercise both the return pair and a high FPR across a mixed-ABI call.
    register volatile f64 copy "f20" = value + 1.5;
    return copy * 2.0;
}

[[abi(ORDER_ABI), noinline, runtime_only]]
global f64 keep_fp(in f64 value) {
    register volatile f64 kept "f20" = value;
    const f64 computed = free_fp(value);
    return kept + computed;
}

[[abi(ORDER_ABI), noinline, runtime_only, variadic(void *args "stack")]]
global u32 stack_args(in u32 named, ...) {
    const WORD *values = (const WORD*)args;
    return named + (u32)values[0] * 2u32 + (u32)values[1] * 5u32;
}

static u32 [[atomic]] cell = 3u32;

[[abi(ORDER_ABI), noinline, runtime_only]]
global u32 compare_swap(in u32 old, in u32 replacement, in u32 mismatch,
                        in u32 extra1, in u32 extra2, in u32 extra3) {
    u32 expected = old;
    if (!$::atomic_compare_exchange(&cell, &expected, replacement,
                                     $::memory::seq_cst, $::memory::relaxed)) return 1u32;
    expected = mismatch;
    if ($::atomic_compare_exchange(&cell, &expected, 0u32,
                                    $::memory::seq_cst, $::memory::relaxed)) return 2u32;
    return expected + extra1 + extra2 + extra3;
}

[[abi(FREE_ABI), noinline, runtime_only]]
global u32 check_stack();

[[abi(ORDER_ABI), noinline, runtime_only]]
global u32 bridge_stack() { return check_stack() + 1u32; }
[[abi(ENTRY_ABI)]] global u32 misaligned_bridge();

[[abi(FREE_ABI), noinline, runtime_only]]
global u32 check_call_alignment(in u32 value, in u32 b, in u32 c,
                                in u32 d, in u32 e, in u32 f, in WORD tail);

[[abi(ORDER_ABI), noinline, runtime_only]]
global u32 repeated_alignment(in u32 value) {
    const u32 a = check_call_alignment(value + 3u32, 0u32, 0u32, 0u32, 0u32, 0u32, (WORD)(value + 7u32));
    const u32 b = check_call_alignment(value + 5u32, 0u32, 0u32, 0u32, 0u32, 0u32, (WORD)(value + 11u32));
    const u32 c = check_call_alignment(value + 9u32, 0u32, 0u32, 0u32, 0u32, 0u32, (WORD)(value + 13u32));
    return a + b + c;
}

[[abi(ORDER_ABI), noinline, runtime_only]]
global u32 loop_alignment(in u32 rounds) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < rounds; ++i) {
        sum += check_call_alignment(i, 0u32, 0u32, 0u32, 0u32, 0u32, (WORD)i);
    }
    return sum;
}

[[abi(ORDER_ABI), noinline, runtime_only]]
global u32 mixed_alignment(in u32 value) {
    const u32 first = constants();
    const u32 second = constants();
    const u32 aligned = check_call_alignment(value, 0u32, 0u32, 0u32, 0u32, 0u32, (WORD)value);
    return first + second + aligned;
}

[[abi(ENTRY_ABI)]] global u32 misaligned_repeated();

[[abi(ORDER_ABI), noinline, runtime_only]]
global u32 touch_view(in u32 value) {
    register volatile u64 wide "s5" = (u64)value << 32u32;
    return (u32)(wide >> 32u32);
}

[[abi(WEAK_ABI), noinline, runtime_only]]
global u32 touch_narrow(in u32 value) {
    register volatile u64 narrow "s5" = (u64)value << 32u32;
    return (u32)(narrow >> 32u32);
}

[[abi(ORDER_ABI), noinline, runtime_only]]
global u32 bridge_view(in u32 value) { return touch_narrow(value); }

[[abi(ORDER_ABI), noinline, runtime_only]]
global u32 check_view(in u32 value) {
    register volatile u64 guard "s5" = 0xfedcba9876543210u64;
    const u32 called = touch_view(value);
    const u32 bridged = bridge_view(value);
    return guard == 0xfedcba9876543210u64 ? called + bridged : 0u32;
}

typedef u64 wide_cell [[aligned(32)]];

[[abi(ANCHOR_ABI), noinline, runtime_only]]
global u32 anchor_frame(in u32 count) {
    volatile wide_cell kept = (u64)count;
    stack volatile u32 values[count];
    values[count - 1u32] = count * 2u32;
    if (((uptr)&kept & 31uptr) != 0uptr) return 0u32;
    return values[count - 1u32] + (u32)kept;
}

[[abi(ENTRY_ABI), noinline]]
global u32 variadic_entry() {
    if (constants() != 662u32) return 1u32;
    if (wide_result(0x11335577u32) != 0x1133557811335576u64) return 2u32;
    if (pair_result(63.25, 4.5) != 58.75) return 3u32;
    if (keep_fp(9.25) != 30.75) return 4u32;
    if (stack_args(7u32, (WORD)11u32, (WORD)19u32) != 124u32) return 5u32;
    if (compare_swap(3u32, 7u32, 9u32, 13u32, 17u32, 19u32) != 56u32) return 6u32;
    if (misaligned_bridge() != 1u32) return 7u32;
    if (check_view(23u32) != 46u32) return 8u32;
    if (anchor_frame(5u32) != 15u32) return 9u32;
    if (misaligned_repeated() != 90u32) return 10u32;
    if (mixed_alignment(6u32) != 1336u32) return 11u32;
    return 0u32;
}

#ifdef REPLACEMENT_PROBE
[[abi("x32"), noinline, runtime_only]]
global u32 replaced_endpoint(in u32 a, in u32 b, in u32 c, in u32 d,
                             in u32 e, in u32 f, in u32 g, in u32 h) {
    return a + b + c + d + e + f + g + h;
}

[[abi("x32"), noinline, runtime_only]]
global u32 call_replaced_endpoint() {
    return replaced_endpoint(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32) + 1u32;
}

[[abi("x32"), noinline, runtime_only]]
global u32 wide_staging_entry(in u32 a, in u32 b, in u32 c, in u32 d,
                              in u32 e, in u32 f, in u32 g, in u32 h,
                              in u32 i, in u32 j, in u32 k, in u32 l,
                              in u32 m, in u32 n) {
    return h + 1u32;
}
#endif
