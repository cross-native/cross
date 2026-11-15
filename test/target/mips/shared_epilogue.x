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
