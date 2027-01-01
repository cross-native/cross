// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[aligned(16)]] static uptr space[8192];
static uptr parent, child;
static volatile u32 phase;

[[naked, abi(SWITCH_ABI), clobber("memory")]]
static void swap_stack(uptr *save, uptr next) {
    register uptr sp "rsp", bp "rbp", bx "rbx";
    register uptr a "r12", b "r13", c "r14", d "r15";
#if MS
    register uptr si "rsi", di "rdi";
    $::_push(si);
    $::_push(di);
#endif
    $::_push(bp);
    $::_push(bx);
    $::_push(a);
    $::_push(b);
    $::_push(c);
    $::_push(d);
    *save = sp;
#if MS
    $::_mov(sp, next);
#else
    sp = next;
#endif
    $::_pop(d);
    $::_pop(c);
    $::_pop(b);
    $::_pop(a);
    $::_pop(bx);
    $::_pop(bp);
#if MS
    $::_pop(di);
    $::_pop(si);
#endif
    $::_ret();
}

// The saved pointer has to stay in its register until the second write.
// A load of the binding between the writes must see the new pointer.
[[naked, abi(SWITCH_ABI), clobber("r10", "memory")]]
static void sample(uptr *seen, uptr next) {
    register uptr sp "rsp";
    register uptr old "r10" = sp;
    sp = next;
    *seen = sp;
    sp = old;
    $::_ret();
}

[[abi(SWITCH_ABI)]]
static void worker() {
    uptr here = $::stack_address();
    if (here > (uptr)&space[0] && here < (uptr)&space[8191]) phase = 1;
    swap_stack(&child, parent);
    if (phase == 2 && $::stack_address() == here) phase = 3;
    swap_stack(&child, parent);
    $::trap();
}

// A jump to a function passes on what was pushed: here one word, and
// in by_hand the return address of a call.
[[naked, abi(SWITCH_ABI), clobber("flags")]]
static uptr take_word() {
    register uptr *sp "rsp";
    register uptr result "rax";
    result = *sp;
    sp += 1;
    $::_ret();
}

[[naked, abi(SWITCH_ABI), clobber("flags")]]
static uptr leave_word(uptr word) {
    $::_push(word);
    goto take_word;
}

[[naked, abi(SWITCH_ABI), clobber("flags")]]
static uptr by_hand(uptr word) {
    register label back "rax" = by_hand::resume;
    $::_push(back);
    goto leave_word;
resume:
    $::_ret();
}

[[abi(HOST_ABI), link_name("switch_entry")]]
global i32 switch_entry() {
    if (by_hand(77) != 77) return 5;
    // Six saved words (eight on Win64), a return target, then space
    // for a return address and Win64's four home slots.
    space[8186] = (uptr)worker;
    child = (uptr)&space[8186 - (MS ? 8 : 6)];
    uptr seen = 0;
    sample(&seen, child);
    if (seen != child) return 4;
    swap_stack(&parent, child);
    if (phase != 1) return 1;
    phase = 2;
    swap_stack(&parent, child);
    if (phase != 3) return 2;
    return 0;
}
