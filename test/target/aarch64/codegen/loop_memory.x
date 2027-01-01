// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] static u32 inspect_bytes(in const u8 *bytes, in u32 offset) {
    return (u32)bytes[offset] + 3u32 * bytes[offset + 1u32] + 5u32 * bytes[offset + 2u32];
}

[[noinline]] static u32 scatter_bytes(in u32 offset, in u32 value) {
    u8 cells[32] = {0};
    cells[offset] = (u8)value;
    cells[offset + 1u32] = (u8)(value >> 8);
    cells[offset + 2u32] = (u8)(value >> 16);
    return inspect_bytes(cells, offset);
}

[[noinline]] static u32 scatter_wrapping(in u32 offset, in u32 value) {
    u8 cells[32] = {0};
    cells[offset + 1u32] = (u8)value;
    cells[offset + 2u32] = (u8)(value >> 8);
    cells[offset + 3u32] = (u8)(value >> 16);
    return inspect_bytes(cells, offset + 1u32);
}

[[noinline]] static u64 scan_windows(in u32 seed) {
    u32 source[24];
    u32 dest[48];
    for (u32 i = 0; i < 24u32; ++i) source[i] = seed + i * 17u32;
    for (u32 i = 0; i < 48u32; ++i) dest[i] = i + 5u32;
    for (u32 k = 0; k < 24u32; ++k) {
        u64 state = dest[k];
        for (u32 i = 0; i < 24u32; ++i) {
            u64 sum = (u64)seed * source[i] + dest[k + i] + state;
            dest[k + i] = (u32)(sum ^ (sum >> 23));
            state = sum >> 32;
        }
        dest[k + 24u32] = (u32)state;
    }
    u64 hash = 0;
    for (u32 i = 0; i < 48u32; ++i) hash = hash * 31u64 + dest[i];
    return hash;
}

[[noinline]] static u64 choose_words(in u32 a, in u32 b, in u32 c, in u32 d, in u32 e) {
    bool outside = a == 3u32 || b < 2u32 || c > 20u32 || d != 11u32 || e >= 19u32;
    u32 first = outside ? b : c;
    u32 second = outside ? a : d;
    return ((u64)first << 32) | second;
}

volatile u32 conditions[6][5] = {
    {0u32, 2u32, 20u32, 11u32, 18u32},
    {3u32, 2u32, 20u32, 11u32, 18u32},
    {0u32, 1u32, 20u32, 11u32, 18u32},
    {0u32, 2u32, 21u32, 11u32, 18u32},
    {1u32, 2u32, 20u32, 12u32, 18u32},
    {0u32, 2u32, 20u32, 11u32, 19u32},
};
const u64 choices[6] = {0x140000000bu64, 0x200000003u64, 0x100000000u64,
                        0x200000000u64, 0x200000001u64, 0x200000000u64};
volatile u32 offsets[2] = {17u32, 0xffffffffu32};
volatile u32 store_value = 0x112233u32;
volatile u32 row_seed = 0x8abcdef1u32;

[[noinline]] static u64 walk_indices(in const u64 *edges, in const u64 *items,
                                    in uptr steps, in uptr repeats) {
    uptr index = 0;
    u64 checksum = 0;
    uptr mask = steps - 1u64;
    for (uptr pass = 0; pass < repeats; ++pass) {
        for (uptr k = 0; k < steps; ++k) {
            index = (uptr)edges[index] & mask;
            checksum ^= items[index] + k;
        }
        index = (index + pass + 1u64) & mask;
    }
    return checksum ^ index;
}

u64 edges[8] = {1u64, 2u64, 5u64, 4u64, 7u64, 0u64, 3u64, 6u64};
u64 items[8] = {3u64, 5u64, 7u64, 11u64, 13u64, 17u64, 19u64, 23u64};
volatile uptr passes = 5u64;
volatile uptr counts[3] = {1u64, 5u64, 8u64};

[[noinline]] static u64 reverse_index(in const u64 *end, in iptr index) {
    return end[-index - 1];
}

static u16 pages[8200];

[[noinline]] static void mirror(in u16 *base, in u32 i, in u16 value) {
    base[i] = value;
    if (i < 8u32) (base + i)[8192] = value;
}

[[noinline]] static u16 earlier(in const u16 *base, in i32 i) {
    return (base + i)[-8192];
}

global u32 test_main() {
    if (scatter_bytes(offsets[0], store_value) != 238u32) return 1;
    if (scatter_wrapping(offsets[1], store_value) != 238u32) return 2;
    if (scan_windows(row_seed) != 0x1c158e844c730000u64) return 3;
    for (u32 i = 0; i < 6u32; ++i) {
        if (choose_words(conditions[i][0], conditions[i][1], conditions[i][2],
                         conditions[i][3], conditions[i][4]) != choices[i]) return 4u32 + i;
    }
    if (walk_indices(edges, items, counts[0], passes) != 3u64) return 10;
    if (walk_indices(edges, items, counts[1], passes) != 13u64) return 11;
    if (walk_indices(edges, items, counts[2], passes) != 31u64) return 12;
    mirror(pages, offsets[0], 71u16);
    mirror(pages, offsets[0] - 12u32, 73u16);
    if (pages[17] != 71u16 || pages[5] != 73u16 || pages[8197] != 73u16) return 13;
    if (earlier(pages + 8199, (i32)offsets[0] - 19) != 73u16) return 14;
    if (reverse_index(items + 8, (iptr)counts[1]) != 7u64 ||
        reverse_index(items + 4, -(iptr)counts[0]) != 13u64) return 15;
    return 0;
}
