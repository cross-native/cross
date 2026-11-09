// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Locals aligned beyond the stack: records and arrays whose addresses escape
// to calls, a constant record, bit-fields, a local kept across a loop of
// calls, and, unless NO_VLA, a frame that also allocates on the stack.
// test_entry and test_main return 0, or the number of the failed check.

typedef struct span [[aligned(32)]] {
    i32 first;
    i32 last;
} span;

struct line [[aligned(64)]] {
    u8 bytes[48];
    u32 sum;
};

struct flags [[aligned(16)]] {
    u32 low : 5;
    u32 mid : 11;
    u32 high : 16;
};

[[noinline]] global u32 misaligned(in const void *address, in uptr alignment) {
    return ((uptr)address & (alignment - 1uptr)) != 0uptr ? 1u32 : 0u32;
}

[[noinline]] global i32 span_length(in const span *s) {
    return s->last - s->first;
}

[[noinline]] global u32 line_fill(in struct line *l, in u32 seed) {
    u32 sum = 0u32;
    for (u32 index = 0u32; index < 48u32; index += 1u32) {
        l->bytes[index] = (u8)(seed + index);
        sum += (u32)l->bytes[index];
    }
    l->sum = sum;
    return sum;
}

[[noinline]] global u32 spans(in i32 base) {
    span pieces[4];
    for (i32 index = 0; index < 4; ++index) {
        pieces[index].first = base + index;
        pieces[index].last = base + index * 3;
    }
    if (misaligned(&pieces[0], 32uptr) != 0u32) return 100u32;
    i32 total = 0;
    for (i32 index = 0; index < 4; ++index) total += span_length(&pieces[index]);
    return (u32)total;
}

[[noinline]] global u32 constant_span(in i32 base) {
    const span fixed = {base, base + 7};
    if (misaligned(&fixed, 32uptr) != 0u32) return 100u32;
    return (u32)span_length(&fixed);
}

[[noinline]] global u32 lines(in u32 seed, in u32 rounds) {
    struct line l;
    u32 total = 0u32;
    for (u32 round = 0u32; round < rounds; round += 1u32) {
        total = total * 3u32 + line_fill(&l, seed + round);
        if (misaligned(&l, 64uptr) != 0u32) return 100u32;
    }
    return total ^ l.sum;
}

[[noinline]] global u32 bit_fields(in u32 value) {
    struct flags f;
    f.low = value;
    f.mid = value >> 5;
    f.high = value >> 16;
    if (misaligned(&f, 16uptr) != 0u32) return 100u32;
    return f.low + f.mid * 3u32 + f.high * 5u32;
}

#ifndef NO_VLA
[[noinline]] global u32 with_array(in u32 count) {
    struct line l;
    u32 values[count];
    for (u32 index = 0u32; index < count; index += 1u32) values[index] = index * index;
    u32 sum = line_fill(&l, values[count - 1u32]);
    if (misaligned(&l, 64uptr) != 0u32) return 100u32;
    return sum + values[count / 2u32];
}
#endif

global u32 test_entry() {
    if (spans($::runtime(10)) != 12u32) return 1u32;
    if (constant_span($::runtime(5)) != 7u32) return 2u32;
    if (lines($::runtime(3u32), $::runtime(4u32)) != 53160u32) return 3u32;
    if (bit_fields($::runtime(0x12345678u32)) != 25397u32) return 4u32;
#ifndef NO_VLA
    if (with_array($::runtime(9u32)) != 4216u32) return 5u32;
#endif
    return 0u32;
}

global u32 test_main() { return test_entry(); }
