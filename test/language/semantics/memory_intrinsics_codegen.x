// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void matrix_copy(in f32 (*to)[4], in const f32 (*from)[4]) {
    $::memcpy(to, from, sizeof(f32[4][4]));
}
global void matrix_move(in f32 (*to)[4], in const f32 (*from)[4]) {
    $::memmove(to, from, sizeof(f32[4][4]));
}
global void matrix_clear(in f32 (*to)[4]) { $::memset(to, 0, sizeof(f32[4][4])); }
global void copy_variable(in u32 *to, in const u32 *from, in uptr count) { $::memcpy(to, from, count); }
global void move_variable(in u32 *to, in const u32 *from, in uptr count) { $::memmove(to, from, count); }
global void set_variable(in u32 *to, in i32 value, in uptr count) { $::memset(to, value, count); }

[[always_inline]] static void put(in void *to, in const void *from, in uptr count) {
    $::memcpy(to, from, count);
}
global void copy_after_inline(in void *to, in const void *from) {
    put(to, from, 64);
}
global void copy_unknown_alignment(in void *to, in const void *from, in uptr count) {
    put(to, from, count);
}
static u64 aligned_from[8];
static u64 aligned_to[8];
global u64 copy_known_alignment() {
    put(aligned_to, aligned_from, 64);
    return aligned_to[7];
}
typedef u64 byte_aligned [[aligned(1)]];
global byte_aligned packed_from[8];
global byte_aligned packed_to[8];
global void copy_byte_aligned() {
    put(packed_to, packed_from, 64);
}

global u32 forwarded(in u32 value) {
    u32 local;
    $::memcpy(&local, &value, sizeof(local));
    return local;
}
global u32 eliminated(in u32 value) {
    u32 local;
    $::memset(&local, 1, sizeof(local));
    $::memcpy(&local, &value, sizeof(local));
    return local;
}

// Counts need not fit the compiler's storage or describe a static object.
global void enormous_copy(in u32 *to, in const u32 *from) { $::memcpy(to, from, 1073741824uptr); }
global void enormous_move(in u32 *to, in const u32 *from) { $::memmove(to, from, 1073741823uptr); }
global void enormous_set(in u32 *to, in u8 value) { $::memset(to, value, 1073741823uptr); }
