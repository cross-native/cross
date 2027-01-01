// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TEST_MAIN
#define TEST_MAIN test_main
#endif
global i32 TEST_MAIN();

#if $::has_abi("sysv_abi")
#define EXIT 60
[[naked, clobber("rax", "rcx", "r11", "flags", "memory")]]
static void finish(uptr n "rax", uptr code "rdi") {
    $::_syscall();
    $::_ret();
}
#elif $::has_abi("aapcs64")
#define EXIT 93
[[naked, clobber("x0", "memory")]]
static void finish(uptr n "x8", uptr code "x0") {
    $::_svc(0);
    $::_ret();
}
#elif $::has_abi("aapcs")
#define EXIT 1
[[naked, clobber("r0", "memory")]]
static void finish(uptr n "r7", uptr code "r0") {
    $::_svc(0);
    $::_ret();
}
#elif $::has_abi("sysv_ppc")
#define EXIT 1
[[naked, clobber("r3", "cr0", "memory")]]
static void finish(uptr n "r0", uptr code "r3") {
    $::_sc();
    $::_blr();
}
#elif $::has_abi("rvx64") || $::has_abi("rvx32")
#define EXIT 93
[[naked, clobber("a0", "a1", "memory")]]
#if $::has_feature($::feature::e)
static void finish(uptr n "t0", uptr code "a0") {
#else
static void finish(uptr n "a7", uptr code "a0") {
#endif
    $::_ecall();
    $::_ret();
}
#else
#define EXIT ($::target::pointer_bytes == 8 ? 5058 : 4001)
[[naked, clobber("v0", "a3", "memory")]]
static void finish(uptr n "v0", uptr code "a0") {
    $::_syscall();
    register void *link "ra";
    $::_jr(link);
}
#endif

[[abi("linux-start"), noreturn]]
global void _start() {
    finish(EXIT, (uptr)TEST_MAIN());
    $::trap();
}
