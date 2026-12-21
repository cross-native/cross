// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The join's test can move next to either incoming comparison.
[[noinline, runtime_only]] static i32 adjust(i32 x) { return x * 5; }

[[noinline]] global i32 branch(i64 a, i64 b, i32 choice) {
    u64 flag = choice ? (u64)(a < b) : (u64)(a > b);
    if (!flag) return 1;
    return adjust(choice);
}

[[noinline]] global u32 low_mask(u32 word, u32 count) {
    u32 bit = 1u32 << count;
    u32 mask = bit - 1u32;
    return word & mask;
}

[[noinline]] global u32 outside(i32 x) {
    u32 sign = x < 0;
    return (u32)x > 91u32 ? sign : (u32)x;
}

struct row { u32 key; u16 field; u16 tag; };

[[noinline]] global u32 digest(const struct row *p, u32 sum) {
    const struct row *end = p + 37;
    const struct row *cursor = p;
    while (cursor != end) {
        sum = sum * 3u32 + cursor->field;
        ++cursor;
    }
    return sum;
}

[[noinline]] global void mark(u32 word, u32 pos, u32 *dest) {
    u32 shifted = word >> pos;
    if ((shifted & 1u32) != 0u32) *dest = word;
}

[[noinline]] global u64 store(u32 *dest, u64 x, u64 y) {
    u64 product = x * y;
    u32 low = (u32)product;
    *dest = low;
    return product;
}

struct pair { u64 a; u64 b; };

[[noinline]] global u64 find(const struct pair *p, u32 bits) {
    u32 upper = bits >> 6u32;
    u32 index = upper & 31u32;
    return p[index].a;
}

[[noinline]] global u32 pick(const u32 *p, u32 choice, u32 alt) {
    u32 truth;
    if (choice) truth = (*p & 15u32) != 0u32;
    else truth = alt;
    if (truth) return *p;
    return 42u32;
}

[[noinline]] global u32 check(const u32 *p, u32 *q) {
    u32 number = *p;
    if (number == 17u32) *q = 2u32;
    return *q;
}

[[noinline]] global u32 jump(const u32 *p) {
    static const label steps[2] = {jump::stop, jump::add};
    u32 result = 0;
next:
    label target = steps[*p++];
    goto target;
add:
    result += 5u32;
    goto next;
stop:
    return result;
}

[[noinline]] global u32 loops(u32 *p, u32 x) {
    for (u32 i = 0; i < 3; ++i) x += p[i];
    for (u32 j = 0; j < 3; ++j) p[j] ^= x;
    return x;
}

#if $::has_instruction($::_addu) && $::has_instruction($::_ins)
// The tied input is temporary. Its result must survive the call.
[[noinline]] global u32 insert_field(u32 initial, u32 field) {
    u32 inserted = initial;
    $::_ins(inserted, field, 4, 8);
    return inserted + (u32)adjust((i32)field);
}
#endif
