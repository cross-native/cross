// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Naked routines with register interfaces, called from managed code, and the
// raw branches inside them. test_entry returns zero when every result
// matches; values live across the calls stay in registers the routines keep.

// 1 for a negative value, 2 for zero, 3 for a positive one.
[[naked, clobber()]]
global u32 sign_class(in i32 value "t4") -> "t6" {
    register u32 result "t6";
    register u32 link "ra";
    result = 1u32;
    $::_bltz(value, done);
    result = 2u32;
    $::_beqz(value, done);
    result = 3u32;
done:
    $::_jr(link);
}

// 0 for equal values, 1 for different ones.
[[naked, clobber()]]
global u32 differ(in u32 a "a2", in u32 b "a3") -> "v1" {
    register u32 result "v1";
    register u32 link "ra";
    result = 0u32;
    $::_beq(a, b, same);
    result = 1u32;
same:
    $::_jr(link);
}

// 10 for zero, 11 for a negative value, 12 for a positive one.
[[naked, clobber()]]
global u32 ranges(in i32 value "a1") -> "v0" {
    register u32 result "v0";
    register u32 link "ra";
    $::_blez(value, small);
    $::_bgtz(value, large);
    result = 9u32;
    $::_b(done);
small:
    result = 10u32;
    $::_bgez(value, done);
    result = 11u32;
    $::_b(done);
large:
    result = 12u32;
done:
    $::_jr(link);
}

// The count of nonzero bytes of a word, with a raw loop.
[[naked, clobber("t0", "t1")]]
global u32 nonzero_bytes(in u32 word "a0") -> "v0" {
    register u32 count "v0";
    register u32 rest "t0";
    register u32 low "t1";
    register u32 link "ra";
    count = 0u32;
    rest = word;
next:
    $::_beqz(rest, finished);
    low = rest & 255u32;
    rest = rest >> 8;
    $::_beqz(low, next);
    count = count + 1u32;
    $::_bnez(rest, next);
finished:
    $::_jr(link);
}

[[naked, clobber()]]
global f32 twice(in f32 x "f8") -> "f10" {
    register f32 y "f10";
    register u32 link "ra";
    y = x + x;
    $::_jr(link);
}

[[naked, clobber()]]
global u32 alternate(in label dest "a0") -> "v0" {
    register u32 result "v0";
    register u32 link "ra";
    result = 29u32;
    $::_jr(link);
    global label resume:
    result = 71u32;
    $::_jr(link);
}

[[naked, clobber()]]
global u32 jump_to_resume(in label dest "a0") -> "v0" {
    goto alternate::resume;
}

[[naked, clobber()]]
global u32 jump_register(in label dest "a0") -> "v0" {
    goto dest;
}

[[naked, clobber()]]
global u32 exchange(in u32 x "t4", inout u32 count "t5", out f32 twice "f6", in f32 y "f8") -> "t6" {
    register u32 result "t6";
    register u32 link "ra";
    result = count;
    count = x + count;
    twice = y + y;
    $::_jr(link);
}

[[raw_inline]] static u32 raw_literal() { return $::patch(0x31415926u32); }
[[naked, clobber("t0", "t1")]] global u32 read_literal() -> "v0" {
    register u32 value "v0";
    register u32 link "ra";
    value = raw_literal();
    $::_jr(link);
}

[[raw_inline]] static f64 convert_unsigned(in u32 word) { return (f64)word; }
[[naked, clobber("t0", "t1", "f2", "f3", "f4", "f5", "f6", "f7")]]
static f64 as_double(in u32 word "a0") -> "f0" {
    register f64 result "f0";
    register u32 link "ra";
    result = convert_unsigned(word);
    $::_jr(link);
}

global u32 interrupt_mask = 0x0000a500u32;

// A global load stages its address in its own result while a temporary
// holds the other half of the expression.
[[naked, clobber("t0", "t1")]]
global u32 limit_interrupts(in u32 status "a0") -> "v0" {
    register u32 bits "v0";
    register label link "ra";
    bits = (status & ~0xff00u32) | (status & 0xff00u32 & interrupt_mask);
    goto link;
}

global u32 entry_table[4] = {5u32, 6u32, 7u32, 8u32};

// Entered at its start and, through `entry`, from enter_load: nothing it
// computes before the label is available after it.
[[naked, clobber("t0", "t1", "t2", "t3", "a1")]]
global u32 load_entry(in u32 index "a0") -> "v0" {
    register u32 result "v0";
    register label back "a1";
    register label link "ra";
    global label entry:
    back = link;
    result = entry_table[index];
    goto back;
}

[[naked, clobber("t0", "t1", "t2", "t3", "a1")]]
global u32 enter_load(in u32 index "a0") -> "v0" {
    register u32 t0 "t0";
    register u32 t1 "t1";
    register u32 t2 "t2";
    register u32 t3 "t3";
    t0 = 1u32;
    t1 = 1u32;
    t2 = 1u32;
    t3 = 1u32;
    goto load_entry::entry;
}

// The same constant and the same machine instruction written in two
// places, with every register of the contract in use between them: each
// is formed where it is written.
[[naked, clobber("t0", "t1", "t2", "t3")]]
global u32 form_twice(in u32 value "a0") -> "v0" {
    register u32 result "v0";
    register label link "ra";
    {
        register u32 t0 "t0";
        register u32 t1 "t1";
        $::_lui(t0, 0x1234u32);
        t1 = 0x56789abcu32;
        result = t0 ^ t1;
    }
    {
        register u32 t0 "t0";
        register u32 t1 "t1";
        register u32 t2 "t2";
        register u32 t3 "t3";
        t0 = value;
        t1 = t0 + 1u32;
        t2 = t1 + 1u32;
        t3 = t2 + 1u32;
        t0 = t0 ^ t1;
        t2 = t2 ^ t3;
        t0 = t0 ^ t2;
        result = result + t0;
    }
    {
        register u32 t2 "t2";
        register u32 t3 "t3";
        $::_lui(t2, 0x1234u32);
        t3 = 0x56789abcu32;
        t2 = t2 + t3;
        result = result + t2;
    }
    goto link;
}

// The caller's array sees the stores through the pointer argument. The
// delay slots take the constant before the branch and the stores before
// the jumps.
[[naked, clobber("t2")]]
global void fill_slots(in u32 *cells "a0", in u32 x "a1") {
    register u32 t2 "t2";
    register void *link "ra";
    t2 = 5u32;
    if (x == 0u32) goto done;
    cells[1] = t2;
done:
    cells[0] = x;
    $::_jr(link);
}

[[naked, clobber()]]
global void fill_label_slot(in u32 *cells "a0", in u32 x "a1") {
    register label link "ra";
    cells[1] = x;
    goto link;
}

// Endpoints without locations take the ones the ABI assigns (a0, a1, v0
// under o32 and n64), which the body reaches through register bindings.
[[naked, clobber()]]
global u32 add_placed(in u32 a, in u32 b) {
    register u32 result "v0";
    register u32 link "ra";
    result = a + b;
    $::_jr(link);
}

// A musttail call jumps to its callee once the arguments are in place.
[[naked, clobber()]]
global u32 add_forward(in u32 a, in u32 b) {
    [[musttail]] return add_placed(a, b);
}

[[naked, clobber("a1")]]
global u32 add_ten(in u32 a) {
    register u32 ten "a1";
    ten = 10u32;
    [[musttail]] return add_placed(a, ten);
}

[[noinline]] static u32 multiply(u32 a, u32 b) { return a * b; }

[[naked, clobber()]]
global u32 multiply_forward(in u32 a, in u32 b) {
    [[musttail]] return multiply(a, b);
}

// A plain declaration of a naked definition whose interface is its ABI's.
u32 difference(u32 a, u32 b);

[[naked, clobber()]]
global u32 difference(in u32 a "a0", in u32 b "a1") -> "v0" {
    register u32 result "v0";
    register u32 link "ra";
    result = a - b;
    $::_jr(link);
}

// The unnamed arguments travel where the ABI places them: the first in a1.
[[naked, clobber()]]
global u32 first_two(in u32 count, ...) {
    register u32 result "v0";
    register u32 second "a1";
    register u32 link "ra";
    result = count + second;
    $::_jr(link);
}

// Narrow endpoints stay in their ABI registers, which hold them extended.
[[noinline]] global i32 widen_sum(i16 a, i16 b) { return (i32)a + (i32)b; }

[[naked, clobber()]]
global i32 widen_forward(i16 a, i16 b) {
    [[musttail]] return widen_sum(a, b);
}

[[naked, clobber()]]
global u16 low_half(u32 value) {
    register u32 result "v0";
    register u32 link "ra";
    result = value & 0xffffu32;
    $::_jr(link);
}

// A located narrow result is its value bits; the caller extends them.
[[naked, clobber()]]
global u16 low_raw(in u32 value "a0") -> "v0" {
    register u32 result "v0";
    register u32 link "ra";
    result = value;
    $::_jr(link);
}

// An inout parameter without a location travels as its channel's address.
[[naked, clobber("t0")]]
global void bump_cell(inout u32 count) {
    register u32 *cell "a0";
    register u32 value "t0";
    register u32 link "ra";
    value = *cell + 1u32;
    *cell = value;
    $::_jr(link);
}

// Temporaries leave a0, a clobber, to the argument that the jump passes on.
[[naked, clobber("a0", "t0", "memory")]]
global i32 note_widen(i16 a, i16 b, u32 *mark) {
    *mark = 7u32;
    [[musttail]] return widen_sum(a, b);
}

// A direct jump has no argument shuffle. The target sees the value in a0.
[[naked, clobber("a1")]]
global u32 forward_entry(in u32 x "a0") -> "v0" {
    goto add_ten;
}

[[naked, clobber()]]
global u32 forward_label(in label dest "a0") -> "v0" {
    $::_j(alternate::resume);
}

[[naked, clobber()]]
static uptr raw_frame() -> "v0" {
    register uptr base "fp";
    register uptr result "v0";
    register uptr link "ra";
    result = base;
    $::_jr(link);
}

[[noinline]] static bool check_registers(uptr size) {
    register uptr frame "fp";
    register uptr cursor "sp";
    register uptr empty "zero";
    uptr before = cursor;
    if (before != $::stack_address() || frame != raw_frame()) return 0;
    {
        stack volatile u8 bytes[size];
        bytes[0] = 1u8;
        if (cursor >= before || cursor != $::stack_address()) return 0;
    }
    return cursor == before && empty == 0uptr;
}

// With all clobbers bound, the reduction must reuse a consumed input.
// The return register stays live throughout.
[[naked, clobber("t0", "t1", "t2")]]
global u32 reduce(in u32 x "a0") -> "v0" {
    register u32 sum "v0";
    register u32 first "t0";
    register u32 second "t1";
    register u32 third "t2";
    register label exit "ra";
    sum = x;
    first = x + 3u32;
    second = x + 5u32;
    third = x + 7u32;
    if (x != 0u32) sum += first ^ second ^ third;
    goto exit;
}

global u32 samples[2] = {11u32, 31u32};
[[naked, clobber("t5")]]
global u32 load_first() -> "v0" {
    register label exit "ra";
    goto read;
    register u32 *base "t5";
    register u32 value "v0";
read:
    base = &samples[0];
    value = *base;
    goto exit;
}

[[naked, clobber("t6", "t7")]]
global u32 jump_inside() -> "v0" {
    register label target "t6";
    register label back "ra";
    target = jump_inside::write;
    goto target;
    register u32 tmp "t7";
    register u32 answer "v0";
write:
    tmp = 45u32;
    answer = tmp + 2u32;
    goto back;
}

static label saved;
static label steps[2] = { through_memory::first, through_memory::second };
global u32 visits;

[[noinline]] global void visit() { visits += 3u32; }

// The function that it jumps to returns to its label.
[[naked, clobber("at", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7", "t8", "t9", "memory")]]
global u32 through_return() -> "v0" {
    register u32 result "v0";
    register label link "ra";
    saved = link;
    link = through_return::resume;
    goto visit;
resume:
    result = visits + 1u32;
    link = saved;
    goto link;
}

[[naked, clobber("t0", "t1")]]
global u32 take_step(in u32 index "a0") -> "v0" {
    register label next "t0";
    next = steps[index];
    goto next;
}

// Only the table names the labels.
[[naked, clobber("t0", "t1")]]
global u32 through_memory(in u32 index "a0") -> "v0" {
    register u32 result "v0";
    register label link "ra";
    goto take_step;
first:
    result = 51u32;
    goto link;
second:
    result = 52u32;
    goto link;
}

global volatile u32 seed = 37u32;

global u32 test_entry() {
    if (read_literal() != 0x31415926u32) return 18u32;
    if (jump_to_resume(alternate::resume) != 71u32 || jump_register(alternate::resume) != 71u32) return 14u32;
    if (as_double(0xffffffffu32) != 4294967295.0f64) return 21u32;
    if (limit_interrupts(0x1234ff56u32) != 0x1234a556u32) return 22u32;
    if (load_entry(2u32) != 7u32 || enter_load(3u32) != 8u32) return 23u32;
    if (through_return() != 4u32 || through_memory(0u32) != 51u32 || through_memory(1u32) != 52u32) return 28u32;
    if (form_twice(5u32) != 0xacf93584u32) return 24u32;
    u32 cells[2] = {11u32, 12u32};
    fill_slots(&cells[0], 0u32);
    if (cells[0] != 0u32 || cells[1] != 12u32) return 25u32;
    fill_slots(&cells[0], 3u32);
    if (cells[0] != 3u32 || cells[1] != 5u32) return 26u32;
    fill_label_slot(&cells[0], 9u32);
    if (cells[0] != 3u32 || cells[1] != 9u32) return 27u32;
    const u32 kept = seed * 3u32;
    const f32 scale = (f32)seed;
    if (sign_class(-5i32) != 1u32) return 1u32;
    if (sign_class(0i32) != 2u32) return 2u32;
    if (sign_class(7i32) != 3u32) return 3u32;
    if (differ(seed, 37u32) != 0u32) return 4u32;
    if (differ(seed, 38u32) != 1u32) return 5u32;
    if (ranges(0i32) != 10u32) return 6u32;
    if (ranges(-3i32) != 11u32) return 7u32;
    if (ranges(4i32) != 12u32) return 8u32;
    if (nonzero_bytes(0x00120034u32) != 2u32) return 9u32;
    if (nonzero_bytes(0u32) != 0u32) return 10u32;
    if (nonzero_bytes(0x80000001u32) != 2u32) return 11u32;
    if (twice(scale) != 74.0f32) return 12u32;
    if (kept != 111u32 || scale != 37.0f32) return 13u32;
    u32 count = seed;
    f32 output;
    if (exchange(4u32, count, output, scale) != 37u32) return 15u32;
    if (output != 74.0f32 || count != 41u32) return 16u32;
    exchange(5u32, count, _, scale);
    if (count != 46u32) return 17u32;
    if (exchange(3u32, count, output, seed != 0u32 ? scale : 0.0f32) != 46u32) return 19u32;
    if (count != 49u32 || output != 74.0f32) return 20u32;
    if (add_placed(seed, 5u32) != 42u32 || add_forward(seed, 6u32) != 43u32) return 28u32;
    if (add_ten(seed) != 47u32 || multiply_forward(seed, 2u32) != 74u32) return 29u32;
    if (difference(seed, 7u32) != 30u32) return 30u32;
    if (first_two(seed, 4u32, 9u32) != 41u32 || kept != 111u32) return 31u32;
    if (widen_forward((i16)seed - 40i16, 7i16) != 4i32) return 32u32;
    if (low_half(seed + 0x50000u32) != 37u16) return 33u32;
    if (low_raw(seed + 0x50000u32) != 37u16 || (u32)low_raw(seed + 0xffff0000u32) != 37u32) return 34u32;
    u32 mark = 0u32;
    if (note_widen((i16)seed, -40i16, &mark) != -3i32 || mark != 7u32) return 35u32;
    u32 counted = seed;
    bump_cell(counted);
    if (counted != 38u32) return 36u32;
    if (forward_entry(seed) != 47u32) return 37u32;
    if (forward_label(alternate::resume) != 71u32) return 38u32;
    if (!check_registers((uptr)seed)) return 39u32;
    if (reduce(seed) != 37u32 + (40u32 ^ 42u32 ^ 44u32)) return 40u32;
    if (load_first() != 11u32) return 41u32;
    if (jump_inside() != 47u32) return 42u32;
    return 0u32;
}
