// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef struct Pair {
    f32 left;
    f32 right;
} Pair;

struct Record {
    u32 header;
    Pair values;
};

[[noinline, runtime_only]] global f32 sum(in const struct Record *p) {
    return p->values.left + p->values.right;
}

[[noinline, runtime_only]] global void write_pair(in struct Record *p, in f32 x, in f32 y) {
    p->values.left = x;
    p->values.right = y;
}

[[noinline, runtime_only]] global Pair *escape(in struct Record *p, out f32 total) {
    total = p->values.left + p->values.right;
    return &p->values;
}

[[noinline, runtime_only]] global f32 first(in const struct Record *p) {
    Pair copy = p->values;
    return copy.left;
}

[[noinline, runtime_only]] global f32 second(in const struct Record *p) {
    Pair copy = p->values;
    return copy.right;
}

struct PackedFloats [[packed]] {
    u8 lead;
    Pair values;
};

[[noinline, runtime_only]] global f32 unaligned_second(in const struct PackedFloats *p) {
    Pair copy = p->values;
    return copy.right;
}

[[noinline, runtime_only]] global f32 volatile_second(in const volatile struct Record *p) {
    Pair copy = p->values;
    return copy.right;
}

[[noinline, runtime_only]] global u32 volatile_high(in const volatile u64 *p) {
    return (u32)(*p >> 32);
}

[[noinline, runtime_only]] global Pair full_pair(in const struct Record *p) {
    return p->values;
}

struct Checks {
    u16 low;
    u16 high;
};

struct WordRecord {
    u32 header;
    struct Checks checks;
};

[[noinline, runtime_only]] global u32 flags(in const struct WordRecord *p) {
    return (u32)p->checks.low | (u32)p->checks.high;
}

struct WordPair [[packed]] {
    u32 left;
    u32 right;
};

struct PackedRecord [[packed]] {
    u8 lead;
    struct WordPair pair;
};

[[noinline, runtime_only]] global u32 packed_access(in struct PackedRecord *p, in u32 v) {
    p->pair.right = v;
    return p->pair.left + p->pair.right;
}

typedef u32 Align1Word [[aligned(1)]];
typedef u64 Align1Double [[aligned(1)]];

[[noinline, runtime_only]] global u32 word_limits(in u8 *p, in u32 x) {
    *(Align1Word *)(p - 32768) = x;
    *(Align1Word *)(p + 32764) = x + 1;
    return *(const Align1Word *)(p + 32765);
}

[[noinline, runtime_only]] global u64 double_limits(in u8 *p, in u64 x) {
    *(Align1Double *)(p - 32768) = x;
    *(Align1Double *)(p + 32760) = x + 1;
    return *(const Align1Double *)(p + 32761);
}

[[noinline, runtime_only]] global u32 byte_limits(in u8 *p, in u8 x) {
    p[-32768] = x;
    p[32767] = x + 1u8;
    return (u32)p[-32769] + (u32)p[32768];
}

struct Lanes {
    u8 first;
    u8 second;
    u8 third;
};

struct LaneRecord {
    u32 state;
    struct Lanes lanes;
};

[[noinline, runtime_only]] global void copy_lanes(in struct LaneRecord *p, in const u8 *from) {
    p->lanes.first = from[0];
    p->lanes.second = from[1];
    p->lanes.third = from[2];
    p->state |= 0x10000u32;
}

struct Vector {
    f32 x;
    f32 y;
    f32 z;
};

struct Body {
    u32 id;
    struct Vector place;
    struct Vector speed;
};

// Loads before stores, or stores that the records keep apart from the later
// loads, leave no gap for an address to fill.
[[noinline, runtime_only]] global void copy_member(
        in struct Body *p, in const struct Body *q) {
    p->place = q->place;
}

[[noinline, runtime_only]] global void copy_fields(
        in struct Body *p, in const struct Body *q) {
    p->place.x = q->place.x;
    p->place.y = q->place.y;
    p->place.z = q->place.z;
}

[[noinline, runtime_only]] global void copy_from_vector(
        in struct Body *p, in const struct Vector *v) {
    p->speed = *v;
}

struct SampleWords {
    u16 low;
    u16 high;
};

struct SampleRecord {
    u32 tag;
    struct SampleWords words;
};

[[noinline, runtime_only]] global u32 live_member(
        in struct SampleRecord *p, in u32 skip) {
    if (skip) return skip;
    const u32 pair = (u32)p->words.low + (u32)p->words.high;
    if (pair >= 65536u32) {
        p->tag = pair;
        return pair;
    }
    return pair + p->tag;
}

[[noinline, runtime_only]] global u32 dead_member(
        in const struct SampleRecord *p, in u32 skip) {
    if (skip) return skip;
    return (u32)p->words.low + (u32)p->words.high;
}

[[noinline, runtime_only]] global u32 terminal_member(
        in const struct SampleRecord *p, in u32 skip) {
    if (skip) return skip;
    const u32 pair = (u32)p->words.low + (u32)p->words.high;
    return pair + p->tag;
}

struct ByteLanes {
    u8 first;
    u8 second;
    u8 third;
};

struct TwoLaneSets {
    u32 state;
    struct ByteLanes output;
    struct ByteLanes input;
};

[[noinline, runtime_only]] global void disjoint_lanes(
        in struct TwoLaneSets *p, in u32 skip) {
    if (skip) return;
    p->output.first = p->input.first;
    p->output.second = p->input.second;
    p->output.third = p->input.third;
    if (p->state & 1u32) p->state |= 0x10000u32;
}

static u8 scratch[65600];

global u32 test_entry() {
    struct Record r;
    write_pair(&r, -3.5f32, 7.75f32);
    struct WordRecord w;
    w.checks.low = 0x1200u16;
    w.checks.high = 0x0034u16;
    if (sum(&r) != 4.25f32 || flags(&w) != 0x1234u32) return 1;
    f32 total;
    if (escape(&r, total) != &r.values || total != 4.25f32) return 2;
    if (first(&r) != -3.5f32 || second(&r) != 7.75f32 ||
        volatile_second(&r) != 7.75f32) return 3;
    struct PackedFloats pf;
    pf.values.left = -2.25f32;
    pf.values.right = 9.75f32;
    if (unaligned_second(&pf) != 9.75f32) return 12;
    Pair all = full_pair(&r);
    if (all.left != -3.5f32 || all.right != 7.75f32) return 4;
    u8 *middle = scratch + 32776;
    middle[-32769] = 2;
    middle[32768] = 3;
    if (byte_limits(middle, 0x25u8) != 5 ||
        middle[-32768] != 0x25u8 || middle[32767] != 0x26u8) return 5;
    middle[32768] = 0xcfu8;
    const u32 word = word_limits(middle, 0x8192a3b4u32);
#if $::target::byte_order == $::target::order_big
    if (word != 0x92a3b5cfu32) return 6;
#else
    if (word != 0xcf8192a3u32) return 6;
#endif
    if (*(const Align1Word *)(middle - 32768) != 0x8192a3b4u32 ||
        *(const Align1Word *)(middle + 32764) != 0x8192a3b5u32) return 7;
    u64 complete = 0x83e2d195a4b6c7f8u64;
    if (volatile_high(&complete) != 0x83e2d195u32) return 11;
    const u64 wide = double_limits(middle, 0x8192a3b4c5d6e7f8u64);
#if $::target::byte_order == $::target::order_big
    if (wide != 0x92a3b4c5d6e7f9cfu64) return 8;
#else
    if (wide != 0xcf8192a3b4c5d6e7u64) return 8;
#endif
    if (*(const Align1Double *)(middle - 32768) != 0x8192a3b4c5d6e7f8u64 ||
        *(const Align1Double *)(middle + 32760) != 0x8192a3b4c5d6e7f9u64) return 9;
    struct PackedRecord p;
    p.lead = 0x83u8;
    p.pair.left = 0x01020408u32;
    if (packed_access(&p, 0x10203040u32) != 0x11223448u32 ||
        p.lead != 0x83u8 || p.pair.right != 0x10203040u32) return 10;
    struct LaneRecord l;
    l.state = 0x29292929u32;
    l.lanes.first = 1u8;
    l.lanes.second = 2u8;
    l.lanes.third = 3u8;
    copy_lanes(&l, (const u8 *)(const void *)&l + 3);
    if (l.lanes.first != 0x29u8 || l.lanes.second != 0x29u8 ||
        l.lanes.third != 0x29u8 || l.state != 0x29292929u32) return 13;
    struct SampleRecord sample;
    sample.tag = 590u32;
    sample.words.low = 120u16;
    sample.words.high = 70u16;
    if (live_member(&sample, 0) != 780 || live_member(&sample, 3) != 3 ||
        dead_member(&sample, 0) != 190 || dead_member(&sample, 7) != 7 ||
        terminal_member(&sample, 0) != 780) return 14;
    sample.words.low = 65535u16;
    if (live_member(&sample, 0) != 65605u32 || sample.tag != 65605u32) return 17;

    struct Body still = { .id = 5, .place = { 1.0f32, 2.0f32, 3.0f32 }, .speed = { 4.0f32, 5.0f32, 6.0f32 } };
    struct Body moved = { .id = 7 };
    copy_member(&moved, &still);
    copy_from_vector(&moved, &moved.place);
    if (moved.id != 7 || moved.place.y != 2.0f32 || moved.place.z != 3.0f32 ||
        moved.speed.x != 1.0f32 || moved.speed.z != 3.0f32) return 18;
    still.place.y = 9.0f32;
    copy_fields(&moved, &still);
    copy_fields(&moved, &moved);
    if (moved.place.x != 1.0f32 || moved.place.y != 9.0f32 || moved.place.z != 3.0f32 ||
        moved.speed.x != 1.0f32) return 19;

    struct TwoLaneSets sets;
    sets.state = 83u32;
    sets.output.first = 9u8;
    sets.output.second = 8u8;
    sets.output.third = 7u8;
    sets.input.first = 0x86u8;
    sets.input.second = 0x71u8;
    sets.input.third = 0xb3u8;
    disjoint_lanes(&sets, 1);
    if (sets.output.first != 9u8 || sets.output.second != 8u8 ||
        sets.output.third != 7u8 || sets.state != 83u32) return 15;
    disjoint_lanes(&sets, 0);
    if (sets.output.first != 0x86u8 || sets.output.second != 0x71u8 ||
        sets.output.third != 0xb3u8 || sets.state != 0x10053u32) return 16;
    return 0;
}
