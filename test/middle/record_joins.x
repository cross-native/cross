// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct byte { u8 x; };
struct pair { u32 x, y; };
struct point { f32 x, y, z; };
struct sample { struct point p; f32 weight; };
struct row { u32 a[50]; };

// Folding the inner call reads a const record. The return has the
// unqualified type even when both arms read the same constant.
struct triple { u64 x[3]; };
static struct triple repeat(u64 v) { return (struct triple){{ v, v, v }}; }
static struct triple fixed(u32 k) { return repeat(37); }
global struct triple choose_fixed(u32 k) { return k ? fixed(k) : fixed(k + 1); }

global struct point origin = { 1, 2, 3 };
global struct row rows[2];
static volatile struct byte flag = { 47 };
static u32 calls;

[[noinline]] global u32 combine(const struct pair *a, const struct pair *b, u32 k) {
    struct pair p = k ? *a : *b;
    return p.x ^ p.y;
}

[[noinline]] global f32 moment(const struct point *p, f32 w) {
    struct sample s;
    s.p = p ? *p : origin;
    s.weight = w;
    return s.p.x + s.p.y * s.p.z + s.weight;
}

[[always_inline]] static struct point choose(const struct point *p, u32 k) {
    if (!k) return origin;
    if (k == 1) return *p;
    struct point local = { 9, 4, 6 };
    return local;
}

[[noinline]] global f32 sum_point(const struct point *p, u32 k) {
    struct point q = choose(p, k);
    return q.x + q.y + q.z;
}

[[noinline]] global struct point same(struct point p, u32 k) {
    return k > 4 ? p : (3 > 7 ? origin : p);
}

[[noinline]] static struct byte count(u8 x) {
    calls++;
    return (struct byte){ x };
}

[[noinline]] static u8 small(u32 k) {
    struct byte local = { 5 };
    struct byte choice = k ? (k == 1 ? count(21) : flag) : local;
    return choice.x;
}

[[noinline]] static u32 exchange(u32 n) {
    struct point a = { 4, 5, 6 };
    struct point b = origin;
    for (u32 i = 0; i < n; ++i) {
        struct point old = a;
        a = (i & 1) ? a : b;
        b = (i & 1) ? b : old;
    }
    return (u32)(a.y * 10 + b.z);
}

[[noinline]] static struct row fetch(u32 index) {
    calls++;
    return rows[index];
}

[[noinline]] global void replace(struct row *dest, const struct row *p, u32 k) {
    *dest = k ? *p : rows[0];
}

[[always_inline]] static struct row read_row(const struct row *p, u32 k) {
    if (k) return *p;
    return rows[1];
}

// A return value remains a snapshot when the assignment overlaps its source.
[[noinline]] static void slide(struct row *dest, const struct row *p, u32 k) {
    *dest = read_row(p, k);
}

[[noinline]] static u32 large(u32 k, u32 index) {
    struct row x = k ? fetch(k & 1) : rows[0];
    return x.a[index];
}

// Both results must survive calls. The second use sees the original
// lanes even after the first call has overwritten the result registers.
struct quad { f32 a, b, c, d; };

[[noinline]] global struct quad series(f32 x) {
    return (struct quad){ x, x + 1, x + 2, x + 3 };
}

[[noinline]] global f32 weighted(struct quad x, struct quad y) {
    return x.a + x.b * 2 + x.c * 3 + x.d * 4 + y.a + y.b + y.c + y.d;
}

[[noinline]] global f32 relay(f32 a) {
    struct quad x = series(a);
    struct quad y = series(a + 4);
    return weighted(x, y) + weighted(y, x);
}

[[noinline]] global f32 update_lane(f32 a) {
    struct quad x = series(a);
    x.d = a;
    return weighted(x, x);
}

struct words { u64 lo, hi; };

[[noinline, runtime_only]]
global u64 update_words(struct words *dest, const struct words *source, u32 which) {
    static const label route[2] = {low, high};
    struct words v = *source;
    goto route[which & 1];
low:
    v.lo += 1;
    goto done;
high:
    v.hi += 2;
done:
    *dest = v;
    return v.lo ^ v.hi;
}

// The halves may have been stored one by one just before.
[[noinline, runtime_only]]
global void copy_words(struct words *dest, const struct words *source, u32 index) {
    dest[index] = source[1];
}

[[noinline, runtime_only]]
global void copy_lanes(struct quad *dest, const struct quad *source, u32 index) {
    dest[index] = source[1];
}

// These stores feed one copy. The reload should not wait for both
// stores when their values are still available.
[[noinline, runtime_only]]
global void copy_updated(struct pair *dest, struct pair *p, u32 a, u32 b) {
    p->x = a;
    p->y = b;
    *dest = *p;
}

[[noinline, runtime_only]]
global void copy_partial(struct quad *dest, struct quad *p, f32 a, f32 b) {
    p->a = a;
    p->b = b;
    *dest = *p;
}

[[noinline, runtime_only]]
global u32 copy_later(struct pair *dest, struct pair *p, u32 a, u32 b) {
    p->x = a;
    p->y = b;
    for (u32 i = 0; i < 6; ++i) a = (a * 33) ^ (a >> 7);
    *dest = *p;
    return a;
}

global i32 test_entry() {
    struct words list[2] = {{ 1, 2 }, { 3, 4 }};
    list[1].hi = $::runtime(5u64);
    copy_words(list, list, 0);
    if (list[0].lo != 3 || list[0].hi != 5 || list[1].lo != 3 || list[1].hi != 5) return 17;
    struct quad lanes[2] = {{ 1, 2, 3, 4 }, { 5, 6, 7, 8 }};
    lanes[1].c = $::runtime(9.0f32);
    copy_lanes(lanes, lanes, 0);
    if (lanes[0].a != 5 || lanes[0].c != 9 || lanes[0].d != 8) return 18;
    copy_partial(lanes, &lanes[1], 13, 15);
    if (lanes[0].a != 13 || lanes[0].b != 15 || lanes[0].c != 9 || lanes[0].d != 8) return 19;
    struct pair first, second;
    copy_updated(&first, &second, 7, 11);
    if (first.x != 7 || first.y != 11 || second.y != 11) return 20;
    copy_updated(&first, &first, 13, 23);
    if (first.x != 13 || first.y != 23) return 21;
    copy_later(&first, &second, 3, 31);
    if (first.x != 3 || first.y != 31) return 22;
    struct words input = { 6, 11 }, result;
    if (update_words(&result, &input, 0) != 12 || result.lo != 7 || result.hi != 11) return 15;
    if (update_words(&result, &result, 1) != 10 || result.lo != 7 || result.hi != 13) return 16;
    if (relay($::runtime(1.0f32)) != 136) return 13;
    if (update_lane($::runtime(1.0f32)) != 25) return 14;
    if (choose_fixed(0).x[1] != 37 || choose_fixed(8).x[2] != 37) return 12;
    struct pair pair = { 9, 12 };
    if (combine(&pair, 0, 1) != 5 || combine(0, &pair, 0) != 5) return 11;
    struct point p = { 7, 8, 9 };
    if (moment(&p, 3) != 82 || moment(0, 2) != 9) return 1;
    if (sum_point(0, 0) != 6 || sum_point(&p, 1) != 24 || sum_point(0, 2) != 19) return 2;
    if (same(p, 1).x != 7 || same(p, 9).z != 9) return 3;
    calls = 0;
    if (small(0) != 5 || small(1) != 21 || small(2) != 47 || calls != 1) return 4;
    if (exchange(0) != 53 || exchange(1) != 26 || exchange(3) != 53 || exchange(6) != 26)
        return 5;
    for (u32 i = 0; i < 50; ++i) {
        rows[0].a[i] = i + 17;
        rows[1].a[i] = 80 - i;
    }
    if (large(0, 22) != 39 || large(3, 22) != 58 || calls != 2) return 6;
    replace(&rows[1], &rows[1], 1);
    for (u32 i = 0; i < 50; ++i) if (rows[1].a[i] != 80 - i) return 7;
    replace(&rows[1], 0, 0);
    for (u32 i = 0; i < 50; ++i) if (rows[1].a[i] != i + 17) return 8;
    u32 data[51];
    for (u32 i = 0; i < 51; ++i) data[i] = i;
    slide((struct row *)&data[1], (struct row *)data, 1);
    for (u32 i = 0; i < 50; ++i) if (data[i + 1] != i) return 9;
    slide((struct row *)data, (struct row *)&data[1], 1);
    for (u32 i = 0; i < 50; ++i) if (data[i] != i) return 10;
    return 0;
}

global i32 test_main() { return test_entry(); }
