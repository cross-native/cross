// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef f32 lanes [[ext_vector_type(4)]];
struct lane_record { lanes field; };

global struct lane_record c_wide_make(const lanes *value);
global f32 c_wide_take(struct lane_record item);

[[noinline]] global struct lane_record x_wide_make(const lanes *value) {
    struct lane_record item = {*value + 1.0f32};
    return item;
}

[[noinline]] global f32 x_wide_take(struct lane_record item) {
    return item.field[0] - item.field[3];
}

[[noinline]] global f32 x_wide_send(const lanes *value) {
    struct lane_record item = {*value * 2.0f32};
    return c_wide_take(item);
}

[[noinline]] global f32 x_wide_read(const lanes *value) {
    struct lane_record item = c_wide_make(value);
    return item.field[0] - item.field[3];
}
