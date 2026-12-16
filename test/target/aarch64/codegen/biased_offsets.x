// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 lanes [[vector_size(16)]];

// From the page at 73728, first and last are at -256 and +3839.
// The two words straddle the page and the vectors can also pair.
struct page {
    u8 pad[73472];
    u8 first;
    u16 half;
    u32 word;
    u64 wide;
    lanes a;
    lanes b;
    u8 gap[204];
    u32 left;
    u32 right;
    u32 [[atomic]] state;
    u8 tail[3831];
    u8 last;
    u8 next;
};

static struct page data;
static u32 words[20000];

[[noinline, runtime_only]]
global void write_fields(in struct page *p, in u32 n, in lanes v) {
    p->first = (u8)n;
    p->half = (u16)(n + 1);
    p->word = n + 2;
    p->wide = (u64)n << 33;
    p->a = v;
    p->b = v + v;
    p->left = n;
    p->right = n + 3;
    p->last = (u8)(n + 4);
}

[[noinline, runtime_only]]
global u64 read_fields(in const struct page *p) {
    lanes sum = p->a + p->b;
    return p->wide + p->first + p->half + p->word + p->left + p->right + p->last + sum[3];
}

[[noinline, runtime_only]]
global void update(in volatile struct page *p, in u32 n) {
    for (u32 i = 0; i < n; ++i) {
        p->left += p->right;
        p->first = p->last;
    }
}

[[noinline, runtime_only]]
global u32 publish(in struct page *p, in u32 n) {
    $::atomic_store(&p->state, n, $::memory::release);
    return $::atomic_load(&p->state, $::memory::acquire);
}

[[noinline, runtime_only]]
global void negative(in u32 *p, in u32 n) {
    p[-16385] = p[-16386] + n;
    p[-16384] = n;
}

// A small displacement can already use the pointer returned to the caller.
[[noinline, runtime_only]]
global u32 *keep(in u32 *p, in u32 n) {
    u32 *q = p + 18000;
    q[1] = n;
    return q;
}

// The base changes on each trip.
[[noinline, runtime_only]]
global u32 moving(in volatile u32 *p, in u32 n) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) {
        sum += p[16385];
        ++p;
    }
    return sum;
}

global u32 test_main() {
    lanes v = (lanes)0u32;
    v[3] = 11;
    data.next = 99;
    write_fields(&data, 7, v);
    if (data.first != 7 || data.half != 8 || data.word != 9 ||
        data.wide != (7u64 << 33) || data.a[3] != 11 || data.b[3] != 22 ||
        data.left != 7 || data.right != 10 || data.last != 11 || data.next != 99) return 1;
    if (read_fields(&data) != (7u64 << 33) + 85) return 2;
    update(&data, 0);
    if (data.first != 7 || data.left != 7) return 3;
    update(&data, 5);
    if (data.first != 11 || data.left != 57 || data.right != 10) return 4;
    if (publish(&data, 42) != 42 || data.state != 42) return 5;
    words[0] = 3;
    negative(&words[16386], 16);
    if (words[1] != 19 || words[2] != 16) return 6;
    words[16385] = 4;
    words[16386] = 5;
    words[16387] = 9;
    if (moving(words, 3) != 18) return 7;
    if (keep(words, 23) != &words[18000] || words[18001] != 23) return 8;
    return 0;
}
