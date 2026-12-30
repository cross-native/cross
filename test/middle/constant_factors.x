// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// One product by a joined constant replaces each of these.
[[noinline, runtime_only]] global u64 shifted_then(u64 x) { return (x << 24) * 889523592379u64; }
[[noinline, runtime_only]] global u64 then_shifted(u64 x) { return (x * 889523592379u64) << 24; }
[[noinline, runtime_only]] global u64 twice(u64 x) { return (x * 889523592379u64) * 11400714819323198485u64; }
[[noinline, runtime_only]] global u64 negated(u64 x) { return (0u64 - x) * 1011; }
[[noinline, runtime_only]] global u64 plus_once(u64 x) { return x * 1011 + x; }
[[noinline, runtime_only]] global u64 minus_shifted(u64 x) { return (x << 4) - x * 1011; }
[[noinline, runtime_only]] global u64 two_products(u64 x) { return x * 1011 + x * 1213; }
[[noinline, runtime_only]] global u64 nested(u64 x) { return ((x * 1011 + x) << 3) * 1213 - x; }
[[noinline, runtime_only]] global i32 signed_twice(i32 x) { return (x * 1011) * 1213; }
[[noinline, runtime_only]] global u16 narrow(u16 x) { return (u16)((u16)(x * 77) * 1213); }
// Shifts, negations, the value itself and a constant.
[[noinline, runtime_only]] global u64 power(u64 x) { return x * 7 + x * 9; }
[[noinline, runtime_only]] global u64 minus(u64 x) { return x * 1020 - x * 1021; }
[[noinline, runtime_only]] global u64 itself(u64 x) { return x * 1021 - (x << 2) * 255; }
[[noinline, runtime_only]] global u64 nothing(u64 x) { return (x << 2) * 255 - x * 1020; }
// The shifted value has another reader, so the shift stays.
[[noinline, runtime_only]] global u64 shared(u64 x) { const u64 y = x << 24; return (y * 889523592379u64) ^ y; }
// The joined constant would overflow the type, where only 0 is multiplied.
[[noinline, runtime_only]] global i32 overflow(i32 x) { return (x * 65536) * 65536; }

[[noinline, runtime_only]] u64 product(u64 x, u64 y) { return x * y; }

global i32 test_main() {
    const u64 values[] = { 0, 1, 2, 3, 0x123456789abcdef, 0x7fffffffffffffff, 0x8000000000000000, 0xffffffffffffffff };
    const u64 all = 0xffffffffffffffff;
    for (u32 i = 0; i < sizeof(values) / sizeof(values[0]); i++) {
        const u64 x = values[i];
        if (shifted_then(x) != product(product(x, 1u64 << 24), 889523592379u64)) return 1;
        if (then_shifted(x) != product(product(x, 1u64 << 24), 889523592379u64)) return 2;
        if (twice(x) != product(product(x, 889523592379u64), 11400714819323198485u64)) return 3;
        if (negated(x) != product(product(x, all), 1011)) return 4;
        if (plus_once(x) != product(x, 1012)) return 5;
        if (minus_shifted(x) != product(product(x, all), 995)) return 6;
        if (two_products(x) != product(x, 2224)) return 7;
        if (nested(x) != product(x, 9820447)) return 8;
        if (narrow((u16)x) != (u16)product(x, 93401)) return 9;
        if (power(x) != product(x, 16)) return 10;
        if (minus(x) != product(x, all)) return 11;
        if (itself(x) != x) return 12;
        if (nothing(x) != 0) return 13;
        const u64 y = product(x, 1u64 << 24);
        if (shared(x) != (product(y, 889523592379u64) ^ y)) return 14;
    }
    for (i32 x = -1700; x <= 1700; x += 17)
        if (signed_twice(x) != (i32)product((u64)x, 1226343)) return 15;
    return overflow(0) == 0 ? 0 : 16;
}

global i32 test_entry() { return test_main(); }
