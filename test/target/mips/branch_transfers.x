// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 transfer_observed;

[[noinline]]
static u32 transfer_call(in u32 x) {
    transfer_observed = x;
    return x * 3u32;
}

// Several exits share a small fixed frame. Results and stores must precede
// the restored registers, including when the result lives in a saved color.
[[noinline]]
static u32 transfer_exits(in u32 x) {
    u32 y = transfer_call(x);
    if (x & 1u32) {
        transfer_observed = y + 11u32;
        return y + 1u32;
    }
    if (x & 2u32) {
        transfer_observed = y + 13u32;
        return y + 2u32;
    }
    transfer_observed = y + 17u32;
    return y + 4u32;
}

[[noinline]]
static f64 transfer_float(in u32 x) {
    u32 y = transfer_call(x);
    f64 result = (f64)y;
    if (x & 1u32) return result + 1.5f64;
    if (x & 2u32) return result - 2.5f64;
    return result * 2.0f64;
}

// The two arms join at another test; its operands include PHIs and a
// floating zero. Some paths leave the loop before its pointer advances.
[[noinline]]
static u32 transfer_join(in u32 x, in u32 n) {
    u32 result = 0u32;
    for (u32 i = 0u32; i < n; i = i + 1u32) {
        u32 next;
        if (x & 1u32) next = x + 5u32;
        else next = x + 3u32;
        if ((f32)next < 0.0f32) return 999u32;
        if (next > 100u32) return result;
        result = result + next;
        x = next;
    }
    return result;
}

// A shared floating test can lend its compare to an incoming jump. Both
// the ordinary entry and the resume after that compare need the FCC gap.
[[noinline]]
static u32 transfer_compare(in f32 left, in f32 right, in u32 which) {
    if (which & 1u32) {
        transfer_observed = which;
        goto compare;
    }
    transfer_observed = which + 1u32;
compare:
    if (left < right) return 7u32;
    if (left == right) return 9u32;
    return 11u32;
}

[[noinline]]
static u32 transfer_zero(in f32 value, in u32 which) {
    if (which & 1u32) {
        transfer_observed = which;
        goto compare_zero;
    }
    transfer_observed = which + 1u32;
compare_zero:
    if (value < 0.0f32) return 3u32;
    if (value > 0.0f32) return 5u32;
    return 7u32;
}

// A store immediately before register-only argument placement keeps its
// memory order when it runs in the call's architectural delay slot.
[[noinline]]
static u32 transfer_store_sink(in u32 x, in u32 y) {
    return transfer_observed + x * 3u32 + y;
}

[[noinline]]
static u32 transfer_call_store(in u32 x, in u32 y) {
    transfer_observed = x ^ 19u32;
    u32 result = transfer_store_sink(x, y);
    return result + 1u32;
}

global u32 test_entry() {
    for (u32 x = 0u32; x < 32u32; x = x + 1u32) {
        if (transfer_call_store(x, x ^ 9u32) !=
            (x ^ 19u32) + x * 3u32 + (x ^ 9u32) + 1u32) {
            return 14u32;
        }
        f32 f = (f32)x;
        if (transfer_compare(f, f + 1.0f32, x) != 7u32) return 5u32;
        if (transfer_compare(f, f, x) != 9u32) return 6u32;
        if (transfer_compare(f + 1.0f32, f, x) != 11u32) return 7u32;
        if (transfer_zero(f + 1.0f32, x) != 5u32) return 10u32;
        if (transfer_zero(-f - 1.0f32, x) != 3u32) return 11u32;
        if (transfer_zero(0.0f32, x) != 7u32) return 12u32;
        u32 offset = (x & 1u32) ? 1u32 : ((x & 2u32) ? 2u32 : 4u32);
        u32 stored = (x & 1u32) ? 11u32 : ((x & 2u32) ? 13u32 : 17u32);
        if (transfer_exits(x) != x * 3u32 + offset) return 1u32;
        if (transfer_observed != x * 3u32 + stored) return 2u32;
        f64 expect = (f64)(x * 3u32);
        if (x & 1u32) expect = expect + 1.5f64;
        else if (x & 2u32) expect = expect - 2.5f64;
        else expect = expect * 2.0f64;
        if (transfer_float(x) != expect) return 3u32;
        for (u32 n = 0u32; n < 24u32; n = n + 1u32) {
            u32 current = x;
            u32 total = 0u32;
            for (u32 i = 0u32; i < n; i = i + 1u32) {
                current = current + ((current & 1u32) ? 5u32 : 3u32);
                if (current > 100u32) break;
                total = total + current;
            }
            if (transfer_join(x, n) != total) return 4u32;
        }
    }
    union { u32 bits; f32 value; } nan;
    nan.bits = 0x7fc00000u32;
    if (transfer_compare(nan.value, 1.0f32, 0u32) != 11u32) return 8u32;
    if (transfer_compare(1.0f32, nan.value, 1u32) != 11u32) return 9u32;
    if (transfer_zero(nan.value, 0u32) != 7u32) return 13u32;
    return 0u32;
}
