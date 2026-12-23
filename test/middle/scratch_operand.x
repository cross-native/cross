// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Under this register pressure the rotate reads its operand from the frame.
// The value stored there last is still in a register that the rotate uses as
// a scratch on 64-bit MIPS.
struct Record { u8 first[3]; u16 half; i32 words[4]; u8 bytes[16]; u16 halves[7]; i32 last; };
static i16 shorts[32] = { 0 };
static u32 table[33];
static i32 levels[20];
static i64 matrix[4][5] = { { 0 }, { 1, 1 }, { 0 }, { 0 } };
static i32 mask = 2;
static struct Record records[5];
static const i32 zeros[16] = { 0 };
[[noinline]] static struct Record pass(struct Record record, u32 x) { return record; }

[[noinline]] global u32 rotate_records(u32 a, u32 b, u32 c) {
    u64 wide[8] = { 0 };
    i8 marks[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    for (u64 low = 0, high = 2; low < high; low++, high--) {
        u32 word = table[low];
        table[low] = table[high];
        table[high] = word;
    }
    for (u8 i = 1; i <= 15; i++) {
        i8 *middle = &marks[3];
        matrix[0][0] ^= (a & 2);
        shorts[i] = (zeros[i]);
    }
    for (i16 i = 12 - 1; i >= 0; i--) {
        struct Record copy = pass(records[2], (b & mask));
        for (u64 j = 2; j != 4; j++) {
            records[2].half = levels[i + j];
            u32 end = (u32)(10 & 3);
            for (u32 k = 1; k != end; k++) {
                shorts[1] = (zeros[k]);
                records[k - 1].last = (c >> 16);
                marks[k + 1] += $::rotl((u32)marks[5 - k], 31u32);
                b |= (a | 1);
            }
        }
    }
    for (u64 i = 5; i-- > 0;) {
        records[3] = (struct Record){
            .first = { zeros[0] }, .half = 255, .words = { c },
            .bytes = { (u8)a, 1, (u32)b, a, (u8)(marks[0]), (u8)(i64)1, 1, matrix[1][1], 1000,
                       (wide[i + 2]), (u8)mask, (c >> 8) },
            .halves = { 0 }, .last = 1 };
        marks[0] = (table[0]);
    }
    return b;
}

global i32 test_entry() {
    if (rotate_records(4, 8, 0x51200) != 13) return 1;
    if (records[0].last != 5 || records[1].last != 0) return 2;
    if (records[3].half != 255 || records[3].words[0] != 0x51200 || records[3].last != 1) return 3;
    const u8 expected[12] = { 4, 1, 13, 4, 0, 1, 1, 1, 0xe8, 0, 2, 0x12 };
    for (u32 i = 0; i < 12; i++)
        if (records[3].bytes[i] != expected[i]) return 4;
    return 0;
}

global i32 test_main() { return test_entry(); }
