// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct pair { u32 first; u32 second; };

[[noinline, variadic(void *args "arg_area")]]
global u32 variadic_cells(in u32 a, in u32 b, in u32 c, in u32 d,
                         in u32 e, in u32 f, in u32 g, in u32 h,
                         in struct pair marker "*t4", in struct pair payload "push",
                         in u32 delta "push=>discard", ...) -> "*t5" {
    u64 *tail = (u64 *)(((uptr)args + 7) & ~(uptr)7);
    return a + b + c + d + e + f + g + h +
           marker.first + marker.second + payload.first + payload.second + delta + (u32)*tail;
}

typedef u32 (*reader)(in u32 a, in u32 b, in u32 c, in u32 d,
                      in u32 e, in u32 f, in u32 g, in u32 h,
                      in struct pair marker "*t4", in struct pair payload "push",
                      in u32 delta "push=>discard", ...) -> "*t5";
reader volatile through_pointer = variadic_cells;

global u32 test_entry() {
    struct pair p;
    p.first = 11u32;
    p.second = 19u32;
    struct pair q;
    q.first = 23u32;
    q.second = 29u32;
    if (variadic_cells(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32, p, q, 31u32, 37u64) != 186u32)
        return 1u32;
    if (through_pointer(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32, q, p, 31u32, 41u64) != 190u32)
        return 2u32;
    return 0u32;
}
