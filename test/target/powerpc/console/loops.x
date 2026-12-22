// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void update(in f32 *d, in const f32 *a, u32 n, f32 scale) {
    for (u32 i = 0; i < n; ++i) d[i] = a[i] * scale + d[i];
}

[[noinline]] global void complex_product(in f32 *d, in const f32 *a, in const f32 *b) {
    f32 r = a[0] * b[0] - a[1] * b[1];
    f32 i = a[0] * b[1] + a[1] * b[0];
    d[0] = r;
    d[1] = i;
}

global i32 loops() {
    f32 data[24];
    volatile f32 expected[24];
    for (u32 n = 0; n <= 9; ++n) {
        for (u32 start = 0; start < 14; ++start) {
            for (u32 i = 0; i < 24; ++i) {
                data[i] = (f32)(i + 1u32);
                expected[i] = data[i];
            }
            update(data + start, data + 2, n, 3.0f32);
            for (u32 i = 0; i < n; ++i) expected[start+i] = expected[i+2] * 3.0f32 + expected[start+i];
            for (u32 i = 0; i < 24; ++i) if (expected[i] != data[i]) return 30;
        }
    }
    f32 a[] = {2, 3, 4, 5};
    complex_product(a, a, a + 2);
    if (a[0] != -7 || a[1] != 22) return 31;
    return 0;
}
