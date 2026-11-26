// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 compare_unsigned(in u32 left, in u32 right) {
    return left >= right;
}

global u32 compare_signed(in i32 left, in i32 right) {
    return left <= right;
}

global u32 compare_equal(in u32 left, in u32 right) {
    return left == right;
}

global u32 compare_immediate(in i32 left) {
    return left == -300;
}

global u64 extend_word(in u32 left) {
    return (u64)left;
}
