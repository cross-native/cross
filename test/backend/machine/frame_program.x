// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u64 frame_observe();

struct frame_aligned_cell [[aligned(64)]] {
    volatile u64 value;
};

[[noinline]]
static u64 frame_distant_argument(in u64 value "stack+8192") -> "rax" {
    return value + 5u64;
}

[[noinline]]
global u64 frame_dynamic(in uptr count) {
    stack volatile u8 bytes[count];
    bytes[0] = 7u8;
    bytes[count - 1u64] = 9u8;
    return frame_distant_argument(frame_observe()) + bytes[0] + bytes[count - 1u64];
}

[[noinline]]
static u64 frame_anchor_argument(in u64 marker "r15") -> "rax" {
    return frame_observe() + marker;
}

[[noinline]]
global u64 frame_realigned(in uptr count) {
    struct frame_aligned_cell cell;
    stack volatile u8 bytes[count];
    cell.value = 11u64;
    bytes[count - 1u64] = 13u8;
    return frame_anchor_argument(2u64) + cell.value + bytes[count - 1u64] +
           ((uptr)&cell & 63u64);
}

[[noinline]]
global u64 frame_probed() {
    volatile u8 bytes[12288];
    bytes[0] = 17u8;
    bytes[4096] = 19u8;
    bytes[8192] = 23u8;
    bytes[12287] = 29u8;
    return frame_observe() + bytes[0] + bytes[4096] + bytes[8192] + bytes[12287];
}

[[noinline]]
global u64 frame_red_zone(in u64 input) {
    volatile u64 local[4];
    local[3] = input;
    local[0] = 31u64;
    return local[3] + local[0];
}

[[abi("sysv_abi"), noinline, variadic(u64 *values "gp_arg_area")]]
global u64 frame_variadic_sysv(in u64 tag, ...) {
    return tag + values[0] + values[1];
}

[[abi("ms_abi"), noinline, variadic(u64 *values "argument_area")]]
global u64 frame_variadic_win64(in u64 tag, ...) {
    return tag + values[0] + values[1];
}

[[noinline]]
static u64 frame_manual(in u64 item "r10") -> "rax" {
    register u64 local "rbx" = item + 37u64;
    return local;
}

[[noinline]]
global u64 frame_manual_entry(in u64 value) {
    register u64 keep "rbx" = value + 41u64;
    return frame_manual(value) + keep;
}
