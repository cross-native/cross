// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("sysv_abi")]]
static i32 peek(in void *list) {
    void *copy = $::variadic_copy(list, "two-banks");
    if ($::variadic_next(copy, i64, "two-banks") != 100) return 3;
    if ($::variadic_next(copy, i32, "two-banks") != -1) return 4;
    return 0;
}

[[abi("two-banks"), variadic(void *cursor "va_list")]]
static i32 walk(in i32 count, ...) {
    i32 status = peek(cursor);
    if (status) return status;
    for (i32 i = 1; i <= count; ++i) {
        if ($::variadic_next(cursor, i64) != i * 100) return 1;
        if ($::variadic_next(cursor, i32) != -i) return 2;
    }
    return 0;
}

[[abi("sysv_abi")]]
global i32 test_main() {
    return walk(4, 100i64, -1, 200i64, -2, 300i64, -3, 400i64, -4);
}
