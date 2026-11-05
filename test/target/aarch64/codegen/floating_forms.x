// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Floating forms that floating_forms.cmake checks in the assembly.

union bits64 { f64 value; u64 bits; };

// Another definition may replace a weak one, so calls of opaque change
// every register that the ABI does not preserve.
[[noinline, weak]] global f64 opaque(in f64 x) { return x; }

global f64 two() { return 2.0; }
global f32 zero32() { return 0.0f32; }
global f64 tenth() { return 0.1; }
global bool less(in f64 x, in f64 y) { return x < y; }
global bool same(in f32 x, in f32 y) { return x == y; }
global bool negative(in f64 x) { return x < 0.0; }
global f64 larger(in f64 x, in f64 y) { return x > y ? x : y; }
global i64 truncate(in f64 x) { return (i64)x; }
global u32 truncate_unsigned(in f32 x) { return (u32)x; }
global f64 from_unsigned(in u16 x) { return (f64)x; }
global f32 narrow(in f64 x) { return (f32)x; }
global u64 bits(in f64 x) { union bits64 cell; cell.value = x; return cell.bits; }
global f64 sign(in f64 x, in f64 y) { return $::copysign(x, y); }
global f64 root(in f64 x) { return $::sqrt(x); }
global f64 minimum(in f64 x, in f64 y) { return $::fmin(x, y); }
global f32 maximum(in f32 x, in f32 y) { return $::fmax(x, y); }
global f64 fused(in f64 a, in f64 b, in f64 c) { return a - b * c; }

// An unused quotient, which may trap only where the profile says so.
global f64 unused_quotient(in f64 x, in f64 y) {
    const f64 quotient = x / y;
    return x;
}

// x lives across the call in a register that calls preserve.
global f64 keep(in f64 x) { return opaque(x + 1.0) + x; }
