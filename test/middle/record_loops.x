// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops over arrays of records of 7, 12, 20, 36, 40, and 48 bytes: reads,
// writes, and updates of several members, counting up and down, with
// constant and variable trip counts, including none, and the loops of
// test_entry that fill and check the arrays. test_entry returns zero when
// every checksum matches the value of a C twin of this file, or the number
// of the first that differs; AArch64 calls it through test_main. With
// RECORD_FLOATS defined, records with f32 members take part too. It runs
// with -fno-eval-calls, so that the calls run.

struct r12 { i32 x; i32 y; i32 z; };
struct r20 { u32 id; i16 a; i16 b; u32 c; u32 d; u32 e; };
struct r36 {
    u8 flags;
    u8 kind;
    i16 timer;
    i16 health;
    u16 yaw;
    i32 position[3];
    i32 velocity[3];
    i32 scale;
};
struct r40 { i32 x; i32 y; i32 z; u32 flags; u8 pad[24]; };
struct r48 { u64 key; u32 a; u32 b; u64 c; u16 d[8]; u32 e; u32 f; };
struct p7 [[packed]] { u8 tag; u32 value; u16 half; };

global struct r12 g12[40];
global struct r20 g20[40];
global struct r36 g36[40];
global struct r40 g40[40];
global struct r48 g48[40];
global struct p7 g7[40];

[[noinline]] global u32 opaque(in u32 value) { return value; }

static u32 mix(in u32 hash, in u32 value) {
    return (hash ^ value) * 16777619u32;
}

// Two members of each element, counting up to a variable bound.
[[noinline]] global i32 sum12(in const struct r12 *a, in u32 n) {
    i32 s = 0;
    for (u32 i = 0u32; i < n; ++i) s = s + a[i].x - a[i].z;
    return s;
}

// Two elements a pass: a scaled index with two lanes, and a step of two.
[[noinline]] global i32 pairs12(in const struct r12 *a, in u32 n) {
    i32 s = 0;
    for (u32 i = 0u32; i < n; ++i) {
        s = s + a[2u32 * i].x * a[2u32 * i + 1u32].y;
    }
    return s;
}

[[noinline]] global i32 step12(in struct r12 *a, in u32 n) {
    i32 s = 0;
    for (u32 i = 0u32; i < n; i += 2u32) {
        s = s + a[i].y - a[i + 1u32].z;
        a[i + 1u32].x = a[i].x + 1;
    }
    return s;
}

// Updates of several members, counting up with != to a variable bound.
[[noinline]] global void update20(in struct r20 *a, in u32 n) {
    for (u32 i = 0u32; i != n; ++i) {
        a[i].a = (i16)(a[i].a + 3);
        a[i].b = (i16)(a[i].b - a[i].a);
        a[i].c = a[i].c * 2u32 + a[i].d;
        a[i].e = a[i].id ^ a[i].c;
    }
}

// A 64-bit index.
[[noinline]] global u32 wide20(in const struct r20 *a, in u64 n) {
    u32 s = 0u32;
    for (u64 i = 0u64; i < n; ++i) s = s + a[i].d - (u32)a[i].b;
    return s;
}

// Updates under a condition through a pointer to the element.
[[noinline]] global u32 integrate36(in struct r36 *actors, in u32 count) {
    u32 grounded = 0u32;
    for (u32 k = 0u32; k < count; ++k) {
        struct r36 *a = &actors[k];
        a->velocity[1] = a->velocity[1] - 3;
        a->position[0] = a->position[0] + a->velocity[0];
        a->position[1] = a->position[1] + a->velocity[1];
        a->position[2] = a->position[2] + a->velocity[2];
        if (a->position[1] < 0) {
            a->position[1] = 0;
            a->velocity[1] = -(a->velocity[1] / 2);
            a->flags = (u8)(a->flags | 2u32);
            grounded = grounded + 1u32;
        } else {
            a->flags = (u8)(a->flags & ~2u32);
        }
        a->timer = (i16)(a->timer + 1);
    }
    return grounded;
}

// Counting down from a variable bound, with an unsigned and a signed index.
[[noinline]] global u32 down40(in struct r40 *a, in u32 n) {
    u32 s = 0u32;
    for (u32 i = n; i > 0u32; --i) {
        s = s * 31u32 + (u32)a[i - 1u32].x + (u32)a[i - 1u32].z;
        a[i - 1u32].flags = a[i - 1u32].flags ^ i;
    }
    return s;
}

[[noinline]] global i32 down40s(in const struct r40 *a, in i32 n) {
    i32 s = 0;
    for (i32 i = n - 1; i >= 0; --i) s = s + a[i].y * (i + 1);
    return s;
}

// A constant trip count over 64-bit and array members.
[[noinline]] global u64 const48(in struct r48 *a) {
    u64 s = 0u64;
    for (u32 i = 0u32; i < 10u32; ++i) {
        a[i].c = a[i].key + (u64)a[i].d[3] + (u64)a[i].d[7];
        s = s + a[i].c + (u64)a[i].e;
    }
    return s;
}

// A search that leaves the loop early.
[[noinline]] global u32 find48(in const struct r48 *a, in u32 n, in u64 key) {
    for (u32 i = 0u32; i < n; ++i) {
        if (a[i].key == key) return i;
    }
    return n;
}

// A packed record, whose members are unaligned.
[[noinline]] global u32 packed7(in struct p7 *a, in u32 n) {
    u32 s = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        a[i].value = a[i].value + (u32)a[i].tag;
        s = s + (u32)a[i].half;
    }
    return s;
}

#ifdef RECORD_FLOATS
struct f40 { f32 x; f32 y; f32 z; u32 flags; u8 pad[24]; };
struct f36 {
    u8 flags;
    u8 kind;
    i16 timer;
    i16 health;
    u16 yaw;
    f32 position[3];
    f32 velocity[3];
    f32 scale;
};

global struct f40 gf40[40];
global struct f36 gf36[40];

union float_view { f32 value; u32 bits; };

static u32 float_bits(in f32 value) {
    union float_view view;
    view.value = value;
    return view.bits;
}

[[noinline]] global f32 sum_x(in const struct f40 *a, in u32 n) {
    f32 s = 0.0f32;
    for (u32 i = 0u32; i < n; i = i + 1u32) { s = s + a[i].x + a[i].z; }
    return s;
}

[[noinline]] global u32 integrate_f(in struct f36 *actors, in u32 count) {
    u32 grounded = 0u32;
    for (u32 k = 0u32; k < count; ++k) {
        struct f36 *a = &actors[k];
        a->velocity[1] = a->velocity[1] - 0.5f32;
        a->position[0] = a->position[0] + a->velocity[0];
        a->position[1] = a->position[1] + a->velocity[1];
        a->position[2] = a->position[2] + a->velocity[2];
        if (a->position[1] < 0.0f32) {
            a->position[1] = 0.0f32;
            a->velocity[1] = -(a->velocity[1] * 0.5f32);
            a->flags = (u8)(a->flags | 2u32);
            grounded = grounded + 1u32;
        } else {
            a->flags = (u8)(a->flags & ~2u32);
        }
    }
    return grounded;
}
#endif

global u32 test_entry() {
    if (sizeof(struct r12) != 12uptr || sizeof(struct r20) != 20uptr ||
        sizeof(struct r36) != 36uptr || sizeof(struct r40) != 40uptr ||
        sizeof(struct r48) != 48uptr || sizeof(struct p7) != 7uptr) {
        return 100u32;
    }
    for (u32 i = 0u32; i < 40u32; ++i) {
        g12[i].x = (i32)(i * 7u32) - 60;
        g12[i].y = (i32)(i * i) - 300;
        g12[i].z = 40 - (i32)(i * 3u32);
        g20[i].id = i * 2654435761u32;
        g20[i].a = (i16)((i32)(i * 5u32) - 90);
        g20[i].b = (i16)(1000 - (i32)(i * 11u32));
        g20[i].c = i * i * 13u32 + 7u32;
        g20[i].d = i * 77u32 + 3u32;
        g20[i].e = 0u32;
        g36[i].flags = (u8)(i * 37u32);
        g36[i].kind = (u8)i;
        g36[i].timer = (i16)i;
        g36[i].health = (i16)(100 - (i32)i);
        g36[i].yaw = (u16)(i * 1000u32);
        for (u32 j = 0u32; j < 3u32; ++j) {
            g36[i].position[j] = (i32)(i * 3u32 + j * 5u32) - 20;
            g36[i].velocity[j] = (i32)((i ^ j) * 2u32) - 9;
        }
        g36[i].scale = (i32)i - 7;
        g40[i].x = (i32)(i * 9u32) - 100;
        g40[i].y = (i32)(i * 4u32) - 30;
        g40[i].z = (i32)(i * i) - 500;
        g40[i].flags = i * 0x01010101u32;
        for (u32 j = 0u32; j < 24u32; ++j) g40[i].pad[j] = (u8)(i + j);
        g48[i].key = (u64)i * 0x100000001u64 + 17u64;
        g48[i].a = i;
        g48[i].b = ~i;
        g48[i].c = 0u64;
        for (u32 j = 0u32; j < 8u32; ++j) g48[i].d[j] = (u16)(i * 300u32 + j);
        g48[i].e = i * 1234567u32;
        g48[i].f = i ^ 0x5a5a5a5au32;
        g7[i].tag = (u8)(i * 3u32 + 1u32);
        g7[i].value = i * 100003u32;
        g7[i].half = (u16)(i * 501u32);
    }

    u32 h = 2166136261u32;
    h = mix(h, (u32)sum12(g12, opaque(37u32)));
    h = mix(h, (u32)sum12(g12, opaque(0u32)));
    h = mix(h, (u32)sum12(g12, opaque(1u32)));
    h = mix(h, (u32)pairs12(g12, opaque(18u32)));
    h = mix(h, (u32)pairs12(g12, opaque(0u32)));
    h = mix(h, (u32)step12(g12, opaque(36u32)));
    h = mix(h, (u32)step12(g12, opaque(0u32)));
    for (u32 i = 0u32; i < 40u32; ++i) {
        h = mix(h, (u32)g12[i].x);
        h = mix(h, (u32)g12[i].y + (u32)g12[i].z);
    }
    if (h != 0x9452ee99u32) return 1u32;

    update20(g20, opaque(37u32));
    update20(g20, opaque(0u32));
    update20(g20, opaque(3u32));
    h = mix(h, wide20(g20, (u64)opaque(37u32)));
    h = mix(h, wide20(g20, (u64)opaque(0u32)));
    for (u32 i = 0u32; i < 40u32; ++i) {
        h = mix(h, g20[i].id);
        h = mix(h, (u32)(i32)g20[i].a);
        h = mix(h, (u32)(i32)g20[i].b);
        h = mix(h, g20[i].c);
        h = mix(h, g20[i].d + g20[i].e);
    }
    if (h != 0xb276ccd1u32) return 2u32;

    h = mix(h, integrate36(g36, opaque(37u32)));
    h = mix(h, integrate36(g36, opaque(0u32)));
    h = mix(h, integrate36(g36, opaque(5u32)));
    for (u32 i = 0u32; i < 40u32; ++i) {
        h = mix(h, (u32)g36[i].flags + ((u32)g36[i].kind << 8u32));
        h = mix(h, (u32)(i32)g36[i].timer);
        h = mix(h, (u32)(i32)g36[i].health + (u32)g36[i].yaw);
        for (u32 j = 0u32; j < 3u32; ++j) {
            h = mix(h, (u32)g36[i].position[j]);
            h = mix(h, (u32)g36[i].velocity[j]);
        }
        h = mix(h, (u32)g36[i].scale);
    }
    if (h != 0x589e6d95u32) return 3u32;

    h = mix(h, down40(g40, opaque(37u32)));
    h = mix(h, down40(g40, opaque(0u32)));
    h = mix(h, down40(g40, opaque(2u32)));
    h = mix(h, (u32)down40s(g40, (i32)opaque(37u32)));
    h = mix(h, (u32)down40s(g40, (i32)opaque(0u32)));
    for (u32 i = 0u32; i < 40u32; ++i) {
        h = mix(h, (u32)g40[i].x + (u32)g40[i].y);
        h = mix(h, (u32)g40[i].z);
        h = mix(h, g40[i].flags);
        h = mix(h, (u32)g40[i].pad[i % 24u32]);
    }
    if (h != 0xeaa776ddu32) return 4u32;

    u64 total = const48(g48);
    h = mix(h, (u32)total);
    h = mix(h, (u32)(total >> 32u32));
    h = mix(h, find48(g48, opaque(37u32), 20u64 * 0x100000001u64 + 17u64));
    h = mix(h, find48(g48, opaque(37u32), 5u64));
    h = mix(h, find48(g48, opaque(0u32), 17u64));
    for (u32 i = 0u32; i < 40u32; ++i) {
        h = mix(h, (u32)g48[i].key);
        h = mix(h, (u32)(g48[i].c >> 16u32));
        h = mix(h, g48[i].a + g48[i].b);
        h = mix(h, (u32)g48[i].d[i % 8u32]);
        h = mix(h, g48[i].e ^ g48[i].f);
    }
    if (h != 0xdfdf0495u32) return 5u32;

    h = mix(h, packed7(g7, opaque(37u32)));
    h = mix(h, packed7(g7, opaque(0u32)));
    h = mix(h, packed7(g7, opaque(4u32)));
    for (u32 i = 0u32; i < 40u32; ++i) {
        h = mix(h, (u32)g7[i].tag);
        h = mix(h, g7[i].value);
        h = mix(h, (u32)g7[i].half);
    }
    if (h != 0x45df36c8u32) return 6u32;

#ifdef RECORD_FLOATS
    for (u32 i = 0u32; i < 40u32; ++i) {
        gf40[i].x = (f32)(i32)i * 1.5f32 - 20.0f32;
        gf40[i].y = 3.0f32;
        gf40[i].z = (f32)(i32)(i % 7u32) * 0.25f32;
        gf40[i].flags = i;
        gf36[i].flags = (u8)i;
        for (u32 j = 0u32; j < 3u32; ++j) {
            gf36[i].position[j] = (f32)(i32)(i + j) * 0.5f32 - 4.0f32;
            gf36[i].velocity[j] = (f32)(i32)(i % 5u32) - (f32)(i32)j;
        }
    }
    h = mix(h, float_bits(sum_x(gf40, opaque(37u32))));
    h = mix(h, float_bits(sum_x(gf40, opaque(0u32))));
    h = mix(h, float_bits(sum_x(gf40, opaque(3u32))));
    h = mix(h, integrate_f(gf36, opaque(37u32)));
    h = mix(h, integrate_f(gf36, opaque(0u32)));
    h = mix(h, integrate_f(gf36, opaque(2u32)));
    for (u32 i = 0u32; i < 40u32; ++i) {
        h = mix(h, (u32)gf36[i].flags);
        for (u32 j = 0u32; j < 3u32; ++j) {
            h = mix(h, float_bits(gf36[i].position[j]));
            h = mix(h, float_bits(gf36[i].velocity[j]));
        }
    }
    if (h != 0xe96e373bu32) return 7u32;
#endif
    return 0u32;
}

global u32 test_main() { return test_entry(); }
