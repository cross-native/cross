// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A select whose test may move above the address of an element. Most of these
// strides take a multiplication or a shift, which change the flags.
#define ROWS(n) \
    struct Row##n { i64 words[n]; }; \
    [[noinline]] global i64 use##n(in const struct Row##n *row, in i64 chosen, in i32 more) { \
        return row->words[n - 1] * 3 + chosen - more; \
    } \
    [[noinline, abi("sysv_abi")]] global i64 pick##n(in const struct Row##n *rows, in i32 i, in i64 a, in i64 b) { \
        return use##n(&rows[3 - i], (i & 2) != 0 ? a : b, i) + 1; \
    }
ROWS(1) ROWS(2) ROWS(3) ROWS(5) ROWS(7) ROWS(9) ROWS(10) ROWS(12) ROWS(16) ROWS(25)

// So may the forms of a thread-local address that add the thread pointer.
[[thread_local, tls_model("initial-exec")]] global i64 counter;
[[noinline]] global i64 bump(in i64 *at, in i64 chosen) { return *at += chosen; }
[[noinline, abi("sysv_abi")]] global i64 count(in i32 i, in i64 a, in i64 b) {
    return bump(&counter, (i & 2) != 0 ? a : b);
}

// The cursors may overlap. Each byte must become visible before the
// next load, even when the destination address advances in place.
[[noinline, abi("sysv_abi")]] global u8 *repeat(u8 *dst, const u8 *src, u32 count) {
    if (count) do *dst++ = *src++; while (--count);
    return dst;
}
