// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Register inputs include constants, arithmetic, memory reads and calls.
global u32 next_word();
global void write_controls(in u32 bits, in u8 *line, in u32 *words) {
    u32 old;
    $::_mfc0(old, 12);
    $::_mtc0(old | bits, 12);
    $::_mtc0(0u32, 11);
    $::_mtc0(9u32, 9);
    $::_ctc1(words[1] & 3u32, 31);
    $::_ctc1(0u32, 31);
    $::_cache(16 + 1, *(line + bits));
    $::_mtc0(next_word(), 9);
}

global uptr base_bits() {
    register uptr base "gp";
    register u32 empty "zero";
    $::_mtc0(empty, 9);
    return base;
}

#if WIDE
global void wide_controls(in u64 address) {
    $::_dmtc0(address + 8u64, 14);
    $::_dmtc0(0u64, 10);
}
#else
global void selected_controls(in u32 x) {
    $::_mtc0(x ^ 3u32, 16, 2);
    $::_mtc0(0u32, 16, 1);
}
#endif

// Both a fixed zero binding and a literal must work with only one temporary.
// Reusing the first result across the intervening write would need a spill.
[[naked, clobber("t1")]] global void reload() {
    register uptr link "ra";
    register u32 value "t1";
    register u32 z "zero";
    $::_addiu(value, 0u32, 2);
    $::_mtc0(value, 18);
    $::_addiu(value, z, 3);
    $::_mtc0(value, 18);
    $::_addiu(value, 0u32, 2);
    $::_mtc0(value, 18);
    $::_addiu(value, z, 3);
    $::_mtc0(value, 18);
    $::_jr(link);
}

void receive(in u32 word);
[[naked, clobber()]] global void enter() { goto receive; }
[[naked, clobber()]] global void enter_raw() { $::_j(receive); }
[[naked, clobber()]] global void enter_address() { goto (label)(uptr)&receive; }
[[naked, clobber("ra")]] global void enter_link() { $::_jal(receive); }

[[naked, clobber()]] global void finish() {
    register uptr link "ra";
    global label landing:
    $::_jr(link);
}
[[naked, clobber()]] global void land() { $::_j(finish::landing); }
[[naked, clobber("ra")]] global void land_link() { $::_jal(finish::landing); }
