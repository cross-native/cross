// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] static u64 mix(in u64 x, in u32 y) {
    return (x ^ (u64)y) * 0x9e3779b97f4a7c15u64;
}

// One component of the frame can be restored before the other.
[[noinline]] global u32 separated(in u32 arg, in u32 b, in u32 c) {
    u64 full = ((u64)arg << 32) | (u64)(b ^ 0x9e3779b9u32);
    u64 other = ((u64)c << 29) ^ (u64)b ^ 0x0123456789abcdefu64;
    u64 value = (u64)((i32)full >> 15) ^ (u64)((i64)full >> (arg & 63u32));
    value ^= mix(full, (u32)value ^ b);
    u64 pick = 511u64 ^ (u64)(i32)arg;
    if (((i32)arg >> 2) <= (full + full != 0u64 ? 0 : -1))
        pick = (u64)arg ^ full;
    else
        pick ^= full;
    u32 flags = (u32)(other >> 6) & 4095u32;
    if (1u32 != 27u32)
        flags = 2047u32;
    else
        flags ^= b;
    u64 count = 1u64;
    for (u32 i = 0; i < 2; ++i)
        count = (u64)(i32)i;
    return flags ^ (u32)(value ^ (value >> 32)) ^ (u32)(pick ^ (pick >> 32))
           ^ (u32)(count ^ (count >> 32));
}

// Finishing the loop folds a long sequence of redundant expressions.
[[noinline]] global u32 peeled(in u32 a, in u32 b) {
    u64 bits = $::bswap(0xfffffffff8000003u64);
    for (u32 i = 0; i < 4; ++i)
        bits = ~bits;
    u64 combined = (bits + (u64)b) != 0u64 ? 0u64 : ~0u64;
    if (a == 42u32)
        b += 19u32;
    return (u32)(combined ^ bits) ^ b;
}

// The first reload of the return expression can precede both updates.
[[noinline]] global u32 reload(in u32 a, in u32 b, in u32 c) {
    u64 A = ((u64)a << 32) | (u64)(b ^ 0x9e3779b9u32);
    u64 B = ((u64)c << 29) ^ (u64)b ^ 0x0123456789abcdefu64;
    u64 t1 = (u64)((i64)B >> 60);
    u64 t2 = B;
    for (u32 i = 0; i < 3; ++i)
        t2 = ($::bswap(A) << ((b ^ a) & 63u32)) / ((t2 & 240u64) != 0u64 ? 5u64 : 3u64);
    u64 t3 = t2 + 1u64;
    u32 t4 = a * c;
    u32 t5 = c / (a | 1u32);
    u32 current = a ^ c;
    current ^= (u32)mix(B, current ^ 25u32);
    current += b;
    return t5 ^ current ^ (u32)(t1 ^ (t1 >> 32))
           ^ (u32)(t2 ^ (t2 >> 32)) ^ (u32)(t3 ^ (t3 >> 32)) ^ (u32)t4;
}

// The return uses both the input and the result of if-conversion.
[[noinline]] global u64 choose(in u64 x, in u64 y, in u64 flag) {
    u64 selected = x;
    if ((i64)flag < 0)
        selected = y;
    else
        selected ^= flag;
    return selected + x;
}

// The mask needs no instruction after the shift. Its variable must not
// appear in the shared register before the shift has run.
[[noinline]] global u32 masked(in u32 a, in u32 b, in u32 c) {
    u64 A = ((u64)a << 32) | (u64)(b ^ 0x9e3779b9u32);
    u64 B = ((u64)c << 29) ^ (u64)b ^ 0x0123456789abcdefu64;
    u64 spread = (u64)((i64)(0u64 - (c != 0u64 - A ? 1u64 : 0u64)) >> (a < 21u32 ? 11u32 : 12u32));
    u32 low = (u32)(B >> 11);
    u32 field = b >> 10 & 0x3fffffu32;
    u32 rounds = (u32)(spread >> 21) & 7u32;
    while (rounds != 0u32) {
        field = (u32)((i32)(u32)B >> 18) & 0x1fffffffu32;
        rounds = rounds - 1u32;
    }
    return low ^ field ^ (u32)(spread ^ (spread >> 32));
}
