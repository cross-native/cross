// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct pair { u32 first; u32 second; };
global volatile u32 seed = 11u32;

[[noinline]] global u32 endpoints(in u32 step "stack", inout struct pair p "*t4",
                                  out u32 side "stack+4") -> "stack+8" {
    p.first += step;
    side = p.first;
    return p.second - step;
}

typedef u32 (*operation)(in u32 step "stack", inout struct pair p "*t4",
                         out u32 side "stack+4") -> "stack+8";

[[noinline]] global u32 invoke(in operation f, inout struct pair p, out u32 side) {
    return f(seed, p, side);
}

[[noinline]] global struct pair record(in struct pair p "stack+8",
                                      inout u32 n "stack=>*t4") -> "*t5" {
    struct pair result = p;
    result.second += n;
    n = result.second;
    return result;
}

[[noinline]] global u32 addressed(in i16 a "*t4", out u32 b "*t5") -> "*t6" {
    b = (u32)(a + 8);
    return b + 3u32;
}

[[noinline, clobber("a0")]] global struct pair stack_result(in struct pair p "*t4",
                                             inout struct pair q "stack") -> "stack+8" {
    struct pair result = p;
    q.first += p.first;
    result.second += q.second;
    return result;
}

struct packet { u64 a; u64 b; u64 c; };
[[noinline]] global struct packet packet_result(in u32 marker "t4", out u32 side "t6") -> "*t5" {
    struct packet result;
    result.a = marker;
    result.b = marker + 1u32;
    result.c = marker + 2u32;
    side = marker + 3u32;
    return result;
}

global u32 test_entry() {
    struct pair p;
    p.first = 7u32;
    p.second = 29u32;
    u32 side;
    if (endpoints(seed, p, side) != 18u32 || p.first != 18u32 || side != 18u32) return 1u32;
    if (invoke(endpoints, p, side) != 18u32 || p.first != 29u32 || side != 29u32) return 2u32;
    u32 n = seed;
    struct pair got = record(p, n);
    if (got.first != 29u32 || got.second != 40u32 || n != 40u32) return 3u32;
    if (addressed(-5i16, side) != 6u32 || side != 3u32) return 4u32;
    got = stack_result(got, p);
    if (got.first != 29u32 || got.second != 69u32 || p.first != 58u32) return 5u32;
    struct packet packet = packet_result(seed, side);
    if (packet.a != 11u64 || packet.b != 12u64 || packet.c != 13u64 || side != 14u32) return 6u32;
    return 0u32;
}
