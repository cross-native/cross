// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Pair { u64 a; u32 b; };
typedef u32 V [[vector_size(32)]];

[[abi("aapcs64"), noinline]]
global struct Pair update(in struct Pair p "stack+32", inout V lanes "push=>pop",
    out u64 first "reserve=>pop", inout u64 second "*x9=>stack", out struct Pair copy,
    inout u64 count, in u64 delta "push=>discard") -> "*x10" {
    lanes += (u32)p.a;
    first = lanes[5];
    second += delta;
    count += second;
    copy = p;
    p.a += first;
    p.b += (u32)second;
    return p;
}

typedef struct Pair (*Update)(in struct Pair p "stack+32", inout V lanes "push=>pop",
    out u64 first "reserve=>pop", inout u64 second "*x9=>stack", out struct Pair copy,
    inout u64 count, in u64 delta "push=>discard") -> "*x10" [[abi("aapcs64")]];

[[abi("aapcs64"), noinline]]
global V shifted(in V lanes "*x9", in u32 k "stack") -> "stack" {
    return lanes + k;
}

[[abi("aapcs64"), noinline]]
global u64 add(in u64 n "stack+8") -> "stack+24" { return n + 7u64; }

typedef u64 (*Adder)(in u64 n "stack+8") -> "stack+24" [[abi("aapcs64")]];

[[abi("aapcs64"), noinline]]
global u64 relay(in u64 n "stack+8", in Adder f) -> "stack+24" {
    [[musttail]] return f(n * 2u64);
}

[[abi("aapcs64"), noinline, variadic(void *top "__gr_top", i32 offset "__gr_offs")]]
global u64 named(in u64 seed "*x9", ...) -> "*x10" {
    return seed + *(u64 *)((u8 *)top + offset);
}

typedef u64 (*Reader)(in u64 seed "*x9", ...) -> "*x10" [[abi("aapcs64")]];

[[noinline]] global u64 invoke(in Reader f) { return f(20u64, 22u64); }

[[noinline]] global u32 check(in Update f) {
    V lanes = 2;
    lanes[5] = 13;
    struct Pair p = {4, 5}, copy;
    u64 first, second = 11, count = 3;
    struct Pair result = f(p, lanes, first, second, copy, count, 9);
    if (lanes[5] != 17 || lanes[0] != 6 || first != 17 || second != 20 || count != 23) return 1;
    if (copy.a != 4 || copy.b != 5 || result.a != 21 || result.b != 25) return 2;
    lanes = shifted(lanes, 6);
    return lanes[5] == 23 && lanes[7] == 12 ? 0u32 : 3u32;
}

[[abi("aapcs64"), noinline]]
global void write(inout u64 n "*x9", out u64 value "x10", in u64 k "stack+16") {
    n = n * 3u64;
    value = n + k;
}

[[abi("aapcs64"), noinline]]
global void pass(inout u64 n "*x11", out u64 value "x10", out u64 before "*x12", in u64 k "stack+16") {
    before = n;
    n += 1u64;
    [[musttail]] return write(n, value, k);
}

[[abi("aapcs64"), stack_cleanup("callee"), noinline]]
global u64 pop(in u64 n "push") -> "x9" { return n + 3u64; }

[[abi("aapcs64"), stack_cleanup("callee"), noinline]]
global u64 pop_tail(in u64 n "stack") -> "x9" { [[musttail]] return pop(n + 7u64); }

[[abi("aapcs64"), noinline]]
global u64 memory_tail(in u64 n "*x9") -> "*x10" {
    [[musttail]] return indirect_add(n + 4u64);
}

[[abi("aapcs64"), noinline]]
global u64 indirect_add(in u64 n "*x9") -> "*x13" { return n * 2u64; }

[[abi("aapcs64"), noinline, variadic(void *overflow "__stack")]]
global u64 ninth(in u64 a, in u64 b, in u64 c, in u64 d, in u64 e, in u64 f,
    in u64 g, in u64 h, in u64 i "stack", ...) {
    return a + h + i + *(u64 *)overflow;
}

[[abi("aapcs64"), noinline]] global u64 held(in u64 n "x19") { return n + 3u64; }
[[abi("aapcs64"), noinline]] global u64 keep(in u64 n "x19") { [[musttail]] return held(n); }

struct TwoWords { u64 a; u64 b; };
[[abi("aapcs64")]] global struct TwoWords foreign(in u32 a "push", inout u64 b "push=>pop",
    out u32 t "reserve=>pop", in u64 c "stack+24") -> "stack";

[[abi("aapcs64"), noinline]] global struct TwoWords managed(in u32 a "push", inout u64 b "push=>pop",
    out u32 t "reserve=>pop", in u64 c "stack+24") -> "stack" {
    b += c;
    t = a + (u32)c;
    struct TwoWords p = {b, t};
    return p;
}

[[abi("aapcs64")]] global u32 asm_call();

global u32 test_main() {
    u64 b = 3;
    u32 t;
    struct TwoWords pair = foreign(7u32, b, t, 13u64);
    if (b != 16 || t != 20 || pair.a != b || pair.b != t || asm_call() != 0) return 10;
    if (keep(6u64) != 9u64) return 9;
    if (ninth(1,2,3,4,5,6,7,8,9,15u64) != 33u64) return 8;
    u64 n = 6, value, before;
    pass(n, value, before, 3);
    if (n != 21 || value != 24 || before != 6) return 6;
    if (pop_tail(2u64) != 12u64 || memory_tail(5u64) != 18u64) return 7;
    if (relay(9u64, add) != 25u64) return 4;
    if (named(3u64, 7u64) != 10u64 || invoke(named) != 42u64) return 5;
    return check(update);
}
