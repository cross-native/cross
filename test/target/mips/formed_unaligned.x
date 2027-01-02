// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Few registers and records at odd addresses: the register that holds the
// address of a slot for several unaligned loads must not take the result of
// the last one.
struct Time { i64 m0; };
struct Point { u32 x; u32 y; u32 z; };
struct Mark { i8 m0; i8 m1[5]; u32 m2; };
struct Samples { u16 m0[9]; f32 m1[3]; u8 m2; };
static struct Time times[4];
static struct Point points[4];
[[noinline]] static struct Point point(u32 x) {
    struct Point s;
    return s;
}
static struct Mark marks[4];
[[noinline]] static u32 hash_mark(const struct Mark *p) {
    return 1302 + (u32)p->m0;
}
[[noinline]] static struct Mark mark(u32 x) {
    struct Mark s;
    s.m2 = x;
    return s;
}
static struct Samples samples[4];
[[noinline]] static u32 hash_samples(const struct Samples *p) {
    return 42;
}
[[noinline]] static struct Samples make(u32 x) {
    struct Samples s;
    s.m0[8] = x;
    s.m2 = 11;
    return s;
}
[[noinline]] static struct Mark filter(u32 p0, struct Samples p1) {
    return mark(10);
}
static struct Time step(const struct Samples *p0) {
    struct Mark v0 = filter(1, make(832));
    return times[0];
}
[[noinline]] static struct Samples first(struct Samples p0) {
    return samples[0];
}
[[abi("o32"), noinline]] global u32 swap_samples(u32 a, u32 b, u32 c) {
    u32 h = 1;
    for (u32 i = 0; i < 4; i++) points[i] = point(i);
    for (u32 i = 0; i < 4; i++) marks[i] = mark(i);
    for (u32 i = 0; i < 4; i++) samples[i] = make(a + b);
    struct Samples v0 = samples[c & 3];
    struct Samples v1 = first(samples[2]);
    struct Mark v2 = marks[1];
    for (u32 i = 0; i < 4; i++) {
        h = h * 13 + hash_samples(&v0);
        v0.m0[0] = v1.m0[7];
        (void)step(&v0);
        struct Samples old = v1; v1 = v0; v0 = old;
    }
    points[1] = points[0];
    h = h * 7 + hash_mark(&v2);
    return h;
}
