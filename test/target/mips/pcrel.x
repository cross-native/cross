// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[visibility("hidden")]] global volatile u8 byte_value = 19u8;
global volatile i32 signed_word = -37i32;
global volatile u32 unsigned_word = 0xf2345678u32;
global volatile u64 doubleword = 0x23456789abcdef01u64;
[[aligned(65536)]] global volatile u8 page_byte = 73u8;

[[noinline]] global i32 read_word() { return signed_word; }
[[noinline]] global u64 widen_word() { return (u64)unsigned_word; }
[[noinline]] global u64 read_doubleword() { return doubleword; }
[[noinline]] global volatile u8* byte_address() { return &byte_value; }
[[noinline]] global volatile u8* page_address() { return &page_byte; }
[[noinline]] global volatile i32* word_address() { return &signed_word; }
[[noinline]] global u64 integer_literal() { return 0x1122334455667788u64; }

global i32 test_entry() {
    byte_value = byte_value + 3u8;
    return read_word() != -37i32 ||
           widen_word() != 0xf2345678u64 ||
           read_doubleword() != 0x23456789abcdef01u64 ||
           *byte_address() != 22u8 ||
           *page_address() != 73u8 ||
           *word_address() != -37i32 ||
           integer_literal() != 0x1122334455667788u64;
}
