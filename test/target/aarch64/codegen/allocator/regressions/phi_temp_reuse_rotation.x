// Indirect and direct musttail under pressure, with a large frame, and
// x-ABI calls whose arguments travel in preserved x19-x28.
global u64 fz_out[16];
global u64 fz_count = 16u64;
global volatile u64 fz_in[8];
global u64 fz_mem[64];
typedef u64 (*binop)(in u64 a, in u64 b);
[[noinline]] static u64 add2(in u64 a, in u64 b) { return a * 3u64 + b; }
[[noinline]] static u64 xor2(in u64 a, in u64 b) { return (a ^ b) + 0x1234u64; }
[[noinline]] static u64 sum20(in u64 a1, in u64 a2, in u64 a3, in u64 a4, in u64 a5,
                              in u64 a6, in u64 a7, in u64 a8, in u64 a9, in u64 a10,
                              in u64 a11, in u64 a12, in u64 a13, in u64 a14, in u64 a15,
                              in u64 a16, in u64 a17, in u64 a18, in u64 a19, in u64 a20) {
    return a1 + a2 * 2u64 + a3 * 3u64 + a4 * 5u64 + a5 * 7u64 + a6 * 11u64 + a7 * 13u64 +
           a8 * 17u64 + a9 * 19u64 + a10 * 23u64 + a11 * 29u64 + a12 * 31u64 + a13 * 37u64 +
           a14 * 41u64 + a15 * 43u64 + a16 * 47u64 + a17 * 53u64 + a18 * 59u64 + a19 * 61u64 +
           a20 * 67u64;
}
// The target is chosen early and kept live across pressure and a big frame.
[[noinline]] static u64 tail_big(in u64 x, in u64 y) {
    const binop f = (x & 1u64) != 0u64 ? add2 : xor2;
    u64 big[700];
    for (u32 i = 0u32; i < 700u32; ++i) big[i] = (u64)i * x + y;
    u64 s0 = big[x % 700u64]; u64 s1 = big[y % 700u64]; u64 s2 = s0 ^ s1;
    u64 s3 = s0 + 7u64; u64 s4 = s1 * 9u64; u64 s5 = s2 - s3; u64 s6 = s4 ^ s5;
    u64 s7 = s6 + x; u64 s8 = s7 * y; u64 s9 = s8 ^ 0x55u64; u64 s10 = s9 + s0;
    u64 s11 = s10 ^ s1; u64 s12 = s11 + s2; u64 s13 = s12 ^ s3; u64 s14 = s13 + s4;
    u64 s15 = s14 ^ s5; u64 s16 = s15 + s6; u64 s17 = s16 ^ s7; u64 s18 = s17 + s8;
    u64 s19 = s18 ^ s9; u64 s20 = s19 + s10; u64 s21 = s20 ^ s11; u64 s22 = s21 + s12;
    u64 s23 = s22 ^ s13; u64 s24 = s23 + s14; u64 s25 = s24 ^ s15; u64 s26 = s25 + s16;
    for (u32 k = 0u32; k < 3u32; ++k) {
        const u64 t = s0; s0 = s1; s1 = s2; s2 = s3; s3 = s4; s4 = s5; s5 = s6; s6 = s7;
        s7 = s8; s8 = s9; s9 = s10; s10 = s11; s11 = s12; s12 = s13; s13 = s14; s14 = s15;
        s15 = s16; s16 = s17; s17 = s18; s18 = s19; s19 = s20; s20 = s21; s21 = s22;
        s22 = s23; s23 = s24; s24 = s25; s25 = s26; s26 = t + big[(t + k) % 700u64];
    }
    fz_mem[3] = s0 ^ s1 ^ s2 ^ s3 ^ s4 ^ s5 ^ s6 ^ s7 ^ s8 ^ s9 ^ s10 ^ s11 ^ s12 ^ s13 ^
                s14 ^ s15 ^ s16 ^ s17 ^ s18 ^ s19 ^ s20 ^ s21 ^ s22 ^ s23 ^ s24 ^ s25 ^ s26;
    [[musttail]] return f(s26 + s0, s13 ^ y);
}
[[noinline]] static u64 tail_direct(in u64 x, in u64 y) {
    u64 a = x * 3u64; u64 b = y * 5u64; u64 c = a ^ b;
    for (u32 k = 0u32; k < 4u32; ++k) { const u64 t = a; a = b; b = c; c = t + k; }
    [[musttail]] return add2(c, a + b);
}
// Values live across calls whose arguments use x19 and up.
[[noinline]] static u64 wide_calls(in u64 x) {
    u64 acc = 0u64;
    u64 k0 = x + 1u64; u64 k1 = x + 2u64; u64 k2 = x * 3u64; u64 k3 = x ^ 0x99u64;
    for (u32 i = 0u32; i < 4u32; ++i) {
        acc = acc ^ sum20(k0, k1, k2, k3, x, acc, k0 + 1u64, k1 + 1u64, k2 + 1u64, k3 + 1u64,
                          k0 * 2u64, k1 * 2u64, k2 * 2u64, k3 * 2u64, (u64)i, acc + 1u64,
                          k3, k2, k1, k0);
        const u64 t = k0; k0 = k1; k1 = k2; k2 = k3; k3 = t + acc;
    }
    return acc + k0 + k1 + k2 + k3;
}
[[abi("aapcs64"), noinline]] global void fz_run() {
    fz_in[0] = 0x123456789u64; fz_in[1] = 0xfedcba987u64; fz_in[2] = 77u64; fz_in[3] = 1000003u64;
    fz_out[0] = tail_big(fz_in[0], fz_in[1]);
    fz_out[1] = tail_big(fz_in[2], fz_in[3]);
    fz_out[2] = tail_big(fz_in[1], fz_in[2]);
    fz_out[3] = fz_mem[3];
    fz_out[4] = tail_direct(fz_in[0], fz_in[3]);
    fz_out[5] = tail_direct(fz_in[2], fz_in[1]);
    fz_out[6] = wide_calls(fz_in[0]);
    fz_out[7] = wide_calls(fz_in[3]);
}
