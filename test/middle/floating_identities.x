// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union Word { f32 value; u32 bits; };
static f32 real(u32 bits) { union Word w; w.bits = bits; return w.value; }
static u32 bits(f32 value) { union Word w; w.value = value; return w.bits; }

#define API [[noinline, runtime_only]] global
API f32 magnitude(f32 x, f32 y) { return (f32)$::fabs((f64)(x + y)); }
API f32 reversed_sign(f32 x, f32 y) { return (f32)-(f64)(x - y); }
API f32 raw_sign(f32 x) { return (f32)$::fabs((f64)x); }
API f32 product(f32 x) { return x * 1.0f32; }
API f32 quotient(f32 x) { return x / 1.0f32; }
API f32 sum(f32 x) { return -0.0f32 + x; }
API f32 difference(f32 x) { return x - 0.0f32; }
API f32 positive(f32 x) { return x + 0.0f32; }
API f32 negative(f32 x) { return x - -0.0f32; }
API f32 inverse(f32 x) { return 1.0f32 / x; }
API f32 doubled(f32 x) { return x * 2.0f32; }
API f32 twofold(f32 x) { return x / 0.5f32; }
API f32 reverse(f32 x) { return 0.0f32 - x; }

API f32 left(u32 gate, f32 x, const f32 *p) {
    f32 v;
    if (gate) v = *p;
    else v = 1.0f32;
    return v * x;
}
API f32 right(u32 gate, f32 x, const f32 *p) {
    f32 v;
    if (gate) v = 1.0f32;
    else v = *p;
    return x / v;
}
API f32 addend(u32 gate, f32 x, f32 y) {
    return x + (gate ? -0.0f32 : y);
}
API f32 subtrahend(u32 gate, f32 x, f32 y) {
    return x - (gate ? y : 0.0f32);
}
API f32 selected(u32 gate, f32 x, f32 y) {
    return (gate ? y : 1.0f32) * x;
}
API f32 divisor(u32 gate, f32 x, f32 y) {
    return x / (gate ? 1.0f32 : y);
}
API f32 pair(u32 gate, const f32 *p, f32 x) {
    f32 a, b;
    if (gate) { a = p[0]; b = p[1]; }
    else { a = x; b = 1.0f32; }
    return a * b;
}
API void shared(u32 gate, const f32 *p, const f32 *src, f32 *dst) {
    f32 y = 1.0f32;
    if (gate) y = *p;
    dst[0] = src[0] * y;
    dst[1] = src[1] * y;
    dst[2] = src[2] * y;
}

#ifdef WIDE
API fptr by_one(fptr x) { return 1.0fptr * x; }
API f64 double_sum(f64 x) { return x + -0.0; }
API f80 extended(f80 x) { return x / 1.0f80; }
API f128 quad(f128 x) { return x * 1.0f128; }
#endif

#ifdef HOST_ABI
[[abi(HOST_ABI)]]
#endif
global u32 test_entry() {
    const u32 inputs[] = {0, 0x80000000u32, 1, 0x80000001u32, 0x7f800000u32,
                          0xff800000u32, 0x7fc00023u32, 0xff800023u32};
    f32 data[] = {2.0f32, 3.0f32, 4.0f32, 5.0f32};
    for (u32 i = 0; i < 8; ++i) {
        u32 n = inputs[i];
        f32 x = real(n);
        if (bits(product(x)) != n || bits(quotient(x)) != n ||
            bits(sum(x)) != n || bits(difference(x)) != n) return 1;
        if (bits(left(0, x, data)) != n || bits(right(1, x, data)) != n ||
            bits(pair(0, data, x)) != n) return 2;
        if (bits(addend(1, x, data[0])) != n || bits(subtrahend(0, x, data[0])) != n ||
            bits(selected(0, x, data[0])) != n || bits(divisor(1, x, data[0])) != n) return 3;
    }
    f32 z = -0.0f32;
    if (bits(positive(z)) || bits(negative(z)) || bits(reverse(0.0f32))) return 4;
    if (inverse(2.0f32) != 0.5f32 || pair(1, data, z) != 6.0f32) return 5;
    if (left(1, 4.0f32, data) != 8.0f32 || right(0, 4.0f32, data) != 2.0f32 ||
        addend(0, 4.0f32, data[0]) != 6.0f32 || subtrahend(1, 4.0f32, data[0]) != 2.0f32 ||
        selected(1, 4.0f32, data[0]) != 8.0f32 || divisor(0, 4.0f32, data[0]) != 2.0f32)
        return 6;
    // The first store changes what the second load reads.
    shared(1, data, data, data + 1);
    if (data[1] != 4.0f32 || data[2] != 8.0f32 || data[3] != 16.0f32) return 7;
    shared(0, data, data, data + 1);
    if (data[1] != 2.0f32 || data[2] != 2.0f32 || data[3] != 2.0f32) return 8;
    return 0;
}

global u32 test_main() { return test_entry(); }

#ifdef HOST_ABI
// One scalar ABI boundary for the floating-environment runner.
[[abi(HOST_ABI)]]
global u32 apply(u32 operation, u32 word) {
    f32 x = real(word);
    f32 y = 2.0f32;
    if (operation == 0) return bits(product(x));
    if (operation == 1) return bits(quotient(x));
    if (operation == 2) return bits(sum(x));
    if (operation == 3) return bits(difference(x));
    if (operation == 4) return bits(left(0, x, &y));
    if (operation == 5) return bits(right(1, x, &y));
    if (operation == 6) return bits(addend(1, x, y));
    if (operation == 7) return bits(subtrahend(0, x, y));
    if (operation == 8) return bits(selected(0, x, y));
    return bits(divisor(1, x, y));
}
#endif

#ifdef PLACEMENT
// The factor has a second use, so its merge survives placement. A hot
// bypass pays for both product copies, a cold one does not.
#define RETAIN(name, likely) \
API f32 name(u32 gate, const f32 *p, f32 x, f32 *dst) { \
    f32 factor = 1.0f32; \
    if ($::expect(gate != 0, likely)) { \
        if (gate & 2) factor = *p; \
        else factor = p[3]; \
    } \
    f32 result = x * factor; \
    *dst = factor; \
    return result; \
}
RETAIN(hot_bypass, 0)
RETAIN(cold_bypass, 1)

// Both operands survive. Two merged results would need one more
// floating register at the join than the single merged factor.
API f32 live_inputs(u32 gate, const f32 *p, f32 x, f32 y, f32 *dst) {
    f32 factor = 1.0f32;
    if (gate) factor = *p;
    f32 a = x * factor;
    f32 b = y * factor;
    dst[0] = x;
    dst[1] = y;
    return a + b;
}
#endif
