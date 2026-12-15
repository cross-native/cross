// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct sample { i32 dx; i32 dy; i32 step; };

[[noinline, runtime_only]]
global const struct sample *walk(in const struct sample *origin, in u32 start, in i32 target) {
    const struct sample *point = origin + start;
    while (point->dx != target) {
        i32 step = point->step;
        if (step == 0) return (const struct sample *)0;
        point += step;
    }
    return point;
}

global u32 test_main() {
    struct sample trail[4] = {{5, 0, 2}, {4, 0, 0}, {3, 1, 1}, {1, 2, -2}};
    if (walk(trail, 0, 5) != trail) return 1;
    if (walk(trail, 2, 4) != trail + 1) return 2;
    if (walk(trail, 0, 2) != (const struct sample *)0) return 3;
    return 0;
}
