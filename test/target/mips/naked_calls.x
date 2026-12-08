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

global volatile u32 seed = 37u32;

global u32 test_entry() {
    if (read_literal() != 0x31415926u32) return 18u32;
    if (jump_to_resume(alternate::resume) != 71u32 || jump_register(alternate::resume) != 71u32) return 14u32;
    if (as_double(0xffffffffu32) != 4294967295.0f64) return 21u32;
    if (limit_interrupts(0x1234ff56u32) != 0x1234a556u32) return 22u32;
    if (load_entry(2u32) != 7u32 || enter_load(3u32) != 8u32) return 23u32;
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
    return 0u32;
}
