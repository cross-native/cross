// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 packet_sum(in const u8 *input, in u32 limit, in u32 initial) {
    u32 at = 0u32;
    u32 sum = initial;
    while (at < limit) {
        u32 code = input[at++];
        u32 payload = code;
        if (code >= 96u32) {
            u32 offset = code - 112u32;
            u32 available = offset <= 12u32 ? 1u32 : (code & 3u32);
            u32 taken = 0u32;
            payload = 2u32 + (code & 7u32);
            while (taken < available && at + taken < limit) {
                u32 data = input[at + taken];
                if (data >= 32u32) break;
                payload = (payload << 3u32) ^ data;
                ++taken;
            }
            if (taken == available) {
                at += taken;
            } else {
                payload += code;
            }
        }
        sum = (sum * 17u32) ^ payload;
    }
    return sum;
}

[[noinline]] global i32 guarded(i32 a, i32 b, i32 c) {
    if (a < 2) return 4;
    if (b < a) return 7;
    if (c > 9) return b*c;
    return 2*b+a;
}

[[noinline]] global i32 frequent_exit(i32 a, i32 b, i32 c) {
    if ($::expect(a < 2, 1)) return 4;
    if (b < a) return 7;
    if (c > 9) return b*c;
    return 2*b+a;
}

[[abi("sysv_abi")]] global i32 test_entry() {
    if (guarded(1, 3, 4) != 4 || guarded(3, 2, 5) != 7 ||
        guarded(3, 4, 11) != 44 || guarded(3, 4, 6) != 11) return 2;
    if (frequent_exit(1, 3, 4) != 4 || frequent_exit(3, 2, 5) != 7 ||
        frequent_exit(3, 4, 11) != 44 || frequent_exit(3, 4, 6) != 11) return 3;
    u8 bytes[12] = {11u8, 97u8, 3u8, 8u8, 112u8, 33u8, 121u8, 21u8, 94u8, 251u8, 2u8, 0u8};
    u32 expected[13] = {
        0x7u32, 0x7cu32, 0x858u32, 0x827u32, 0x8a9fu32, 0x934fdu32,
        0x9c84ecu32, 0xa64d3d0u32, 0xa64d3a1u32, 0xb0b20defu32,
        0xbbd2eddfu32, 0x7901cd98u32, 0x91f5536u32
    };
    for (u32 limit = 0u32; limit <= 12u32; ++limit) {
        if (packet_sum(bytes, limit, 7u32) != expected[limit]) return 1;
    }
    return 0;
}
