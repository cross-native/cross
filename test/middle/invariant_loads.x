// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Image { u32 width, height; };
struct Part { struct Image *image; const u8 *data; };

static u32 moved;

[[noinline, runtime_only]] static void copy(u8 *to, const u8 *from, i32 bytes) {
    for (i32 i = 0; i < bytes; i++) to[i] = from[i];
    moved += (u32)bytes;
}

// The inner loop holds more values than there are preserved registers. The
// pass and its four table entries do not change in it.
[[noinline, runtime_only]] global void weave(struct Part *part, u8 *final, i32 x, i32 y, i32 pass, i32 bytes) {
    const i32 first_x[] = { 0, 4, 0, 2, 0, 1, 0 }, first_y[] = { 0, 0, 4, 0, 2, 0, 1 };
    const i32 step_x[] = { 8, 8, 4, 4, 2, 2, 1 }, step_y[] = { 8, 8, 8, 4, 4, 2, 2 };
    for (i32 j = 0; j < y; ++j)
        for (i32 i = 0; i < x; ++i) {
            const i32 row = j * step_y[pass] + first_y[pass], column = i * step_x[pass] + first_x[pass];
            copy(final + (u32)row * part->image->width * (u32)bytes + column * bytes,
                 part->data + (j * x + i) * bytes, bytes);
        }
}

struct Table { const u16 *codes; const u32 *extra; u32 base; };

// Each row reads two entries that only it selects.
[[noinline, runtime_only]] global u32 rows(const struct Table *tables, const u8 *kinds, const u8 *data, u32 count, u32 width) {
    u32 sum = 0;
    for (u32 row = 0; row < count; ++row)
        for (u32 i = 0; i < width; ++i) {
            const struct Table *table = &tables[kinds[row]];
            sum = sum * 3 + table->codes[data[i] & 7] + table->extra[data[i] >> 5] * table->base;
        }
    return sum;
}

global i32 test_main() {
    const u8 source[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    u8 final[96];
    for (i32 i = 0; i < 96; i++) final[i] = 0;
    struct Image image = { 6, 8 };
    struct Part part = { &image, source };
    weave(&part, final, 2, 2, 4, 2);
    if (moved != 8) return 1;
    for (i32 i = 0; i < 96; i++) {
        // Rows 2 and 6, columns 0 and 2.
        const i32 row = i / 12, byte = i % 12;
        u8 wanted = 0;
        if ((row == 2 || row == 6) && (byte < 2 || byte == 4 || byte == 5))
            wanted = (u8)((row == 6 ? 4 : 0) + (byte < 2 ? byte : byte - 2) + 1);
        if (final[i] != wanted) return 2;
    }
    weave(&part, final, 0, 5, 1, 2);
    if (moved != 8) return 3;
    const u16 codes[2][8] = { { 1, 2, 3, 4, 5, 6, 7, 8 }, { 11, 12, 13, 14, 15, 16, 17, 18 } };
    const u32 extra[8] = { 5, 7, 9, 11, 13, 15, 17, 19 };
    const struct Table tables[2] = { { codes[0], extra, 3 }, { codes[1], extra, 100 } };
    const u8 kinds[3] = { 1, 0, 1 };
    u32 sum = 0;
    for (u32 row = 0; row < 3; row++)
        for (u32 i = 0; i < 8; i++)
            sum = sum * 3 + codes[kinds[row]][source[i] * 29 & 7] + extra[(u8)(source[i] * 29) >> 5] * (kinds[row] ? 100u32 : 3u32);
    u8 data[8];
    for (u32 i = 0; i < 8; i++) data[i] = (u8)(source[i] * 29);
    if (rows(tables, kinds, data, 3, 8) != sum || rows(tables, kinds, data, 3, 0) != 0) return 4;
    return 0;
}

global i32 test_entry() { return test_main(); }
