// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global uptr byte_site;
global uptr half_site;
global uptr word_site;
struct record { u64 prefix; uptr site; u32 suffix; };
global struct record directory = {.prefix = 29u64, .suffix = 31u32};
global u64 array[3];
global uptr address_site;
[[noinline]] global u8 byte_value() { return $::patch(3u8, byte_site); }
[[noinline]] global i16 half_value() { return $::patch(-7i16, half_site); }
[[noinline]] global u32 word_value() { return $::patch(0x12345678u32, word_site); }
[[noinline]] global u64 wide_value() { return $::patch(0x12345678u64, directory.site); }
[[noinline]] global uptr address_value() { return $::patch((uptr)&array[2], address_site); }
[[always_inline]] static u32 copied() { return $::patch(37u32); }
global u32 combined(in u32 x) { return x * copied() + copied(); }
global i32 test_main() {
    if (directory.prefix != 29u64 || directory.suffix != 31u32 || word_site == directory.site) return 1;
    if (*(u8*)byte_site != 3u8 || *(i16*)half_site != -7i16 ||
        *(u32*)word_site != 0x12345678u32 || *(u64*)directory.site != 0x12345678u64) return 2;
    if (*(uptr*)address_site != (uptr)&array[2]) return 3;
    *(u8*)byte_site = 251u8;
    *(i16*)half_site = -27481i16;
    *(u32*)word_site = 0xabcdef01u32;
    *(u64*)directory.site = 0x100000001u64;
    *(uptr*)address_site = (uptr)&array[1];
    if (byte_value() != 251u8 || half_value() != -27481i16 || word_value() != 0xabcdef01u32) return 4;
    if (wide_value() != 0x100000001u64 || address_value() != (uptr)&array[1]) return 5;
    if (combined(2) != 111u32) return 6;
    return 0;
}
