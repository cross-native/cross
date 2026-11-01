// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Products that an add or subtract reads: with -ffp-contract=fast and
// -fmachine-combine they fuse into fmadd, fmsub, and fnmsub, which round
// once, and FUSED is defined; otherwise each operation rounds. test_main
// returns 0, or the number of the failed check.

volatile f64 v_cell = 0.0;
volatile f32 v_cell32 = 0.0f32;

static f64 h64(in f64 x) { v_cell = x; return v_cell; }
static f32 h32(in f32 x) { v_cell32 = x; return v_cell32; }

[[noinline]] static f64 madd(in f64 a, in f64 b, in f64 c) { return a + b * c; }
[[noinline]] static f64 madd_left(in f64 a, in f64 b, in f64 c) { return b * c + a; }
[[noinline]] static f64 msub(in f64 a, in f64 b, in f64 c) { return a - b * c; }
[[noinline]] static f64 nmsub(in f64 a, in f64 b, in f64 c) { return b * c - a; }
[[noinline]] static f32 madd32(in f32 a, in f32 b, in f32 c) { return a + b * c; }
[[noinline]] static f32 msub32(in f32 a, in f32 b, in f32 c) { return a - b * c; }
[[noinline]] static f32 nmsub32(in f32 a, in f32 b, in f32 c) { return b * c - a; }

// A product used twice stays a multiplication.
[[noinline]] static f64 shared(in f64 a, in f64 b, in f64 c) {
    const f64 product = b * c;
    return (a + product) * product;
}

global u32 test_main() {
    const f64 ten = h64(10.0);
    if (madd(ten, 3.0, 2.0) != 16.0 || madd_left(ten, 3.0, 2.0) != 16.0) return 1u32;
    if (msub(ten, 3.0, 2.0) != 4.0 || nmsub(ten, 3.0, 2.0) != -4.0) return 2u32;
    const f32 ten32 = h32(10.0f32);
    if (madd32(ten32, 3.0f32, 2.0f32) != 16.0f32 || msub32(ten32, 3.0f32, 2.0f32) != 4.0f32 ||
        nmsub32(ten32, 3.0f32, 2.0f32) != -4.0f32) {
        return 3u32;
    }
    if (shared(ten, 3.0, 2.0) != 96.0) return 4u32;
    // (1 + 2^-30)(1 - 2^-30) - 1 is -2^-60 exactly, and 0 once the product
    // is rounded.
    const f64 a = h64(1.0 + 1.0 / 1073741824.0);
    const f64 b = h64(1.0 - 1.0 / 1073741824.0);
#if defined(FUSED)
    if (madd(-1.0, a, b) != -1.0 / 1152921504606846976.0) return 5u32;
    if (nmsub(1.0, a, b) != -1.0 / 1152921504606846976.0) return 6u32;
    if (msub(1.0, a, b) != 1.0 / 1152921504606846976.0) return 7u32;
#else
    if (madd(-1.0, a, b) != 0.0 || nmsub(1.0, a, b) != 0.0 || msub(1.0, a, b) != 0.0) return 8u32;
#endif
    return 0u32;
}
