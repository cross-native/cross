// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 visits;
global volatile u32 bias;

[[noinline, weak]] global u32 read_value(u32 value) {
    visits += 1;
    return value + bias;
}

[[noinline]] static u32 work(u32 value, u32 multiplier) {
    return read_value(value) * multiplier + (value ^ multiplier);
}

[[noinline]] static u32 relay(u32 value, u32 multiplier) {
    return work(value, multiplier) + 3;
}

[[noinline]] static u32 cycle_right(u32 depth, u32 value);

[[noinline]] static u32 cycle_left(u32 depth, u32 value) {
    if (depth == 0) return relay(value, 4);
    return cycle_right(depth - 1, value + 1) + 5;
}

[[noinline]] static u32 cycle_right(u32 depth, u32 value) {
    if (depth == 0) return relay(value, 7);
    return cycle_left(depth - 1, value + 2) + 8;
}

[[noinline]] global u32 direct(u32 value) {
    return work(value, 2) ^ 8;
}

[[noinline]] global u32 via_relay(u32 value) {
    return relay(value, 3) ^ 6;
}

[[noinline]] static u32 transitive_work(u32 value) {
    return read_value(value ^ 3) + value * 5;
}

[[noinline]] static u32 transitive_relay(u32 value) {
    return transitive_work(value) + 17;
}

[[noinline]] global u32 transitive(u32 value) {
    if (value & 1) return transitive_relay(value) ^ 8;
    return transitive_relay(value + 1) ^ 6;
}

[[noinline]] static u32 held_work(u32 value, u32 multiplier) {
    return (read_value(value) ^ multiplier) + value * multiplier;
}

[[noinline]] global u32 busy(volatile u32 *row, u32 value) {
    u32 a = row[0], b = row[1], c = row[2], d = row[3];
    u32 e = row[4], f = row[5], g = row[6], h = row[7];
    u32 result = held_work(value, value + 3);
    return (result ^ a) * b + (result ^ c) * d +
           (result ^ e) * f + (result ^ g) * h;
}

global i32 test_entry() {
    bias = 11;
    visits = 0;
    if (direct(7) != 33 || via_relay(9) != 79) return 1;
    if (cycle_left(3, 4) != 169 || cycle_right(2, 8) != 182) return 2;
    if (transitive(5) != 51 || transitive(6) != 69) return 3;
    u32 row[8] = { 2, 3, 4, 5, 6, 7, 8, 9 };
    if (busy(row, 2) != 532) return 4;
    return visits != 7;
}
