// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void enable_bits(in u32 mask) {
    u32 flags;
    $::_mfc0(flags, 12);
    flags |= mask;
    $::_mtc0(flags, 12);
}

global void change_mode(in u32 flags) {
    $::_mtc0(flags, 12);
}

global void select_space(in u32 id) {
    $::_mtc0(id, 10);
}

global void probe_space(in u32 id) {
    $::_mtc0(id, 10);
    $::_tlbp();
}

global void notify();
global u32 progress;

global void publish(in u32 *dest, in u32 phase) {
    dest[1] = 42;
    notify();
    progress = 11;
    if (phase == 3) progress = 12;
}

global void install_watch(in u32 *dest, in u32 phase) {
    dest[1] = 42;
    notify();
    progress = 11;
    if (phase == 3) $::_mtc0(phase, 18);
}

#if $::has_instruction($::_cache)
global void flush_line(in u32 *dest, in u32 phase) {
    dest[1] = 42;
    notify();
    progress = 11;
    if (phase == 3) $::_cache(17, dest[1]);
}

global void flush_first(in u32 *line) {
    $::_cache(17, line[0]);
}
#endif

global void watch_after_store(in u32 *dest, in u32 flags) {
    dest[0] = flags;
    if (flags) $::_mtc0(flags, 19);
}

#if $::has_instruction($::_cache)
global void flush_after_store(in u32 *dest, in u32 flags) {
    dest[0] = flags;
    if (flags) $::_cache(17, dest[0]);
}
#endif
