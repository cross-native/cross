// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Dense switches that targets may dispatch through jump tables: each
// selector width, with and without a default, with gaps, negative and
// offset ranges, a bounded selector, cases that share or merge into one
// block, and loops. test_entry compares every selector value around each
// range, and the extremes, with an arithmetic expectation and returns zero
// when all match; runtime_check returns one then.

[[noinline]] global u32 bump(in u32 x, in u32 k) { return x * 7u32 + k; }

// Case n of the zero-based switches returns x * (n + 2) + n * n.
[[noinline]] global u32 by_u8(in u8 s, in u32 x) {
    switch (s) {
    case 0: return x * 2u32;
    case 1: return x * 3u32 + 1u32;
    case 2: return x * 4u32 + 4u32;
    case 3: return x * 5u32 + 9u32;
    case 4: return x * 6u32 + 16u32;
    case 5: return x * 7u32 + 25u32;
    case 6: return x * 8u32 + 36u32;
    case 7: return x * 9u32 + 49u32;
    case 8: return x * 10u32 + 64u32;
    case 9: return x * 11u32 + 81u32;
    case 10: return x * 12u32 + 100u32;
    case 11: return x * 13u32 + 121u32;
    default: return x + 1000u32;
    }
}

// The cases read the selector's byte again, so it stays a narrow value.
[[noinline]] global u32 reread(in const u8 *s, in u32 x) {
    switch (*s) {
    case 0: return x * 2u32;
    case 1: return x * 3u32 + *s;
    case 2: return x * (*s + 2u32) + 4u32;
    case 3: return x * 5u32 + 9u32;
    case 4: return x * 6u32 + (*s << 2);
    case 5: return x * (*s + 2u32) + 25u32;
    case 6: return x * 8u32 + 36u32;
    case 7: return x * 9u32 + *s * 7u32;
    case 8: return x * 10u32 + 64u32;
    case 9: return x * (*s + 2u32) + 81u32;
    case 10: return x * 12u32 + *s * 10u32;
    case 11: return x * 13u32 + 121u32;
    default: return x + 1000u32;
    }
}

// An offset range: case 1000 + n returns x * (n + 2) + n * n.
[[noinline]] global u32 by_u16(in u16 s, in u32 x) {
    switch (s) {
    case 1000: return x * 2u32;
    case 1001: return x * 3u32 + 1u32;
    case 1002: return x * 4u32 + 4u32;
    case 1003: return x * 5u32 + 9u32;
    case 1004: return x * 6u32 + 16u32;
    case 1005: return x * 7u32 + 25u32;
    case 1006: return x * 8u32 + 36u32;
    case 1007: return x * 9u32 + 49u32;
    case 1008: return x * 10u32 + 64u32;
    case 1009: return x * 11u32 + 81u32;
    default: return x + 1000u32;
    }
}

// Gaps at 3, 7, and 10 reach the default.
[[noinline]] global u32 by_u32(in u32 s, in u32 x) {
    switch (s) {
    case 0: return x * 2u32;
    case 1: return x * 3u32 + 1u32;
    case 2: return x * 4u32 + 4u32;
    case 4: return x * 6u32 + 16u32;
    case 5: return x * 7u32 + 25u32;
    case 6: return x * 8u32 + 36u32;
    case 8: return x * 10u32 + 64u32;
    case 9: return x * 11u32 + 81u32;
    case 11: return x * 13u32 + 121u32;
    case 12: return bump(x, 12u32);
    default: return x + 1000u32;
    }
}

// A negative range, -6 through 5: case n returns x * (n + 10) - n.
[[noinline]] global i32 by_i32(in i32 s, in i32 x) {
    switch (s) {
    case -6: return x * 4 + 6;
    case -5: return x * 5 + 5;
    case -4: return x * 6 + 4;
    case -3: return x * 7 + 3;
    case -2: return x * 8 + 2;
    case -1: return x * 9 + 1;
    case 0: return x * 10;
    case 1: return x * 11 - 1;
    case 2: return x * 12 - 2;
    case 3: return x * 13 - 3;
    case 4: return x * 14 - 4;
    case 5: return x * 15 - 5;
    default: return -7;
    }
}

// Cases written out of order, from 4 through 13.
[[noinline]] global u64 by_u64(in u64 s, in u64 x) {
    switch (s) {
    case 9: return x * 11u64 + 81u64;
    case 4: return x * 6u64 + 16u64;
    case 5: return x * 7u64 + 25u64;
    case 6: return x * 8u64 + 36u64;
    case 13: return x * 15u64 + 169u64;
    case 7: return x * 9u64 + 49u64;
    case 8: return x * 10u64 + 64u64;
    case 10: return x * 12u64 + 100u64;
    case 11: return x * 13u64 + 121u64;
    case 12: return x * 14u64 + 144u64;
    default: return x + 1000u64;
    }
}

// No default: the switch falls through to the shared tail.
[[noinline]] global u32 no_default(in u32 s, in u32 x) {
    u32 r = x;
    switch (s) {
    case 0: r = x * 2u32; break;
    case 1: r = x * 3u32 + 1u32; break;
    case 2: r = x * 4u32 + 4u32; break;
    case 3: r = x * 5u32 + 9u32; break;
    case 4: r = x * 6u32 + 16u32; break;
    case 5: r = x * 7u32 + 25u32; break;
    case 6: r = x * 8u32 + 36u32; break;
    case 7: r = x * 9u32 + 49u32; break;
    case 8: r = x * 10u32 + 64u32; break;
    case 9: r = x * 11u32 + 81u32; break;
    }
    return r + 1u32;
}

// Empty cases branch straight to the tail, which merges their value with
// the other cases'; 13 and 14 share one body.
[[noinline]] global u32 merging(in u32 s, in u32 x) {
    u32 r = x;
    switch (s) {
    case 0: r = x + 10u32; break;
    case 1: break;
    case 2: r = x + 30u32; break;
    case 3: break;
    case 4: r = x + 50u32; break;
    case 5: r = x + 60u32; break;
    case 6: break;
    case 7: r = x + 80u32; break;
    case 8: r = x + 90u32; break;
    case 9: r = x + 100u32; break;
    case 13:
    case 14: r = x * 3u32; break;
    default: r = 7u32; break;
    }
    return r;
}

// Every value of the masked selector has a case.
[[noinline]] global u32 masked(in u32 s, in u32 x) {
    switch (s & 7u32) {
    case 0: return x * 2u32;
    case 1: return x * 3u32 + 1u32;
    case 2: return x * 4u32 + 4u32;
    case 3: return x * 5u32 + 9u32;
    case 4: return x * 6u32 + 16u32;
    case 5: return x * 7u32 + 25u32;
    case 6: return x * 8u32 + 36u32;
    case 7: return x * 9u32 + 49u32;
    }
    return 0u32;
}

// The mask leaves one value past the cases to the default.
[[noinline]] global u32 masked_default(in u32 s, in u32 x) {
    switch (s & 15u32) {
    case 0: return x * 2u32;
    case 1: return x * 3u32 + 1u32;
    case 2: return x * 4u32 + 4u32;
    case 3: return x * 5u32 + 9u32;
    case 4: return x * 6u32 + 16u32;
    case 5: return x * 7u32 + 25u32;
    case 6: return x * 8u32 + 36u32;
    case 7: return x * 9u32 + 49u32;
    case 8: return x * 10u32 + 64u32;
    case 9: return x * 11u32 + 81u32;
    case 10: return x * 12u32 + 100u32;
    case 11: return x * 13u32 + 121u32;
    case 12: return x * 14u32 + 144u32;
    case 13: return x * 15u32 + 169u32;
    case 14: return x * 16u32 + 196u32;
    default: return x + 1000u32;
    }
}

// Values outside the cases are undefined.
[[noinline]] global u32 unreachable_default(in u32 s, in u32 x) {
    switch (s) {
    case 0: return x * 2u32;
    case 1: return x * 3u32 + 1u32;
    case 2: return x * 4u32 + 4u32;
    case 3: return x * 5u32 + 9u32;
    case 4: return x * 6u32 + 16u32;
    case 5: return x * 7u32 + 25u32;
    case 6: return x * 8u32 + 36u32;
    case 7: return x * 9u32 + 49u32;
    case 8: return x * 10u32 + 64u32;
    case 9: return x * 11u32 + 81u32;
    default: $::unreachable();
    }
}

// A state machine: each step's case updates the accumulator and the next
// state; state 4 continues the loop directly.
[[noinline]] global u32 machine_run(in u32 steps, in u32 seed) {
    u32 state = seed % 14u32;
    u32 acc = seed;
    for (u32 i = 0u32; i < steps; ++i) {
        switch (state) {
        case 0: acc += 1u32; state = 3u32; break;
        case 1: acc *= 3u32; state = 4u32; break;
        case 2: acc ^= 0x55u32; state = 0u32; break;
        case 3: acc += 7u32; state = 5u32; break;
        case 4: acc -= 2u32; state = 2u32; continue;
        case 5: acc <<= 1; state = 1u32; break;
        case 6: acc += i; state = 8u32; break;
        case 7: acc = acc * 5u32 + 1u32; state = 6u32; break;
        case 8: acc >>= 1; state = 9u32; break;
        case 9: acc += 11u32; state = 7u32; break;
        case 10: acc ^= 10u32; state = 9u32; break;
        case 11: acc ^= 11u32; state = 10u32; break;
        case 12: acc ^= 12u32; state = 11u32; break;
        case 13: acc ^= 13u32; state = 12u32; break;
        default: state = 0u32; break;
        }
        acc += state;
    }
    return acc;
}

// The machine as arithmetic over state tables, without a switch.
global u32 machine_next[14] = {3u32, 4u32, 0u32, 5u32, 2u32, 1u32, 8u32,
                              6u32, 9u32, 7u32, 9u32, 10u32, 11u32, 12u32};
[[noinline]] global u32 machine_model(in u32 steps, in u32 seed) {
    u32 state = seed % 14u32;
    u32 acc = seed;
    for (u32 i = 0u32; i < steps; ++i) {
        const u32 now = state;
        if (now < 1u32) acc += 1u32;
        else if (now < 2u32) acc *= 3u32;
        else if (now < 3u32) acc ^= 0x55u32;
        else if (now < 4u32) acc += 7u32;
        else if (now < 5u32) acc -= 2u32;
        else if (now < 6u32) acc <<= 1;
        else if (now < 7u32) acc += i;
        else if (now < 8u32) acc = acc * 5u32 + 1u32;
        else if (now < 9u32) acc >>= 1;
        else if (now == 9u32) acc += 11u32;
        else acc ^= now;
        state = machine_next[now];
        if (now != 4u32) acc += state;
    }
    return acc;
}

// Two high words share low selector values but have different results.
[[noinline]] global u32 wide_groups(in u64 s, in u32 x) {
    switch (s) {
    case 0x100000000u64: return x * 2u32 + 0u32;
    case 0xff00000000000000u64: return x + 30u32;
    case 0x100000001u64: return x * 3u32 + 1u32;
    case 0xff00000000000001u64: return x + 31u32;
    case 0x100000002u64: return x * 4u32 + 4u32;
    case 0xff00000000000002u64: return x + 32u32;
    case 0x100000003u64: return x * 5u32 + 9u32;
    case 0x100000004u64: return x * 6u32 + 16u32;
    case 0x100000005u64: return x * 7u32 + 25u32;
    case 0x100000006u64: return x * 8u32 + 36u32;
    case 0x100000007u64: return x * 9u32 + 49u32;
    case 0x100000008u64: return x * 10u32 + 64u32;
    case 0x100000009u64: return x * 11u32 + 81u32;
    case 0x10000000au64: return x * 12u32 + 100u32;
    case 0x10000000bu64: return x * 13u32 + 121u32;
    case 0x200000102u64: return x ^ 77u32;
    default: return x + 1000u32;
    }
}

[[noinline]] global u32 expect_zero_based(in u32 s, in u32 x, in u32 cases) {
    return s < cases ? x * (s + 2u32) + s * s : x + 1000u32;
}

global i32 test_entry() {
    const u32 x = 0x01234567u32;
    for (u32 s = 0u32; s < 300u32; ++s) {
        if (by_u8((u8)s, x) != expect_zero_based(s & 255u32, x, 12u32)) return 1;
        const u8 byte = (u8)s;
        if (reread(&byte, x) != expect_zero_based(byte, x, 12u32)) return 19;
        const u32 want = expect_zero_based(s, x, 12u32);
        if (wide_groups(0x100000000u64 + (u64)s, x) != want ||
            wide_groups(0xff00000000000000u64 + (u64)s, x) !=
                (s < 3u32 ? x + 30u32 + s : x + 1000u32) ||
            wide_groups(0x200000000u64 + (u64)s, x) !=
                (s == 0x102u32 ? x ^ 77u32 : x + 1000u32) ||
            wide_groups(0x300000000u64 + (u64)s, x) != x + 1000u32 ||
            wide_groups((u64)s, x) != x + 1000u32) return 18;
        if (by_u16((u16)(s + 900u32), x) !=
            (s + 900u32 >= 1000u32 && s + 900u32 < 1010u32
                 ? expect_zero_based(s - 100u32, x, 10u32) : x + 1000u32)) return 2;
        u32 u32_expected = x + 1000u32;
        if (s == 12u32) {
            u32_expected = x * 7u32 + 12u32;
        } else if (s < 12u32 && s != 3u32 && s != 7u32 && s != 10u32) {
            u32_expected = expect_zero_based(s, x, 13u32);
        }
        if (by_u32(s, x) != u32_expected) return 3;
        if (no_default(s, x) != expect_zero_based(s, x, 10u32) + (s < 10u32 ? 1u32 : 0u32) -
                                    (s < 10u32 ? 0u32 : 999u32)) return 4;
        u32 merged = 7u32;
        if (s == 1u32 || s == 3u32 || s == 6u32) {
            merged = x;
        } else if (s < 10u32) {
            merged = x + 10u32 * (s + 1u32);
        } else if (s == 13u32 || s == 14u32) {
            merged = x * 3u32;
        }
        if (merging(s, x) != merged) return 5;
        if (masked(s, x) != expect_zero_based(s & 7u32, x, 8u32)) return 6;
        if (masked_default(s, x) != expect_zero_based(s & 15u32, x, 15u32)) return 7;
        if (s < 10u32 && unreachable_default(s, x) != expect_zero_based(s, x, 10u32)) return 8;
    }
    // Selectors far outside the ranges, around the unsigned and signed
    // extremes.
    for (u32 s = 0u32; s < 40u32; ++s) {
        const u32 low = 0u32 - s - 1u32;
        const u32 middle = 0x7fffffecu32 + s;
        if (by_u32(low, x) != x + 1000u32 || by_u32(middle, x) != x + 1000u32 ||
            no_default(low, x) != x + 1u32 || merging(middle, x) != 7u32 ||
            masked_default(low, x) != expect_zero_based(low & 15u32, x, 15u32) ||
            by_u16((u16)low, x) != x + 1000u32) {
            return 9;
        }
    }
    for (i32 s = -40; s < 40; ++s) {
        const i32 expected = s >= -6 && s <= 5 ? 0x01234567 * (s + 10) - s : -7;
        if (by_i32(s, 0x01234567) != expected) return 10;
    }
    if (by_i32(-2147483647 - 1, 3) != -7 || by_i32(2147483647, 3) != -7) return 11;
    const u64 wide = 0x0123456789abcdefu64;
    for (u64 s = 0u64; s < 20u64; ++s) {
        const u64 expected = s >= 4u64 && s <= 13u64 ? wide * (s + 2u64) + s * s : wide + 1000u64;
        if (by_u64(s, wide) != expected) return 12;
        if (by_u64(s + 0x100000000u64, wide) != wide + 1000u64) return 13;
        if (by_u64(s + 0x8000000000000000u64, wide) != wide + 1000u64) return 14;
        if (by_u64(0u64 - s - 1u64, wide) != wide + 1000u64) return 15;
    }
    for (u32 seed = 0u32; seed < 14u32; ++seed) {
        if (machine_run(57u32, seed * 13u32) != machine_model(57u32, seed * 13u32)) return 16;
    }
    return 0;
}

global u32 runtime_check(in u32 round) {
    return test_entry() == 0 && round < 3u32 ? 1u32 : 0u32;
}
