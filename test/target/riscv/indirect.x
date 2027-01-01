// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef void (*Callback)(u32 x);
global volatile u32 result;

[[noinline]] static void add(u32 x) { result += x; }

[[noinline]] global void invoke(Callback f) {
    add(1);
    f(2);
    f(4);
    f(8);
}

global i32 test_main() {
    invoke(add);
    return result != 15;
}
