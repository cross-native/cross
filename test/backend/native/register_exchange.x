// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// One value more than the registers hold. The parameter is read three times,
// less often than each of the others, but it lives everywhere: only without it
// do the short values of every phase find a register. test_entry returns zero
// when the results match a second computation in memory.

global volatile u32 port, seen;

#define TWELVE(X) X(1, 0) X(2, 1) X(3, 2) X(4, 3) X(5, 4) X(6, 5) X(7, 6) X(8, 7) X(9, 8) X(10, 9) X(11, 10)
#define FOURTEEN(X) TWELVE(X) X(12, 11) X(13, 12)
#define READ(n, before) u32 v##n = port;
#define STEP(n, before) v##n += v##before;
#define JOIN(n, before) ^ v##n
#define PHASE(LIST, last, k) { u32 t = port; port = t; v0 = (v0 ^ t) + k; LIST(STEP) port = t + last; }

#define PHASES(name, LIST, last) \
    [[noinline]] global u32 name(u32 h) { \
        u32 v0 = port; LIST(READ) \
        PHASE(LIST, last, 1u32) PHASE(LIST, last, 8u32) seen = h; \
        PHASE(LIST, last, 15u32) PHASE(LIST, last, 22u32) seen = h; \
        PHASE(LIST, last, 29u32) PHASE(LIST, last, 36u32) seen = h; \
        PHASE(LIST, last, 43u32) PHASE(LIST, last, 50u32) \
        return h ^ v0 LIST(JOIN); \
    }

PHASES(twelve, TWELVE, v11)
PHASES(fourteen, FOURTEEN, v13)

[[noinline]] global u32 expected(u32 h, i32 count) {
    u32 v[14];
    for (i32 i = 0; i < count; ++i) v[i] = port;
    for (u32 k = 0; k < 8; ++k) {
        u32 t = port; port = t;
        v[0] = (v[0] ^ t) + k * 7u32 + 1u32;
        for (i32 i = 1; i < count; ++i) v[i] += v[i - 1];
        port = t + v[count - 1];
    }
    for (i32 i = 0; i < count; ++i) h ^= v[i];
    return h;
}

global i32 test_entry() {
    for (u32 i = 1; i < 40; ++i) {
        const u32 start = i * 2654435761u32;
        port = start;
        const u32 a = twelve(i), last = port;
        port = start;
        if (expected(i, 12) != a || port != last || seen != i) return 1;
        port = start;
        const u32 b = fourteen(i), end = port;
        port = start;
        if (expected(i, 14) != b || port != end) return 2;
    }
    return 0;
}

global i32 test_main() { return test_entry(); }
