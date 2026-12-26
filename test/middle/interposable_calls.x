// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 observed;

[[noinline]] global u32 maybe_write(u32 x) { return x; }
[[noinline, visibility("hidden")]] global u32 local_value(u32 x) { return x; }

global u32 after_call(u32 x) {
    observed = x;
    u32 result = maybe_write(5);
    return observed + result + local_value(7);
}
