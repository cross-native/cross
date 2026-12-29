// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global f32 chains(f32 a, f32 b, f32 c, f32 d, f32 e, f32 f) {
    return (a * b + c) * a + (d * e + f) * d;
}

[[noinline]] global f32 sums(f32 a, f32 b, f32 c, f32 d, f32 e, f32 f) {
    return ((a + b) - c) * a + ((d + e) - f) * d;
}

[[noinline]] global u32 bytes(u8 *a, u8 *b, u8 *c, u32 x) {
    return ((a[0] + 7u32) * (b[1] + 5u32) + c[2]) ^ x;
}

global i32 test_main() {
    u8 p[3] = {1, 2, 3};
    if (chains(1, 2, 3, 4, 5, 6) != 109) return 1;
    if (sums(1, 2, 3, 4, 5, 6) != 12) return 2;
    return bytes(p, p, p, 4) != 63;
}
