// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Accesses of consecutive pieces of memory that -fstore-merging joins, and
// ones that must keep their order or width. test_main returns zero when each
// function agrees with accesses of single bytes at every alignment.

[[noinline, runtime_only]] global void from_be(u16 *d, const u8 *s, u32 n) {
    for (u32 i = 0; i < n; ++i, ++d, s += 2)
        *d = (u16)(s[0] << 8 | s[1]);
}
[[noinline, runtime_only]] global void from_le(u16 *d, const u8 *s, u32 n) {
    for (u32 i = 0; i < n; ++i, ++d, s += 2)
        *d = (u16)(s[1] << 8 | s[0]);
}

[[noinline]] global u32 read_be32(const u8 *p) {
    return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | (u32)p[3];
}
[[noinline]] global u32 read_le32(const u8 *p) {
    return (u32)p[0] + ((u32)p[1] << 8) + ((u32)p[2] << 16) + ((u32)p[3] << 24);
}
[[noinline]] global i32 read_signed(const u8 *p) {
    return (i32)(i8)p[3] << 24 ^ (i32)p[2] << 16 ^ (i32)p[1] << 8 ^ (i32)p[0];
}
// A sign that reaches bits above the read cannot come from one load.
[[noinline]] global i32 read_low_signed(const u8 *p) { return (i32)(i8)p[1] << 8 | (i32)p[0]; }
[[noinline]] global u16 read_be16(const u8 *p) { return (u16)(p[0] << 8 | p[1]); }
[[noinline]] global u32 read_le16(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8; }
[[noinline]] global u64 read_be64(const u8 *p) {
    u64 value = 0;
    for (i32 i = 0; i < 8; ++i) value = value << 8 | p[i];
    return value;
}
[[noinline]] global u64 read_le64(const u8 *p) {
    const u32 low = (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
    const u32 high = (u32)p[4] | (u32)p[5] << 8 | (u32)p[6] << 16 | (u32)p[7] << 24;
    return (u64)high << 32 | low;
}
[[noinline]] global u64 read_halves(const u16 *p) {
    return (u64)p[0] << 48 | (u64)p[1] << 32 | (u64)p[2] << 16 | (u64)p[3];
}
[[noinline]] global u32 read_high(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16; }
[[noinline]] global u32 read_three(const u8 *p) {
    return (u32)p[0] << 16 | (u32)p[1] << 8 | (u32)p[2];
}
// The store between the reads may change what the later ones see.
[[noinline]] global u32 read_across(const u8 *p, u8 *q) {
    u32 value = (u32)p[0] | (u32)p[1] << 8;
    *q = 0x5au8;
    return value | (u32)p[2] << 16 | (u32)p[3] << 24;
}
[[noinline]] global u32 read_volatile(const volatile u8 *p) {
    return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
}

[[noinline]] global void write_be32(u8 *p, u32 value) {
    p[0] = (u8)(value >> 24);
    p[1] = (u8)(value >> 16);
    p[2] = (u8)(value >> 8);
    p[3] = (u8)value;
}
[[noinline]] global void write_le32(u8 *p, i32 value) {
    p[3] = (u8)(value >> 24);
    p[0] = (u8)value;
    p[2] = (u8)((value & 0xff0000) >> 16);
    p[1] = (u8)(value >> 8);
}
[[noinline]] global void write_be16(u8 *p, u16 value) {
    p[0] = (u8)(value >> 8);
    p[1] = (u8)value;
}
[[noinline]] global void write_be64(u8 *p, u64 value) {
    for (i32 i = 0; i < 8; ++i) p[i] = (u8)(value >> (56 - 8 * i));
}
[[noinline]] global void write_le64(u8 *p, u64 value) {
    for (i32 i = 0; i < 8; ++i) p[i] = (u8)(value >> 8 * i);
}
[[noinline]] global void write_upper(u8 *p, u64 value) {
    p[0] = (u8)(value >> 32);
    p[1] = (u8)(value >> 40);
    p[2] = (u8)(value >> 48);
    p[3] = (u8)(value >> 56);
}
[[noinline]] global void write_halves(u16 *p, u32 value) {
    p[0] = (u16)(value >> 16);
    p[1] = (u16)value;
}
[[noinline]] global void write_three(u8 *p, u32 value) {
    p[0] = (u8)value;
    p[1] = (u8)(value >> 8);
    p[2] = (u8)(value >> 16);
}
// The same byte twice, then a gap.
[[noinline]] global void write_uneven(u8 *p, u32 value) {
    p[0] = (u8)value;
    p[1] = (u8)value;
    p[3] = (u8)(value >> 8);
    p[4] = (u8)(value >> 16);
}
[[noinline]] global u8 write_across(u8 *p, u32 value, const u8 *q) {
    p[0] = (u8)value;
    p[1] = (u8)(value >> 8);
    const u8 seen = *q;
    p[2] = (u8)(value >> 16);
    p[3] = (u8)(value >> 24);
    return seen;
}
[[noinline]] global void write_over(u8 *p, u32 value, u8 *q) {
    p[0] = (u8)value;
    p[1] = (u8)(value >> 8);
    *q = 0xc3u8;
    p[2] = (u8)(value >> 16);
    p[3] = (u8)(value >> 24);
}
[[noinline]] global void write_volatile(volatile u8 *p, u32 value) {
    p[0] = (u8)value;
    p[1] = (u8)(value >> 8);
}
[[noinline]] global void write_two(u8 *p, u16 first, u16 second) {
    p[0] = (u8)first;
    p[2] = (u8)second;
    p[1] = (u8)(first >> 8);
    p[3] = (u8)(second >> 8);
}

// Two read-modify-writes cover one word. The first one touches only
// its last byte. A reader in between must see the updated field.
struct Fields {
    u32 length : 29;
    u8 kind : 3;
    u32 code : 30;
    u8 flags : 2;
};
[[noinline]] global void set_fields(struct Fields *p, u32 length, u32 kind) {
    p->kind = (u8)kind;
    p->length = length;
    p->flags = 0;
    p->code = 0;
}
[[noinline]] global u32 observe_fields(struct Fields *p, const struct Fields *q, u32 n) {
    p->kind = (u8)n;
    const u32 seen = q->kind + q->length;
    p->length = n;
    return seen;
}
[[noinline]] global void volatile_fields(volatile struct Fields *p, u32 n) {
    p->kind = (u8)n;
    p->length = n;
}

struct Header {
    u8 tag[4];
    u32 size;
    bool open;
    bool dirty;
    u16 version;
    u32 first;
    u32 last;
    struct Header *next;
};
[[noinline]] global void start(struct Header *h, u32 size) {
    h->tag[0] = 0x52u8;
    h->tag[1] = 0x49u8;
    h->tag[2] = 0x46u8;
    h->tag[3] = 0x58u8;
    h->size = size;
    h->open = 1;
    h->dirty = 0;
    h->version = 0x0203u16;
    h->first = 0;
    h->last = 0;
    h->next = 0;
}

struct Octets { u8 data[4]; };
struct Message { u32 index; struct Octets field; u8 tail[8]; };
struct Envelope [[packed]] { u8 tag; struct Message message; };

[[noinline]] global void copy_field(struct Message *to, const struct Message *from) {
    to->field = from->field;
}
[[noinline]] global void copy_packed(struct Envelope *to, const struct Envelope *from) {
    to->message.field = from->message.field;
}
[[noinline]] global void write_pair(struct Message *p, u32 n) {
    p->tail[2] = (u8)(n >> 8);
    p->tail[3] = (u8)n;
}
[[noinline]] global void duplicate_pair(struct Message *p, u32 n) {
    p->tail[0] = p->tail[4] = (u8)(n >> 16);
    p->tail[1] = p->tail[5] = (u8)(n >> 8);
}
[[noinline]] global void write_index(struct Message *p, u32 i, u32 n) {
    p->tail[i] = (u8)(n >> 8);
    p->tail[i + 1] = (u8)n;
}

struct Coordinates { i32 x; i32 y; i32 z; };
struct Block { u64 stamp; struct Coordinates current; };
[[noinline]] global void put_coordinates(struct Block *to, const struct Coordinates *from) {
    to->current = *from;
}
struct Channels { u16 value[3]; };
struct Frame { u32 stamp; struct Channels values; };
[[noinline]] global void copy_values(struct Frame *to, const struct Frame *from) {
    to->values = from->values;
}

[[always_inline]] static void read_channels(struct Channels *out_, const struct Frame *from) {
    *out_ = from->values;
}
[[always_inline]] static void write_channels(struct Frame *to, const struct Channels *in_) {
    to->values = *in_;
    ++to->stamp;
}
[[noinline]] global void adjust(struct Frame *p) {
    struct Channels temp;
    read_channels(&temp, p);
    temp.value[1] += 3;
    write_channels(p, &temp);
}

// With a byte-aligned source, the original reads must still precede
// every write, including a write back into the same bytes.
[[noinline]] global void sample(u16 *dst, const u8 *p) {
    *dst = (u16)(p[0] << 8 | p[1]);
}
[[noinline]] global void sample4(u32 *dst, const u8 *p) {
    *dst = ((u32)p[3] << 24) | ((u32)p[0] << 16) | ((u32)p[1] << 8) | p[2];
}
[[noinline]] global void sample_sparse(u16 *dst, const u8 *p) {
    *dst = (u16)(p[0] << 8 | p[2]);
}
[[noinline]] global void sample_volatile(volatile u16 *dst, const u8 *p) {
    *dst = (u16)(p[0] << 8 | p[1]);
}
[[noinline]] global u16 sample_used(u16 *dst, const u8 *p) {
    u16 value = (u16)(p[0] << 8 | p[1]);
    *dst = value;
    return value;
}

static u32 failures;

static void expect(bool condition) { if (!condition) ++failures; }

global u32 test_main() {
    u16 pair;
    u8 *p = (u8 *)&pair;
    p[0] = 0x31;
    p[1] = 0x76;
    sample(&pair, p);
    expect(pair == 0x3176);
    u32 word;
    u8 *q = (u8 *)&word;
    q[0] = 0x31;
    q[1] = 0x76;
    q[2] = 0x29;
    q[3] = 0x14;
    sample4(&word, q);
    expect(word == 0x14317629u32);
    const u8 unaligned[4] = {0, 19, 23, 7};
    sample(&pair, unaligned + 1);
    expect(pair == 0x1317);
    sample_sparse(&pair, unaligned + 1);
    expect(pair == 0x1307);
    sample_volatile(&pair, unaligned + 2);
    expect(pair == 0x1707);
    expect(sample_used(&pair, unaligned + 1) == 0x1317 && pair == 0x1317);
    struct Message src = { 1, { { 5, 6, 7, 8 } } };
    struct Message dst = { 2 };
    copy_field(&dst, &src);
    write_pair(&dst, 0xabcd);
    write_index(&dst, 5, 0xef01);
    expect(dst.index == 2 && dst.tail[1] == 0 && dst.tail[2] == 0xab && dst.tail[3] == 0xcd);
    expect(dst.tail[4] == 0 && dst.tail[5] == 0xef && dst.tail[6] == 1 && dst.tail[7] == 0);
    duplicate_pair(&dst, 0x905172b3u32);
    expect(dst.tail[0] == 0x51 && dst.tail[1] == 0x72 && dst.tail[2] == 0xab);
    expect(dst.tail[4] == 0x51 && dst.tail[5] == 0x72 && dst.tail[6] == 1);
    struct Envelope a = { 1, src };
    struct Envelope b = { 2, { 3 } };
    copy_packed(&b, &a);
    expect(b.tag == 2 && b.message.index == 3 && b.message.tail[0] == 0);
    for (u32 i = 0; i < 4; ++i) {
        expect(dst.field.data[i] == 5 + i);
        expect(b.message.field.data[i] == 5 + i);
    }
    struct Block block = { 9 };
    struct Coordinates coords = { 1, -2, 3 };
    put_coordinates(&block, &coords);
    expect(block.stamp == 9 && block.current.x == 1 && block.current.y == -2 && block.current.z == 3);
    struct Frame input = { 4, { { 0x1234, 0x5678, 0x9abc } } };
    struct Frame output = { 5 };
    copy_values(&output, &input);
    expect(output.stamp == 5 && output.values.value[0] == 0x1234);
    expect(output.values.value[1] == 0x5678 && output.values.value[2] == 0x9abc);
    adjust(&output);
    expect(output.stamp == 6 && output.values.value[0] == 0x1234);
    expect(output.values.value[1] == 0x567b && output.values.value[2] == 0x9abc);

    u8 bytes[32];
    volatile u8 model[32];
    for (u32 seed = 1; seed < 200; ++seed) {
        struct Fields fields = { 1, 2, 3, 1 };
        const u32 n = seed * 0x9e3779b9u32;
        set_fields(&fields, n, seed);
        expect(fields.length == (n & 0x1fffffffu32) && fields.kind == (seed & 7u32));
        expect(!fields.code && !fields.flags);
        expect(observe_fields(&fields, &fields, seed + 1) == (n & 0x1fffffffu32) + ((seed + 1) & 7u32));
        expect(fields.length == seed + 1);
        volatile_fields(&fields, n);
        expect(fields.kind == (n & 7u32) && fields.length == (n & 0x1fffffffu32));
        const u32 at = seed & 7u32;
        for (u32 i = 0; i < 32; ++i) bytes[i] = model[i] = (u8)(seed * (i + 3u32) * 37u32 + (seed >> 3));
        const u8 *p = bytes + at;
        volatile u8 *m = model + at;
        const u32 be = (u32)m[0] * 16777216u32 + (u32)m[1] * 65536u32 + (u32)m[2] * 256u32 + m[3];
        const u32 le = (u32)m[3] * 16777216u32 + (u32)m[2] * 65536u32 + (u32)m[1] * 256u32 + m[0];
        const u32 be_next = (u32)m[4] * 16777216u32 + (u32)m[5] * 65536u32 + (u32)m[6] * 256u32 + m[7];
        const u32 le_next = (u32)m[7] * 16777216u32 + (u32)m[6] * 65536u32 + (u32)m[5] * 256u32 + m[4];
        expect(read_be32(p) == be);
        expect(read_le32(p) == le);
        expect((u32)read_signed(p) == le);
        expect(read_low_signed(p) == (i32)(i16)(le % 65536u32));
        expect(read_be16(p) == be / 65536u32);
        expect(read_le16(p) == le % 65536u32);
        expect(read_be64(p) == (u64)be * 4294967296u64 + be_next);
        expect(read_le64(p) == (u64)le_next * 4294967296u64 + le);
        expect(read_high(p) == be - be % 65536u32);
        expect(read_three(p) == be / 256u32);
        expect(read_volatile(p) == le);
        if (at % 2 == 0) {
            const u16 *h = (const u16 *)p;
            expect(read_halves(h) == (((u64)h[0] * 65536u64 + h[1]) * 65536u64 + h[2]) * 65536u64 + h[3]);
        }
        for (u32 q = 0; q < 5; ++q) {
            const u8 old = bytes[at + q];
            u32 seen = (u32)m[0] + (u32)m[1] * 256u32;
            m[q] = 0x5au8;
            seen += (u32)m[2] * 65536u32 + (u32)m[3] * 16777216u32;
            expect(read_across(p, bytes + at + q) == seen);
            bytes[at + q] = m[q] = old;
        }

        u8 *w = bytes + at;
        const u64 value = ((u64)be << 32 | le) * 0x9e3779b97f4a7c15u64 + seed;
        const u32 low = (u32)value;
        write_be32(w, low);
        for (u32 i = 0; i < 4; ++i) m[i] = (u8)(low >> (24 - 8 * i));
        write_le32(w + 5, (i32)low);
        for (u32 i = 0; i < 4; ++i) m[5 + i] = (u8)(low >> 8 * i);
        write_be16(w + 9, (u16)low);
        m[9] = (u8)(low >> 8);
        m[10] = (u8)low;
        write_be64(w + 11, value);
        for (u32 i = 0; i < 8; ++i) m[11 + i] = (u8)(value >> (56 - 8 * i));
        for (u32 i = 0; i < 32; ++i) expect(bytes[i] == model[i]);
        write_le64(w + 1, value);
        for (u32 i = 0; i < 8; ++i) m[1 + i] = (u8)(value >> 8 * i);
        write_upper(w + 10, value);
        for (u32 i = 0; i < 4; ++i) m[10 + i] = (u8)(value >> (32 + 8 * i));
        write_three(w + 15, low);
        for (u32 i = 0; i < 3; ++i) m[15 + i] = (u8)(low >> 8 * i);
        write_uneven(w + 19, low);
        m[19] = m[20] = (u8)low;
        m[22] = (u8)(low >> 8);
        m[23] = (u8)(low >> 16);
        for (u32 i = 0; i < 32; ++i) expect(bytes[i] == model[i]);
        for (u32 q = 0; q < 5; ++q) {
            m[0] = (u8)(low + q);
            m[1] = (u8)(low + q >> 8);
            const u8 seen = m[q];
            m[2] = (u8)(low + q >> 16);
            m[3] = (u8)(low + q >> 24);
            expect(write_across(w, low + q, w + q) == seen);
            m[8] = (u8)low;
            m[9] = (u8)(low >> 8);
            m[8 + q] = 0xc3u8;
            m[10] = (u8)(low >> 16);
            m[11] = (u8)(low >> 24);
            write_over(w + 8, low, w + 8 + q);
            for (u32 i = 0; i < 32; ++i) expect(bytes[i] == model[i]);
        }
        write_two(w + 3, (u16)low, (u16)be);
        m[3] = (u8)low;
        m[4] = (u8)(low >> 8);
        m[5] = (u8)be;
        m[6] = (u8)(be >> 8);
        write_volatile(w + 7, low);
        m[7] = (u8)low;
        m[8] = (u8)(low >> 8);
        for (u32 i = 0; i < 32; ++i) expect(bytes[i] == model[i]);
        u16 halves[3] = {1, 2, 3};
        write_halves(halves + (seed & 1u32), low);
        expect(halves[seed & 1u32] == low / 65536u32 && halves[(seed & 1u32) + 1] == low % 65536u32);
        expect(halves[seed & 1u32 ? 0 : 2] == (seed & 1u32 ? 1 : 3));
    }
    struct Header h[2];
    for (u32 i = 0; i < sizeof(h); ++i) ((u8 *)h)[i] = 0xeeu8;
    start(h, 77);
    expect(h[0].tag[0] == 0x52 && h[0].tag[1] == 0x49 && h[0].tag[2] == 0x46 && h[0].tag[3] == 0x58);
    expect(h[0].size == 77 && h[0].open && !h[0].dirty && h[0].version == 0x203);
    expect(h[0].first == 0 && h[0].last == 0 && h[0].next == 0 && h[1].tag[0] == 0xee);
    // Equal pointers, both directions of overlap, odd source offsets
    // and every possible alignment prefix and tail.
    for (u32 count = 0; count <= 17; ++count)
        for (u32 d = 0; d <= 6; ++d)
            for (u32 s = 0; s <= 12; ++s)
                for (u32 order = 0; order < 2; ++order) {
                    u16 a[24], b[24];
                    for (u32 i = 0; i < 24; ++i) a[i] = b[i] = (u16)(i * 503 + 341);
                    if (order) from_be(a + d, (u8 *)a + s, count);
                    else from_le(a + d, (u8 *)a + s, count);
                    const volatile u8 *r = (u8 *)b + s;
                    for (u32 i = 0; i < count; ++i, r += 2) {
                        u8 hi = r[1 - order], lo = r[order];
                        b[d + i] = (u16)(hi << 8 | lo);
                    }
                    for (u32 i = 0; i < 24; ++i) expect(a[i] == b[i]);
                }
    return failures;
}

global u32 test_entry() { return test_main(); }
