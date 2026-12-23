// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// $f0, $f2, and $f4 hold values where no expansion uses them as scratches.
global f32 half(in f32 x);

// Seven inputs, two products, and a sum live at once fit in the volatile
// registers.
global void ten_values(in const f32 *v, in f32 *result) {
    const f32 a = v[0], b = v[1], c = v[2], d = v[3], e = v[4], f = v[5], g = v[6];
    result[0] = a * b + c * d;
    result[1] = b * c + d * e;
    result[2] = c * f + e * g;
    result[3] = f * a + g * d;
    result[4] = d * f + e * a;
    result[5] = b * g + f * e;
    result[6] = a * c + e * b;
    result[7] = a * g + f * b;
}

// A result is used in the register that returns it.
global f32 use_result(in f32 x, in f32 *place) {
    *place = half(x) + 1.0f32;
    return half(x) * 2.0f32;
}
