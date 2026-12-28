// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
typedef u32 block [[vector_size(64)]];
typedef void (*adder)(block *a, block *b);

global adder choose();
global block x, y;

[[abi("sysv_abi")]] global i32 main() {
    for (u32 i = 0; i < 16; ++i) x[i] = i+1;
    y = x;
    adder op = choose();
    op(&x, &y);
    for (u32 i = 0; i < 16; ++i) if (x[i] != (i+1)*2) return 1;
    return 0;
}
