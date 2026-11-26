// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("ms_abi")]] u64 simd_save_pulse(in u64 input);

[[noinline, abi("ms_abi")]]
global u64 many_exits(in f64 input, in u64 mode) {
    f64 held = input * 3.0;
    u64 result = simd_save_pulse(mode);
    if (mode == 0) return result + 1;
    if (mode == 1) return result + 2;
    if (mode == 2) return result + 3;
    if (mode == 3) return result + 4;
    return result + (u64)held;
}

[[noinline, abi("ms_abi")]]
global u64 one_exit(in f64 input, in u64 mode) {
    f64 held = input * 3.0;
    u64 result = simd_save_pulse(mode);
    return result + (u64)held;
}
