// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef struct Row {
    u64 key;
    u64 payload;
    u8 mark;
} Row;

[[noinline]]
global const Row *offset(const Row *base, i32 relative) {
    return base + relative;
}

[[noinline]]
global u64 lookup(const Row *row, i32 index) {
    if (!(index <= -12)) {
        if (!(row->mark == 29u8)) return row->key;
        return row->payload;
    }
    return 7u64;
}

[[noinline]]
global u64 retain(const Row *row) {
    u8 id = row->mark;
    if (id == 37u8) return row->key;
    return row->payload + id;
}

[[noinline]]
global u64 observed(const volatile u8 *tag, const Row *row) {
    if (*tag == 29u8) return row->payload;
    return row->key;
}

[[noinline]]
global u64 choose(const Row *p, u32 mode, u32 packed) {
    if (mode == 0u32) return p[(packed >> 4u32) & 3u32].payload;
    if (mode == 1u32) return p[(packed >> 6u32) & 3u32].key;
    if (mode == 2u32) return p[(packed >> 8u32) & 3u32].payload;
    return 55u64;
}

[[noinline]] global u32 present(in u8 x) { return !((x & 13u32) == 0u32); }
[[noinline]] global u32 absent(in u8 x) { return !((x & 13u32) != 0u32); }
[[noinline]] global u32 different(in u32 x, in u32 y) { return !(x == y); }

[[noinline]]
global u32 both(in u32 x) {
    bool clear = (x & 13u32) == 0u32;
    return ((u32)clear << 4) | (u32)!clear;
}

[[noinline]] global u64 triple(in u64 x) { return x * 3u64; }
[[noinline]] global u64 read_next(in const u64 *p) { return *p + 1u64; }

[[noinline]] global u64 route(in u64 x) {
    if (x < 10u64) return triple(x);
    u64 copy = x;
    return read_next(&copy);
}

typedef struct Cell {
    i32 delta;
    u32 data;
} Cell;

[[noinline]] global const Cell *advance(in const Cell *p) {
    i32 n = p->delta;
    if (n == 0i32) return (const Cell *)0;
    return p + n;
}

[[noinline]] global u32 merge_bits(in const Cell *p, in u32 choose, in u32 fallback) {
    u32 yes;
    if (choose != 0u32) yes = (p->data & 15u32) != 0u32;
    else yes = fallback;
    if (yes) return p->data;
    return 42u32;
}

[[noinline]] global u32 keep_bits(in const Cell *p, in u32 choose, in u32 fallback) {
    u32 yes;
    if (choose != 0u32) yes = (p->data & 15u32) != 0u32;
    else yes = fallback;
    if (yes) return yes + 1u32;
    return 42u32;
}

[[noinline]] global u32 walk(in const u32 *p) {
    static const label steps[3] = {walk::halt, walk::add, walk::scale};
    u32 z = 0;
next:
    goto steps[*p++];
add:
    z += 5u32;
    goto next;
scale:
    z *= 3u32;
    goto next;
halt:
    return z;
}

typedef struct Pair { u64 first; u8 second; } Pair;
[[noinline]]
global void move_pair(Pair *base, u32 word) {
    u32 i = (word >> 13u32) & 127u32;
    u32 j = (word >> 4u32) & 127u32;
    base[j].first = base[i].first;
    base[j].second = base[i].second;
}

[[noinline, runtime_only]]
static u64 pick(const u64 *p, const u64 *q) {
    if (*p == 0u64) return *q;
    return q[1] ^ *p;
}

[[noinline]] global u32 adjust(u32 x) { return x >> 1u32; }

[[noinline, runtime_only]]
global u32 accumulate(const u32 *data, u32 n, u32 seed, u32 on_empty, u32 limit, u32 extra) {
    u32 s = seed;
    for (u32 i = 0; i < n; ++i) {
        u32 a = data[i];
        if (a == 0) return on_empty + adjust(s);
        s += adjust(a);
        if (s > limit) return adjust(s) + extra;
    }
    return s;
}

static i32 check_loop() {
    u32 a[4] = {6, 2, 4, 0};
    if (accumulate(a, 3, 1, 51, 9, 10) != 7) return 1;
    if (accumulate(a, 4, 1, 51, 9, 10) != 54) return 2;
    if (accumulate(a, 4, 1, 51, 4, 10) != 12) return 3;
    return 0;
}

// A signed dword can wrap before the pointer-width extension.
// A scaled unsigned word fits even at its maximum value.
[[noinline, runtime_only]] global u32 biased_word(const u8 *p, const i32 *i) {
    return *(const u32*)(p + ((iptr)(*i * 4) + 8));
}

[[noinline, runtime_only]] global u16 halfword(const u8 *p, const u16 *i) {
    return *(const u16*)(p + (iptr)(*i * 2));
}

static i32 check_address() {
    u32 dwords[4] = {41, 42, 43, 44};
    u16 words[3] = {0, 255, 65535};
    i32 index = -1;
    if (biased_word((const u8*)dwords, &index) != 42) return 1;
    index = 0x40000001;
    if (biased_word((const u8*)dwords, &index) != 44) return 2;
    u16 half = 2;
    if (halfword((const u8*)words, &half) != 65535) return 3;
    half = 1;
    return halfword((const u8*)words, &half) != 255;
}

// Seven values cross the switch, mostly unchanged. Calls in two
// arms should not displace the cursor used by every iteration.
[[noinline, runtime_only]]
global u32 interpret(const u8 *p, u32 count, u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g) {
    u32 steps = 0;
    while (steps < count) {
        switch (p[steps]) {
        case 0: a += adjust(b); break;
        case 1: b += adjust(c + 1u32); break;
        case 2: c += d ^ 3u32; break;
        case 3: d += e ^ 4u32; break;
        case 4: e += f ^ 5u32; break;
        case 5: f += g ^ 6u32; break;
        case 6: g += a ^ 7u32; break;
        case 7: a += b ^ 8u32; break;
        case 8: b += c ^ 9u32; break;
        case 9: c += d ^ 10u32; break;
        default: return steps;
        }
        ++steps;
    }
    return a + b + c + d + e + f + g;
}

[[noinline, runtime_only]] global u32 dispatch(const u8 *p, u32 n) {
    u8 x = *p;
    u32 z = x;
    switch (x) {
    case 1: case 7: return z + n;
    case 2: case 5: return z - n;
    case 3: case 6: return z ^ n;
    case 4: case 9: return z * n;
    default: return z | (n + 8);
    }
}
[[noinline, runtime_only]] global u32 parallel(const u16 *p, volatile u16 *q) {
    u16 x = *p;
    u32 z = x;
    *q = x;
    return z * z;
}

typedef void (*Callback)(u32 *p, u32 y);
[[noinline, runtime_only]] global void increment(u32 *p, u32 y) {
    *p += y;
}
[[noinline, runtime_only]] global void forward(Callback fn, u32 *p, u32 y) {
    if (*p) fn(p, y);
}
[[noinline, runtime_only]] global void local(Callback fn, u32 y) {
    fn(&y, y+1);
}
static i32 check_forward() {
    u32 v = 3;
    forward(increment,&v,7);
    if (v != 10) return 1;
    local(increment,3);
    return 0;
}

[[abi("sysv_abi")]]
global i32 test_entry() {
    const u8 ops[11] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    if (interpret(ops, 10, 1, 2, 3, 4, 5, 6, 7) != 78) return 40;
    if (interpret(ops, 11, 1, 2, 3, 4, 5, 6, 7) != 10) return 41;
    if (check_forward()) return 36;
    u16 hi = 65535, lo = 0;
    if (parallel(&hi, &lo) != 0xfffe0001u32 || lo != hi) return 37;
    u8 sel = 7;
    if (dispatch(&sel, 19) != 26) return 38;
    sel = 255;
    if (dispatch(&sel, 256) != 511) return 39;
    if (check_address()) return 35;
    if (check_loop()) return 34;
    u64 a[2] = {0u64, 7u64};
    u64 b[2] = {4u64, 13u64};
    if (pick(a, b) != 4u64 || pick(b, a) != 3u64) return 33;
    Pair pairs[3] = {{0, 0}, {73, 29}, {1, 1}};
    move_pair(pairs, 0xfff02020u32);
    if (pairs[2].first != 73 || pairs[2].second != 29) return 31;
    move_pair(pairs, 0x2010u32);
    if (pairs[1].first != 73 || pairs[1].second != 29) return 32;
    Row rows[4] = {{2u64, 5u64, 29u8}, {7u64, 11u64, 37u8},
                   {13u64, 17u64, 2u8}, {19u64, 23u64, 0u8}};
    if (offset(rows + 2, -2) != rows || offset(rows, 3) != rows + 3) return 1;
    if (lookup(rows, -11) != 5u64 || lookup(rows + 1, 4) != 7u64) return 2;
    if (lookup((const Row *)0, -12) != 7u64) return 3;
    if (retain(rows) != 34u64 || retain(rows + 1) != 7u64) return 4;
    if (choose(rows, 0u32, 0x1b0u32) != 23u64) return 5;
    if (choose(rows, 1u32, 0x1b0u32) != 13u64) return 6;
    if (choose(rows, 2u32, 0x1b0u32) != 11u64) return 7;
    if (choose((const Row *)0, 3u32, 0u32) != 55u64) return 8;
    if (observed(&rows[0].mark, rows) != 5u64 || observed(&rows[2].mark, rows) != 2u64) return 9;
    if (present(2) != 0 || present(11) != 1) return 10;
    if (absent(2) != 1 || absent(11) != 0) return 11;
    if (different(12, 12) != 0 || different(12, 11) != 1) return 12;
    if (both(2) != 16 || both(11) != 1) return 13;
    if (route(7) != 21 || route(10) != 11) return 14;
    Cell cells[3] = {{2, 32}, {0, 12}, {-1, 2}};
    if (advance(cells) != cells + 2 || advance(cells + 2) != cells + 1) return 15;
    if (advance(cells + 1) != (const Cell *)0) return 16;
    if (merge_bits(cells, 1, 3) != 42 || merge_bits(cells + 1, 1, 0) != 12) return 17;
    if (merge_bits(cells, 0, 3) != 32 || merge_bits(cells + 1, 0, 0) != 42) return 18;
    if (keep_bits(cells + 1, 1, 0) != 2 || keep_bits(cells, 0, 5) != 6) return 19;
    u32 steps[5] = {1, 2, 1, 2, 0};
    if (walk(steps) != 60 || walk(steps + 3) != 0) return 20;
    return 0;
}
