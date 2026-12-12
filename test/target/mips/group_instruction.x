// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 status;

[[noinline]] global void reset_state() {
    status = 4;
}

[[noinline]] global void update(u8 *addr, u32 len) {
    if (len < 4096u32) $::_cache(17, *addr);
    else reset_state();
}

[[noinline]] global void set_config(u32 word) {
    $::_mtc0(word, 12);
    status = 2;
}

[[noinline]] global u32 check(u8 *addr, u32 word) {
    $::_cache(17, *addr);
    if (word == 7) return 0;
    return 1;
}

global u32 drive(u8 *addr, u32 word) {
    set_config(word);
    update(addr, word);
    return check(addr, word) + 2;
}
