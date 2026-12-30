// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 checkpoint;
global volatile u32 status;

[[noinline]] global u32 change(in u32 input) {
    status = input + 3;
    return status;
}

[[noinline]] global u32 recover(in u32 incoming, in u32 control) {
    u32 doubled = incoming * 2;
    checkpoint = doubled;
    u32 actual = change(control + 100);
    checkpoint = actual;
    return actual;
}

[[noinline]] global u32 discard_input(in u32 ignored, in u32 used) {
    return change(used);
}

global u32 other(in u32 value);

// Once the parameter has a new value, its incoming one describes nothing.
[[noinline]] global u32 reassign(in u32 given) {
    u32 sum = given * 31u32 + 5u32;
    given = other(sum);
    sum = sum ^ given;
    sum = sum * 31u32 + 7u32;
    return sum ^ (sum >> 3u32);
}

// Both results arrive in the same register, once in each pass.
[[noinline]] global u32 repeat(in u32 count) {
    u32 sum = 7u32;
    for (u32 pass = 0u32; pass < count; pass = pass + 1u32) {
        u32 early = other(sum);
        sum = sum * 31u32 + early;
        u32 later = other(pass);
        sum = sum ^ later;
        sum = sum + (sum >> 5u32) * pass;
    }
    return sum;
}
