// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef f64 Doubles [[vector_size(32)]];

[[noinline]]
static f64 sum(const Doubles *input) {
    Doubles v = *input + *input;
    return v[0] + v[1] + v[2] + v[3];
}

[[noinline]]
static f64 maximum(const Doubles *input) {
    Doubles v = *input + *input;
    f64 m = v[0];
    m = v[1] > m ? v[1] : m;
    m = v[2] > m ? v[2] : m;
    return v[3] > m ? v[3] : m;
}

global i32 test_entry() {
    Doubles v;
    v[0] = 1.0;
    v[1] = 2.0;
    v[2] = $::runtime(8.0);
    v[3] = 4.0;
    return (sum(&v) != 30.0) + 2 * (maximum(&v) != 16.0);
}
