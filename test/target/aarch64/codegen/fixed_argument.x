// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]] global f64 add(in f64 x, in f64 y, in f64 z) {
    return x + y + z;
}

[[noinline, runtime_only]] global f64 call(in f64 x) {
    return add(x, x, 7.0);
}

global i32 test_main() {
    return call(2.0) != 11.0;
}
