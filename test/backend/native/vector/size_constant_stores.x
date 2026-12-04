// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void initialize(in f32* dst, in f32 dynamic) {
    dst[0] = 0.25f32;
    dst[1] = -0.0f32;
    dst[2] = 0.0f32;
    dst[3] = dynamic;
    dst[4] = -0.5f32;
    dst[5] = 1.25f32;
    dst[6] = 0.0f32;
    dst[7] = 0.0f32;
    dst[8] = 0.0f32;
    dst[9] = 0.0f32;
    dst[10] = 1.0f32;
    dst[11] = 0.0f32;
    dst[12] = 0.0f32;
    dst[13] = 0.0f32;
    dst[14] = 0.0f32;
    dst[15] = 1.0f32;
}

[[noinline]] global void write_volatile(in volatile f32* dst) {
    dst[0] = 0.25f32;
    dst[1] = -0.5f32;
    dst[2] = 1.25f32;
    dst[3] = 1.0f32;
}

[[noinline]] global f32 write_interleaved(in f32* dst, in const f32* src) {
    dst[0] = 0.25f32;
    dst[1] = -0.5f32;
    const f32 observed = *src;
    dst[2] = 1.25f32;
    dst[3] = 1.0f32;
    return observed;
}

[[noinline]] global void write_pair(in f64* dst) {
    dst[0] = 0.25;
    dst[1] = -0.5;
}

typedef f32 f32x4 [[vector_size(16)]];

[[noinline]] global f32x4 existing_vector() {
    f32x4 value = 2.5f32;
    value[1] = 0.0f32;
    value[2] = 0.0f32;
    value[3] = -1.0f32;
    return value;
}

[[noinline]] global void reuse_existing_vector(in f32* dst) {
    dst[0] = 2.5f32;
    dst[1] = 0.0f32;
    dst[2] = 0.0f32;
    dst[3] = -1.0f32;
}

[[noinline]] global void share_new_vector(in f32* dst) {
    dst[0] = 0.0f32;
    dst[1] = -3.5f32;
    dst[2] = 0.0f32;
    dst[3] = 1.0f32;
}

[[noinline]] global void reuse_new_vector(in f32* dst) {
    dst[0] = 0.0f32;
    dst[1] = -3.5f32;
    dst[2] = 0.0f32;
    dst[3] = 1.0f32;
}

union float_image { f32 value; u32 bits; };

static f32 buffer[17];
static f64 pair[2];

global u32 test_entry() {
    buffer[0] = 42.0f32;
    initialize(&buffer[1], 7.0f32);
    union float_image negative_zero;
    negative_zero.value = buffer[2];
    if (buffer[0] != 42.0f32 ||
        buffer[1] != 0.25f32 || negative_zero.bits != 0x80000000u32 ||
        buffer[3] != 0.0f32 || buffer[4] != 7.0f32 ||
        buffer[5] != -0.5f32 || buffer[6] != 1.25f32 ||
        buffer[11] != 1.0f32 || buffer[16] != 1.0f32) return 1u32;
    for (u32 i = 7; i < 16; ++i) {
        if (i != 11 && buffer[i] != 0.0f32) return 2u32;
    }
    write_volatile(&buffer[1]);
    if (buffer[1] != 0.25f32 || buffer[2] != -0.5f32 ||
        buffer[3] != 1.25f32 || buffer[4] != 1.0f32) return 3u32;
    if (write_interleaved(&buffer[1], &buffer[2]) != -0.5f32) return 4u32;
    write_pair(&pair[0]);
    if (pair[0] != 0.25 || pair[1] != -0.5) return 5u32;
    const f32x4 image = existing_vector();
    reuse_existing_vector(&buffer[1]);
    for (u32 i = 0; i < 4; ++i) {
        if (buffer[i + 1u32] != image[i]) return 6u32;
    }
    share_new_vector(&buffer[1]);
    reuse_new_vector(&buffer[5]);
    if (buffer[1] != 0.0f32 || buffer[2] != -3.5f32 ||
        buffer[3] != 0.0f32 || buffer[4] != 1.0f32) return 7u32;
    for (u32 i = 1; i <= 4; ++i) {
        if (buffer[i] != buffer[i + 4u32]) return 8u32;
    }
    return 0u32;
}
