// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, weak, runtime_only]]
global i32 update_cell(i32 *cell, i32 value, i32 subtract) {
    return (*cell += value) - subtract;
}

// The call saves a, c and flag in their private homes. The fixed argument
// copy is independent of those stores. Both the saved values and the
// callee's argument placement affect the result.
[[noinline]]
global i32 guarded_direct(i32 a, i32 b, i32 c, i32 flag) {
    if (flag < 0) return flag;
    i32 cell = b;
    i32 r = update_cell(&cell, a, c);
    return r + cell + c + a + flag;
}

global u32 test_entry() {
    if (guarded_direct(3, 4, 2, -1) != -1) return 1u32;
    if (guarded_direct(3, 4, 2, 1) != 18) return 2u32;
    if (guarded_direct(7, 6, -2, 0) != 33) return 3u32;
    return 0u32;
}
