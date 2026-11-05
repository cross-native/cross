// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Private functions receive their parameters where their bodies read them
// (the dynamic ABI): across calls that change every register their ABI does
// not preserve, as arguments of other private calls, and as results, and
// pass words sign-extended. test_entry returns zero when every result
// matches, or the number of the first check that fails; AArch64, where
// direct calls know what each private callee changes, calls it through
// test_main.

global u32 inputs[8] = {
    0x12345678u32, 0x9abcdef0u32, 7u32, 0x80000001u32,
    0xfffffff0u32, 3u32, 0x7fffffffu32, 41u32,
};
global u64 wide_input = 0xfedcba9876543210u64;

// A registered callee that another definition may replace: calls to it
// change every unpreserved register.
[[noinline, weak]] global u32 opaque(in u32 value) {
    return (value ^ 0x5au32) * 3u32;
}

[[noinline]] static u32 across(in u32 a, in u32 b, in u32 c) {
    u32 x = opaque(a);
    u32 y = opaque(x + b);
    return x + y + a * 3u32 + b + c;
}

// Many values stay live across calls that change s-registers unsaved.
[[noinline]] static u32 crowded(in u32 v) {
    u32 k0 = v * 3u32;
    u32 k1 = v ^ 0x1111u32;
    u32 k2 = v + 0x2222u32;
    u32 k3 = v >> 3;
    u32 k4 = v * 7u32;
    u32 k5 = v - 9u32;
    u32 k6 = v | 0x40u32;
    u32 k7 = v * v;
    u32 first = across(k0, k1, k2);
    u32 second = across(k3, k4, k5);
    return first + second + k0 + k1 + k2 + k3 + k4 + k5 + k6 + k7;
}

[[noinline]] static u32 leaf(in u32 x, in u32 y) {
    return x * 7u32 - y;
}

// q and p go on to leaf, r after it.
[[noinline]] static u32 forward(in u32 p, in u32 q, in u32 r) {
    return leaf(q, p) + r;
}

[[noinline]] static u32 pick(in u32 a, in u32 b, in bool first) {
    if (first) {
        return a;
    }
    return b;
}

[[noinline]] static u32 ignore(in u32 unused, in u32 value) {
    return value + 1u32;
}

[[noinline]] static u32 many(in u32 a, in u32 b, in u32 c, in u32 d, in u32 e,
                             in u32 f, in u32 g, in u32 h, in u32 i, in u32 j) {
    return a + b * 2u32 + c * 3u32 + d * 4u32 + e * 5u32 + f * 6u32 +
           g * 7u32 + h * 8u32 + i * 9u32 + j * 10u32;
}

// Words that 64-bit arithmetic produces travel sign-extended both ways.
[[noinline]] static u64 widen(in u32 word, in i32 signed_word) {
    return (u64)word + (u64)(i64)signed_word;
}

[[noinline]] static u32 low_word(in u64 value) {
    return (u32)(value >> 4);
}

[[noinline]] static i16 narrow(in i8 small, in u16 half, in u64 wide) {
    return (i16)((i32)small * 3 + (i32)half - (i32)(wide & 0xffu64));
}

[[noinline]] static f32 mixed(in f32 x, in u32 n, in f32 y, in u32 m) {
    return x * (f32)n + y - (f32)m;
}

[[noinline]] static void split(in u32 value, out u32 high, out u32 low) {
    high = value >> 16;
    low = value & 0xffffu32;
}

// split returns the cells of high and low in registers.
[[noinline]] static u32 halves(in u32 value) {
    u32 high;
    u32 low;
    split(value, high, low);
    return high * 3u32 + low;
}

// An inout cell beside a result.
[[noinline]] static u32 bump(inout u32 counter, in u32 step) {
    u32 old = counter;
    counter = counter + step;
    return old;
}

// An inout cell that the body only reads.
[[noinline]] static u32 peek(inout u32 cell) {
    return cell + 1u32;
}

// One return leaves the inout cell as it came.
[[noinline]] static void clamp(inout u32 value, in u32 limit) {
    if (value <= limit) {
        return;
    }
    value = limit;
}

// order takes its parameters where split returns the cells that
// sorted_halves passes it.
[[noinline]] static void order(in u32 a, in u32 b, out u32 low, out u32 high) {
    if (a < b) {
        low = a;
        high = b;
    } else {
        low = b;
        high = a;
    }
}

[[noinline]] static u32 sorted_halves(in u32 value) {
    u32 high;
    u32 low;
    split(value, high, low);
    u32 first;
    u32 second;
    order(high, low, first, second);
    return first * 5u32 + second;
}

// Every call passes 9 as limit, which capped then compares with directly,
// so capped_sum passes nothing for it.
[[noinline]] static u32 capped(in u32 value, in u32 limit) {
    if (value > limit) {
        return limit;
    }
    return value;
}

[[noinline]] static u32 capped_sum(in u32 a, in u32 b) {
    return capped(a, 9u32) + capped(b, 9u32) * 3u32;
}

global u32 split_high = 0u32;
global u32 split_lows[4] = {0u32, 0u32, 0u32, 0u32};

// A registered callee that no other definition may replace: its callers
// keep across a call to it what its body leaves alone, so around keeps
// value in a register it never saves.
[[noinline]] global u32 hashed(in u32 value) {
    return value * 2654435761u32;
}

[[noinline]] static u32 around(in u32 value) {
    u32 first = hashed(value);
    return first ^ hashed(value + 1u32) ^ value;
}

// A registered callee keeps its channel, whose frame address doubled
// computes in its argument register.
[[noinline]] global void spread(in u32 value, out u32 twice) {
    twice = value * 2u32;
}

[[noinline]] static u32 doubled(in u32 value) {
    u32 twice;
    spread(value, twice);
    return twice + 1u32;
}

[[noinline]] static u32 depth(in u32 n) {
    if (n == 0u32) {
        return 0u32;
    }
    return 2u32 + depth(n - 1u32);
}

// A planned function that calls planned functions and recursion.
[[noinline]] static u32 chain(in u32 a, in u32 b) {
    u32 x = across(a, b, a ^ b);
    u32 y = depth(b & 7u32);
    return x + y + opaque(a) + b;
}

[[noinline]] static u32 twice(in u32 value) {
    return value * 2u32 + 1u32;
}

global u32 (*twice_pointer)(in u32) = twice;

global i32 test_entry() {
    u32 a = inputs[0];
    u32 b = inputs[1];
    u32 c = inputs[2];
    u32 d = inputs[3];
    if (across(a, b, c) !=
        ((a ^ 0x5au32) * 3u32) +
            (((((a ^ 0x5au32) * 3u32) + b) ^ 0x5au32) * 3u32) + a * 3u32 + b + c) {
        return 1;
    }
    u32 v = inputs[7];
    u32 expected = 0u32;
    {
        u32 k0 = v * 3u32;
        u32 k1 = v ^ 0x1111u32;
        u32 k2 = v + 0x2222u32;
        u32 k3 = v >> 3;
        u32 k4 = v * 7u32;
        u32 k5 = v - 9u32;
        u32 k6 = v | 0x40u32;
        u32 k7 = v * v;
        u32 x0 = (k0 ^ 0x5au32) * 3u32;
        u32 y0 = ((x0 + k1) ^ 0x5au32) * 3u32;
        u32 x1 = (k3 ^ 0x5au32) * 3u32;
        u32 y1 = ((x1 + k4) ^ 0x5au32) * 3u32;
        expected = x0 + y0 + k0 * 3u32 + k1 + k2 + x1 + y1 + k3 * 3u32 + k4 + k5 +
                   k0 + k1 + k2 + k3 + k4 + k5 + k6 + k7;
    }
    if (crowded(v) != expected) {
        return 2;
    }
    if (forward(a, b, c) != b * 7u32 - a + c) {
        return 3;
    }
    if (pick(a, b, c == 7u32) != a || pick(a, b, c != 7u32) != b) {
        return 4;
    }
    if (ignore(a, b) != b + 1u32) {
        return 5;
    }
    if (many(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32, 9u32, a) !=
        1u32 + 4u32 + 9u32 + 16u32 + 25u32 + 36u32 + 49u32 + 64u32 + 81u32 + a * 10u32) {
        return 6;
    }
    u64 wide = wide_input;
    u32 word = (u32)(wide >> 8);
    i32 signed_word = (i32)(wide >> 20);
    if (widen(word, signed_word) != (u64)word + (u64)(i64)signed_word) {
        return 7;
    }
    if (widen(d, (i32)d) != 0x80000001u64 + 0xffffffff80000001u64) {
        return 8;
    }
    u32 low = low_word(wide);
    if ((u64)low != ((wide >> 4) & 0xffffffffu64) || (i64)(i32)low != (i64)(i32)(u32)(wide >> 4)) {
        return 9;
    }
    if (narrow((i8)inputs[4], (u16)inputs[1], wide) !=
        (i16)((i32)(i8)inputs[4] * 3 + (i32)(u16)inputs[1] - (i32)(wide & 0xffu64))) {
        return 10;
    }
    if (mixed(1.5f32, c, 2.25f32, inputs[5]) != 1.5f32 * (f32)c + 2.25f32 - (f32)inputs[5]) {
        return 11;
    }
    u32 high = 0u32;
    u32 rest = 0u32;
    split(a, high, rest);
    if (high != a >> 16 || rest != (a & 0xffffu32)) {
        return 12;
    }
    u32 chained = chain(d, inputs[6]);
    u32 chained_expected = across(d, inputs[6], d ^ inputs[6]) + 2u32 * (inputs[6] & 7u32) +
                           opaque(d) + inputs[6];
    if (chained != chained_expected) {
        return 13;
    }
    if (twice(c) != c * 2u32 + 1u32 || twice_pointer(c) != c * 2u32 + 1u32) {
        return 14;
    }
    if (halves(b) != (b >> 16) * 3u32 + (b & 0xffffu32)) {
        return 15;
    }
    u32 counter = c;
    u32 total = 0u32;
    for (u32 round = 0u32; round < 5u32; ++round) {
        total = total + bump(counter, round);
    }
    if (counter != c + 10u32 || total != 5u32 * c + 0u32 + 1u32 + 3u32 + 6u32) {
        return 16;
    }
    u32 kept = d;
    if (peek(kept) != d + 1u32 || kept != d) {
        return 17;
    }
    u32 small = c;
    u32 large = d;
    clamp(small, 100u32);
    clamp(large, 100u32);
    if (small != c || large != 100u32) {
        return 18;
    }
    u32 same = 0u32;
    u32 only = 0u32;
    split(a, same, same);
    split(b, _, only);
    if (same != (a & 0xffffu32) || only != (b & 0xffffu32)) {
        return 19;
    }
    split(a, split_high, split_lows[c & 3u32]);
    if (split_high != a >> 16 || split_lows[c & 3u32] != (a & 0xffffu32)) {
        return 20;
    }
    if (doubled(b) != b * 2u32 + 1u32) {
        return 21;
    }
    {
        u32 top = a >> 16;
        u32 bottom = a & 0xffffu32;
        u32 least = top < bottom ? top : bottom;
        u32 most = top < bottom ? bottom : top;
        if (sorted_halves(a) != least * 5u32 + most || sorted_halves(0x00030009u32) != 3u32 * 5u32 + 9u32) {
            return 22;
        }
    }
    if (capped_sum(c, d) != 7u32 + 9u32 * 3u32 || capped_sum(inputs[5], 9u32) != 3u32 + 27u32) {
        return 23;
    }
    if (around(b) != ((b * 2654435761u32) ^ ((b + 1u32) * 2654435761u32) ^ b)) {
        return 24;
    }
    return 0;
}

global i32 test_main() { return test_entry(); }
