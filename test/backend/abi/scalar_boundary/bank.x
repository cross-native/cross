// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("cross_bank"), noinline, runtime_only]]
static f64 return_real(in i64 a, in f64 b, in u32 c, in f32 d) {
    return (f64)a - b + (f64)c + (f64)d;
}

[[abi("cross_bank"), noinline, runtime_only]]
static i64 return_integer(in i64 a, in f64 b, in u32 c, in f32 d) {
    return a + (i64)b * 2 + (i64)c * 3 - (i64)d;
}

[[abi("sysv_abi"), link_name("scalar_bank_entry")]]
global i32 scalar_bank_entry() {
    if (return_real(-8, 4.5, 23u32, 0.5f32) != 11.0) return 1;
    if (return_integer(29, 5.0, 3u32, 2.0f32) != 46) return 2;
    return 0;
}
