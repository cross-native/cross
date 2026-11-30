// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 Words [[vector_size(16)]];
typedef f32 Floats [[vector_size(16)]];

global volatile Words observed;

[[noinline]] global Words integer_identities(in Words values) {
    return (((values * (Words)1) + (Words)0) & (Words)0xffffffffu32) / (Words)1;
}

[[noinline]] global Words integer_zero() {
    return observed * (Words)0;
}

[[noinline]] global Floats floating_identity(in Floats values) {
    return values * (Floats)1.0f32;
}

#ifdef AARCH64
[[abi("aapcs64")]]
#endif
global u32 test_main() {
    Words words = 31;
    words[2] = 0xffffffffu32;
    Words rebuilt = integer_identities(words);
    if (rebuilt[0] != 31 || rebuilt[2] != 0xffffffffu32) return 1;
    observed = words;
    Words zero = integer_zero();
    if (zero[0] != 0 || zero[2] != 0) return 2;
    Floats source = 1.25f32;
    source[1] = -3.0f32;
    Floats copy = floating_identity(source);
    if (copy[0] != 1.25f32 || copy[1] != -3.0f32) return 3;
    return 0;
}
