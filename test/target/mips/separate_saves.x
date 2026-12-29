// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Kernels whose values need preserved registers on some paths, in or
// around loops, before several exits, a call that becomes a jump, a call
// that never returns, in floating registers, in a private function's
// callers, and beside a call that keeps only part of them, which
// -fshrink-wrap-separate saves where they are needed. Each
// runs through separate_call, which the startup provides: it calls the
// kernel with a canary in every register that the ABI preserves and counts
// the canaries that come back changed in canary_failures. test_entry
// returns zero when every result matches values computed independently and
// no canary changed.

typedef u32 (*kernel)(in u32 a, in u32 b, in u32 c);

global u32 canary_failures = 0u32;
global u32 separate_call(in kernel function, in u32 a, in u32 b, in u32 c);
[[noreturn]] global void separate_fatal(in u32 code);

global u32 opaque_calls = 0u32;
global f64 float_result = 0.0;

// Another definition may replace a weak one, so calls of opaque and
// fopaque change every register that the ABI does not preserve.
[[noinline, runtime_only, weak]]
global u32 opaque(in u32 value) {
    opaque_calls += 1u32;
    return value * 2654435761u32 + 1u32;
}

[[noinline, runtime_only, weak]]
global f64 fopaque(in f64 value) {
    opaque_calls += 1u32;
    return value * 1.5 + 0.25;
}

// Values cross calls only where the low bits of `a` are 3.
[[noinline, runtime_only]]
global u32 one_path(in u32 a, in u32 b, in u32 c) {
    u32 total = a + b;
    if ((a & 7u32) == 3u32) {
        const u32 x = opaque(a);
        const u32 y = opaque(x ^ b);
        const u32 z = opaque(y + c);
        total += x ^ y ^ z ^ b ^ c;
    }
    return total * 3u32 + c;
}

// Values cross the calls of a loop that runs only for some arguments.
[[noinline, runtime_only]]
global u32 around_loop(in u32 count, in u32 seed, in u32 c) {
    if (count > 100u32) return seed ^ c;
    u32 total = seed;
    u32 mix = c;
    for (u32 k = 0u32; k < count; ++k) {
        total += opaque(mix + k);
        mix = mix * 5u32 + total;
    }
    return total ^ mix;
}

// Only some passes of a loop call.
[[noinline, runtime_only]]
global u32 inside_loop(in u32 count, in u32 seed, in u32 mask) {
    u32 total = seed;
    for (u32 k = 0u32; k < count; ++k) {
        if ((k & mask) == mask) {
            const u32 x = opaque(total ^ k);
            const u32 y = opaque(x + seed);
            total ^= x + y;
        }
        total = total * 33u32 + k;
    }
    return total;
}

// Returns before any call, between calls, and after them.
[[noinline, runtime_only]]
global u32 many_exits(in u32 a, in u32 b, in u32 c) {
    if (a == 0u32) return b + c;
    const u32 x = opaque(a);
    if ((x & 1u32) != 0u32) return x ^ b;
    const u32 y = opaque(x + b);
    if (y < c) return y + a;
    const u32 z = opaque(y ^ c);
    return x + y + z + a + b + c;
}

// One path ends in a call that may become a jump; the other keeps values
// across calls.
[[noinline, runtime_only]]
global u32 tail_path(in u32 a, in u32 b, in u32 c) {
    if ((a & 1u32) != 0u32) return opaque(a + b + c);
    const u32 x = opaque(a);
    const u32 y = opaque(b);
    return x * 3u32 + y * 5u32 + a + c;
}

// One path never returns.
[[noinline, runtime_only]]
global u32 noreturn_path(in u32 a, in u32 b, in u32 c) {
    if (a == 0xffffffffu32) separate_fatal(b);
    if ((a & 3u32) == 2u32) {
        const u32 x = opaque(a + c);
        const u32 y = opaque(x + b);
        return x ^ y ^ a ^ c;
    }
    return a + b;
}

// Floating values cross calls only where the low bits of `b` are 1.
[[noinline, runtime_only]]
global u32 float_path(in u32 a, in u32 b, in u32 c) {
    f64 value = (f64)a * 0.5;
    if ((b & 3u32) == 1u32) {
        const f64 x = fopaque(value);
        const f64 y = fopaque(x + (f64)c);
        value = value + x * 2.0 + y;
    }
    float_result = value;
    return b + c;
}

// A private function whose values cross its own calls, so that its plan
// may change the preserved registers.
[[noinline]]
static u32 churn(in u32 a) {
    const u32 v0 = opaque(a);
    const u32 v1 = opaque(v0 + 1u32);
    const u32 v2 = opaque(v1 + 2u32);
    const u32 v3 = opaque(v2 + 3u32);
    const u32 v4 = opaque(v3 + 4u32);
    return v0 ^ v1 ^ v2 ^ v3 ^ v4 ^ a;
}

// A private function that calls churn on one path and may keep preserved
// registers for its callers.
[[noinline]]
static u32 keeper(in u32 a) {
    if ((a & 15u32) == 9u32) return churn(a) + a;
    return a * 7u32 + 3u32;
}

// Values live across every call to keeper.
[[noinline, runtime_only]]
global u32 dynamic_caller(in u32 count, in u32 seed, in u32 c) {
    u32 p = seed;
    u32 q = seed ^ c;
    u32 r = seed + c;
    u32 s = seed * 3u32;
    u32 t = c * 5u32;
    u32 u = seed ^ 0x55u32;
    u32 v = c + 9u32;
    for (u32 k = 0u32; k < count; ++k) {
        const u32 w = keeper(k + p);
        p = p + w;
        q = q ^ (w + k);
        r = r + (q >> 3);
        s = s ^ (r << 1);
        t = t + s;
        u = u ^ (t + k);
        v = v + u;
    }
    return p ^ q ^ r ^ s ^ t ^ u ^ v;
}

// Every path calls opaque, which keeps only the low words of the preserved
// registers under o32 on a 64-bit CPU; other values cross calls only where
// the low bits of that call's result are 5.
[[noinline, runtime_only]]
global u32 word_kept(in u32 a, in u32 b, in u32 c) {
    const u32 first = opaque(a);
    if ((first & 7u32) != 5u32) return first + b;
    const u32 x = opaque(first);
    const u32 y = opaque(x ^ c);
    const u32 z = opaque(y + x);
    return x ^ y ^ z ^ b;
}

// The array fixes the frame at entry. Only the private call can
// clobber the preserved floating-point registers in bridge.
[[noinline]]
static u32 cold_path(in u32 n) {
    const f64 a = fopaque((f64)n);
    const f64 b = fopaque(a);
    const f64 c = fopaque(b);
    const f64 d = fopaque(c);
    const f64 e = fopaque(d);
    const f64 f = fopaque(e);
    const f64 g = fopaque(f);
    const f64 h = fopaque(g);
    const u32 count = opaque(n);
    float_result = a + b + c + d + e + f + g + h;
    return count;
}
[[noinline, runtime_only]]
global u32 bridge(in u32 n, in u32 key, in u32 add) {
    stack volatile u32 saved[n];
    saved[n - 1u32] = key;
    if (key == 43u32) key += cold_path(n);
    return key + saved[n - 1u32] + add;
}

// Each check is one line: a macro invocation cannot span lines.
#define EXPECT(site, call, expected) if ((call) != (expected)) return (site)

global i32 test_entry() {
    EXPECT(1, separate_call(one_path, 11u32, 5u32, 9u32), 0xf5b92c73u32);
    EXPECT(2, separate_call(one_path, 12u32, 5u32, 9u32), 0x0000003cu32);
    EXPECT(3, separate_call(around_loop, 9u32, 77u32, 5u32), 0xc90a23a5u32);
    EXPECT(4, separate_call(around_loop, 200u32, 77u32, 5u32), 0x00000048u32);
    EXPECT(5, separate_call(inside_loop, 40u32, 3u32, 7u32), 0x63ea4533u32);
    EXPECT(6, separate_call(inside_loop, 0u32, 3u32, 7u32), 0x00000003u32);
    EXPECT(7, separate_call(many_exits, 0u32, 4u32, 5u32), 0x00000009u32);
    EXPECT(8, separate_call(many_exits, 2u32, 6u32, 7u32), 0x3c6ef365u32);
    EXPECT(9, separate_call(many_exits, 3u32, 6u32, 7u32), 0xcdaa285cu32);
    EXPECT(10, separate_call(many_exits, 4u32, 9u32, 0xffffffffu32), 0x78dde6ccu32);
    EXPECT(11, separate_call(many_exits, 6u32, 1u32, 2u32), 0xb54cda26u32);
    EXPECT(12, separate_call(tail_path, 7u32, 8u32, 9u32), 0xd5336899u32);
    EXPECT(13, separate_call(tail_path, 10u32, 8u32, 9u32), 0x432b4681u32);
    EXPECT(14, separate_call(noreturn_path, 6u32, 1u32, 2u32), 0xca1e9be6u32);
    EXPECT(15, separate_call(noreturn_path, 5u32, 1u32, 2u32), 0x00000006u32);
    EXPECT(16, separate_call(float_path, 7u32, 5u32, 3u32), 0x00000008u32);
    if (float_result != 27.5) return 17;
    EXPECT(18, separate_call(float_path, 8u32, 4u32, 3u32), 0x00000007u32);
    if (float_result != 4.0) return 19;
    EXPECT(20, separate_call(dynamic_caller, 40u32, 21u32, 4u32), 0xe0a46d7cu32);
    EXPECT(21, separate_call(dynamic_caller, 0u32, 21u32, 4u32), 0x0000007bu32);
    EXPECT(22, separate_call(word_kept, 4u32, 2u32, 3u32), 0x0460bc8fu32);
    EXPECT(23, separate_call(word_kept, 12u32, 9u32, 7u32), 0x98b2b874u32);
    EXPECT(24, separate_call(word_kept, 1u32, 2u32, 3u32), 0x9e3779b4u32);
    EXPECT(25, separate_call(bridge, 11u32, 7u32, 0u32), 14u32);
    EXPECT(26, separate_call(bridge, 13u32, 43u32, 0u32), 147926612u32);
    if (canary_failures != 0u32) return 27;
    if (opaque_calls != 53u32) return 28;
    return 0;
}
