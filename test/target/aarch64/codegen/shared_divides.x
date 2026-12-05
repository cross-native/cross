// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Four distinct reciprocals feed eight projected coordinates in each pass.
struct projection_matrix {
    f32 m[4][4];
};

static struct projection_matrix view;
static struct projection_matrix model;
static struct projection_matrix world;

static const f32 quad[4][3] = {
    {-8.0f32, -8.0f32, 0.0f32},
    {8.0f32, -8.0f32, 0.0f32},
    {8.0f32, 8.0f32, 0.0f32},
    {-8.0f32, 8.0f32, 0.0f32},
};

static void multiply(in struct projection_matrix *result,
                     in const struct projection_matrix *a,
                     in const struct projection_matrix *b) {
    for (u32 i = 0u32; i < 4u32; ++i) {
        for (u32 j = 0u32; j < 4u32; ++j) {
            result->m[i][j] = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] +
                               a->m[i][2] * b->m[2][j] + a->m[i][3] * b->m[3][j];
        }
    }
}

[[noinline, runtime_only]]
global u64 shared_divides(in const f32 *entries, in uptr passes) {
    view.m[0][0] = entries[0];
    view.m[0][2] = -entries[1];
    view.m[1][1] = 1.0f32;
    view.m[2][0] = entries[1];
    view.m[2][2] = entries[0];
    view.m[2][3] = 320.0f32;
    view.m[3][3] = 1.0f32;
    u32 hash = 0u32;
    u32 visible = 0u32;
    for (uptr n = 0; n < passes; ++n) {
        f32 a = entries[n + 2u32];
        f32 b = entries[n + 3u32];
        model.m[0][0] = a;
        model.m[0][1] = a * b;
        model.m[0][2] = a * a;
        model.m[0][3] = a + b;
        model.m[1][1] = b;
        model.m[1][2] = -(b * b);
        model.m[1][3] = a - b;
        model.m[2][0] = -a;
        model.m[2][1] = b * b;
        model.m[2][2] = a * b;
        model.m[2][3] = b - a;
        model.m[3][3] = 1.0f32;
        multiply(&world, &view, &model);
        for (u32 v = 0u32; v < 4u32; ++v) {
            f32 x = quad[v][0];
            f32 y = quad[v][1];
            f32 z = quad[v][2];
            f32 cx = world.m[0][0] * x + world.m[0][1] * y +
                     world.m[0][2] * z + world.m[0][3];
            f32 cy = world.m[1][0] * x + world.m[1][1] * y +
                     world.m[1][2] * z + world.m[1][3];
            f32 cz = world.m[2][0] * x + world.m[2][1] * y +
                     world.m[2][2] * z + world.m[2][3];
            f32 inverse = 1.0f32 / cz;
            f32 sx = cx * inverse * 512.0f32 + 160.0f32;
            f32 sy = cy * inverse * 512.0f32 + 120.0f32;
            i16 px = (i16)(i32)sx;
            i16 py = (i16)(i32)sy;
            if (px >= 0 && px < 320 && py >= 0 && py < 240) {
                visible = visible + 1u32;
            }
            hash = hash * 31u32 + (u32)(u16)px;
            hash = hash * 31u32 + (u32)(u16)py;
        }
    }
    return ((u64)visible << 32) | (u64)hash;
}

global u32 test_main() {
    static const f32 entries[7] = {0.5f32, 0.25f32, 2.0f32, 3.0f32, 3.5f32, -1.0f32, 4.0f32};
    if (shared_divides(entries, 0) != 0u64) return 1u32;
    if (shared_divides(entries, 1) != 0x404ee2359u64) return 2u32;
    if (shared_divides(entries, 3) != 0xc456ff73au64) return 3u32;
    if (shared_divides(entries, 4) != 0x10acd2f71du64) return 4u32;
    return 0u32;
}
