// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Create Dirty Exclusive (operation 13) claims a data cache line and leaves
// its bytes undefined. Values from before it stay valid; other operations may
// change any memory.
global u32 total;

global u32 open_line(in f32 *line) {
    const u32 before = total;
    $::_cache(13, line[0]);
    line[0] = line[1] = line[2] = line[3] = 1.0f32;
    return before + total;
}

global u32 invalidate_line(in f32 *line) {
    const u32 before = total;
    $::_cache(21, line[0]);
    return before + total;
}

global u32 open_lines(in u32 *lines, in const u32 *factor, in u32 count) {
    u32 sum = 0;
    for (u32 i = 0; i < count; i++) {
        $::_cache(13, lines[4 * i]);
        sum += *factor * i;
    }
    return sum;
}

global u32 read_first(in u32 *line) {
    const u32 value = line[0];
    $::_cache(13, line[0]);
    line[1] = 5;
    return value;
}

global void write_both(in u32 *line) {
    line[0] = 7;
    $::_cache(13, line[0]);
    line[0] = 9;
}

// The stores of a loop after opened lines are scheduled as in one without.
[[always_inline]] static void convert(in const f32 (*rows)[4], in u32 *high, in u32 *low, in u32 count) {
    for (u32 i = 0; i < count; i++) {
        const i32 a = (i32)(rows[i][0] * 65536.0f32), b = (i32)(rows[i][1] * 65536.0f32);
        high[2 * i] = ((u32)a & 0xffff0000) | ((u32)b >> 16);
        low[2 * i] = ((u32)a << 16) | ((u32)b & 0xffff);
    }
}

global void convert_plain(in const f32 (*rows)[4], in u32 *matrix, in u32 count) {
    convert(rows, matrix, matrix + 8, count);
}

global void convert_opened(in const f32 (*rows)[4], in u32 *matrix, in u32 count) {
    if (((uptr)matrix & 15) == 0) {
        $::_cache(13, matrix[0]);
        $::_cache(13, matrix[8]);
    }
    convert(rows, matrix, matrix + 8, count);
}
