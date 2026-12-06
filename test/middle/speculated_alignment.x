// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Guarded word loads inside defined objects, at addresses that the objects'
// alignment and the offsets do not make word-aligned. Loop-invariant motion
// (licm_*), -ftree-pre (pre_*), and if-conversion (select_*) may move the
// aligned controls but must keep the others behind their guards, since a
// misaligned load faults on MIPS and on AArch64 with alignment checks.
// test_entry returns zero when every result matches; AArch64 calls it through
// the test_main of speculated_alignment_aarch64.s, which turns alignment
// checks on.

global u32 words[32];
// A byte array that follows a byte, so that it starts at an odd address.
global u8 lead;
global u8 bytes[128];

// The loop writes the word only on paths that do not read it.
#define PRE_CASE(name, address) \
    [[noinline]] global u32 name(in u32 mask, in u32 count) { \
        u32 sum = 0; \
        for (u32 j = 0; j < count; ++j) { \
            if (mask & j) sum += *(u32 *)(address); \
            else if (j == mask) *(u32 *)(address) = j; \
            sum ^= j; \
        } \
        return sum; \
    }
// The loop never writes it.
#define LICM_CASE(name, address) \
    [[noinline]] global u32 name(in u32 mask, in u32 count) { \
        u32 sum = 0; \
        for (u32 j = 0; j < count; ++j) { \
            if (mask & j) sum += *(u32 *)(address); \
            sum ^= j; \
        } \
        return sum; \
    }
PRE_CASE(pre_aligned, (u8 *)words + 4)
PRE_CASE(pre_misaligned, (u8 *)words + 1)
PRE_CASE(pre_bytes, bytes)
LICM_CASE(licm_aligned, (u8 *)words + 4)
LICM_CASE(licm_misaligned, (u8 *)words + 1)
LICM_CASE(licm_bytes, bytes)
#undef PRE_CASE
#undef LICM_CASE

[[noinline]] global u32 select_words(in u32 c, in u32 i) {
    u32 r = 5;
    if (c) r = words[i & 31u32];
    return r;
}

[[noinline]] global u32 select_bytes(in u32 c, in u32 i) {
    u32 r = 5;
    if (c) r = ((u32 *)bytes)[i & 31u32];
    return r;
}

global u32 test_entry() {
    // A mask of 32 skips every read and write of four passes.
    if ($::runtime(pre_misaligned(32, 4)) != 0 || $::runtime(pre_bytes(32, 4)) != 0 ||
        $::runtime(licm_misaligned(32, 4)) != 0 || $::runtime(licm_bytes(32, 4)) != 0)
        return 1u32;
    if ($::runtime(select_bytes(0, 3)) != 5) return 2u32;
    words[1] = 7;
    if ($::runtime(pre_aligned(1, 4)) != 8 || $::runtime(licm_aligned(2, 4)) != 18 ||
        $::runtime(select_words(1, 1)) != 7 || $::runtime(select_words(0, 1)) != 5)
        return 3u32;
    if ($::runtime(pre_aligned(0, 1)) != 0 || words[1] != 0) return 4u32;
    return 0u32;
}
