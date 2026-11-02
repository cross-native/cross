// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Halfwords may also have one-byte alignment through a typedef.
typedef u16 any16 [[aligned(1)]];
[[aligned(8)]] static u8 raw_actual[304];
[[aligned(8)]] static volatile u8 raw_expected[304];
[[noinline]] global void any_fill16(in any16 *d, in u16 v, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = v;
}
[[noinline]] global void any_copy16(in any16 *d, in const any16 *s, in u32 n) {
    for (u32 i = 0u32; i < n; ++i) d[i] = s[i];
}
[[noinline]] static void any_reference(in volatile any16 *d, in const volatile any16 *s,
                                       in u16 v, in u32 n, in u32 mode) {
    u32 i = 0u32;
    while (i != n) { d[i] = mode == 0u32 ? v : s[i]; ++i; }
}
[[noinline]] static u32 check_any16() {
    for (u32 mode = 0u32; mode < 2u32; ++mode) {
        for (u32 a = 0u32; a < 8u32; ++a) {
            for (u32 s = 0u32; s < (mode == 0u32 ? 1u32 : 8u32); ++s) {
                for (u32 n = 0u32; n <= 70u32; ++n) {
                    for (u32 k = 0u32; k < 304u32; ++k) {
                        u8 v = (u8)(k * 173u32 + n * 37u32 + 0xa53cu32);
                        raw_actual[k] = v; raw_expected[k] = v;
                    }
                    if (mode == 0u32) any_fill16((any16 *)&raw_actual[a], (u16)0xa53c, n);
                    else any_copy16((any16 *)&raw_actual[a], (const any16 *)&raw_actual[152u32 + s], n);
                    any_reference((volatile any16 *)&raw_expected[a],
                                  (const volatile any16 *)&raw_expected[152u32 + s],
                                  (u16)0xa53c, n, mode);
                    for (u32 k = 0u32; k < 304u32; ++k)
                        if (raw_actual[k] != raw_expected[k]) return 1u32;
                }
            }
        }
    }
    return 0u32;
}

global u32 test_entry() { return check_any16(); }
global u32 test_main() { return test_entry(); }
