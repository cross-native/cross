// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loads that the MIPS schedulers may move. Under a profile whose floating
// operations may trap and -ffp-exception-behavior=strict, a load that cannot
// fault moves before such an operation and one through a pointer stays after
// it, which also moves under maytrap and ignore; loads through a
// pointer pass stores to a local that only calls that do not keep its
// address reach, also a call that walks it with a pointer; and a region
// whose values live in preserved registers across a call loads ahead as far
// as the volatile ones allow. test_entry returns zero when every result
// matches values computed independently; access_order.cmake checks the
// orders.

global f32 weights[4] = {0.5f32, 0.25f32, 2.0f32, 4.0f32};

[[noinline]]
global f32 object_after_sum(in f32 a, in f32 b) {
    f32 s = a + b;
    f32 t = weights[2] * a;
    return s - t;
}

[[noinline]]
global f32 pointer_after_sum(in f32 a, in f32 b, in const f32 *v) {
    f32 s = a + b;
    f32 t = v[2] * a;
    return s - t;
}

struct point { f32 x; f32 y; f32 z; };
struct face { u32 flags; struct point v[3]; };

[[noinline]]
static f32 spread(in const struct point *p) {
    return p[0].x * p[0].y - p[0].z;
}

[[noinline]]
static f32 depth(in const struct point *p) {
    return p->x - p->z;
}

// Walks the points with a pointer, which merges the argument with the steps
// from it.
[[noinline]]
static f32 walk(in const struct point *p, in const struct point *end) {
    f32 total = 0.0f32;
    for (const struct point *q = p; q != end; ++q) total = total + depth(q);
    return total;
}

[[noinline]]
global f32 copy_spread(in struct face **faces, in u32 n) {
    struct point verts[3];
    f32 sum = 0.0f32;
    for (u32 i = 0u32; i < n; ++i) {
        const struct face *f = faces[i];
        verts[0].x = f->v[0].x;
        verts[0].y = f->v[0].y;
        verts[0].z = f->v[0].z;
        sum = sum + spread(&verts[0]);
    }
    return sum;
}

[[noinline]]
global f32 copy_walk(in struct face **faces, in u32 n) {
    struct point verts[3];
    f32 sum = 0.0f32;
    for (u32 i = 0u32; i < n; ++i) {
        const struct face *f = faces[i];
        verts[0].x = f->v[0].x;
        verts[0].y = f->v[0].y;
        verts[0].z = f->v[0].z;
        sum = sum + walk(&verts[0], &verts[1]);
    }
    return sum;
}

struct offset { f32 scale; f32 dx; f32 dy; f32 dz; };

// Another definition may replace a weak one, so the call may write any
// memory that its argument does not reach.
[[noinline, weak]]
global void locate(in u32 id, in struct point *at) {
    at->x = (f32)id;
    at->y = 2.0f32;
    at->z = -1.0f32;
}

// The origin's coordinates live in preserved registers across the call,
// which leaves few volatile ones for the differences after it.
[[noinline]]
global void relative(in struct offset *result, in const struct point *origin,
                     in u32 id, in f32 scale, in f32 lift) {
    f32 ox = origin->x;
    f32 oy = origin->y;
    f32 oz = origin->z;
    struct point at;
    locate(id, &at);
    if (scale != -1.0f32) result->scale = scale;
    result->dx = at.x - ox;
    result->dy = at.y - oy + lift;
    result->dz = at.z - oz;
}

global struct face face_data[3];
global struct face *face_list[3];

global i32 test_entry() {
    if (object_after_sum(3.0f32, 1.5f32) != -1.5f32) return 1;
    f32 values[3] = {1.0f32, 2.0f32, 0.5f32};
    if (pointer_after_sum(3.0f32, 1.5f32, &values[0]) != 3.0f32) return 2;
    for (u32 i = 0u32; i < 3u32; ++i) {
        face_data[i].flags = i;
        for (u32 j = 0u32; j < 3u32; ++j) {
            face_data[i].v[j].x = (f32)(i + j) + 1.0f32;
            face_data[i].v[j].y = (f32)(2u32 * i) + 0.5f32;
            face_data[i].v[j].z = (f32)j - 1.0f32;
        }
        face_list[i] = &face_data[i];
    }
    // spread: x*y - z over v[0] of each face: 1*0.5+1, 2*2.5+1, 3*4.5+1.
    if (copy_spread(&face_list[0], 3u32) != 22.0f32) return 3;
    // walk: x - z over v[0]: 2, 3, 4.
    if (copy_walk(&face_list[0], 3u32) != 9.0f32) return 4;
    struct point origin = {0.5f32, 1.0f32, 2.0f32};
    struct offset result = {0.0f32, 0.0f32, 0.0f32, 0.0f32};
    relative(&result, &origin, 7u32, 3.0f32, 0.25f32);
    if (result.scale != 3.0f32 || result.dx != 6.5f32 || result.dy != 1.25f32 ||
        result.dz != -3.0f32) {
        return 5;
    }
    relative(&result, &origin, 1u32, -1.0f32, 0.0f32);
    if (result.scale != 3.0f32 || result.dx != 0.5f32 || result.dy != 1.0f32) return 6;
    return 0;
}
