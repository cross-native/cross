// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Cross contributors

[[noinline]] global f64 narrow_pair(u64 a, u64 b) {
    f128 x = (f128)a;
    f128 y = (f128)b;
    return (f64)(x * y + x * x) + (f64)(x + y);
}

global u32 test_entry() {
    return narrow_pair(7, 11) != 144.0;
}
