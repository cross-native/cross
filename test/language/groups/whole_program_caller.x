// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef WP_START
u32 wp_provider(in u32 value);
u32 wp_shared;
u32 wp_local(in u32 value, in u32 ignored, out u32 other);
u32 wp_inline(in u32 value);
volatile u32 wp_local_storage;

typedef u32 (*wp_step)(in u32);
wp_step wp_callback;

global u32 wp_input [[link_name("wp_listed_object")]] = 3u32;
[[noinline]] global u32 wp_peer(in u32 value) { return value + wp_shared; }

[[export]] global u32 wp_api(in u32 value);
global u32 wp_api(in u32 value) { return value - 2u32; }

// Nothing uses these, so their references keep nothing external.
static u32 unused_reader() { return wp_inline(wp_local_storage); }
static u32 unused_caller() { return unused_reader(); }

#ifdef WP_HOST
u32 wp_jump_target(u32 value);
[[naked]] global u32 wp_relay(u32 value) { goto wp_jump_target; }
#endif

global i32 WP_START() {
#ifdef WP_HOST
    if (wp_relay(9u32) != 34u32) return 2;
#endif
    const u32 value = wp_provider(wp_input);
    const wp_step callback = wp_callback;
    return value == 28u32 && callback(value) == 21u32 && wp_api(value) == 26u32 ? 0 : 1;
}
#endif
