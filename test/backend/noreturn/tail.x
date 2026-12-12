// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[naked, noreturn, clobber("f20", "s3")]] global void stop_now();
global volatile u32 state;

#ifdef PUBLIC
[[noinline]] global void advance(u32 count) {
#else
[[noinline]] void advance(u32 count) {
#endif
    if (state == count) stop_now();
    state = count + 1u32;
}

void callback() {
    [[musttail]] return advance(3u32);
}
global void (*hook)() = callback;
