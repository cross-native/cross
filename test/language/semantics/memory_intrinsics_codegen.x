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
