// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[runtime_only, noinline]]
global uptr address_leaf(in uptr expected, in uptr caller_stack, in uptr count) {
    return $::return_address();
}

global uptr address_call(in uptr value);

[[runtime_only, noinline]]
global uptr address_nonleaf(in uptr expected, in uptr caller_stack, in uptr count) {
    uptr before = $::return_address();
    uptr value = address_call(count);
    uptr after = $::return_address();
    if (value != (count ^ 19uptr) || before != after) return 0uptr;
    return after;
}

[[always_inline]]
static uptr address_helper() { return $::return_address(); }

[[runtime_only, noinline]]
global uptr address_inline(in uptr expected, in uptr caller_stack, in uptr count) {
    uptr value = address_call(count);
    if (value != (count ^ 19uptr)) return 0uptr;
    return address_helper();
}

[[runtime_only, noinline]]
global uptr address_stack_leaf(in uptr expected, in uptr caller_stack, in uptr count) {
    return $::stack_address();
}

[[always_inline]]
static uptr address_stack_helper() { return $::stack_address(); }

[[runtime_only, noinline]]
global uptr address_stack(in uptr expected, in uptr caller_stack, in uptr count) {
    stack volatile u8 local[32];
    local[0] = 7u8;
    uptr sp = $::stack_address();
    if (address_stack_helper() != sp) return 0uptr;
    uptr location = (uptr)&local[0];
    if ((location < sp ? sp - location > 128uptr : location - sp > 4096uptr) ||
        location >= caller_stack || $::return_address() != expected) return 0uptr;
    return expected;
}

[[runtime_only, noinline]]
global uptr address_vla(in uptr expected, in uptr caller_stack, in uptr count) {
#ifdef REALIGNED
    [[aligned(64)]] stack volatile u8 anchor[32];
    anchor[0] = 1u8;
#endif
    uptr before = $::stack_address();
    {
        stack volatile u8 cells[count];
        cells[0] = 11u8;
        cells[count - 1uptr] = 13u8;
        uptr during = $::stack_address();
        uptr location = (uptr)&cells[0];
        if (address_stack_helper() != during) return 0uptr;
        if (during >= before || during > location || location - during > 4096uptr ||
            before - during < count || before >= caller_stack) return 0uptr;
        if (address_call(count) != (count ^ 19uptr)) return 0uptr;
        if ($::return_address() != expected) return 0uptr;
    }
    if ($::stack_address() != before) return 0uptr;
    return expected;
}
