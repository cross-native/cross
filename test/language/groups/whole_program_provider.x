// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef WP_START
u32 wp_peer(in u32 value);
u32 wp_input [[link_name("wp_listed_object")]];
global u32 wp_shared = 7u32;

global volatile u32 wp_local_storage;
global u32 wp_written[2];
global const u32 wp_constant[2] = {11u32, 29u32};
global u32 wp_escaped;
global u32 wp_initialized_address;
[[export]] global u32 *wp_address_table[1] = { &wp_initialized_address };

global u32 *wp_object_address() [[export]] { return &wp_escaped; }

typedef u32 (*wp_step)(in u32);
[[noinline]] global u32 wp_indirect(in u32 value) { return value ^ 9u32; }
[[export]] global wp_step wp_callback = wp_indirect;

[[used]] global u32 wp_used;
[[retain]] global u32 wp_retained() { return 1u32; }
[[abi(WP_ABI)]] global u32 wp_explicit(in u32 value) { return value; }

#ifdef WP_HOST
global u32 wp_manual(in u32 value "ecx") -> "eax" { return value; }
[[naked]] global void wp_raw() { $::_ret(); }
#endif

global u32 wp_unused() { return 99u32; }
global u32 wp_inline(in u32 value) { return value + 1u32; }

[[noinline]]
global u32 wp_local(in u32 value, in u32 ignored, out u32 other) {
    other = value + wp_constant[0];
    return wp_inline(value);
}

[[noinline]]
global u32 wp_provider(in u32 value) {
    wp_written[value & 1u32] = value;
    wp_local_storage = value;
    u32 other;
    const u32 result = wp_local(wp_local_storage, value, other);
    return result + other + wp_peer(wp_input);
}
#endif
