// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]] global u64 product(in u64 x, in u64 y) { return x * y; }
[[noinline, runtime_only]] global u64 quotient(in u64 x, in u64 y) { return x / y; }
[[noinline, runtime_only]] global u64 residue(in u64 x, in u64 y) { return x % y; }
[[noinline, runtime_only]] global i64 signed_quotient(in i64 x, in i64 y) { return x / y; }
[[noinline, runtime_only]] global i64 signed_residue(in i64 x, in i64 y) { return x % y; }

global u32 test_entry() {
    if (product(0x123456789abcdef0u64, 0xfedcba9876543210u64) !=
        0x236d88fe5618cf00u64) return 1u32;
    if (quotient(0xefffffffffffffffu64, 0x8000000000000001u64) != 1u64 ||
        residue(0xefffffffffffffffu64, 0x8000000000000001u64) !=
        0x6ffffffffffffffeu64) return 2u32;
    if (quotient(0xf0000000ffffffffu64, 0x100000000u64) != 0xf0000000u64 ||
        residue(0xf0000000ffffffffu64, 0x100000000u64) != 0xffffffffu64) return 3u32;
    if (signed_quotient(-0x123456789abcdefi64, 0x100000000i64) != -0x1234567i64 ||
        signed_residue(-0x123456789abcdefi64, 0x100000000i64) != -0x89abcdefi64 ||
        signed_quotient(-0x123456789abcdefi64, -0x100000000i64) != 0x1234567i64 ||
        signed_residue(0x123456789abcdefi64, -0x100000000i64) != 0x89abcdefi64) return 4u32;
    return 0u32;
}
