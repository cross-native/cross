// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[naked, clobber("memory", "a0", "a1", "a7")]] global void exit_zero() {
    register uptr n "a7";
    register uptr code "a0";
    $::_addi(n, (uptr)0, 93);
    $::_addi(code, (uptr)0, 0);
    $::_ecall();
    $::_ebreak();
}

[[naked, clobber("memory", "t0")]] global void restore() {
    register uptr t "t0";
    $::_csrrsi(t, "mhartid", 0);
    $::_csrrs(t, "mie", t);
    $::_csrrw(t, "mscratch", t);
    $::_csrrc(t, "mie", t);
    $::_csrrwi(t, "mscratch", 7);
    $::_csrrsi(t, "mstatus", 8);
    $::_csrrci(t, 0x300, 8);
    $::_fence("rw", "iorw");
    $::_wfi();
    $::_mret();
}

[[naked]] global void resume() {
    $::_sret();
}

global volatile i32 ticks;
global volatile f32 input = 1.5f32;
[[noinline]] global f32 compute(f32 v) { return v + 2.5f32; }
[[interrupt("machine")]] global void tick() {
    ticks += (i32)compute(input);
}
[[interrupt("supervisor")]] global void increment() {
    ticks += 1;
}
