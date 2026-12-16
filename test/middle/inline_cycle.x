// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A three-edge cycle becomes a two-edge cycle, preserving the work after each call.
global u32 descend(in u32 n);
[[noinline]] static u32 step(in u32 n) {
    return descend(n - 1u32) + 1u32;
}
static u32 adjust(in u32 n) {
    return step(n) + 2u32;
}
global u32 descend(in u32 n) {
    if (n == 0u32) return 7u32;
    return adjust(n) + 4u32;
}

static u32 self(in u32 n) {
    if (n == 0u32) return 1u32;
    return self(n - 1u32) + n;
}
global u32 bounce(in u32 n);
static u32 back(in u32 n) {
    return bounce(n - 1u32) + 5u32;
}
global u32 bounce(in u32 n) {
    if (n == 0u32) return 0u32;
    return back(n) + 3u32;
}
static u32 shared(in u32 n) {
    return step(n) + 11u32;
}
[[noinline]] static u32 pinned(in u32 n) {
    return step(n) + 17u32;
}

global u32 test_entry() {
    if (descend(512u32) != 3591u32) return 1u32;
    if (self(8u32) != 37u32) return 2u32;
    if (bounce(11u32) != 88u32) return 3u32;
    if (shared(1u32) + shared(2u32) != 45u32) return 4u32;
    if (pinned(3u32) != 39u32) return 5u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
