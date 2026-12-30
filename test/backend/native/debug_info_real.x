// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
global u32 deliver(f32 narrow, f64 wide);

global u32 signs(u32 bits, f64 input) {
    f32 signed_zero = (bits & 1) ? (f32)-0.0 : (f32)(i32)(bits & 65535);
    f64 precise = input + 1.0;
    return deliver(signed_zero, precise);
}

global u32 forward(f32 first, f64 second) {
    return deliver(first, second);
}
