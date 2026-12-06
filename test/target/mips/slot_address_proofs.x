// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct WordPair { u32 first; u32 second; };
global u32 words[32];
global u32 short_words[31];
global u8 bytes[133] [[aligned(4)]];

[[noinline, runtime_only]]
global u32 both_read(in const u32 *p, in u32 test) {
    if (test) return *p + 17;
    return *p * 3;
}

[[noinline, runtime_only]]
global u32 store_first(in const u32 *p, in u32 *q, in u32 test) {
    if (test) {
        *q = 23;
        return *p + 17;
    }
    return *p * 3;
}

[[noinline, runtime_only]]
static void change_word(in u32 *p) {
    *p = 19;
}

[[noinline, runtime_only]]
global u32 call_first(in const u32 *p, in u32 *q, in u32 test) {
    if (test) {
        change_word(q);
        return *p + 17;
    }
    return *p * 3;
}

[[noinline, runtime_only]]
global u32 earlier_read(in const struct WordPair *p, in u32 other) {
    u32 tag = p->first;
    if (tag == 0) return other;
    return tag + p->second;
}

[[noinline, runtime_only]]
global u32 different_base(in const struct WordPair *p,
                          in const struct WordPair *q, in u32 other) {
    u32 tag = p->first;
    const struct WordPair *next = q;
    if (tag == 0) return other;
    return tag + next->second;
}

[[noinline, runtime_only]]
global u32 different_index(in const struct WordPair *p, in u32 i, in u32 j) {
    u32 original = i;
    u32 tag = p[i].first;
    u32 next = j;
    if (tag == 0) return original;
    return tag + p[next].second;
}

#define INDEXED(name, base) \
    [[noinline, runtime_only]] \
    global u32 name(in u32 index, in u32 mask, in u32 count) { \
        index &= 31; \
        u32 sum = 0; \
        for (u32 i = 0; i < count; ++i) { \
            if (mask & i) sum += base[index]; \
            else if (i == mask) base[index] = i; \
            sum ^= i; \
        } \
        return sum; \
    }

INDEXED(bounded, words)
INDEXED(one_past, short_words)
INDEXED(misaligned, ((u32 *)(bytes + 1)))
#undef INDEXED

global i32 test_entry() {
    u32 v = 5;
    if (both_read(&v, 0) != 15 || both_read(&v, 1) != 22) return 1;
    if (store_first(&v, &v, 1) != 40 || store_first(&v, &v, 0) != 69) return 2;
    if (call_first(&v, &v, 1) != 36 || call_first(&v, &v, 0) != 57) return 3;
    struct WordPair records[2];
    records[0].first = 3;
    records[0].second = 8;
    records[1].first = 0;
    records[1].second = 12;
    if (earlier_read(records, 11) != 11 || earlier_read(&records[1], 17) != 17) return 4;
    if (different_base(records, &records[1], 17) != 15 ||
        different_base(&records[1], 0, 17) != 17) return 5;
    if (different_index(records, 0, 1) != 15 ||
        different_index(records, 1, 0x10000000u32) != 1) return 6;
    words[31] = 7;
    if (bounded(63, 1, 4) != 8 ||
        one_past(31, 32, 4) != 0 ||
        misaligned(0, 32, 4) != 0) return 7;
    return 0;
}
