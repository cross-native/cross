// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 update(in const u32 *p, in const u32 *end, in u32 total) {
    while (p != end) {
        const u32 v = *p;
        switch (v & 3u32) {
        case 0: total += v; break;
        case 1: total ^= v; break;
        case 2: total -= v; break;
        default: total = total * 3u32 + v;
        }
        ++p;
    }
    return total;
}

// Both values at this join stay visible. The early exit returns the address
// of the stopping element, and the other arms exchange two live values.
[[noinline]] global u32 stop_at(in const u32 *p, in const u32 *end, in u32 *result) {
    const u32 *start = p;
    u32 a = 7, b = 11;
    while (p != end) {
        const u32 v = *p;
        if (v == 23u32) break;
        if (v & 1u32) { const u32 old = a; a = b; b = old; }
        else a = a + v;
        ++p;
    }
    *result = a + 17u32 * b;
    return (u32)(p - start);
}

[[noinline]] global u32 walk(in const u32 *limits, in u32 rounds, in u32 yes, in u32 no) {
    u32 value = 0;
    for (u32 r = 0; r < rounds; ++r) {
        const bool active = (r & 2u32) != 0u32;
        for (u32 j = 0; j < limits[r]; ++j) {
            value = value * 7u32 + (active ? yes : no);
        }
    }
    return value;
}

[[noinline]] global u32 varying(in const u32 *p, in u32 n, in u32 mask) {
    u32 v = 0;
    for (u32 i = 0; i < n; ++i) {
        const bool take = (i & mask) == 0u32;
        for (u32 j = 0; j < p[i]; ++j) v += take ? j : i;
    }
    return v;
}

static const u32 values[9] = {8, 5, 10, 7, 12, 23, 4, 2, 1};
static const u32 trips[5] = {0, 2, 3, 0, 4};

// The last partial chunk resumes with the forward index. An early exit
// in the other loop observes the index before it reaches the bound.
[[noinline, link_name("serial_hash")]] global u32 serial_hash(in u32 value, in uptr count) {
    u32 step = 5;
    for (uptr k = 0; k < count; ++k) {
        value = (value ^ (value >> 3)) + step;
        step += 9;
    }
    return value;
}

[[noinline]] global uptr first_set(in const u32 *p, in uptr count) {
    for (uptr i = 0; i < count; ++i) {
        if (p[i] == 7u32) return i;
    }
    return count;
}

[[noinline, runtime_only]] static u64 combine(in u64 a, in u64 b) {
    return a - b;
}

[[noinline, link_name("saved_arg")]] global u64 saved_arg(in u64 a, in u64 b) {
    const u64 first = combine(a, b);
    return combine(b, first);
}

[[noinline, link_name("narrow_arg")]] global u64 narrow_arg(in u64 a, in u64 b) {
    const u64 first = combine(a, (u32)b);
    return combine(b, first);
}

struct reading { u32 stamp; u16 sample; u16 state; };

[[noinline, link_name("field_hash")]] global u32 field_hash(in const struct reading *p, in u32 v) {
    for (u32 i = 0; i < 37; ++i) v = v * 3u32 + p[i].sample;
    return v;
}

[[noinline, link_name("field_escape")]] global uptr field_escape(in const struct reading *p, in u16 needle) {
    for (u32 i = 0; i < 37; ++i) if (p[i].sample == needle) return (uptr)&p[i];
    return 0;
}

[[noinline, link_name("choose_word")]] global u16 choose_word(in u32 word, in u16 a, in u16 b) {
    if (word < a) return a;
    if ((word ^ 9u32) > b) return b;
    return (u16)word;
}

global u32 test_main() {
    if (choose_word(5u32, 8u16, 90u16) != 8u16 || choose_word(27u32, 2u16, 9u16) != 9u16 ||
        choose_word(41u32, 7u16, 60u16) != 41u16) return 33;
    struct reading records[37];
    u32 expected = 11u32;
    for (u32 i = 0; i < 37; ++i) {
        records[i].stamp = 1000u32 + i;
        records[i].sample = (u16)(7u32 * i + 3u32);
        records[i].state = (u16)(99u32 - i);
        expected = expected * 3u32 + 7u32 * i + 3u32;
    }
    if (field_hash(records, 11u32) != expected || field_escape(records, 31u16) != (uptr)&records[4] ||
        field_escape(records, 999u16) != 0) return 31;
    if (update(values, values, 9) != 9u32 ||
        update(values, values + 5, 9) != 49u32) return 1;
    u32 state;
    if (stop_at(values, values + 9, &state) != 5u32 || state != 384u32) return 2;
    if (stop_at(values + 5, values + 9, &state) != 0u32 || state != 194u32) return 3;
    if (stop_at(values + 6, values + 9, &state) != 3u32 || state != 232u32) return 4;
    if (walk(trips, 0, 11, 3) != 0u32 || walk(trips, 5, 11, 3) != 21271659u32) return 5;
    if (varying(trips, 5, 2) != 13u32 || varying(trips, 5, 1) != 11u32) return 6;
    if (serial_hash(99, 0) != 99 || serial_hash(99, 1) != 116 ||
        serial_hash(99, 18) != 2202 || serial_hash(99, 19) != 2608) return 7;
    if (first_set(values, 9) != 3 || first_set(values, 2) != 2) return 8;
    const u64 b = 0x8000000000000007u64;
    if (saved_arg(3u64, b) != 11u64) return 9;
    if (narrow_arg(3u64, b) != 0x800000000000000bu64) return 10;
    return 0;
}
