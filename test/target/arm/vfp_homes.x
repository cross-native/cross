// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Point { f32 x; f32 y; };

[[noinline]] global void seed(u32 *words, struct Point *a, struct Point *b, u32 i) {
    words[i] = 23;
    a->x = 3.0f32;
    a->y = 4.0f32;
    b->x = 5.0f32;
    b->y = 6.0f32;
}

[[noinline]] global f32 distance(const struct Point *a, const struct Point *b) {
    return a->x * b->x + a->y * b->y;
}

[[noinline]] global f32 probe(u32 i) {
    u32 words[512];
    struct Point a;
    struct Point b;
    seed(words, &a, &b, i);
    f32 scale = distance(&a, &b);
    return scale + a.x * b.y + b.x * a.y + (f32)words[i];
}

global i32 test_main() {
    return probe(48) != 100.0f32 || probe(501) != 100.0f32;
}
