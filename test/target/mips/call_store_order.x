// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]]
global u32 slot_order_read(in u32 *cell, in u32 value) {
    return *cell + value;
}

[[noinline]]
global u32 slot_order_write(in u32 *cell, in u32 value) {
    *cell = value;
    return slot_order_read(cell, value) + 1u32;
}
