// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct draw { u16 depth; u8 layer; u8 flags; u16 id; i16 x; };
struct padded { u8 tag; u32 word; u16 tail; };
struct packed [[packed]] { u8 tag; u32 word; u16 tail; };
struct nested { struct draw d; u16 values[3]; u8 tag; };
struct mixed { f32 value; u32 tag; u32 *pointer; };
struct copy_record { u32 fields[8]; };
union wide_view { f64 floating; u64 integer; };

[[noinline]] global u64 wide_bits(in f64 value) {
    union wide_view view;
    view.floating = value;
    return view.integer;
}

static u32 key(in const struct draw *d) {
    return ((u32)d->layer << 16) | d->depth;
}

[[noinline]] global void sort(in struct draw *draws, in u32 count) {
    for (u32 i = 1u32; i < count; ++i) {
        struct draw item = draws[i];
        u32 k = key(&item);
        u32 j = i;
        while (j > 0u32 && key(&draws[j - 1u32]) > k) {
            draws[j] = draws[j - 1u32];
            --j;
        }
        draws[j] = item;
    }
}

[[noinline]] global void copy_back(in struct copy_record *p, in u32 n) {
    *p = (struct copy_record){ *p, .fields[4] = n };
}

[[noinline]] global u32 record_parameter(in struct nested value, in u32 n) {
    struct draw local = value.d;
    return key(&local) + n;
}

static void update_padded(in struct padded *p, in u32 n) {
    p->tag += (u8)n;
    if ((n & 1u32) != 0u32) p->word ^= 0x76543210u32;
    else p->word += n;
    p->tail -= (u16)n;
}
static void update_packed(in struct packed *p, in u32 n) {
    p->tag ^= (u8)n; p->word += n; p->tail += (u16)(n * 3u32);
}
static void update_nested(in struct nested *p, in u32 n) {
    p->values[1] += (u16)n;
    p->d.x -= (i16)n;
    p->tag = (u8)(p->d.flags + p->values[2]);
}
static void update_mixed(in struct mixed *p) {
    p->value *= 2.0f32; p->pointer[0] += p->tag;
}

[[noinline]] static u32 shapes(in u32 n) {
    struct padded a = {3u8, 0x12345678u32, 900u16};
    ((u8 *)&a)[1] = 0xabu8;
    ((u8 *)&a)[2] = 0xcdu8;
    ((u8 *)&a)[3] = 0xefu8;
    struct padded b = a;
    for (u32 i = 0u32; i < 3u32; ++i) update_padded(&b, n + i);
    u32 word = a.word;
    for (u32 i = 0u32; i < 3u32; ++i) {
        if (((n + i) & 1u32) != 0u32) word ^= 0x76543210u32;
        else word += n + i;
    }
    a = b;
    if (a.word != word || a.tag != (u8)(6u32 + 3u32 * n) ||
        a.tail != (u16)(897u32 - 3u32 * n)) return 1u32;
    if (((u8 *)&a)[1] != 0xabu8 || ((u8 *)&a)[2] != 0xcdu8 ||
        ((u8 *)&a)[3] != 0xefu8) return 9u32;
    struct packed p = {0xa5u8, 0xfedcba98u32, 0xffe0u16};
    update_packed(&p, n);
    struct packed q = p;
    if (q.tag != (u8)(0xa5u32 ^ n) || q.word != 0xfedcba98u32 + n ||
        q.tail != (u16)(0xffe0u32 + n * 3u32)) return 2u32;
    struct nested nest = {{70u16, 2u8, 9u8, 77u16, -123i16}, {5u16, 6u16, 7u16}, 0u8};
    struct nested other = nest;
    if (record_parameter(nest, n) != ((2u32 << 16) | 70u32) + n) return 13u32;
    update_nested(&other, n);
    nest.d = other.d;
    nest.values[1] = other.values[1];
    if (nest.d.x != (i16)(-123i32 - (i32)n) || nest.d.id != 77u16 ||
        nest.values[0] != 5u16 || nest.values[1] != (u16)(6u32 + n) ||
        other.tag != 16u8) return 3u32;
    u32 pointee = n;
    struct mixed m = {1.5f32, 9u32, &pointee};
    update_mixed(&m);
    struct mixed copy = m;
    if (copy.value != 3.0f32 || copy.pointer != &pointee || pointee != n + 9u32) return 4u32;
    struct copy_record c = {{1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32}};
    copy_back(&c, n);
    for (u32 i = 0u32; i < 8u32; ++i)
        if (c.fields[i] != (i == 4u32 ? n : i + 1u32)) return 14u32;
    return 0u32;
}

static struct draw *saved;
[[noinline]] static void escape(in struct draw *p) { saved = p; }
[[noinline]] static void change_saved(in u16 n) { saved->depth += n; }
static u16 read_volatile(in const volatile struct draw *p) { return p->depth; }
static bool same(in const struct draw *a, in const struct draw *b) { return a == b; }
[[noinline]] static u32 retained(in u32 n, in const struct draw *other) {
    struct draw local = {(u16)n, 1u8, 2u8, 3u16, -4i16};
    escape(&local); change_saved(7u16);
    if (local.depth != (u16)(n + 7u32)) return 5u32;
    volatile struct draw device = local;
    device.depth += 2u16;
    if (read_volatile(&device) != (u16)(n + 9u32)) return 6u32;
    if (same(&local, other)) return 7u32;
    struct nested array = {local, {10u16, 20u16, 30u16}, 0u8};
    array.values[n % 3u32] += 1u16;
    if ((u32)array.values[0] + array.values[1] + array.values[2] != 61u32) return 8u32;
    return 0u32;
}

static void mix_cell(in u32 *value, in u32 step) {
    *value = *value * 3u32 + step;
}

[[noinline]] global u32 scalar_steps(in u32 n) {
    u32 value = n;
    for (u32 k = 0u32; k < n; ++k) mix_cell(&value, k);
    if (n & 1u32) mix_cell(&value, 2u32);
    return value;
}

struct pair { u32 x; u32 y; };

static void mix_pair(in struct pair *p, in u32 step) {
    p->x += step;
    p->y ^= p->x;
}

[[noinline]] global u32 record_steps(in u32 n) {
    struct pair value = {3u32, 5u32};
again:
    if (!n) return value.x + value.y;
    mix_pair(&value, n);
    --n;
    goto again;
}

[[noinline]] global u32 selected_cell(in u32 x) {
    u32 a = x;
    u32 b = 2u32;
    mix_cell(&a, 1u32);
    u32 *dest = x & 1u32 ? &a : &b;
    *dest = 11u32;
    return a * 10u32 + b;
}

[[noinline]] static void overwrite(in u32 *p) { *p = 21u32; }

[[noinline]] global u32 shared_cell(in u32 x) {
    u32 v = x;
    mix_cell(&v, 1u32);
    if (x & 1u32) overwrite(&v);
    mix_cell(&v, 3u32);
    return v;
}

global i32 test_entry() {
    if (scalar_steps(0u32) != 0u32 || scalar_steps(2u32) != 19u32 ||
        scalar_steps(3u32) != 260u32) return 17;
    if (record_steps(0u32) != 8u32 || record_steps(3u32) != 11u32) return 18;
    if (selected_cell(1u32) != 112u32 || selected_cell(2u32) != 81u32) return 20;
    if (shared_cell(1u32) != 66u32 || shared_cell(2u32) != 24u32) return 19;
    if (wide_bits(3.25f64) != 0x400a000000000000u64) return 15;
    if (wide_bits(-0.0f64) != 0x8000000000000000u64) return 16;
    struct draw rows[17];
    for (u32 trial = 0u32; trial < 12u32; ++trial) {
        for (u32 i = 0u32; i < 17u32; ++i) {
            rows[i].depth = (u16)((i * 73u32 + trial * 31u32) % 97u32);
            rows[i].layer = (u8)((i + trial) % 3u32);
            rows[i].flags = (u8)(i + 9u32);
            rows[i].id = (u16)i;
            rows[i].x = (i16)(-100i32 - (i32)i);
        }
        sort(rows, 17u32);
        u32 ids = 0u32;
        for (u32 i = 0u32; i < 17u32; ++i) {
            u32 id = rows[i].id;
            if (id >= 17u32 || (ids & (1u32 << id)) != 0u32) return 10;
            ids |= 1u32 << id;
            if (rows[i].flags != (u8)(id + 9u32) || rows[i].x != (i16)(-100i32 - (i32)id) ||
                rows[i].depth != (u16)((id * 73u32 + trial * 31u32) % 97u32) ||
                rows[i].layer != (u8)((id + trial) % 3u32)) return 11;
            if (i > 0u32 && key(&rows[i - 1u32]) > key(&rows[i])) return 12;
        }
        u32 result = shapes(trial * 19u32);
        if (result != 0u32) return (i32)result;
        result = retained(trial * 17u32, &rows[0]);
        if (result != 0u32) return (i32)result;
    }
    return 0;
}

global i32 test_main() { return test_entry(); }
