// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct parcel { u32 lo; u32 mid; u32 hi; };

[[noinline]] global void write_parcel(in struct parcel *p, in u64 *wide, in u32 *word) {
    p->lo = 17u32;
    p->mid = 29u32;
    p->hi = 43u32;
    *wide = 0x123456789abcdef0u64;
    *word = 61u32;
}

// In source order the doubleword leaves four bytes after the parcel.
[[noinline]] global u32 late_word() {
    struct parcel package;
    u64 wide;
    u32 word;
    write_parcel(&package, &wide, &word);
    return package.lo + package.mid + package.hi + word +
        (u32)(wide >> 32) + (u32)wide;
}

// In increasing size order the aligned doubleword leaves twelve bytes
// after the word, exactly enough for the later parcel.
[[noinline]] global u32 late_parcel() {
    u32 word;
    [[aligned(16)]] u64 wide;
    struct parcel package;
    write_parcel(&package, &wide, &word);
    if (((uptr)&wide & 15uptr) != 0uptr) return 0u32;
    return package.lo + package.mid + package.hi + word +
        (u32)(wide >> 32) + (u32)wide;
}

global u32 test_entry() {
    if (late_word() != 0xacf135feu32) return 1u32;
    if (late_parcel() != 0xacf135feu32) return 2u32;
    return 0u32;
}
global u32 test_main() { return test_entry(); }
