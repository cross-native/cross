// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u64 U64x8 [[vector_size(64)]];
typedef i64 I64x8 [[vector_size(64)]];
global U64x8 input_a;
global U64x8 input_b;
global I64x8 masks;

#ifdef PRIVATE
[[noinline]]
static void compare_private() {
    masks = input_a < input_b;
}

[[abi("mask-test")]]
global void compare() {
    compare_private();
}
#else
[[abi("mask-test")]]
global void compare() {
    masks = input_a < input_b;
}
#endif
