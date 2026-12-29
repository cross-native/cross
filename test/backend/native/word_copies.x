// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Record { u32 a[28]; };
struct Short { u32 a[9]; };
struct Medium { u32 a[23]; };
struct Long { u32 a[51]; };
[[noinline]] global void transfer(struct Record *d, const struct Record *s) { *d = *s; }
[[noinline]] global struct Short produce(const struct Short *s) { return *s; }
[[noinline]] global struct Medium pick(const struct Medium *p) { return *p; }
[[noinline]] global void many(struct Long *d, const struct Long *s) { *d = *s; }

// The caller may pass the fresh result of produce directly, but the
// callee must get its own copy of an argument still in use.
[[noinline]] global u32 change(struct Short v, u32 i) {
    v.a[i] += 17;
    return v.a[1];
}

[[noinline]] global u32 bump(u32 a) { return a + 13; }
[[noinline]] global void short_transfer(struct Short *d, const struct Short *s, u32 *answer, u32 x, u32 y) {
    u32 z = bump(x);
    *answer = z + x + y;
    struct Short tmp = produce(s);
    *d = tmp;
}

// The callee reads the old destination through the last argument.
// Its stores must finish before the caller replaces the object.
[[noinline]] global struct Record rotate(u32 n, const struct Record *src) {
    struct Record result;
    for (u32 i = 0; i < 28; ++i) result.a[i] = src->a[(i + n) % 28];
    return result;
}

global i32 test_main() {
    struct Record r = {{0}}, dst;
    struct Short a = {{0}};
    struct Medium m = {{0}};
    struct Long v = {{0}}, w;
    for (u32 i = 0; i < 28; i++) r.a[i] = 37 + i;
    for (u32 i = 0; i < 9; i++) a.a[i] = 3 * i;
    for (u32 i = 0; i < 51; i++) v.a[i] = 91 - i;
    for (u32 i = 0; i < 23; i++) m.a[i] = 91 + i;
    struct Medium n = pick(&m);
    transfer(&dst, &r);
    struct Short b = produce(&a);
    u32 sum = 0;
    struct Short c;
    short_transfer(&c, &a, &sum, 7, 9);
    if (sum != 36) return 4;
    if (change(produce(&a), 1) != 20 || change(b, 1) != 20) return 6;
    many(&w, &v);
    for (u32 i = 0; i < 28; i++) if (dst.a[i] != 37 + i) return 1;
    for (u32 i = 0; i < 9; i++) if (b.a[i] != 3 * i || c.a[i] != 3 * i) return 2;
    for (u32 i = 0; i < 51; i++) if (w.a[i] != 91 - i) return 3;
    for (u32 i = 0; i < 23; i++) if (n.a[i] != 91 + i) return 5;
    dst = rotate(3, &dst);
    for (u32 i = 0; i < 28; ++i) if (dst.a[i] != 37 + (i + 3) % 28) return 7;
    return 0;
}
