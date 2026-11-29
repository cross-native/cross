// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static uptr patch_address;
static u64 initial() { return 0x1234567800000000u64; }

[[naked]] global void raw_values(out u64 wide "r10", out i64 negative "r11",
                                out uptr layout "r8") {
    $::_movabs(wide, ($::patch(initial() + (u64)0xabcdefu128, patch_address)));
    $::_movabs(negative, $::patch(-1i64));
    $::_movabs(layout, (($::patch((uptr)sizeof(u64)))));
    $::_ret();
}

[[naked]] static void raw_absolute(out uptr address "r9") {
    $::_movabs(address, $::patch((uptr)&*((u32*)0x1000uptr + 2u32)));
    $::_ret();
}

global uptr copied_field;

[[syntax_expander]] static $::meta::tokens arms(in $::meta::syntax_match input) {
    $::meta::syntax condition = $::syntax::node(input, "condition");
    $::meta::syntax instruction = $::syntax::node(input, "instruction");
    return $::quote { if ($::unquote(condition)) { $::unquote(instruction) } else { $::unquote(instruction) } };
}
syntax Arms : statement {
    prefix "choose_arm";
    match "(" condition:expr ")" instruction:stmt;
    expand arms;
}
syntax Arms;

[[naked, clobber("flags")]]
static u64 copied(in u32 choose "r9d") -> "r8" {
    register u64 value "r8";
    choose_arm(choose) $::_movabs(value, $::patch(7u64, copied_field));
    $::_ret();
}

[[raw_inline]] static u16 materializer() { return $::patch(0x9234u16); }
[[naked, clobber("flags")]]
static u32 counted(in u64 input "r9") -> "r8d" {
    register u32 result "r8d";
    result = $::popcount(input);
    $::_ret();
}

[[naked, clobber("r10")]]
static u32 widened() -> "r8d" {
    register u32 result "r8d";
    result = (u32)materializer();
    $::_ret();
}

[[noinline]] static i32 check_values() {
    u64 wide;
    i64 negative;
    uptr layout;
    raw_values(wide, negative, layout);
    if (wide != 0x1234567800abcdefu64) return 1;
    if (negative != -1i64 || layout != sizeof(u64)) return 2;
    if (!patch_address || *((u64*)patch_address) != wide) return 3;
    uptr absolute;
    raw_absolute(absolute);
    if (absolute != 0x1008uptr) return 4;
    if (copied(0u32) != 0xabcdef0087654321u64 ||
        copied(1u32) != 0xabcdef0087654321u64) return 5;
    if (counted(0x800000ff00000001u64) != 10u32) return 6;
    if (widened() != 0x9234u32) return 7;
    return 0;
}

[[abi(HOST_ABI), link_name("raw_patch_entry")]]
global i32 raw_patch_entry() { return check_values(); }
