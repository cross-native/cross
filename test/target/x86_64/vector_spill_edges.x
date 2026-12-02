// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef i32 Words [[ext_vector_type(LANES)]];

global Words edge_left;
global Words edge_right;
global Words edge_data;
global Words edge_out;

[[abi(TEST_ABI), noinline]] global void vector_edges(in u32 count) {
    volatile u8 pad[count];
    pad[count - 1u32] = 7u8;
    const Words x = edge_left;
    const Words y = edge_right;
    const Words bits = edge_data;
    edge_out = ((x != y) & bits) | (x & (x <= y));
    if (pad[count - 1u32] != 7u8) edge_out = ~bits;
}

[[abi(TEST_ABI), noinline]] global f32 edge_literal(in u32 flags) {
    f32 result = 1.0f32;
    for (u32 i = 0u32; i < 4u32; ++i) {
        if (flags & (1u32 << i)) result += 3.25f32;
        else result = -7.5f32;
    }
    return result;
}

global i32 test_entry() {
    for (u32 i = 0; i < LANES; ++i) {
        edge_left[i] = (i32)i - 5;
        edge_right[i] = 2 - (i32)i;
        if (i == 1u32) edge_right[i] = edge_left[i];
        edge_data[i] = (i32)(0x3579bdfu32 * (i + 1u32));
    }
    vector_edges(37u32);
    for (u32 i = 0; i < LANES; ++i) {
        const i32 x = edge_left[i], y = edge_right[i];
        const i32 expected = (x != y ? edge_data[i] : 0) | (x <= y ? x : 0);
        if (edge_out[i] != expected) return 1;
    }
    if (edge_literal(15u32) != 14.0f32) return 2;
    if (edge_literal(12u32) != -1.0f32) return 3;
    return 0;
}
