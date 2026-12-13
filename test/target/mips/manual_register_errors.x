// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if defined(INPUT)
global void f(in u32 x "a1", in u32 y) {}
#elif defined(OUTPUT)
global u32 f(out u32 x "v0") { x = 2u32; return 3u32; }
#elif defined(PAIR)
global void f(in f64 x "f6", in f32 y "f7") {}
#elif defined(PRESERVED)
global u32 f(in u32 x) -> "s1" { return x; }
#elif defined(WRONG_CLASS)
global void f(in f32 x "a0") {}
#elif defined(OWNED)
global void f(in u32 x "sp") {}
#elif defined(CUSTOM)
[[abi("user_counted")]] global void f(in f32 x, out f32 y "f6") { y = x; }
#elif defined(BOUND_PAIR)
global f64 f(in f64 x) {
    register volatile f64 both "f6" = x;
    register volatile f32 upper "f7" = 3.5f32;
    return both + (f64)upper;
}
#elif defined(HIDDEN_INPUT) || defined(HIDDEN_OUTPUT)
struct packet { u64 a; u64 b; u64 c; };
#if defined(HIDDEN_INPUT)
global struct packet f(in u32 x "a0") { struct packet p; return p; }
#else
global struct packet f(out u32 x "v0") { struct packet p; x = 1u32; return p; }
#endif
#elif defined(FLAGS_CALL)
[[clobber("flags")]] global u32 peer(in u32 x "a0") -> "v0";
global u32 f(in u32 x "t4") -> "t5" { return peer(x) + 1u32; }
#elif defined(SPECIAL_CALL)
[[noinline]] global u32 inner(in u32 a) { return a * a; }
global u32 f(in u32 x "t4") -> "t5" { return inner(x) + 1u32; }
#elif defined(TWICE_CALL)
[[returns_twice]] global u32 peer(in u32 x);
[[naked]] global u32 peer(in u32 x "a0") {
    register uptr link "ra";
    goto (label)link;
}
global u32 f(in u32 x "t4") -> "t5" { return peer(x) + 1u32; }
#elif defined(SPECIAL)
global u32 f(in u32 x "t7", in u32 y "t6") -> "v0" { return x * y; }
#endif

#if defined(STACK_OVERLAP)
global void stack_overlap(in u32 a "stack+0", out u16 b "stack+2") {
    b = (u16)a;
}
#endif

#if defined(STACK_ALIGNMENT)
global u32 stack_alignment(in u32 a "stack+2") { return a; }
#endif

#if defined(ADDRESS_OVERLAP)
global u32 address_overlap(in u32 a "*t4", out u32 b "*t4") {
    b = a;
    return a;
}
#endif

#if defined(VARIADIC_STACK)
global u32 variadic_stack(in u32 a "push", ...) { return a; }
#endif

#if defined(VARIADIC_ADDRESS)
global u32 variadic_address(in u32 a, ...) -> "*a1" { return a; }
#endif

#if defined(AUTOMATIC_RESULT) || defined(EXPLICIT_RESULT)
struct packet { u64 a; u64 b; u64 c; };

#ifdef EXPLICIT_RESULT
#define PLACEMENT -> "*t5"
#else
#define PLACEMENT
#endif

global struct packet result(in u32 marker "t4", out u32 side "t6") PLACEMENT {
    struct packet packet;
    packet.a = marker;
    packet.b = marker + 1u32;
    packet.c = marker + 2u32;
    side = marker;
    return packet;
}
#endif
