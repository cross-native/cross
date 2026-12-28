// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Frame [[packed]] { u64 data; u16 count; f64 weight; };
struct Block { u8 bytes[133]; };

[[noinline]] global void transfer(struct Frame *dest, const struct Frame *src) {
    dest->data = src->data;
    dest->count = src->count;
    dest->weight = src->weight;
}

[[noinline]] global void block_copy(struct Block *dest, const struct Block *src) {
    *dest = *src;
}

[[noinline]] global u32 big_word(const u8 *p) {
    return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | (u32)p[3];
}

[[noinline]] global u16 big_half(const u8 *p) {
    return (u16)(p[0] << 8 | p[1]);
}

struct Buffer [[packed]] { u8 tag; struct Frame cell; struct Block block; u8 tail; };
global struct Buffer input[4], output[4];
global i32 test_main() {
    for (i32 i = 0; i < 4; ++i) {
        input[i].cell.data = 0xa5b6789024138901u64;
        input[i].cell.count = 0xf054u16;
        input[i].cell.weight = -2.75;
        for (i32 j = 0; j < 133; ++j) input[i].block.bytes[j] = (u8)(j + i);
        output[i].tag = 73;
        output[i].tail = 55;
        transfer(&output[i].cell, &input[i].cell);
        block_copy(&output[i].block, &input[i].block);
        if (output[i].cell.data != 0xa5b6789024138901u64 || output[i].cell.count != 0xf054u16) return 1;
        if (output[i].cell.weight != -2.75 || output[i].tag != 73 || output[i].tail != 55) return 2;
        for (i32 j = 0; j < 133; ++j) if (output[i].block.bytes[j] != j + i) return 3;
        if (big_word(&output[i].block.bytes[32 - i]) != 0x20212223u32) return 4;
        if (big_half(&output[i].block.bytes[41 - i]) != 0x292au16) return 5;
    }
    return 0;
}
