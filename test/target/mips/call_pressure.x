// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops that keep more values live across calls than the preserved
// registers hold, so that allocation chooses which values those registers
// keep and splits the others around the calls. call_pressure_failures
// returns the number of wrong results, which test_entry returns unless
// GCC_CALLER leaves test_entry to a GCC unit that calls pressure itself. It
// runs with -fno-eval-calls, and the expected values come from an
// independent C reference.

global i16 samples[66] = {
    12, -7, 1500, 33, -2048, 999, 1000, -1000, -1001, 4, 87, -300,
    2047, -15, 640, 0, 1, -1, 777, -777, 32767, -32768, 250, 123,
    -456, 789, 1001, -999, 64, 8, -64, 512, 31, -31, 1024, -1024,
    5, 6, 7, 8, 9, 10, -11, -12, 13, 14, -15, 16,
    300, -301, 302, -303, 304, -305, 306, -307, 1200, -1200, 41, 42,
    43, 44, 45, 46, 47, 48};

global u32 clamp_calls = 0u32;

// Another definition may replace a weak one, so calls of clamp change every
// register that the ABI does not preserve.
[[noinline, runtime_only, weak]]
global i16 clamp(in i32 value, in i16 low, in i16 high) {
    clamp_calls += 1u32;
    if (value < (i32)low) return low;
    if (value > (i32)high) return high;
    return (i16)value;
}

// Six accumulators, a counter whose next value the loop also needs, a
// pointer, and the loop-invariant bound live across two calls.
[[noinline, runtime_only]]
global u32 pressure(in const i16 *data, in u32 count) {
    u32 a = 0u32;
    u32 b = 1u32;
    u32 c = 2u32;
    u32 d = 3u32;
    u32 e = 4u32;
    u32 f = 5u32;
    for (u32 k = 0u32; k < count; ++k) {
        i16 x = clamp(data[k], -1000, 1000);
        i16 y = clamp(data[k + 1u32], -1000, 1000);
        a = a + (u32)x;
        b = b ^ (u32)y;
        c = c + k;
        d = d ^ a;
        e = e + b;
        f = f ^ c;
    }
    return a ^ b ^ c ^ d ^ e ^ f;
}

// Ten accumulators across each call: more than s0-s7 and fp.
[[noinline, runtime_only]]
global u32 crowded(in const i16 *data, in u32 count) {
    u32 a = 1u32;
    u32 b = 2u32;
    u32 c = 3u32;
    u32 d = 4u32;
    u32 e = 5u32;
    u32 f = 6u32;
    u32 g = 7u32;
    u32 h = 8u32;
    u32 i = 9u32;
    u32 j = 10u32;
    for (u32 k = 0u32; k < count; ++k) {
        i16 x = clamp(data[k], -500, 500);
        a = a * 3u32 + (u32)x;
        b = b ^ a;
        c = c + b;
        d = d ^ (c >> 3);
        e = e + d;
        i16 y = clamp(data[k + 1u32], -200, 200);
        f = f ^ (e + (u32)y);
        g = g + f;
        h = h ^ (g << 1);
        i = i + h;
        j = j ^ (i + k);
    }
    return a + b + c + d + e + f + g + h + i + j;
}

// The same pressure in a frame that allocates on the stack, whose $fp
// stays the frame pointer.
[[noinline, runtime_only]]
global u32 dynamic(in const i16 *data, in u32 count) {
    u32 kept[count];
    u32 a = 0u32;
    u32 b = 1u32;
    u32 c = 2u32;
    u32 d = 3u32;
    u32 e = 4u32;
    u32 f = 5u32;
    for (u32 k = 0u32; k < count; ++k) {
        i16 x = clamp(data[k], -1000, 1000);
        i16 y = clamp(data[k + 1u32], -1000, 1000);
        a = a + (u32)x;
        b = b ^ (u32)y;
        c = c + k;
        d = d ^ a;
        e = e + b;
        f = f ^ c;
        kept[k] = a ^ f;
    }
    u32 sum = 0u32;
    for (u32 k = 0u32; k < count; ++k) sum = sum * 5u32 + kept[k];
    return sum ^ b ^ c ^ d ^ e;
}

// The same pressure with a local aligned beyond the stack, whose address
// of its own leaves the frame unaligned and fp free.
[[noinline, runtime_only]]
global u32 realigned(in const i16 *data, in u32 count) {
    [[aligned(64)]] u32 kept[16];
    u32 a = 0u32;
    u32 b = 1u32;
    u32 c = 2u32;
    u32 d = 3u32;
    u32 e = 4u32;
    u32 f = 5u32;
    for (u32 k = 0u32; k < count; ++k) {
        i16 x = clamp(data[k], -1000, 1000);
        i16 y = clamp(data[k + 1u32], -1000, 1000);
        a = a + (u32)x;
        b = b ^ (u32)y;
        c = c + k;
        d = d ^ a;
        e = e + b;
        f = f ^ c;
        kept[k & 15u32] = a ^ f;
    }
    u32 sum = (u32)((uptr)kept & 63uptr);
    for (u32 k = 0u32; k < 16u32; ++k) sum = sum * 5u32 + kept[k];
    return sum ^ b ^ c ^ d ^ e;
}

// Floating accumulators and a loop-invariant scale live across calls; the
// products by powers of two are exact, so contraction cannot change them.
[[noinline, runtime_only]]
global f32 floating(in const i16 *data, in u32 count, in f32 scale) {
    f32 a = 0.5f32;
    f32 b = 1.0f32;
    f32 c = 1.5f32;
    f32 d = 2.0f32;
    f32 e = 2.5f32;
    f32 f = 3.0f32;
    f32 g = 3.5f32;
    for (u32 k = 0u32; k < count; ++k) {
        i16 x = clamp(data[k], -100, 100);
        a = a + (f32)x * scale;
        b = b * 0.5f32 + a;
        c = c + b * scale;
        i16 y = clamp(data[k + 1u32], -100, 100);
        d = d * 0.25f32 + (f32)y;
        e = e + d * scale;
        f = f * 0.5f32 + e;
        g = g + f * 0.125f32;
    }
    return a + b + c + d + e + f + g;
}

global u32 call_pressure_failures() {
    const u32 calls = clamp_calls;
    u32 failed = 0u32;
    if (pressure(samples, 64u32) != 0x00000c16u32) failed += 1u32;
    if (pressure(samples, 0u32) != 1u32) failed += 1u32;
    if (crowded(samples, 64u32) != 0x020ff7eau32) failed += 1u32;
    if (dynamic(samples, 40u32) != 0xfeb8a002u32) failed += 1u32;
    if (realigned(samples, 50u32) != 0x810c7f94u32) failed += 1u32;
    if (floating(samples, 60u32, 0.5f32) != 17829.9765625f32) failed += 1u32;
    if (clamp_calls - calls != 556u32) failed += 1u32;
    return failed;
}

#ifndef GCC_CALLER
global u32 test_entry() {
    return call_pressure_failures();
}
#endif
