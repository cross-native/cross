// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 samples[64];
global u32 last_sample;
global u32 tiny[2];

[[noinline]] global u32 small_read() {
    return *(volatile u32 *)((uptr)&tiny + 4uptr);
}

// All three stores can share one fully formed base.
[[noinline]] global void clear_three() {
    samples[0] = 0u32;
    samples[1] = 0u32;
    samples[2] = 0u32;
}

// Compile only. An indeterminate operand supplies no constant bits.
global u32 unknown_sum() {
    u32 x;
    return x + 1u32;
}

// Forming the argument can use the same register before the implicit
// definition. This also exercises two-word lowering on MIPS I.
global u64 unknown_wide(in u64 n) {
    u64 x;
    return x + n;
}

[[noinline]] global u32 sample_read() {
    return *(volatile u32 *)((uptr)&samples + 156uptr);
}

[[noinline]] global void sample_write(in u32 x) {
    *(volatile u32 *)((uptr)&samples[40] - 4uptr) = x;
}

[[noinline]] global void *limit() {
    return &samples[64];
}

#if defined(MIPS_REGISTERS)
typedef u32 packed_word [[aligned(1)]];
global u32 source[2] = { 0x12345678u32, 0xabcdef98u32 };

[[noinline]] global u32 merged(in const u8 *p) {
    u32 result;
#if $::target::byte_order == $::target::order_big
    $::_lwl(result, *(const packed_word *)p);
    $::_lwr(result, *(const packed_word *)(p + 3));
#else
    $::_lwl(result, *(const packed_word *)(p + 3));
    $::_lwr(result, *(const packed_word *)p);
#endif
    return result;
}

// The incoming edge carries no bits. A second partial write must keep
// the first write's bytes, including around the backedge.
[[noinline]] global u32 merge_loop(in const u8 *p, in u32 n) {
    u32 result;
    while (n != 0u32) {
#if $::target::byte_order == $::target::order_big
        $::_lwl(result, *(const packed_word *)p);
#else
        $::_lwl(result, *(const packed_word *)(p + 3));
#endif
        --n;
    }
#if $::target::byte_order == $::target::order_big
    $::_lwr(result, *(const packed_word *)(p + 3));
#else
    $::_lwr(result, *(const packed_word *)p);
#endif
    return result;
}

[[noinline]] global void snapshot(in u32 *a, in f32 *b) {
    register u32 saved "s1";
    register f32 fraction "f24";
    *a = saved;
    *b = fraction;
}

[[noinline]] global u32 change(in u32 n) {
    register u32 saved "s1";
    saved = n;
    return saved;
}

[[noinline]] global u32 increment(in u32 n) {
    register u32 saved "s1";
    $::_addiu(saved, n, 7);
    return saved;
}

[[naked, clobber("t0")]] global void publish(in u32 x "a0") {
    register label link "ra";
    last_sample = x;
    goto link;
}

[[naked, clobber("t0")]] global void publish_at(in u32 x "a0") {
    register label link "ra";
    samples[3] = x;
    goto link;
}

[[naked, clobber()]] global u32 pass_word(in u32 x "a0") -> "v0" {
    register label link "ra";
    register u32 result "v0";
    result = x;
    goto link;
}

[[naked, clobber()]] global void *read_stack() -> "v0" {
    register label link "ra";
    register void *result "v0";
    register void *base "sp";
    result = base;
    goto link;
}

// Compile only. A sign-extended LUI and a negative displacement
// would produce an invalid 64-bit effective address here.
global u32 below_boundary() {
    return *(volatile u32 *)(uptr)0x7ffffff0u32;
}

// Scratch RAM above the test image and below the test stack.
[[noinline]] global u32 scratch_word(in u32 x) {
    *(volatile u32 *)(iptr)(i32)0x80608010u32 = x;
    return *(volatile u32 *)(iptr)(i32)0x80600014u32;
}

[[noinline]] global u32 scratch_reverse(in u32 x) {
    *(volatile u32 *)(iptr)(i32)0x80600014u32 = x;
    return *(volatile u32 *)(iptr)(i32)0x80608010u32;
}

[[noinline]] global u32 check_registers() {
    register u32 original "s1" = 91u32;
    register f32 fraction "f24" = 3.5f32;
    u32 copy;
    f32 other;
    if (change(13u32) != 13u32 || increment(21u32) != 28u32) return 1u32;
    snapshot(&copy, &other);
    return original != 91u32 || fraction != 3.5f32 || copy != 91u32 || other != 3.5f32;
}
#endif

global u32 test_entry() {
    tiny[1] = 27u32;
    if (small_read() != 27u32) return 8u32;
    sample_write(47u32);
    if (sample_read() != 47u32 || samples[39] != 47u32) return 1u32;
    if (limit() != (void *)((uptr)samples + 256uptr)) return 2u32;
#if defined(MIPS_REGISTERS)
    const u8 *p = (const u8 *)source + 1;
#if $::target::byte_order == $::target::order_big
    u32 expected = 0x345678abu32;
#else
    u32 expected = 0x98123456u32;
#endif
    if (merged(p) != expected || merge_loop(p, 5u32) != expected) return 3u32;
    if (check_registers() != 0u32) return 4u32;
    publish(pass_word(63u32));
    publish_at(19u32);
    if (last_sample != 63u32 || samples[3] != 19u32) return 5u32;
    if (read_stack() != (void *)$::stack_address()) return 6u32;
    scratch_word(36u32);
    if (scratch_reverse(77u32) != 36u32 || scratch_word(9u32) != 77u32) return 7u32;
#endif
    return 0u32;
}

global u32 test_main() { return test_entry(); }
