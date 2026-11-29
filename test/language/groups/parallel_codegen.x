// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] static i32 step_again(in i32 value);

[[noinline]] static i32 step(in i32 value) {
    if (value <= 0) return value;
    return step_again(value - 2) + value;
}

[[noinline]] static i32 step_again(in i32 value) {
    if (value <= 0) return 0;
    return step(value - 1) ^ value;
}

[[noinline]] static i32 adjust(in i32 value) {
    return value ^ 17;
}

global i32 parallel_entry(in i32 value) {
    return adjust(value) + step(value);
}

global i32 another_entry(in i32 value) {
    return step_again(value) - adjust(value);
}
