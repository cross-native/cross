/* Copyright (C) 2026 Cross contributors
   SPDX-License-Identifier: GPL-3.0-or-later */

typedef float lanes __attribute__((vector_size(16)));
struct lane_record { lanes field; };

struct lane_record x_wide_make(const lanes *value);
float x_wide_take(struct lane_record item);
float x_wide_send(const lanes *value);
float x_wide_read(const lanes *value);

struct lane_record c_wide_make(const lanes *value) {
    return (struct lane_record){*value + 1.0f};
}

float c_wide_take(struct lane_record item) {
    return item.field[0] - item.field[3];
}

float c_wide_send(const lanes *value) {
    return x_wide_take((struct lane_record){*value * 2.0f});
}

float c_wide_read(const lanes *value) {
    return c_wide_take(x_wide_make(value));
}

int main(void) {
    const lanes value = {-3.0f, 4.5f, -2.75f, 1.25f};
    const struct lane_record result = x_wide_make(&value);
    if (result.field[0] != -2.0f || result.field[1] != 5.5f ||
        result.field[2] != -1.75f || result.field[3] != 2.25f) return 1;
    if (x_wide_take(result) != -4.25f || x_wide_read(&value) != -4.25f) return 2;
    if (x_wide_send(&value) != -8.5f || c_wide_send(&value) != -8.5f) return 3;
    return 0;
}
