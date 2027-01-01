// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef struct Sample { i32 reading; i32 flags; } Sample;
typedef struct Header { i32 choice; i32 serial; } Header;
typedef struct ShortLog { Header head; Sample data[3]; } ShortLog;
typedef struct LongLog { Header head; Sample data[6]; } LongLog;
typedef struct PaddedLog { Header head; Sample pad; Sample data[3]; } PaddedLog;
typedef struct WideSample { Sample item; i32 history[2]; } WideSample;
typedef struct WideLog { Header head; WideSample data[3]; } WideLog;

[[noinline]] global const Sample *equal_indexed(Header *p, i32 i) {
    const ShortLog *small = (const ShortLog *)p;
    LongLog *large = (LongLog *)p;
    return p->choice ? &small->data[i] : &large->data[i];
}

[[noinline]] global Sample *equal_steps(Header *p, iptr i, iptr j) {
    Sample *data = ((ShortLog *)p)->data;
    return p->choice ? (data + i) + j : (data + j) + i;
}

[[noinline]] global Sample *equal_join(Header *p, i32 i, volatile i32 *observed) {
    Sample *result;
    if (p->choice) {
        *observed = 11;
        result = &((ShortLog *)p)->data[i];
    } else {
        *observed = 22;
        result = &((LongLog *)p)->data[i];
    }
    return result;
}

[[noinline]] global Sample *unequal_offset(Header *p, i32 i) {
    return p->choice ? &((PaddedLog *)p)->data[i] : &((LongLog *)p)->data[i];
}
[[noinline]] global Sample *unequal_scale(Header *p, i32 i) {
    return p->choice ? &((WideLog *)p)->data[i].item : &((LongLog *)p)->data[i];
}
[[noinline]] global Sample *unequal_index(Header *p, i32 i, i32 j) {
    return p->choice ? &((ShortLog *)p)->data[i] : &((LongLog *)p)->data[j];
}
[[noinline]] global Sample *unequal_base(Header *p, Header *q, i32 i) {
    return p->choice ? &((ShortLog *)p)->data[i] : &((LongLog *)q)->data[i];
}

[[noinline]] global Sample *different_extension(Header *p, i32 i) {
    return p->choice ? &((ShortLog *)p)->data[i] : &((LongLog *)p)->data[(u32)i];
}

typedef union Log {
    ShortLog small;
    LongLog large;
    PaddedLog padded;
    WideLog wide;
} Log;

[[noinline]] global i32 write_and_read(Log *p, i32 i, i32 value) {
    i32 before = p->large.data[i].reading;
    (p->large.head.choice ? &p->small.data[i] : &p->large.data[i])->reading = value;
    return before + p->large.data[i].reading;
}

typedef struct Bin { u32 value; u32 rest[3]; } Bin;

[[noinline]] global u32 extract_index(in const Bin *p, in u32 word) {
    return p[(word >> 9u32) & 7u32].value;
}

[[noinline]] global u32 joined_index(in const u32 *p, in u32 word) {
    return p[((word >> 12) & 6) | ((word >> 5) & 1)];
}

[[noinline]] global u32 xor_index(in const u32 *p, in u32 x, in u32 y) {
    return p[((x >> 2) & 7) ^ ((y >> 8) & 3)];
}

[[noinline]] global u32 shared_index(in const Bin *p, in u32 word) {
    u32 field = (word >> 9u32) & 7u32;
    return p[field].value + field;
}

[[noinline]] global const Bin *choose_bin(in bool flag, in const Bin *a,
                                         in const Bin *b, in u32 i, in u32 j) {
    return flag ? &a[(i >> 1) & 7] : &b[(j >> 3) & 7];
}

[[noinline]] global const u32 *choose_word(in bool flag, in const u32 *a,
                                          in const u32 *b, in u32 i, in u32 j) {
    return flag ? &a[(i >> 1) & 7] : &b[(j >> 3) & 7];
}

global u32 test_entry() {
    Bin bins[8];
    Bin other[8];
    u32 words[8];
    u32 more[8];
    if (choose_bin(1, bins, other, 27, 56) != &bins[5]) return 13;
    if (choose_bin(0, bins, other, 27, 56) != &other[7]) return 14;
    if (choose_word(1, words, more, 27, 56) != &words[5]) return 15;
    if (choose_word(0, words, more, 27, 56) != &more[7]) return 16;
    for (u32 i = 0u32; i < 8u32; ++i) {
        bins[i].value = i * 3u32;
        words[i] = 5u32 + i;
    }
    for (u32 i = 0u32; i < 8u32; ++i) {
        u32 word = 0xfffff1ffu32 | (i << 9u32);
        if (extract_index(bins, word) != i * 3u32) return 11;
        if (shared_index(bins, word) != i * 4u32) return 12;
        if (joined_index(words, (i << 12) | (i << 5) | 0xffff800fu32) != 5u32 + i) return 17;
        if (xor_index(words, (i << 2) | 3, 0x2ff) != 5u32 + (i ^ 2)) return 18;
    }
    Log p = { .large = { { 0, 0 }, { { 10, 0 }, { 20, 0 }, { 30, 0 } } } };
    Log q = { .large = { { 0, 0 }, { { 90, 0 } } } };
    volatile i32 wrote = 0;

    for (i32 choice = 0; choice < 2; ++choice) {
        p.large.head.choice = choice;
        if (equal_indexed(&p.large.head, 1) != &p.large.data[1]) return 1;
        if (equal_steps(&p.large.head, 2, -1) != &p.large.data[1]) return 2;
        if (equal_join(&p.large.head, 2, &wrote) != &p.large.data[2]) return 3;
        if (wrote != (choice ? 11 : 22)) return 4;
        if (unequal_offset(&p.large.head, 1) != &p.large.data[choice ? 2 : 1]) return 5;
        if (unequal_scale(&p.large.head, 1) != &p.large.data[choice ? 2 : 1]) return 6;
        if (unequal_index(&p.large.head, 1, 2) != &p.large.data[choice ? 1 : 2]) return 7;
        if (unequal_base(&p.large.head, &q.large.head, 0) !=
            (choice ? &p.large.data[0] : &q.large.data[0])) return 8;
        if (write_and_read(&p, 1, 45 + choice) != (choice ? 91 : 65)) return 9;
        // Form the addresses without dereferencing outside the arrays.
        uptr distance = choice ? (uptr)-8 : 8 * (uptr)0xffffffffu32;
        if ((uptr)different_extension(&p.large.head, -1) !=
            (uptr)&p.large.data[0] + distance) return 10;
    }
    return 0;
}

global u32 test_main() { return test_entry(); }
