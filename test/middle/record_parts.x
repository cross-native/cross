// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Copies between parts of local records: every byte that something reads
// later has to arrive, whichever side of a copy names the field.

struct byte { u8 value; };
struct nested { struct byte part; };
struct holder { struct byte first; struct nested second; };
struct half { u16 lo, hi; };
struct halves { struct half a, b; };
struct three { struct half v[3]; u32 tail; };
struct pair { f32 x, y; };
struct box { struct pair low, high; };
union word { u64 w; struct halves h; };
struct mixed { union word u; u32 k; };
struct many { u8 m[72]; struct half last; };
struct cell { i8 v; };
struct cells { struct cell a, b; };
struct rows { struct cell lead[2]; struct cells one, first[4], second[4]; u8 rest[3]; };
struct table { u8 lead[3]; struct rows used, more; u64 end; };

static struct holder holder = { { 1 }, { { 5 } } };
static struct halves halves = { { 1, 2 }, { 3, 4 } };
static struct three three = { { { 1, 2 }, { 3, 4 }, { 5, 6 } }, 7 };
static struct box box = { { 1, 2 }, { 3, 4 } };
static struct mixed mixed, other;
static struct many many;
static struct half half = { 9, 11 };
static struct table table;
static struct rows spare;

[[noinline]] global u32 first_from_second() {
    struct holder x = holder;
    x.first = x.second.part;
    return x.first.value;
}

[[noinline]] global u32 exchange() {
    struct halves t = halves;
    const struct half keep = t.a;
    t.a = t.b;
    t.b = keep;
    return ((u32)t.a.lo << 16) | t.b.hi;
}

[[noinline]] global u32 shift_down() {
    struct three t = three;
    t.v[0] = t.v[1];
    t.v[1] = t.v[2];
    return ((u32)t.v[0].hi << 16) | t.v[1].lo;
}

[[noinline]] global f32 corner() {
    struct box b = box;
    b.low = b.high;
    return b.low.y;
}

[[noinline]] global u32 in_a_loop(u32 n) {
    struct three t = three;
    struct halves s;
    s.b = t.v[2];
    s.a = s.b;
    for (u32 i = 0; i < n; ++i) {
        s.a.lo += s.b.hi;
        t.v[0] = s.a;
    }
    return ((u32)t.v[0].lo << 16) | t.v[0].hi;
}

// One reader takes a field of the copied half, another the whole word.
[[noinline]] global u64 across() {
    const struct mixed m = mixed;
    struct mixed n = other;
    n.u.h.a = m.u.h.b;
    return n.u.w + (u64)n.u.h.a.lo;
}

// Two arrays of one record are indexed from addresses that build on each
// other. The last byte belongs to neither store.
[[noinline]] global i32 columns(u32 a, u32 b, u32 c) {
    struct table t = table;
    t.used.first[0].b.v = t.used.second[3].a.v;
    struct rows r = spare;
    r.first[2].a.v = (i8)(c * 61);
    struct cell keep = r.first[0].a; r.first[0].a = t.used.first[a & 3].a; t.used.first[a & 3].a = keep;
    t.used.second[b & 3].b = t.used.first[0].a;
    return t.used.second[2].a.v;
}

#define FOUR(x, i) r = r * 3 + x.m[i]; r = r * 3 + x.m[i + 1]; r = r * 3 + x.m[i + 2]; r = r * 3 + x.m[i + 3];
#define HALF(x, i) FOUR(x, i) FOUR(x, i + 4) FOUR(x, i + 8) FOUR(x, i + 12) FOUR(x, i + 16) \
                   FOUR(x, i + 20) FOUR(x, i + 24) FOUR(x, i + 28) FOUR(x, i + 32)

// More fields than the compiler counts for one record. The last one is
// read only in the final copy.
[[noinline]] global u32 spread() {
    const struct half a = half;
    struct many b = many;
    b.last = a;
    const struct many c = b;
    u32 r = a.lo;
    HALF(b, 0)
    HALF(c, 36)
    return r * 3 + c.last.hi;
}

[[noinline]] static void add_high(inout struct half value) {
    value.lo += value.hi;
}

// Only the callee reads the high field of the copy.
[[noinline]] global u32 low_sum(const struct half *input) {
    struct half value = *input;
    add_high(value);
    return value.lo;
}

[[noinline]] global u32 both_fields(const struct half *input) {
    struct half value = *input;
    volatile u16 *high = &value.hi;
    return value.lo + *high;
}

// The ordinary read has to see what the volatile view wrote.
[[noinline]] global u32 written_by_view(u32 count) {
    struct half value = { 1, 2 };
    u32 h = 0;
    for (u32 i = 0; i < count; ++i) {
        h = h * 3 + value.lo;
        volatile u16 *low = &value.lo;
        *low = (u16)(h + 1);
    }
    return h;
}

// At size goals the copy in is a loop, and the second parameter follows it.
struct long_row { u32 at[60]; };
[[noinline]] static void raise(inout struct long_row row, u32 by, u32 unread) {
    row.at[1] = row.at[59] + by;
}

[[noinline]] global u32 raised(const struct long_row *input) {
    struct long_row row = *input;
    raise(row, 5, 6);
    return row.at[1] * 100 + row.at[0];
}

struct sample { f32 weight; u64 count; };
struct group { f32 tag; struct sample item; };
static struct group input_group;

[[noinline]] static void set_count(inout struct sample item, u32 n) {
    item.count = n;
}

// The snapshot can supply the weight, but the call writes the count.
[[noinline]] global u32 updated_count(u32 n) {
    struct group data = input_group;
    struct sample before;
    $::memcpy(&before, &data.item, sizeof(struct sample));
    set_count(data.item, n);
    return (u32)before.weight + (u32)data.item.count;
}

global i32 test_entry() {
    if (first_from_second() != 5) return 1;
    if (exchange() != 0x00030002) return 2;
    if (shift_down() != 0x00040005) return 3;
    if (corner() != 4) return 4;
    if (in_a_loop(3) != 0x00170006) return 5;
    mixed.u.h = halves;
    other.u.h = (struct halves){ { 5, 6 }, { 7, 8 } };
    union word expected;
    expected.h = (struct halves){ { 3, 4 }, { 7, 8 } };
    if (across() != expected.w + 3) return 6;
    u32 sum = 9;
    for (u32 i = 0; i < 72; ++i) {
        many.m[i] = (u8)(i * 7 + 3);
        sum = sum * 3 + many.m[i];
    }
    if (spread() != sum * 3 + 11) return 7;
    table.used.second[2].a.v = 77;
    spare.first[0].a.v = 50;
    for (u32 i = 0; i < 16; ++i)
        if (columns(i & 3, i >> 2, 7) != 77) return 8;
    struct half input = { 1, 3 };
    if (low_sum(&input) != 4) return 9;
    input.hi = 7;
    if (low_sum(&input) != 8) return 10;
    if (both_fields(&input) != 8) return 11;
    input.hi = 3;
    if (both_fields(&input) != 4) return 12;
    if (written_by_view(4) != 85) return 13;
    static struct long_row row;
    row.at[0] = 7;
    row.at[59] = 30;
    if (raised(&row) != 3507) return 14;
    if (updated_count(19) != 19) return 15;
    return 0;
}

global i32 test_main() { return test_entry(); }
