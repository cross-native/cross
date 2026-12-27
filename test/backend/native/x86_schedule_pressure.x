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

// The five bases live through the loop. Products and partial sums
// compete with them for integer registers only briefly.
[[noinline]] global u32 mix_streams(in u32 count, in const u32 *a, in const u32 *b,
                                   in const u32 *c, in const u32 *d, in const u32 *e) {
    u32 x = 5, y = 7, z = 11;
    for (u32 j = 0; j < count; ++j) {
        x += a[j] * (a[j] + y); y ^= x; z += y;
        x += b[j] * (b[j] + y); y ^= x; z += y;
        x += c[j] * (c[j] + y); y ^= x; z += y;
        x += d[j] * (d[j] + y); y ^= x; z += y;
        x += e[j] * (e[j] + y); y ^= x; z += y;
    }
    return x + y + z;
}

global f32 row_samples[128];

// Three entry parameters stay invariant while each row's eight
// differences and their products fill the floating registers.
[[noinline, runtime_only]] global f32 scaled_rows(in f32 k0, in f32 k1, in f32 k2, in i32 rows) {
    f32 total = 0.0f32;
    for (i32 r = 0; r < rows; ++r) {
        i32 at = r * 16;
        f32 d0 = row_samples[at] - row_samples[at + 1];
        f32 d1 = row_samples[at + 2] - row_samples[at + 3];
        f32 d2 = row_samples[at + 4] - row_samples[at + 5];
        f32 d3 = row_samples[at + 6] - row_samples[at + 7];
        f32 d4 = row_samples[at + 8] - row_samples[at + 9];
        f32 d5 = row_samples[at + 10] - row_samples[at + 11];
        f32 d6 = row_samples[at + 12] - row_samples[at + 13];
        f32 d7 = row_samples[at + 14] - row_samples[at + 15];
        f32 term = 0.0f32;
        if (k0 != 0.0f32) term += k0 * ((d0 * d1 + d2 * d3) + d4 * d5);
        if (k1 != 0.0f32) term += k1 * ((d2 * d5 + d0 * d7) + d1 * d6);
        if (k2 != 0.0f32) term += k2 * ((d4 * d7 + d3 * d6) + d0 * d2);
        total += term;
    }
    return total;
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
    u32 expected[5] = {23u32, 261021826u32, 4032974544u32, 616535119u32, 2009543071u32};
    for (u32 i = 0u32; i < 5u32; ++i) {
        if (mix_streams(i, &stream_state[0], &stream_state[1], &stream_state[2],
                        &stream_state[3], &stream_state[4]) != expected[i]) return 38u32 + i;
    }
    return 0u32;
}
