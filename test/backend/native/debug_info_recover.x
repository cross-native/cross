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
