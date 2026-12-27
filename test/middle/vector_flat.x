// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void flat_triples(f32 *d, const f32 *a, const f32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        d[3*i] = a[3*i] + b[3*i];
        d[3*i+1] = a[3*i+1] + b[3*i+1];
        d[3*i+2] = a[3*i+2] + b[3*i+2];
    }
}

[[noinline]] global void flat_pairs(u32 *d, const u32 *a, uptr n, u32 k) {
    for (uptr i = 0; i < n; ++i) {
        d[2*i] = (a[2*i] ^ k) + 17u32;
        d[2*i+1] = (a[2*i+1] ^ k) + 17u32;
    }
}

// The first and third fields read the second field too. Renaming
// a single input must not discard that shared dependence.
[[noinline]] global void mixed_triples(f32 *d, const f32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) {
        d[3*i] = a[3*i] + a[3*i+1];
        d[3*i+1] = a[3*i+1] + a[3*i];
        d[3*i+2] = a[3*i+2] + a[3*i+1];
    }
}

i32 check_flat() {
    f32 a[201], b[201], d[201];
    u32 u[134], v[134];
    for (uptr i = 0; i < 201; ++i) {
        a[i] = (f32)i;
        b[i] = (f32)(i * i);
        if (i < 134) u[i] = (u32)i * 7654321u32;
    }
    for (uptr n = 0; n <= 67; ++n) {
        flat_triples(d, a, b, n);
        for (uptr i = 0; i < 3*n; ++i)
            if (d[i] != a[i] + b[i]) return 151;
        flat_pairs(v, u, n, 98765u32);
        for (uptr i = 0; i < 2*n; ++i)
            if (v[i] != (u[i] ^ 98765u32) + 17u32) return 152;
        mixed_triples(d, a, n);
        for (uptr i = 0; i < n; ++i) {
            if (d[3*i] != a[3*i] + a[3*i+1] || d[3*i+1] != d[3*i]) return 153;
            if (d[3*i+2] != a[3*i+2] + a[3*i+1]) return 154;
        }
    }
    return 0;
}
