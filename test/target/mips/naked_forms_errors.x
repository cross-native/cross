// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if NAKED_ERROR == 0
[[naked, clobber("k1")]]
global void vector() {
    register u32 epc "k1";
    $::_rfe(epc);
}
#elif NAKED_ERROR == 1
[[naked, clobber("k0")]]
global void vector() {
    register u32 config "k0";
    $::_mfc0(config, 16, 1);
    $::_eret();
}
#elif NAKED_ERROR == 2
[[naked]]
global void idle() {
    $::_wait();
    $::_eret();
}
#elif NAKED_ERROR == 3
global u32 managed(in u32 a, in u32 b) {
    $::_beq(a, b, done);
    return 1u32;
done:
    return 0u32;
}
#elif NAKED_ERROR == 4
[[naked, clobber()]]
global void bump(inout u32 value "*t4") {
    register u32 link "ra";
    value = value + 1u32;
    $::_jr(link);
}
global u32 caller(in u32 start) {
    u32 value = start;
    bump(value);
    return value;
}
#elif NAKED_ERROR == 5
// One 32-bit GPR cannot hold a u64 parameter.
[[naked, clobber()]]
global void wide(in u64 value "a0") {
    register u32 link "ra";
    $::_jr(link);
}
global void caller(in u64 start) {
    wide(start);
}
#elif NAKED_ERROR == 6
// A selected constant word needs a GPR even if its result lives in an FPR.
[[naked, clobber()]]
global f32 literal() -> "f4" {
    register f32 result "f4";
    register u32 link "ra";
    result = 3.25f32;
    $::_jr(link);
}
#elif NAKED_ERROR == 7
// A plain declaration names the ABI's location, a0.
u32 pick(u32 value);
[[naked, clobber()]]
global u32 pick(in u32 value "t4") -> "v0" {
    register u32 result "v0";
    register u32 link "ra";
    result = value;
    $::_jr(link);
}
#elif NAKED_ERROR == 8
// A plain declaration keeps the ABI's saved registers.
u32 spill(u32 value);
[[naked, clobber("s0")]]
global u32 spill(in u32 value) {
    register u32 result "v0";
    register u32 saved "s0";
    register u32 link "ra";
    saved = value;
    result = saved;
    $::_jr(link);
}
#elif NAKED_ERROR == 9
void pair(u32 a, u32 b);
[[naked, clobber()]]
global void swap(in u32 a, in u32 b) {
    [[musttail]] return pair(b, a);
}
#elif NAKED_ERROR == 10
global void (*hook)();
[[naked, clobber()]]
global void call_hook() {
    [[musttail]] return hook();
}
#elif NAKED_ERROR == 11
void report(u32 code, ...);
[[naked, clobber()]]
global void forward(in u32 code, in u32 extra) {
    [[musttail]] return report(code, extra);
}
#elif NAKED_ERROR == 12
// A 32-bit CPU's ABI passes a u64 in two registers.
[[naked, clobber()]]
global u32 low_word(in u64 wide) -> "v0" {
    register u32 result "v0";
    register u32 link "ra";
    result = (u32)wide;
    $::_jr(link);
}
#elif NAKED_ERROR == 13
// A plain definition keeps its ABI's contract, which a naked one replaces.
[[naked, clobber()]] void plain_body(in u32 value "a0");
global void plain_body(u32 value) {}
#elif NAKED_ERROR == 14
// An unsigned parameter in a0 is not extended as a signed one.
void take_unsigned(u16 value);
[[naked, clobber()]]
global void pass_signed(i16 value) {
    [[musttail]] return take_unsigned(value);
}
#elif NAKED_ERROR == 15
// No register holds a record; the body reads its bits through a binding.
struct pair { u16 low; u16 high; };
[[naked, clobber()]]
global u32 low_of(struct pair value) -> "v0" {
    register u32 result "v0";
    register u32 link "ra";
    result = (u32)value.low;
    $::_jr(link);
}
#elif NAKED_ERROR == 16
// An explicit location passes a narrow value without its ABI's extension.
void take_short(i16 value);
[[naked, clobber()]]
global void pass_raw(in i16 value "a0") {
    [[musttail]] return take_short(value);
}
#elif NAKED_ERROR == 17
// An out parameter travels as the address of its cell.
void fill(out u32 value);
[[naked, clobber()]]
global void pass_cell() {
    register u32 word "a0";
    [[musttail]] return fill(word);
}
#elif NAKED_ERROR == 18
// The o32 callee may store its register arguments in 16 bytes that the
// naked function's callers do not reserve.
void take_word(u32 value);
[[naked, clobber()]]
global void pass_word(in u32 value "a0") {
    [[musttail]] return take_word(value);
}
#elif NAKED_ERROR == 19
// Under -mabicalls a jump to a function defined elsewhere goes through the GOT.
void elsewhere(void);
[[naked, clobber()]]
global void leave() {
    [[musttail]] return elsewhere();
}
#elif NAKED_ERROR == 20
// A plain declaration extends a narrow result as its ABI does; a named
// result register carries raw bits.
u16 low_half(u32 value);
[[naked, clobber()]]
global u16 low_half(in u32 value "a0") -> "v0" {
    register u32 result "v0";
    register u32 link "ra";
    result = value;
    $::_jr(link);
}
#elif NAKED_ERROR == 21
u32 widen(u16 value "a0");
[[naked, clobber()]]
global u32 widen(in u16 value) {
    register u32 result "v0";
    register u32 word "a0";
    register u32 link "ra";
    result = word;
    $::_jr(link);
}
#elif NAKED_ERROR == 22
// An inout parameter without a location is its channel's address.
[[naked, clobber()]]
global u32 peek(inout u32 count) {
    register u32 result "v0";
    register u32 link "ra";
    result = count;
    $::_jr(link);
}
#endif
