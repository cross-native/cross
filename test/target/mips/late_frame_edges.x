// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 step(in u32 x);
global u32 (*dispatch)(in u32);

[[naked, clobber("t2")]]
static u32 fixed_mix(in u32 a "t1", in u32 b "t0") -> "v1" {
    register u32 result "v1", scratch "t2";
    register void *link "ra";
    $::_sll(scratch, b, 2);
    $::_xor(result, a, scratch);
    $::_jr(link);
}

[[noinline, runtime_only]]
global u32 fixed_or_ordinary(in u32 a, in u32 b, in u32 path) {
    u32 before = a + b;
    u32 result = path ? fixed_mix(b, a) : step(b);
    return (before + result) ^ a;
}

[[noinline, runtime_only]]
global u32 tail_or_literal(in u32 x) {
    if (!x) return 0xabcd8000u32;
    [[musttail]] return step(x);
}

[[noinline, runtime_only]]
global u32 frame_paths(in u32 x, in u32 y, in u32 paths) {
    if (!paths) return 0x81238000u32;
    if (paths == 1) return dispatch(y);
    u32 z = step(x);
    if (paths == 2) return dispatch(z + y);
    if (paths == 3) return z ^ x;
    return step(y) + x + z;
}

[[noinline, runtime_only]]
global u32 nested_frames(in u32 x, in u32 paths) {
    u32 saved = step(x);
    return frame_paths(x, saved, paths) ^ saved;
}

global i32 test_entry() {
    dispatch = &step;
    // step(11) = 40. The indirect callee overwrites all volatile GPRs.
    if (nested_frames(11, 0) != (0x81238000u32 ^ 40u32)) return 1;
    if (nested_frames(11, 1) != (127u32 ^ 40u32)) return 2;
    if (nested_frames(11, 2) != (247u32 ^ 40u32)) return 3;
    if (nested_frames(11, 3) != 11u32) return 4;
    if (nested_frames(11, 4) != (178u32 ^ 40u32)) return 5;
    if (tail_or_literal(0) != 0xabcd8000u32 || tail_or_literal(13) != 46) return 6;
    if (fixed_or_ordinary(7, 5, 0) != (34u32 ^ 7u32) ||
        fixed_or_ordinary(7, 5, 1) != (37u32 ^ 7u32)) return 7;
    return 0;
}
