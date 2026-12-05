// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global i32 calls = 0;

[[noinline]] global void note(i32 v) { calls = calls + v; }

// The framed path returns through its own copy of the epilogue and the
// early exit needs no frame, so nothing reaches a shared epilogue.
[[noinline]] global i32 early_or_call(i32 a, i32 b, i32 c) {
    if (c > 0) {
        note(1);
        return a * b + 7;
    }
    return c;
}

// Several framed returns share one epilogue at a size goal.
[[noinline]] global i32 shared_exits(i32 a, i32 c) {
    note(a);
    if (c > 0) {
        note(c);
        return a + c;
    }
    if (c < -5) {
        note(-c);
        return a - c;
    }
    note(2);
    return a;
}

[[noinline]] static u32 record_sample(in u32 value) {
    note((i32)value);
    return value >> 2;
}

[[noinline]] global u32 guarded_adjustment(in u32 value, in u32 extra) {
    u32 sum = value + (record_sample(value) & 3u32);
    if (sum >= 100u32) {
        sum = sum - 100u32 + (record_sample(extra) & 1u32);
    }
    return sum ^ (value & extra);
}

global u32 test_entry() {
    calls = 0;
    if (guarded_adjustment(48u32, 12u32) != 48u32 || calls != 48) return 1u32;
    if (guarded_adjustment(103u32, 12u32) != 1u32 || calls != 163) return 2u32;
    return 0u32;
}
