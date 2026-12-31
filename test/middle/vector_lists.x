// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Brace lists for vectors: static, automatic, and volatile objects, compound
// literals, members and elements, bases, ranges, and replaced lanes.
typedef i32 word4 [[vector_size(16)]];
typedef u8 byte8 [[vector_size(8)]];
typedef f32 float8 [[vector_size(32)]];
struct line { i32 tag; word4 v; byte8 b; };
struct page { struct line lines[2]; float8 f; };

static word4 down = {4, 3, 2, 1};
static const word4 up = {1, 2, 3, 4};
static const word4 changed = {up, [1] = 20};
static const struct line fixed = {1, .v = up, .v[2] = 9, .b = {[0 ... 6] = 5, 6}};

$::static_assert(((word4){1, 2, 3})[2] == 3 && ((word4){1, 2, 3})[3] == 0, "lanes in order");
$::static_assert(changed[0] == 1 && changed[1] == 20 && changed[3] == 4, "a base");
$::static_assert(((struct line){.v = up + up, .v[0] = 9}).v[0] == 9, "a replaced lane");
$::static_assert(((struct line){.v = up + up, .v[0] = 9}).v[1] == 4, "a kept lane");

static i32 calls;
[[noinline]] static i32 next(void) { return ++calls; }
[[noinline]] static void twice(word4 *v) { *v = *v + *v; }

// Every lane of these lists is alike, wherever the index comes from.
[[noinline]] static i32 lane(i32 n) {
    const word4 none = {}, same = {7, 7, 7, 7};
    return none[n & 3] + same[n & 3];
}

[[noinline]] static i32 digits(const struct line *l) {
    i32 result = l->tag;
    for (i32 i = 0; i < 4; ++i) result = result * 10 + l->v[i];
    for (i32 i = 0; i < 8; ++i) result = result * 3 + l->b[i];
    return result;
}

global i32 test_main() {
    if (digits(&fixed) != 11294 * 6561 + 5 * (6558 / 2) + 6) return 1;
    word4 v = down;
    twice(&v);
    struct line l = {.tag = 2, .v = v, .v[3] = 7, .b = {1, 2, 3}};
    if (l.v[0] != 8 || l.v[1] != 6 || l.v[2] != 4 || l.v[3] != 7) return 2;
    if (l.b[2] != 3 || l.b[3] != 0) return 3;

    // The entries run in order, a range's value once.
    const word4 w = {v, [0] = next(), [2] = next()};
    if (w[0] != 1 || w[1] != 6 || w[2] != 2 || w[3] != 2) return 4;
    const word4 r = {[1 ... 3] = next(), [0] = next()};
    if (r[0] != 4 || r[1] != 3 || r[2] != 3 || r[3] != 3 || calls != 4) return 5;

    const struct page p = {{{.v = {[1] = 5}}, l}, {1.5, [7] = 2}};
    if (p.lines[0].v[0] != 0 || p.lines[0].v[1] != 5 || p.lines[1].v[3] != 7) return 6;
    if (p.f[0] != 1.5 || p.f[1] != 0 || p.f[7] != 2) return 7;
    volatile word4 q = {1, next()};
    if (q[0] != 1 || q[1] != 5 || q[2] != 0) return 8;
    l = (struct line){.v = l.v + l.v, .v[1] = l.v[0]};
    if (l.v[0] != 16 || l.v[1] != 8 || l.v[2] != 8 || l.v[3] != 14 || l.tag != 0) return 9;
    word4 *literal = &(word4){1, 2, 3, next()};
    (*literal)[0] += 1;
    if ((*literal)[0] != 2 || (*literal)[3] != 6) return 10;
    const word4 table[3] = {[0 ... 1] = {7, [3] = 8}, {next()}};
    if (table[1][0] != 7 || table[1][3] != 8 || table[0][3] != 8) return 11;
    if (lane(calls) != 7) return 13;
    return table[2][0] == 7 && table[2][1] == 0 ? 0 : 12;
}

global i32 test_entry() { return test_main(); }
