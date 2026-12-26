// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u64 low_mask(u64 x) { return x & 4294967292u64; }
global u32 keep_both(u32 x) { return (x >> 8u32) ^ x; }
global u64 last_arg(u64 a, u64 b, u64 c, u64 d, u64 e) { return e; }

global i32 feed(i64 x, i32 n);
global i32 negative_call(i64 x) { return feed(x, -2) + 1; }
global u64 zero_extended() { return (u64)(u32)-2; }

[[thread_local]] global u32 *error_code;
global u32 first, second, third, fourth;
global u32 choose_error(u32 status) {
    if (status < 2) { error_code = &first; return 0; }
    if (status == 6) { error_code = &second; return 0; }
    if (status == 9) { error_code = &third; return 0; }
    if (status > 13) { error_code = &fourth; return 0; }
    return status;
}
