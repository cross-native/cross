// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, link_name("byte_guard")]]
global u32 byte_guard(in const u8 *p, in uptr i, in u32 bias) {
    u32 value = p[i];
    if (value < 128u32) return value + bias;
    return value ^ bias;
}

[[noinline, link_name("word_guard")]]
global u64 word_guard(in const u16 *p, in uptr i, in u64 bias) {
    u64 value = p[i];
    if (value <= 16383u64) return value ^ bias;
    return value + bias;
}

[[noinline, link_name("raw_byte")]]
global u32 raw_byte(in const u8 *p, in uptr i, in u8 *dest, in u32 bias) {
    u8 lane = p[i];
    *dest = lane;
    u32 value = lane;
    if (value < 64u32) return value + bias;
    return value ^ bias;
}

[[noinline, link_name("validate_packet")]]
global u32 validate_packet(in const u8 *left, in const u8 *right, in u32 length,
                          in u32 end, in u8 expected) {
    u32 sum = 0u32;
    for (u32 i = 0; i < length; ++i) {
        u32 a = left[i];
        u32 b = right[i];
        if ((a | b) >= 64u32) {
            if (i != end || b != expected || (a & 7u32) != 0u32) return 4294967295u32;
            sum += (a ^ b) + 7u32;
        } else {
            sum += a;
            sum += b;
        }
    }
    return sum;
}

[[abi("sysv_abi")]]
global i32 test_entry() {
    u8 bytes[6] = {0u8, 63u8, 64u8, 127u8, 128u8, 255u8};
    u32 expected_bytes[6] = {37u32, 100u32, 101u32, 164u32, 165u32, 218u32};
    u32 expected_raw[6] = {37u32, 100u32, 101u32, 90u32, 165u32, 218u32};
    for (uptr i = 0; i < 6uptr; ++i) {
        u8 copy = 1u8;
        if (byte_guard(bytes, i, 37u32) != expected_bytes[i]) return 1;
        if (raw_byte(bytes, i, &copy, 37u32) != expected_raw[i] || copy != bytes[i]) return 2;
    }

    u16 words[5] = {0u16, 16383u16, 16384u16, 32768u16, 65535u16};
    u64 expected_words[5] = {0x10007u64, 0x13ff8u64, 0x14007u64, 0x18007u64, 0x20006u64};
    for (uptr i = 0; i < 5uptr; ++i) {
        if (word_guard(words, i, 0x10007u64) != expected_words[i]) return 3;
    }
    u8 left[3] = {1u8, 4u8, 64u8};
    u8 right[3] = {2u8, 8u8, 11u8};
    if (validate_packet(left, right, 0u32, 2u32, 11u8) != 0u32) return 4;
    if (validate_packet(left, right, 2u32, 2u32, 11u8) != 15u32) return 5;
    if (validate_packet(left, right, 3u32, 2u32, 11u8) != 97u32) return 6;
    if (validate_packet(left, right, 3u32, 1u32, 11u8) != 4294967295u32) return 7;
    if (validate_packet(left, right, 3u32, 2u32, 9u8) != 4294967295u32) return 8;
    left[2] = 65u8;
    if (validate_packet(left, right, 3u32, 2u32, 11u8) != 4294967295u32) return 9;
    return 0;
}
