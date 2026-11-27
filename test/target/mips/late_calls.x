// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 add_three(u32 value) {
    return value + 3u32;
}

[[noinline]] global u32 via_sibling(u32 value) {
    return add_three(value + 1u32);
}

[[noinline]] static u32 via_register(u32 (*operation)(u32 value), u32 value) {
    return operation(value) + 5u32;
}

global u32 test_entry() {
    return (via_sibling(11u32) == 15u32 &&
            via_register(add_three, 11u32) == 19u32) ? 0u32 : 1u32;
}
