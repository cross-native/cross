// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void unaligned16(u8 *dst, const u8 *src) {
    $::memcpy(dst, src, 16);
}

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

// A spilled field base must not overwrite the second argument in RAX.
[[noinline]] global u32 clustered(in u32 *p "rdi", in u32 x "eax") -> "eax" {
    x += (u32)feed(0, 0);
    p[1000] = x;
    p[1001] = x + 1;
    p[1003] = x + 2;
    p[1005] = x + 3;
    p[1008] = x + 4;
    p[1020] = x + 5;
    p[1024] = x + 6;
    p[1032] = x + 7;
    p[1063] = x + 8;
    return p[1064] ^ p[999];
}

global u32 check_clustered(u32 *p, u32 x) { return clustered(p, x); }

struct View { u32 *data; u64 tag; };
global struct View read_view(u32 *p, u64 tag);
global u64 finish_view(u64 tag, u64 sum);
global u64 consume_view(u32 *p, u64 tag) {
    struct View v = read_view(p, tag);
    u32 *q = v.data;
    u64 sum = q[1000] + q[1001] + q[1003] + q[1005] +
              q[1008] + q[1020] + q[1024] + q[1032] + q[1040];
    [[musttail]] return finish_view(v.tag, sum);
}
