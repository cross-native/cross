// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The registered entry can only carry word results. This private component
// needs its existing doubleword channel.
[[noinline]] static i64 accumulate_bits(i32 depth, i64 term) {
    if (depth == 0) return term;
    return accumulate_bits(depth - 1, term << 1) + term;
}

global i32 test_entry() {
    return (i32)accumulate_bits(3, 5i64) != 75;
}
