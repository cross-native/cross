// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef WP_START
u32 wp_peer(in u32 value);
u32 wp_input [[link_name("wp_listed_object")]];
global u32 wp_shared = 5u32;

global volatile u32 wp_local_storage;
global u32 wp_written[2];
global const u32 wp_constant[2] = {11u32, 29u32};
global const u32 private_seed = 13u32;
global u32 inline_seed = 19u32;
static u32 local_seed = 23u32;
global u32 private_target;
global u32 *private_slot;
struct publication { u32 *address; };
global u32 via_record = 3u32;
static struct publication record_holder = { &via_record };
[[export]] global struct publication get_record() { return record_holder; }
[[export, noinline]] global u32 read_via_record() { return via_record; }
global u32 modified = 7u32;
global u32 recorded = 2u32;
static u32 *publication[1];
static void publish(in u32 *p) { publication[0] = p; }
[[export]] global u32 *published() { return publication[0]; }
[[export, noinline]] global u32 read_recorded() { return recorded; }
static void change(in u32 *p, in u32 v) { *p = v; }
static u32 *save_private(in u32 *p) { private_slot = p; return p; }
global u32 *private_table[1] = { &private_target };
static const u32 *relay(in const u32 *p) { return p; }
[[noinline]] static u32 inspect(in const u32 *p, in u32 value) { return *relay(p) + value; }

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
global u32 wp_jump_target(u32 value) { return value * 3u32 + 7u32; }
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
    if (*save_private(&inline_seed) != 19u32 || inspect(&private_seed, value) != value + 13u32) return 0u32;
    if (*save_private(&local_seed) != 23u32) return 0u32;
    struct publication saved = get_record();
    *saved.address = value;
    if (read_via_record() != value) return 0u32;
    publish(&recorded);
    *published() = value;
    if (read_recorded() != value) return 0u32;
    change(&modified, value);
    if (modified != value) return 0u32;
    private_slot = &private_target;
    wp_written[value & 1u32] = value;
    wp_local_storage = value;
    u32 other;
    const u32 result = wp_local(wp_local_storage, value, other);
    wp_shared = wp_input + 4u32;
    return result + other + wp_peer(wp_input);
}
#endif
