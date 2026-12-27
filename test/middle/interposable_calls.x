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

global const u32 number = 6;
[[noinline]] static u32 read_number(u32 x) { return number + x; }

$::static_assert(read_number(3) == 9, "required evaluation uses the initializer");

global u32 through_read() { return read_number(3) + 1; }

global u32 another;
global u32 copy(u32 x) { return x; }

// The executable can supply aliases for either pair of definitions.
[[noinline]] static u32 same_objects() { return (u32)(&observed == &another); }
[[noinline]] static u32 same_functions() { return (u32)(&maybe_write == &copy); }

global u32 check_addresses() { return same_objects() + 2 * same_functions(); }
