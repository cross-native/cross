// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
global f80 poly(f80 x, const f80 *c) {
    f80 r = c[0];
    for (u32 i = 1; i < 5; ++i) r = r * x + c[i];
    return r;
}

global f80 norm(const f80 *v, u32 n) {
    f80 s = 0.0f80;
    for (u32 i = 0; i < n; ++i) s += v[i] * v[i];
    return s;
}

global f80 choose(f80 a, f80 b, f80 c) {
    f80 t = a - b;
    if (t < c) t = c / t;
    else t = t / c;
    return a - (b - t);
}

global f80 swap_loop(f80 a, f80 b, u32 n) {
    for (u32 i = 0; i < n; ++i) {
        f80 tmp = a;
        a = b;
        b = tmp;
    }
    return a - b;
}

global f80 external(f80 x, f80 y);
global f80 through_call(f80 a, f80 b) {
    f80 kept = a + b;
    f80 other = external(a, b);
    return kept - other;
}

global f80 pressure(const f80 *v, u32 i) {
    f80 a = v[0], b = v[1], c = v[2], d = v[3], e = v[4];
    f80 f = v[5], g = v[6], h = v[7], j = v[8], k = v[9];
    if (i != 0) { a = b - j; g = e * k; }
    return (a * b + c * d) - (e * f - g * h) + j / k;
}

global f80 signs(f80 x, f80 y) { return x == y ? x : -x; }
global f80 self(f80 x) { return x < x ? -x : x; }

// Only normal, exactly representable literals can be narrowed on load.
global f80 scaled(f80 x, i32 n) {
    return (x + 0.125f80) * (f80)n + 0x1.00000001p0f80;
}

global f80 tiny(f80 x) { return x * 0x1p-140f80; }
global f80 reciprocal(f80 x) { return 1.0f80 / x; }
global f80 adjusted(f80 x) { return external(x, x) + 1.0f80; }
