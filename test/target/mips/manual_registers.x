// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 seed = 13u32;

[[noinline]] global u32 combine(in u32 first "s1", in u32 second,
                                 inout u32 total "t4=>t5", out f32 twice "f6",
                                 in f32 scale "f8", in u32 last) -> "t6" {
    twice = scale + scale;
    total = total + first + last;
    return second - first;
}

[[noinline]] global i16 adjust(in i16 delta "t5", inout i16 automatic,
                               out i16 copied) -> "v1" {
    copied = automatic;
    automatic = (i16)(automatic + delta);
    return delta;
}

[[noinline]] global u32 custom(in u32 x "t4") -> "t5" {
    return (x << 3u32) + 1u32;
}

[[noinline, clobber("s2")]] global u32 declared(in u32 x) -> "s2" {
    return custom(x) + 5u32;
}

#if defined(CUSTOM_MODEL)
[[abi("user_counted"), noinline]] global u32 modeled(in u32 x "s5", in u32 y,
                                                    out f32 copy "f12") -> "t6" {
    copy = 2.5f32;
    return x - y;
}
#endif

typedef u32 (*transform)(in u32 first "s1", in u32 second, inout u32 total "t4=>t5",
                         out f32 twice "f6", in f32 scale "f8", in u32 last) -> "t6";

[[noinline]] global u32 invoke(in transform op, inout u32 value, out f32 twice) {
    return op(value, 32u32, value, twice, 2.5f32, value == 13u32 ? 9u32 : 17u32);
}

typedef u32 (*increment)(in u32 x "a1") -> "v1";
[[noinline]] global u32 successor(in u32 x) { return x + 1u32; }
increment adapted = successor;

[[noinline]] global u32 bound(in u32 x) {
    volatile register u32 saved "t4" = x + 1u32;
    register u32 across "s0" = x + 2u32;
    volatile register f32 scale "f6" = 2.5f32;
    u32 sum = x;
    f32 twice;
    u32 delta = combine(x, x + 7u32, sum, twice, scale, 3u32);
    if (twice != 5.0f32 || scale != 2.5f32) return 0u32;
    saved += delta;
    return saved + across + sum;
}

[[noinline]] global u32 scratch(in u32 x) {
    register volatile u32 hold "t0" = x;
    u32 y = x * x + seed;
    if (x > 5u32) y += hold;
    return hold + y;
}

struct packet { u64 a; u64 b; u64 c; };
[[noinline]] global struct packet make(in u32 x "t7", out u32 side "t5") {
    struct packet p;
    p.a = x + 1u32; p.b = x + 3u32; p.c = x + 5u32;
    side = x + 7u32;
    return p;
}
typedef struct packet (*maker)(in u32 x "t7", out u32 side "t5");
[[noinline]] global u32 check_packet(in maker build, in u32 x) {
    u32 side;
    struct packet p = build(x, side);
    return p.a != x + 1u32 || p.b != x + 3u32 || p.c != x + 5u32 || side != x + 7u32;
}

global u32 test_entry() {
    u32 value = seed;
    f32 twice;
    u32 result = combine(value, 44u32, value, twice, 1.5f32, 9u32);
    if (result != 31u32 || value != 35u32 || twice != 3.0f32) return 1u32;
    i16 a = -7i16;
    i16 b;
    if (adjust(-3i16, a, b) != -3i16 || a != -10i16 || b != -7i16) return 2u32;
    if (declared(seed) != 110u32) return 3u32;
#if defined(CUSTOM_MODEL)
    if (modeled(seed, 3u32, twice) != 10u32 || twice != 2.5f32) return 4u32;
#endif
    value = seed;
    if (invoke(combine, value, twice) != 19u32 || value != 35u32 || twice != 5.0f32) return 5u32;
    if (adapted(seed) != 14u32) return 6u32;
    if (bound(seed) != 65u32) return 7u32;
    if (scratch(seed) != 208u32) return 8u32;
    u32 side;
    struct packet p = make(value, side);
    if (p.a != 36u64 || p.b != 38u64 || p.c != 40u64 || side != 42u32) return 9u32;
    if (check_packet(make, seed)) return 10u32;
    return 0u32;
}
