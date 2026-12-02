// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if defined(TEST_SYSV)
#define INPUT_REG "edi"
#define ADDRESS_REG "*rsi"
#define C_ABI "sysv_abi"
#elif defined(TEST_WIN64)
#define INPUT_REG "ecx"
#define ADDRESS_REG "*rdx"
#define C_ABI "ms_abi"
#define WIN64
#elif defined(TEST_X86_CROSS)
#define INPUT_REG "edi"
#define ADDRESS_REG "*rsi"
#elif defined(TEST_AAPCS64)
#define INPUT_REG "w0"
#define ADDRESS_REG "*x1"
#define C_ABI "aapcs64"
#define MANUAL_FLAGS [[clobber("nzcv")]]
#elif defined(TEST_AARCH64_CROSS)
#define INPUT_REG "w0"
#define ADDRESS_REG "*x1"
#define MANUAL_FLAGS [[clobber("nzcv")]]
#elif defined(TEST_MIPS)
#define INPUT_REG "a0"
#define ADDRESS_REG "*a1"
#if defined(TEST_O32)
#define C_ABI "o32"
#elif defined(TEST_N64)
#define C_ABI "n64"
#endif
#endif
#ifndef MANUAL_FLAGS
#define MANUAL_FLAGS
#endif

struct pair { u64 lo; u64 hi; };

[[noinline]] global struct pair rotate_pair(in struct pair p, in u64 salt) {
    struct pair r = {p.hi + salt, p.lo ^ salt};
    return r;
}

[[noinline]] global struct pair tail_pair(in struct pair p, in u64 salt) {
    [[musttail]] return rotate_pair(p, salt);
}

[[noinline]] global struct pair stack_pair(in u32 a, in u32 b, in u32 c, in u32 d,
    in u32 e, in u32 f, in u32 g, in u32 h, in u32 i, in u32 j, in struct pair p) {
    p.lo += (u64)(a + 2u32 * b + c + d + e + f + g + h + i + j);
    return p;
}

[[noinline]] global struct pair tail_stack_pair(in u32 a, in u32 b, in u32 c, in u32 d,
    in u32 e, in u32 f, in u32 g, in u32 h, in u32 i, in u32 j, in struct pair p) {
    [[musttail]] return stack_pair(j, i, h, g, f, e, d, c, b, a, p);
}

[[noinline]] global f64 sum_float(in f64 a, in f64 b, in f64 c, in f64 d, in f64 e,
                                  in f64 f, in f64 g, in f64 h, in f64 i, in f64 j) {
    return a - b + c - d + e - f + g - h + i - j;
}

[[noinline]] global f64 tail_float(in f64 a, in f64 b, in f64 c, in f64 d, in f64 e,
                                   in f64 f, in f64 g, in f64 h, in f64 i, in f64 j) {
    [[musttail]] return sum_float(j, i, h, g, f, e, d, c, b, a);
}

[[noinline]] global u32 tail_depth(in u32 n, in u32 result, in u32 a, in u32 b,
                                    in u32 c, in u32 d, in u32 e, in u32 f,
                                    in u32 g, in u32 h) {
    if (n == 0u32) return result + a - b + c - d + e - f + g - h;
    [[musttail]] return tail_depth(n - 1u32, result + 1u32, b, a, d, c, f, e, h, g);
}

[[noinline]] global u32 read_value(in u32 value) { return value + 2u32; }
typedef u32 (*read_function)(in u32 value);
[[noinline]] global u32 tail_indirect(in read_function fn, in u32 value) {
    [[musttail]] return fn(value);
}

[[noinline]] global u32 tail_release(in uptr count, in u32 value) {
    u32 array[count];
    array[count - (uptr)1] = value;
    [[musttail]] return read_value(array[count - (uptr)1]);
}

[[noreturn, noinline]] global void stop_here() { $::trap(); }
[[noinline]] global void tail_stop_here() { [[musttail]] return stop_here(); }

[[noinline]] global void update_cell(inout u32 value) { value = value * 3u32; }
[[noinline]] global void tail_update(out u32 other, inout u32 value) {
    other = value + 11u32;
    value = value + 1u32;
    [[musttail]] return update_cell(value);
}

#ifdef INPUT_REG
[[noinline]] global u32 manual_stack(in u32 a "stack", in u32 b INPUT_REG) {
    return a - b;
}
[[noinline]] global u32 tail_manual_stack(in u32 a "stack", in u32 b INPUT_REG) {
    [[musttail]] return manual_stack(b, a);
}

[[noinline]] global u64 manual_address(in struct pair p ADDRESS_REG) {
    return p.lo - p.hi;
}
[[noinline]] global u64 tail_manual_address(in struct pair p ADDRESS_REG) {
    [[musttail]] return manual_address(p);
}

[[noinline]] global u32 automatic_id(in u32 a) { return a ^ 7u32; }
[[noinline]] global u32 tail_to_manual(in u32 a) {
    [[musttail]] return manual_id(a);
}
[[noinline]] global u32 manual_id(in u32 a INPUT_REG) { return a ^ 9u32; }
[[noinline]] global u32 tail_from_manual(in u32 a INPUT_REG) {
    [[musttail]] return automatic_id(a);
}

[[noinline]] global void addressed_output(inout u32 a ADDRESS_REG) { a = a + 4u32; }
[[noinline]] global void tail_addressed_output(inout u32 a) {
    a = a + 3u32;
    [[musttail]] return addressed_output(a);
}

#ifdef C_ABI
[[abi(C_ABI), noinline]] global void c_abi_update(inout u32 a) { a = a + a + a; }
[[abi(C_ABI), noinline]] global void tail_address_to_auto(inout u32 a ADDRESS_REG) {
    a = a + 1u32;
    [[musttail]] return c_abi_update(a);
}
#endif

MANUAL_FLAGS [[noinline]] global void manual_cell(inout u32 a INPUT_REG) { a = a + 8u32; }
MANUAL_FLAGS [[noinline]] global void tail_manual_cell(inout u32 a INPUT_REG) {
    a = a + a;
    [[musttail]] return manual_cell(a);
}
#endif

#ifdef TEST_SYSV
[[abi("sysv_abi"), clobber("rbx"), noinline]] global void tail_deliver_register(out u64 keep "rbx", inout u32 value "edi") {
    keep = (u64)value + 5u64;
    [[musttail]] return manual_cell(value);
}
#endif

#ifdef WIDE
[[noinline]] global u128 change_wide(in u32 a, in u32 b, in u32 c, in u32 d,
                                    in u32 e, in u32 f, in u32 g, in u32 h,
                                    in u128 v) {
    return v ^ ((u128)(a + b + c + d + e + f + g + h) << 100u32);
}
[[noinline]] global u128 tail_wide(in u32 a, in u32 b, in u32 c, in u32 d,
                                  in u32 e, in u32 f, in u32 g, in u32 h,
                                  in u128 v) {
    [[musttail]] return change_wide(h, g, f, e, d, c, b, a, v);
}
#endif

#ifdef VECTOR
typedef i32 lanes [[ext_vector_type(4)]];
[[noinline]] global lanes vector_last(in lanes a, in lanes b, in lanes c, in lanes d,
                                      in lanes e, in lanes f, in lanes g, in lanes h,
                                      in lanes i) {
    return a + b + c + d + e + f + g + h + i;
}
[[noinline]] global lanes tail_vector(in lanes a, in lanes b, in lanes c, in lanes d,
                                      in lanes e, in lanes f, in lanes g, in lanes h,
                                      in lanes i) {
    [[musttail]] return vector_last(i, h, g, f, e, d, c, b, a);
}
#endif

#ifdef C_ABI
[[abi(C_ABI)]] global struct pair c_tail_target(in struct pair p, in f64 f, in u32 a,
    in u32 b, in u32 c, in u32 d, in u32 e, in u32 g, in u32 h, in u32 i);

[[abi(C_ABI), noinline]] global struct pair tail_to_c(in struct pair p, in f64 f, in u32 a,
    in u32 b, in u32 c, in u32 d, in u32 e, in u32 g, in u32 h, in u32 i) {
    [[musttail]] return c_tail_target(p, f, i, h, g, e, d, c, b, a);
}
#endif

#ifdef TEST_MIPS
[[noinline]] global u32 preserve_input(in u32 value "s0") { return value + 1u32; }
[[noinline]] global u32 tail_preserve_input(in u32 value "s0") {
    [[musttail]] return preserve_input(value);
}
[[noinline]] global u32 stack_result(in u32 value "a0") -> "stack" { return value + 1u32; }
[[noinline]] global u32 tail_stack_result(in u32 value "a0") -> "stack" {
    [[musttail]] return stack_result(value);
}
#endif

#if defined(TEST_SYSV) || defined(TEST_WIN64) || defined(TEST_X86_CROSS)
[[noinline]] global u32 tail_bound_register(in u32 value) {
    register u32 local "r12d" = value + 7u32;
    [[musttail]] return read_value(local);
}
#endif

#ifdef TEST_SYSV
[[noinline]] global f80 extend_float(in f80 a, in f80 b) { return a - b; }
[[noinline]] global f80 tail_extended_float(in f80 a, in f80 b) {
    [[musttail]] return extend_float(b, a);
}
[[noinline]] global f80 x87_sub(in f80 a "st0", in f80 b "st1") -> "st0" { return a - b; }
[[noinline]] global f80 tail_x87(in f80 a "st0", in f80 b "st1") -> "st0" {
    [[musttail]] return x87_sub(b, a);
}
#endif

#ifdef WIN64
[[abi("ms_abi"), noinline]] global u64 keep_rdi(in u64 x "rdi") { return x + 1u64; }
[[abi("ms_abi"), noinline]] global u64 tail_keep_rdi(in u64 x "rdi") {
    [[musttail]] return keep_rdi(x);
}
#endif

global i32 test_entry() {
    u32 seed = $::runtime(7u32);
    struct pair p = {(u64)seed, (u64)(seed + 3u32)};
    struct pair q = tail_pair(p, 11u64);
    if (q.lo != 21u64 || q.hi != 12u64) return 1;
    q = tail_stack_pair(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32, 9u32, 10u32, p);
    if (q.lo != 71u64 || q.hi != 10u64) return 21;
    if (tail_float(1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0) != 5.0) return 2;
    // A real call at every step exceeds the host and bare-metal stacks.
    if (tail_depth(5000000u32, seed, 1u32, 2u32, 3u32, 4u32, 5u32, 6u32,
                   7u32, 8u32) != 5000003u32) return 3;
    u32 other = 0u32;
    u32 cell = seed;
    tail_update(other, cell);
    if (other != 18u32 || cell != 24u32) return 4;
#ifdef INPUT_REG
    if (tail_manual_stack(3u32, seed) != 4u32) return 5;
    if (tail_manual_address(p) != (u64)-3i64) return 6;
    if (tail_to_manual(seed) != 14u32 || tail_from_manual(seed) != 0u32) return 7;
    tail_manual_cell(cell);
    if (cell != 56u32) return 8;
    tail_addressed_output(cell);
    if (cell != 63u32) return 17;
#ifdef C_ABI
    tail_address_to_auto(cell);
    if (cell != 192u32) return 18;
#endif
#ifdef TEST_SYSV
    u64 delivered = 0u64;
    tail_deliver_register(delivered, cell);
    if (delivered != 197u64 || cell != 200u32) return 23;
#endif
#endif
#ifdef WIDE
    u128 wide = ((u128)seed << 73u32) + (u128)seed;
    u128 result = tail_wide(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32, wide);
    if (result != (wide ^ ((u128)36u32 << 100u32))) return 9;
#endif
#ifdef VECTOR
    lanes v;
    v[0] = (i32)seed; v[1] = 13; v[2] = 17; v[3] = 19;
    lanes r = tail_vector(v, v, v, v, v, v, v, v, v);
    if (r[0] != 63 || r[1] != 117 || r[2] != 153 || r[3] != 171) return 10;
#endif
#ifdef C_ABI
    q = tail_to_c(p, 3.5, 1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32);
    if (q.lo != 54u64 || q.hi != 11u64) return 11;
#endif
#ifdef WIN64
    if (tail_keep_rdi((u64)seed) != 8u64) return 12;
#endif
    if (tail_release((uptr)seed, seed) != 9u32) return 13;
    if (tail_indirect(&read_value, seed) != 9u32) return 14;
#if defined(TEST_SYSV) || defined(TEST_WIN64) || defined(TEST_X86_CROSS)
    if (tail_bound_register(seed) != 16u32) return 22;
#endif
#ifdef TEST_MIPS
    if (tail_preserve_input(seed) != 8u32) return 15;
    if (tail_stack_result(seed) != 8u32) return 19;
#endif
#ifdef TEST_SYSV
    if (tail_extended_float(3.0f80, 17.0f80) != 14.0f80) return 16;
    if (tail_x87(3.0f80, 17.0f80) != 14.0f80) return 20;
#endif
    return 0;
}

global i32 test_main() { return test_entry(); }
