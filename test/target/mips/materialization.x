// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 materialization_object[2];
static u32 materialization_local[2];
u32 materialization_external[2];

global u32 materialization_word() {
    return 0x1234abcdu32;
}

global u64 materialization_doubleword() {
    return 0x1122334455667788u64;
}

global f32 materialization_float(in f32 value) {
    return value + 1.2345f32;
}

global f64 materialization_double(in f64 value) {
    return value + 1.23456789f64;
}

global u32* materialization_absolute() {
    return &materialization_object[1u32];
}

global u32* materialization_page() {
    return &materialization_local[1u32];
}

global u32* materialization_got() {
    return &materialization_external[1u32];
}

[[noinline, runtime_only]]
global u32 materialization_label(in u32 which) {
    label target = which ? materialization_label::first : materialization_label::second;
    goto target;
first:
    return 11u32;
second:
    return 13u32;
}
