// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Rounds of table lookups, as in AES. The last round reads the same bytes of
// the state as each earlier one, so all sixteen could be extracted before the
// loop's test. Few targets have registers for them all.

global u32 tables[4][256];
global u8 last[256];

#define ROUND(a, b, c, d) (tables[0][a & 255] ^ tables[1][b >> 8 & 255] ^ tables[2][c >> 16 & 255] ^ tables[3][d >> 24])
#define FINAL(a, b, c, d) \
    ((u32)last[a & 255] | (u32)last[b >> 8 & 255] << 8 | (u32)last[c >> 16 & 255] << 16 | (u32)last[d >> 24] << 24)

[[noinline]] global void rounds(const u32 *keys, u32 count, u32 *state) {
    u32 a = state[0] ^ keys[0], b = state[1] ^ keys[1], c = state[2] ^ keys[2], d = state[3] ^ keys[3];
    for (u32 i = 1; i < count; ++i) {
        const u32 *key = keys + 4 * i;
        const u32 e = ROUND(a, b, c, d) ^ key[0], f = ROUND(b, c, d, a) ^ key[1];
        const u32 g = ROUND(c, d, a, b) ^ key[2], h = ROUND(d, a, b, c) ^ key[3];
        a = e; b = f; c = g; d = h;
    }
    keys += 4 * count;
    state[0] = FINAL(a, b, c, d) ^ keys[0];
    state[1] = FINAL(b, c, d, a) ^ keys[1];
    state[2] = FINAL(c, d, a, b) ^ keys[2];
    state[3] = FINAL(d, a, b, c) ^ keys[3];
}

// The same, one byte at a time.
static void reference(const u32 *keys, u32 count, u32 *state) {
    volatile u32 now[4], next[4];
    for (u32 i = 0; i < 4; ++i) now[i] = state[i] ^ keys[i];
    for (u32 round = 1; round <= count; ++round) {
        for (u32 i = 0; i < 4; ++i) {
            next[i] = keys[4 * round + i];
            for (u32 j = 0; j < 4; ++j) {
                const u32 byte = now[(i + j) & 3] >> 8 * j & 255;
                next[i] = next[i] ^ (round < count ? tables[j][byte] : (u32)last[byte] << 8 * j);
            }
        }
        for (u32 i = 0; i < 4; ++i) now[i] = next[i];
    }
    for (u32 i = 0; i < 4; ++i) state[i] = now[i];
}

global i32 test_entry() {
    u32 seed = 1, keys[48], state[4] = {1, 0x80000001, 0x12345678, 0xffffffff}, expected[4];
    for (u32 i = 0; i < 1024; ++i) { seed = seed * 1103515245 + 12345; tables[i >> 8][i & 255] = seed ^ seed >> 15; }
    for (u32 i = 0; i < 256; ++i) { seed = seed * 1103515245 + 12345; last[i] = (u8)(seed >> 16); }
    for (u32 i = 0; i < 48; ++i) { seed = seed * 1103515245 + 12345; keys[i] = seed ^ seed >> 13; }
    for (u32 count = 1; count < 12; ++count) {
        for (u32 i = 0; i < 4; ++i) expected[i] = state[i];
        reference(keys, count, expected);
        rounds(keys, count, state);
        for (u32 i = 0; i < 4; ++i) if (state[i] != expected[i]) return (i32)(count * 4 + i + 1);
    }
    return 0;
}
global i32 test_main() { return test_entry(); }
