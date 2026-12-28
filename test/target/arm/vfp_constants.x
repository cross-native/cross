// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global f64 translate(f64 x) {
    return (x + 0x1.123456789abcdp0) * -0x1.1111111111111p1;
}

global i32 test_main() {
    if (translate(0.0) >= -2.0) return 1;
    if (translate(-0x1.123456789abcdp0) != 0.0) return 2;
    if (translate(1.0 - 0x1.123456789abcdp0) != -0x1.1111111111111p1) return 3;
    return 0;
}
