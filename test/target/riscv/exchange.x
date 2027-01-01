// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global f32 rotate(f32 a, f32 b, u32 n) {
    while (n != 0) {
        f32 tmp = a;
        a = b;
        b = tmp;
        n -= 1;
    }
    return a - b;
}

global i32 test_main() {
    return rotate(1.0f32, 2.0f32, 3) != 1.0f32 || rotate(1.0f32, 2.0f32, 4) != -1.0f32;
}
