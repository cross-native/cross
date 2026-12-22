// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[returns_twice]] i32 save_context(u32 *);
[[noreturn]] void resume_context(u32 *);

global u32 saved[20];
global volatile u32 sample = 7u32;
[[atomic]] global u32 total = 4u32;

[[noinline]] global u32 update(volatile u32 *p, u32 n) {
    u32 a = *p;
    sample = n;
    u32 b = *p;
    u32 old = $::atomic_fetch_add(&total, a * b, $::memory::seq_cst);
    *p = old;
    return a + b + sample;
}

[[noinline]] global void again(u32 x) {
    sample = x;
    resume_context(saved);
}

global i32 test() {
    u32 first = update(&sample, 11u32);
    if (first != 22u32 || sample != 4u32 || total != 81u32) return 1;
    if (save_context(saved) == 0) again(first + 1u32);
    if (sample != 23u32 || first != 22u32) return 2;
    if (update(&sample, first) != 126u32 || sample != 81u32 || total != 587u32) return 3;
    return 0;
}
