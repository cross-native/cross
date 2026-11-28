// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 stream_state[8];

[[noinline]] global u32 update_streams(in u32 count) {
    u32 a = stream_state[0]; u32 b = stream_state[1];
    u32 c = stream_state[2]; u32 d = stream_state[3];
    u32 e = stream_state[4]; u32 f = stream_state[5];
    u32 g = stream_state[6]; u32 h = stream_state[7];
    for (u32 i = 0u32; i < count; ++i) {
        a = a * 3u32 + b;
        b = b * 3u32 + c;
        c = c * 3u32 + d;
        d = d * 3u32 + e;
        e = e * 3u32 + f;
        f = f * 3u32 + g;
        g = g * 3u32 + h;
        h = h * 3u32 + a;
    }
    return a ^ b ^ c ^ d ^ e ^ f ^ g ^ h;
}

[[noinline]] static u32 reference(in u32 count) {
    u32 state[8];
    for (u32 i = 0u32; i < 8u32; ++i) state[i] = stream_state[i];
    for (u32 i = 0u32; i < count; ++i)
        for (u32 j = 0u32; j < 8u32; ++j)
            state[j] = state[j] * 3u32 + state[(j + 1u32) & 7u32];
    u32 result = 0u32;
    for (u32 i = 0u32; i < 8u32; ++i) result ^= state[i];
    return result;
}

global u32 test_entry() {
    for (u32 i = 0u32; i < 8u32; ++i) stream_state[i] = 0xdeadbeefu32 * (i + 1u32);
    for (u32 i = 0u32; i < 37u32; ++i)
        if (update_streams(i) != reference(i)) return i + 1u32;
    return 0u32;
}
