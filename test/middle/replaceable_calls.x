// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// These bodies have no effects. The definitions selected at link time do.
[[weak, noinline]] global void update(u32 *p, u32 v) {}
[[weak]] global void adjust(u32 *p, u32 v) {}

[[noinline]] static u32 after_update(u32 x, u32 v) {
    update(&x, v);
    return x;
}

[[noinline]] static u32 after_adjust(u32 x, u32 v) {
    adjust(&x, v);
    return x;
}

global u32 observed;
[[weak, noinline]] global u32 maybe_write(u32 x) { return x; }
$::static_assert(maybe_write(5) == 5, "required evaluation uses the visible body");

global i32 test_entry() {
    if (after_update(1, 5) != 22) return 1;
    if (after_adjust(1, 5) != 24) return 2;
    observed = 1;
    u32 value = maybe_write(5);
    if (observed + value != 27) return 3;
    return 0;
}

global i32 test_main() { return test_entry(); }
