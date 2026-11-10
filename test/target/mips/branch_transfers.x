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

[[noinline]]
global u32 transfer_stack_sink(in u32 a0, in u32 a1, in u32 a2, in u32 a3,
                              in u32 a4, in u32 a5, in u32 a6, in u32 a7,
                              in u32 a8, in u32 a9) {
    return a0 * 1u32 + a1 * 2u32 + a2 * 3u32 + a3 * 4u32 + a4 * 5u32 + a5 * 6u32 + a6 * 7u32 + a7 * 8u32 + a8 * 9u32 + a9 * 10u32;
}

[[noinline]]
global u32 transfer_stack_call(in u32 a0, in u32 a1, in u32 a2, in u32 a3,
                              in u32 a4, in u32 a5, in u32 a6, in u32 a7,
                              in u32 a8, in u32 a9) {
    return transfer_stack_sink(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9) + 1u32;
}

// The copy-free exit follows a loop test whose other edge rotates two
// PHIs. The emitted branch skips the inline copies to reach that exit.
[[noinline]]
static u32 transfer_inline_copy_exit(in u32 a, in u32 b, in f32 count) {
    do {
        u32 previous = a;
        a = b;
        b = previous;
        count = count - 1.0f32;
    } while (count > 0.0f32);
    return (a ^ 17u32) + b;
}

// Rotating PHIs under pressure require parallel edge copies between
// registers and frame homes, including reloads in jump delay slots.
global u32 transfer_inputs[28];

[[noinline]]
static u32 transfer_edge_homes(in u32 x) {
    u32 v0 = transfer_inputs[0u32];
    u32 v1 = transfer_inputs[1u32];
    u32 v2 = transfer_inputs[2u32];
    u32 v3 = transfer_inputs[3u32];
    u32 v4 = transfer_inputs[4u32];
    u32 v5 = transfer_inputs[5u32];
    u32 v6 = transfer_inputs[6u32];
    u32 v7 = transfer_inputs[7u32];
    u32 v8 = transfer_inputs[8u32];
    u32 v9 = transfer_inputs[9u32];
    u32 v10 = transfer_inputs[10u32];
    u32 v11 = transfer_inputs[11u32];
    u32 v12 = transfer_inputs[12u32];
    u32 v13 = transfer_inputs[13u32];
    u32 v14 = transfer_inputs[14u32];
    u32 v15 = transfer_inputs[15u32];
    u32 v16 = transfer_inputs[16u32];
    u32 v17 = transfer_inputs[17u32];
    u32 v18 = transfer_inputs[18u32];
    u32 v19 = transfer_inputs[19u32];
    u32 v20 = transfer_inputs[20u32];
    u32 v21 = transfer_inputs[21u32];
    u32 v22 = transfer_inputs[22u32];
    u32 v23 = transfer_inputs[23u32];
    u32 v24 = transfer_inputs[24u32];
    u32 v25 = transfer_inputs[25u32];
    u32 v26 = transfer_inputs[26u32];
    u32 v27 = transfer_inputs[27u32];
    for (u32 step = 0u32; step < 4u32; step = step + 1u32) {
        u32 first = v0;
        if ((x >> step) & 1u32) {
            v0 = v1;
            v1 = v2;
            v2 = v3;
            v3 = v4;
            v4 = v5;
            v5 = v6;
            v6 = v7;
            v7 = v8;
            v8 = v9;
            v9 = v10;
            v10 = v11;
            v11 = v12;
            v12 = v13;
            v13 = v14;
            v14 = v15;
            v15 = v16;
            v16 = v17;
            v17 = v18;
            v18 = v19;
            v19 = v20;
            v20 = v21;
            v21 = v22;
            v22 = v23;
            v23 = v24;
            v24 = v25;
            v25 = v26;
            v26 = v27;
            v27 = first + step;
        } else {
            u32 last = v27;
            v27 = v26;
            v26 = v25;
            v25 = v24;
            v24 = v23;
            v23 = v22;
            v22 = v21;
            v21 = v20;
            v20 = v19;
            v19 = v18;
            v18 = v17;
            v17 = v16;
            v16 = v15;
            v15 = v14;
            v14 = v13;
            v13 = v12;
            v12 = v11;
            v11 = v10;
            v10 = v9;
            v9 = v8;
            v8 = v7;
            v7 = v6;
            v6 = v5;
            v5 = v4;
            v4 = v3;
            v3 = v2;
            v2 = v1;
            v1 = v0;
            v0 = last ^ step;
        }
    }
    return v0 * 1u32 + v1 * 2u32 + v2 * 3u32 + v3 * 4u32 + v4 * 5u32 + v5 * 6u32 + v6 * 7u32 + v7 * 8u32 + v8 * 9u32 + v9 * 10u32 + v10 * 11u32 + v11 * 12u32 + v12 * 13u32 + v13 * 14u32 + v14 * 15u32 + v15 * 16u32 + v16 * 17u32 + v17 * 18u32 + v18 * 19u32 + v19 * 20u32 + v20 * 21u32 + v21 * 22u32 + v22 * 23u32 + v23 * 24u32 + v24 * 25u32 + v25 * 26u32 + v26 * 27u32 + v27 * 28u32;
}

global u32 test_entry() {
    for (u32 x = 0u32; x < 32u32; x = x + 1u32) {
        if (transfer_stack_call(x, x + 1u32, x + 2u32, x + 3u32, x + 4u32, x + 5u32, x + 6u32, x + 7u32, x + 8u32, x + 9u32) !=
            x * 55u32 + 331u32) return 17u32;
        for (u32 rounds = 1u32; rounds < 6u32; rounds = rounds + 1u32) {
            u32 a = (rounds & 1u32) ? x + 7u32 : x;
            u32 b = (rounds & 1u32) ? x : x + 7u32;
            if (transfer_inline_copy_exit(x, x + 7u32, (f32)rounds) !=
                (a ^ 17u32) + b) return 16u32;
        }
        u32 reference[28];
        for (u32 j = 0u32; j < 28u32; j = j + 1u32) {
            transfer_inputs[j] = x * (j + 1u32) + j;
            reference[j] = transfer_inputs[j];
        }
        for (u32 step = 0u32; step < 4u32; step = step + 1u32) {
            if ((x >> step) & 1u32) {
                u32 first = reference[0u32];
                for (u32 j = 0u32; j < 27u32; j = j + 1u32) {
                    reference[j] = reference[j + 1u32];
                }
                reference[27u32] = first + step;
            } else {
                u32 last = reference[27u32];
                for (u32 j = 27u32; j > 0u32; j = j - 1u32) {
                    reference[j] = reference[j - 1u32];
                }
                reference[0u32] = last ^ step;
            }
        }
        u32 checksum = 0u32;
        for (u32 j = 0u32; j < 28u32; j = j + 1u32) {
            checksum = checksum + reference[j] * (j + 1u32);
        }
        if (transfer_edge_homes(x) != checksum) return 15u32;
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
