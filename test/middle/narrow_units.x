// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Compare every byte/halfword, including the untouched guards, against an
// element-wise volatile reference. Entry points use the selected target ABI.

[[noinline]] global void fill8(in u8 *d, in u8 v, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = v;
}
[[noinline]] global void copy8(in u8 *d, in const u8 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = s[i];
}
[[noinline]] global void bits8(in u8 *d, in const u8 *s, in u8 v, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = (u8)(s[i] ^ v);
}
[[noinline]] global void down8(in u8 *d, in const u8 *s, in u32 n) {
    while (n != 0u32) { --n; d[n] = s[n]; }
}
[[noinline]] global void mutate8(in u8 *d, in u8 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) { d[i] = s[i]; s[i] = (u8)0; }
}
[[noinline]] global void volatile8(in volatile u8 *d, in u8 v, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = v;
}
[[noinline]] global void volatile_copy8(in volatile u8 *d, in const volatile u8 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = s[i];
}
[[noinline]] global void signed8(in u8 *d, in u8 v, in i32 n) {
    for (i32 i = 0; i < n; ++i) d[i] = v;
}
[[noinline]] global void signed_copy8(in u8 *d, in const u8 *s, in i32 n) {
    for (i32 i = 0; i < n; ++i) d[i] = s[i];
}
[[noinline]] static void reference8(in volatile u8 *d, in volatile u8 *s,
                                        in u8 v, in u32 n, in u32 mode) {
    if (mode == 3u32 || (mode == 2u32 && (uptr)d > (uptr)s)) {
        while (n != 0u32) { --n; d[n] = s[n]; }
        return;
    }
    u32 i = 0u32;
    while (i != n) {
        if (mode == 0u32 || mode == 6u32) d[i] = v;
        else if (mode == 7u32) d[i] = (u8)(s[i] ^ v);
        else { d[i] = s[i]; if (mode == 5u32) s[i] = (u8)0; }
        ++i;
    }
}
[[aligned(8)]] static u8 actual8[192];
[[aligned(8)]] static volatile u8 expected8[192];
[[noinline]] static u32 check8() {
    for (u32 mode = 0u32; mode < 9u32; ++mode) {
        u32 alignments = mode == 0u32 || mode == 6u32 ? 1u32 : 8u32;
        for (u32 a = 0u32; a < 8u32; ++a) {
            for (u32 s = 0u32; s < alignments; ++s) {
                for (u32 n = 0u32; n <= 70u32; ++n) {
                    for (u32 k = 0u32; k < 192u32; ++k) {
                        u8 v = (u8)(k * 173u32 + n * 37u32 + 0xa53cu32);
                        actual8[k] = v;
                        expected8[k] = v;
                    }
                    u32 dst = (mode == 4u32 ? 32u32 : 16u32) + a;
                    u32 src = mode == 1u32 || mode == 7u32 || mode == 8u32 ? 112u32 + s : 16u32 + s;
                    u8 v = (u8)(0xa53cu32 ^ (n * 257u32 + a + s));
                    if (mode == 0u32) fill8(&actual8[dst], v, n);
                    else if (mode == 2u32 && dst > src) down8(&actual8[dst], &actual8[src], n);
                    else if (mode == 3u32) down8(&actual8[dst], &actual8[src], n);
                    else if (mode == 5u32) mutate8(&actual8[dst], &actual8[src], n);
                    else if (mode == 6u32) volatile8(&actual8[dst], v, n);
                    else if (mode == 7u32) bits8(&actual8[dst], &actual8[src], v, n);
                    else if (mode == 8u32) volatile_copy8(&actual8[dst], &actual8[src], n);
                    else copy8(&actual8[dst], &actual8[src], n);
                    reference8(&expected8[dst], &expected8[src], v, n, mode);
                    for (u32 k = 0u32; k < 192u32; ++k)
                        if (actual8[k] != expected8[k]) return 1u32 + mode;
                }
            }
        }
    }
    for (i32 n = -3; n <= 70; ++n) {
        for (u32 a = 0u32; a < 8u32; ++a) {
            for (u32 k = 0u32; k < 192u32; ++k) { actual8[k] = (u8)0; expected8[k] = (u8)0; }
            signed8(&actual8[a], (u8)0xa53c, n);
            reference8(&expected8[a], &expected8[112], (u8)0xa53c,
                            n > 0 ? (u32)n : 0u32, 0u32);
            for (u32 k = 0u32; k < 192u32; ++k)
                if (actual8[k] != expected8[k]) return 10u32;
        }
    }
    for (i32 n = -3; n <= 70; ++n) {
        for (u32 k = 0u32; k < 192u32; ++k) {
            actual8[k] = (u8)(k * 173u32);
            expected8[k] = actual8[k];
        }
        signed_copy8(&actual8[17], &actual8[108], n);
        reference8(&expected8[17], &expected8[108], 0u8,
                   n > 0 ? (u32)n : 0u32, 1u32);
        for (u32 k = 0u32; k < 192u32; ++k)
            if (actual8[k] != expected8[k]) return 11u32;
    }
    return 0u32;
}

[[noinline]] global void fill16(in u16 *d, in u16 v, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = v;
}
[[noinline]] global void copy16(in u16 *d, in const u16 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = s[i];
}
[[noinline]] global void bits16(in u16 *d, in const u16 *s, in u16 v, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = (u16)(s[i] ^ v);
}
[[noinline]] global void down16(in u16 *d, in const u16 *s, in u32 n) {
    while (n != 0u32) { --n; d[n] = s[n]; }
}
[[noinline]] global void mutate16(in u16 *d, in u16 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) { d[i] = s[i]; s[i] = (u16)0; }
}
[[noinline]] global void volatile16(in volatile u16 *d, in u16 v, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = v;
}
[[noinline]] global void volatile_copy16(in volatile u16 *d, in const volatile u16 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = s[i];
}
[[noinline]] global void signed16(in u16 *d, in u16 v, in i32 n) {
    for (i32 i = 0; i < n; ++i) d[i] = v;
}
[[noinline]] static void reference16(in volatile u16 *d, in volatile u16 *s,
                                        in u16 v, in u32 n, in u32 mode) {
    if (mode == 3u32 || (mode == 2u32 && (uptr)d > (uptr)s)) {
        while (n != 0u32) { --n; d[n] = s[n]; }
        return;
    }
    u32 i = 0u32;
    while (i != n) {
        if (mode == 0u32 || mode == 6u32) d[i] = v;
        else if (mode == 7u32) d[i] = (u16)(s[i] ^ v);
        else { d[i] = s[i]; if (mode == 5u32) s[i] = (u16)0; }
        ++i;
    }
}
[[aligned(8)]] static u16 actual16[192];
[[aligned(8)]] static volatile u16 expected16[192];
[[noinline]] static u32 check16() {
    for (u32 mode = 0u32; mode < 9u32; ++mode) {
        u32 alignments = mode == 0u32 || mode == 6u32 ? 1u32 : 4u32;
        for (u32 a = 0u32; a < 4u32; ++a) {
            for (u32 s = 0u32; s < alignments; ++s) {
                for (u32 n = 0u32; n <= 70u32; ++n) {
                    for (u32 k = 0u32; k < 192u32; ++k) {
                        u16 v = (u16)(k * 173u32 + n * 37u32 + 0xa53cu32);
                        actual16[k] = v;
                        expected16[k] = v;
                    }
                    u32 dst = (mode == 4u32 ? 32u32 : 16u32) + a;
                    u32 src = mode == 1u32 || mode == 7u32 || mode == 8u32 ? 112u32 + s : 16u32 + s;
                    u16 v = (u16)(0xa53cu32 ^ (n * 257u32 + a + s));
                    if (mode == 0u32) fill16(&actual16[dst], v, n);
                    else if (mode == 2u32 && dst > src) down16(&actual16[dst], &actual16[src], n);
                    else if (mode == 3u32) down16(&actual16[dst], &actual16[src], n);
                    else if (mode == 5u32) mutate16(&actual16[dst], &actual16[src], n);
                    else if (mode == 6u32) volatile16(&actual16[dst], v, n);
                    else if (mode == 7u32) bits16(&actual16[dst], &actual16[src], v, n);
                    else if (mode == 8u32) volatile_copy16(&actual16[dst], &actual16[src], n);
                    else copy16(&actual16[dst], &actual16[src], n);
                    reference16(&expected16[dst], &expected16[src], v, n, mode);
                    for (u32 k = 0u32; k < 192u32; ++k)
                        if (actual16[k] != expected16[k]) return 1u32 + mode;
                }
            }
        }
    }
    for (i32 n = -3; n <= 70; ++n) {
        for (u32 a = 0u32; a < 4u32; ++a) {
            for (u32 k = 0u32; k < 192u32; ++k) { actual16[k] = (u16)0; expected16[k] = (u16)0; }
            signed16(&actual16[a], (u16)0xa53c, n);
            reference16(&expected16[a], &expected16[112], (u16)0xa53c,
                            n > 0 ? (u32)n : 0u32, 0u32);
            for (u32 k = 0u32; k < 192u32; ++k)
                if (actual16[k] != expected16[k]) return 10u32;
        }
    }
    return 0u32;
}

// Raised alignment pads the element's stride; its values are not contiguous.
typedef u8 padded8 [[aligned(4)]];
static padded8 padded_dest8[80];
static padded8 padded_source8[80];
[[noinline]] global void padded_fill8(in padded8 *d, in u8 v, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = v;
}
[[noinline]] global void padded_to8(in padded8 *d, in const u8 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = s[i];
}
[[noinline]] global void padded_from8(in u8 *d, in const padded8 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = s[i];
}
[[noinline]] static u32 check_padded8() {
    for (u32 n = 0u32; n <= 70u32; ++n) {
        for (u32 k = 0u32; k < 80u32; ++k) {
            padded_dest8[k] = (u8)0;
            padded_source8[k] = (u8)(k * 173u32 + 0xa53cu32);
            actual8[k] = (u8)(k * 173u32 + 0xa53cu32);
        }
        padded_fill8(padded_dest8, (u8)0xa53c, n);
        for (u32 k = 0u32; k < 80u32; ++k)
            if (padded_dest8[k] != (k < n ? (u8)0xa53c : (u8)0)) return 1u32;
        padded_to8(padded_dest8, actual8, n);
        for (u32 k = 0u32; k < 80u32; ++k)
            if (padded_dest8[k] != (k < n ? actual8[k] : (u8)0)) return 2u32;
        for (u32 k = 0u32; k < 80u32; ++k) actual8[k] = (u8)0;
        padded_from8(actual8, padded_source8, n);
        for (u32 k = 0u32; k < 80u32; ++k)
            if (actual8[k] != (k < n ? (u8)(k * 173u32 + 0xa53cu32) : (u8)0)) return 3u32;
    }
    return 0u32;
}

// Raised alignment pads the element's stride; its values are not contiguous.
typedef u16 padded16 [[aligned(8)]];
static padded16 padded_dest16[80];
static padded16 padded_source16[80];
[[noinline]] global void padded_fill16(in padded16 *d, in u16 v, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = v;
}
[[noinline]] global void padded_to16(in padded16 *d, in const u16 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = s[i];
}
[[noinline]] global void padded_from16(in u16 *d, in const padded16 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = s[i];
}
[[noinline]] static u32 check_padded16() {
    for (u32 n = 0u32; n <= 70u32; ++n) {
        for (u32 k = 0u32; k < 80u32; ++k) {
            padded_dest16[k] = (u16)0;
            padded_source16[k] = (u16)(k * 173u32 + 0xa53cu32);
            actual16[k] = (u16)(k * 173u32 + 0xa53cu32);
        }
        padded_fill16(padded_dest16, (u16)0xa53c, n);
        for (u32 k = 0u32; k < 80u32; ++k)
            if (padded_dest16[k] != (k < n ? (u16)0xa53c : (u16)0)) return 1u32;
        padded_to16(padded_dest16, actual16, n);
        for (u32 k = 0u32; k < 80u32; ++k)
            if (padded_dest16[k] != (k < n ? actual16[k] : (u16)0)) return 2u32;
        for (u32 k = 0u32; k < 80u32; ++k) actual16[k] = (u16)0;
        padded_from16(actual16, padded_source16, n);
        for (u32 k = 0u32; k < 80u32; ++k)
            if (actual16[k] != (k < n ? (u16)(k * 173u32 + 0xa53cu32) : (u16)0)) return 3u32;
    }
    return 0u32;
}


global u32 test_entry() {
    if (check_padded8() != 0u32) return 32u32;
    if (check_padded16() != 0u32) return 33u32;
    u32 a = check8();
    if (a != 0u32) return a;
    u32 b = check16();
    return b == 0u32 ? 0u32 : 16u32 + b;
}
global u32 test_main() { return test_entry(); }
