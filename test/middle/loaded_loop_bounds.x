// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 count;
global volatile u32 volatile_count;
global u32 [[atomic]] atomic_count;
global u64 separate[64];

struct Buffer {
    u32 count;
    u32 data[64];
    u32 source[64];
};

[[noinline]]
global u32 sum_global(in const u32 *src) {
    u32 sum = 0;
    for (u32 i = 0; i < count; ++i) sum += src[i];
    return sum;
}

[[noinline]]
global u32 sum_pointer(in const u32 *src, in const u32 *n) {
    u32 sum = 0;
    for (u32 i = 0; i < *n; ++i) sum += src[i];
    return sum;
}

[[noinline]]
global u32 sum_member(in const struct Buffer *p) {
    u32 sum = 0;
    for (u32 i = 0; i < p->count; ++i) sum += p->source[i];
    return sum;
}

[[noinline]]
global void fill_global(in u64 v) {
    for (u32 i = 0; i < count; ++i) separate[i] = v;
}

[[noinline]]
global void fill_typed(in u64 *dst, in const u32 *n, in u64 v) {
    for (u32 i = 0; i < *n; ++i) dst[i] = v;
}

[[noinline]]
global void fill_member(in struct Buffer *p, in u32 v) {
    for (u32 i = 0; i < p->count; ++i) p->data[i] = v;
}

[[noinline]]
global void copy_member(in struct Buffer *p) {
    for (u32 i = 0; i < p->count; ++i) p->data[i] = p->source[i];
}

[[noinline]]
global u32 sum_and_copy_member(in struct Buffer *p) {
    u32 sum = 0;
    for (u32 i = 0; i < p->count; ++i) {
        u32 value = p->source[i];
        p->data[i] = value;
        sum += value;
    }
    return sum;
}

[[noinline]]
global void fill_alias(in u32 *dst, in const u32 *n) {
    for (u32 i = 0; i < *n; ++i) dst[i] = 0;
}

[[noinline]]
global void fill_overlapping_range(in struct Buffer *p) {
    for (u32 i = 0; i < p->data[1]; ++i) p->data[i] = 0;
}

[[noinline]]
global void fill_same_member(in struct Buffer *p) {
    for (u32 i = 0; i < p->count; ++i) p->count = p->source[i];
}

[[noinline]]
static void set_count(in u32 n) {
    count = n;
}

[[noinline]]
static void set_other(in u32 n) {
    separate[63] = n;
}

[[noinline]]
global u32 sum_writing_call(in const u32 *src) {
    u32 sum = 0;
    for (u32 i = 0; i < count; ++i) {
        sum += src[i];
        set_count(sum);
    }
    return sum;
}

[[noinline]]
global u32 sum_disjoint_call(in const u32 *src) {
    u32 sum = 0;
    for (u32 i = 0; i < count; ++i) {
        sum += src[i];
        set_other(sum);
    }
    return sum;
}

[[noinline]]
global u32 sum_volatile(in const u32 *src) {
    u32 sum = 0;
    for (u32 i = 0; i < volatile_count; ++i) {
        sum += src[i];
        volatile_count = sum;
    }
    return sum;
}

[[noinline]]
global u32 sum_atomic(in const u32 *src) {
    u32 sum = 0;
    for (u32 i = 0; i < $::atomic_load(&atomic_count, $::memory::acquire); ++i) {
        sum += src[i];
        $::atomic_store(&atomic_count, sum, $::memory::release);
    }
    return sum;
}

[[noinline]]
global u32 sum_guarded(in const u32 *src, in const u32 *n, in u32 limit) {
    u32 sum = 0;
    for (u32 i = 0; i < limit; ++i) {
        if (i >= *n) break;
        sum += src[i];
    }
    return sum;
}

// The store can change the next bound. The index itself cannot wrap.
[[noinline]] global i32 ascending(in i32 *data, in const i32 *limit) {
    i32 i = -2;
    for (; i < *limit; i += 2) data[i] -= 3;
    return i;
}

[[noinline]] global void descending(in i32 *data, in const i32 *limit) {
    i32 i = 4;
    do {
        data[i] += 3;
        i -= 2;
    } while (i > *limit);
}

global i32 test_entry() {
    i32 values[8] = {3, 0, 5, 0, 1, 0, 2, 0};
    if (ascending(values + 2, values + 2) != 2 ||
        values[0] != 0 || values[2] != 2 || values[4] != 1) return 15;
    if (ascending(values + 2, values) != 0 || values[0] != -3) return 16;
    if (ascending(values + 2, values) != -2 || values[0] != -3) return 17;
    descending(values + 2, values + 4);
    if (values[6] != 5 || values[4] != 4 || values[2] != 2) return 18;
    descending(values + 2, values);
    if (values[6] != 8 || values[4] != 7 || values[2] != 5 || values[0] != 0) return 19;

    struct Buffer p;
    u64 dst[64];
    for (u32 i = 0; i < 64; ++i) p.source[i] = i + 1;
    // Cover zero, one and both sides of 128-bit and 256-bit vector widths.
    for (u32 n = 0; n <= 17; ++n) {
        count = n;
        p.count = n;
        dst[n] = 99;
        separate[n] = 99;
        p.data[n] = 99;
        u32 expected = (n * (n + 1)) / 2;
        if (sum_global(p.source) != expected ||
            sum_pointer(p.source, &n) != expected ||
            sum_member(&p) != expected ||
            sum_disjoint_call(p.source) != expected) return 1;
        fill_global(11);
        fill_typed(dst, &n, 12);
        fill_member(&p, 13);
        for (u32 i = 0; i < n; ++i)
            if (separate[i] != 11 || dst[i] != 12 || p.data[i] != 13) return 2;
        copy_member(&p);
        for (u32 i = 0; i < n; ++i)
            if (p.data[i] != i + 1) return 3;
        fill_member(&p, 0);
        if (sum_and_copy_member(&p) != expected) return 13;
        for (u32 i = 0; i < n; ++i)
            if (p.data[i] != i + 1) return 14;
        if (separate[n] != 99 || dst[n] != 99 || p.data[n] != 99) return 4;
    }

    p.data[0] = 5;
    p.data[1] = 9;
    fill_alias(p.data, p.data);
    if (p.data[0] != 0 || p.data[1] != 9) return 5;
    p.data[2] = 9;
    fill_overlapping_range(&p);
    if (p.data[1] != 0 || p.data[2] != 9) return 6;
    p.count = 5;
    fill_same_member(&p);
    if (p.count != 1) return 7;
    count = 5;
    if (sum_writing_call(p.source) != 1) return 8;
    volatile_count = 5;
    if (sum_volatile(p.source) != 1) return 9;
    $::atomic_store(&atomic_count, 5u32, $::memory::release);
    if (sum_atomic(p.source) != 1) return 10;
    if (sum_guarded(0, 0, $::runtime(0u32)) != 0) return 11;
    if (sum_guarded(p.source, &p.count, 4) != 1) return 12;
    return 0;
}

global i32 test_main() {
    return test_entry();
}
