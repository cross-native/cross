// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The two identical bodies deliberately have different incoming hazards.
[[unique_address, noinline]] global void private_line(u32 *p) {
    $::_cache(17, *p);
}

[[noinline]] global void shared_line(u32 *p) {
    $::_cache(17, *p);
}

global void clean_edge(u32 *p) {
    private_line(p);
}

global void clean_again(u32 *p) {
    shared_line(p);
}

global void dirty_edge(u32 *p, u32 *other, u32 x) {
    fence();
    *other = x;
    shared_line(p);
}

[[noinline]] global void fence() {
    $::_sync();
}

[[noinline]] global void save_word(u32 *p) {
    *p = 11;
}

global void after_fence(u32 *p) {
    fence();
    $::_cache(17, *p);
}

global void after_save(u32 *p) {
    save_word(p);
    $::_cache(17, *p);
}

global void public_line(u32 *p) {
    $::_cache(17, *p);
}

global u32 read_count(u32 value) {
    $::_mtc0(value, 11);
    u32 result;
    $::_mfc0(result, 9);
    return result;
}

global void record_stack(u32 *where) {
    register void *base "sp";
    *where = (u32)(uptr)base;
}

global void record_frame(u32 *where) {
    register u32 base "fp";
    *where = base;
}
