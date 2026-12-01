// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 [[address_space("bank")]] *bank_pointer;
typedef u32 [[address_space("fixed")]] *fixed_pointer;
typedef u32 [[address_space("flat32")]] *flat_pointer;
typedef u32 (*plain_entry)(in u32 value);
#if $::target::pointer_bytes == 8
typedef u32 [[address_space("code64")]] (*based_entry)(in u32 value);
#else
typedef u32 [[address_space("code32")]] (*based_entry)(in u32 value);
#endif

$::static_assert(sizeof(bank_pointer) == 4, "model pointer width");
$::static_assert(sizeof(fixed_pointer) == 2, "narrow model pointer width");
$::static_assert(sizeof(flat_pointer) == 4, "shipped flat32 width");

global u32 bank_one[4] = {11u32, 12u32, 13u32, 14u32};
global u32 bank_two[4] = {21u32, 22u32, 23u32, 24u32};
global u32 *bank_base = &bank_one[0];
global volatile bank_pointer slot = (bank_pointer)8u32;
global volatile fixed_pointer fixed_slot = (fixed_pointer)(u32 *)0x1210uptr;
global volatile bank_pointer null_slot = 0;

[[noinline]] global u32 read_bank(in bank_pointer p, in iptr index) {
    return p[index];
}

[[noinline]] global bank_pointer narrow(in u32 *p) {
    return (bank_pointer)p;
}

[[noinline]] global u32 *widen(in bank_pointer p) {
    return p;
}

[[noinline]] static bank_pointer step(in bank_pointer p, in iptr index) {
    return p + index;
}

[[noinline]] global u32 dispatch(in based_entry entry, in u32 value) { return entry(value); }
[[noinline]] global u32 increment(in u32 value) { return value + 1u32; }

global i32 test_entry() {
    bank_pointer p = slot;
    const volatile u8 *bytes = (const volatile u8 *)&slot;
    const volatile u8 *fixed_bytes = (const volatile u8 *)&fixed_slot;
    if (bytes[0] != 0 || bytes[1] != 0 || bytes[2] != 0 || bytes[3] != 8) return 1;
    if (fixed_bytes[0] != 0x10 || fixed_bytes[1] != 2) return 2;
    u32 *absolute = fixed_slot;
    if ((uptr)absolute != 0x1210uptr) return 3;
    if (widen(null_slot) != 0 || narrow((u32 *)0) != 0 || null_slot != 0) return 4;
    if (p != narrow(&bank_one[2]) || widen(p) != &bank_one[2]) return 5;
    bank_pointer q = step(p, 1iptr);
    if (q - p != 1 || !(q > p) || read_bank(p, -1iptr) != 12 || *q != 14) return 6;
    slot = step(p, -1iptr);
    if (bytes[3] != 4 || *slot != 12) return 7;
    bank_base = &bank_two[0];
    if (read_bank(p, 0iptr) != 23 || *slot != 22) return 8;
    q[-2] = 91;
    if (bank_two[1] != 91 || bank_one[1] != 12) return 9;
    plain_entry entry = &increment;
    if (dispatch((based_entry)entry, 41u32) != 42u32) return 10;
    return 0;
}

global i32 test_main() { return test_entry(); }
