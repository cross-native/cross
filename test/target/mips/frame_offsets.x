// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Sample { i32 count; f32 low; f32 high; };
global void take_sample(i32 scale, struct Sample *sample);
global void advance(i32 *number);

[[noinline]] global f32 measured(i32 scale, i32 b, i32 c, f32 first, f32 last) {
    struct Sample sample;
    take_sample(scale, &sample);
    return sample.low * first + sample.high * last + (f32)sample.count;
}

[[noinline]] global i32 update_late(i32 a, i32 b, i32 c, i32 d, i32 e,
                                    i32 f, i32 g, i32 h, i32 i, i32 late) {
    i32 local = 3;
    advance(&local);
    advance(&late);
    return late - local + i;
}

// A variadic binding may expose the caller's argument area.
#ifdef O32_CURSOR
[[variadic(void *rest "arg_area")]]
#endif
[[noinline]] global i32 after_variadic(i32 a, i32 b, i32 c, i32 d, i32 last, ...) {
    i32 delta = 8;
    advance(&delta);
#ifdef O32_CURSOR
    delta += ((i32 *)rest)[0];
#endif
    return last + delta;
}

global i32 test_entry() {
    if (measured(6, 0, 0, 2.0f32, 3.0f32) != 52.0f32) return 1;
    if (update_late(0, 1, 2, 3, 4, 5, 6, 7, 4, 15) != 16) return 2;
    i32 expected = 37;
#ifdef O32_CURSOR
    expected += 19;
#endif
    if (after_variadic(1, 2, 3, 4, 22, 19) != expected) return 3;
    return 0;
}
