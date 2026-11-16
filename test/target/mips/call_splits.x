// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops that keep more values live across calls than the preserved
// registers hold, so that allocation splits some of them around the calls:
// values of an outer loop that an inner loop with a call only reads, and a
// local's address that only calls read. test_entry returns zero when every
// result matches values computed independently; call_splits.cmake checks
// where the split values are stored and how the address comes back.

global u32 touches = 0u32;
global u32 split_data[24];

// Another definition may replace a weak one, so calls of these change every
// register that the ABI does not preserve.
[[noinline, runtime_only, weak]]
global u32 touch(in u32 value) {
    touches += 1u32;
    return value * 3u32 + 1u32;
}

[[noinline, runtime_only, weak]]
global u32 fill(in u32 *cells, in u32 value) {
    touches += 1u32;
    cells[0] = cells[0] + value;
    cells[1] = cells[1] ^ value;
    return cells[0] ^ cells[1];
}

// Twelve values of the outer pass live across the inner loop's call; the
// inner loop reads them and changes none.
[[noinline, runtime_only]]
global u32 outer_values(in const u32 *data, in u32 rows, in u32 columns) {
    u32 v0 = 1u32;
    u32 v1 = 2u32;
    u32 v2 = 3u32;
    u32 v3 = 4u32;
    u32 v4 = 5u32;
    u32 v5 = 6u32;
    u32 v6 = 7u32;
    u32 v7 = 8u32;
    u32 v8 = 9u32;
    u32 v9 = 10u32;
    u32 va = 11u32;
    u32 vb = 12u32;
    u32 total = 0u32;
    for (u32 r = 0u32; r < rows; ++r) {
        for (u32 k = 0u32; k < columns; ++k) {
            const u32 x = touch(data[k] ^ v0);
            total = total + (x ^ v1) + (v2 & x) + (v3 | k) + (v4 ^ (x >> 3)) +
                    (v5 + (x << 2)) + (v6 ^ k) + (v7 & (x + 1u32)) + (v8 | (k << 1)) +
                    (v9 ^ x) + (va + k) + (vb ^ (x << 1));
        }
        v0 = v0 * 3u32 + 1u32;
        v1 = v1 ^ v0;
        v2 = v2 + v1;
        v3 = v3 ^ (v2 >> 1);
        v4 = v4 + v3;
        v5 = v5 ^ v4;
        v6 = v6 + (v5 << 1);
        v7 = v7 ^ v6;
        v8 = v8 + v7;
        v9 = v9 ^ (v8 >> 2);
        va = va + v9;
        vb = vb ^ va;
    }
    return total ^ v0 ^ v1 ^ v2 ^ v3 ^ v4 ^ v5 ^ v6 ^ v7 ^ v8 ^ v9 ^ va ^ vb;
}

// A local's address that only the calls read, live across them beside more
// values than the preserved registers hold.
[[noinline, runtime_only]]
global u32 local_address(in u32 count) {
    u32 cells[2] = {0u32, 0u32};
    u32 v0 = 1u32;
    u32 v1 = 2u32;
    u32 v2 = 3u32;
    u32 v3 = 4u32;
    u32 v4 = 5u32;
    u32 v5 = 6u32;
    u32 v6 = 7u32;
    u32 v7 = 8u32;
    u32 v8 = 9u32;
    u32 v9 = 10u32;
    u32 va = 11u32;
    for (u32 k = 0u32; k < count; ++k) {
        const u32 x = fill(&cells[0], k);
        v0 = v0 * 3u32 + x;
        v1 = v1 ^ v0;
        v2 = v2 + v1;
        v3 = v3 ^ (v2 >> 3);
        v4 = v4 + v3;
        const u32 y = fill(&cells[0], v4);
        v5 = v5 ^ (v4 + y);
        v6 = v6 + v5;
        v7 = v7 ^ (v6 << 1);
        v8 = v8 + v7;
        v9 = v9 ^ (v8 + k);
        va = va + v9;
    }
    return v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + va + cells[0] + cells[1];
}

global i32 test_entry() {
    for (u32 i = 0u32; i < 24u32; ++i) split_data[i] = i * 2654435761u32 + 12345u32;
    if (outer_values(&split_data[0], 5u32, 24u32) != 0x406c1364u32) return 1;
    if (outer_values(&split_data[0], 0u32, 24u32) != 0x0000000cu32) return 2;
    if (local_address(37u32) != 0x51ee0dcbu32) return 3;
    if (local_address(0u32) != 0x00000042u32) return 4;
    if (touches != 194u32) return 5;
    return 0;
}
