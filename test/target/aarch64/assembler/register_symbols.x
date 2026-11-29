// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 S0 = 11u32;
global u32 x31 = 13u32;
global u32 V0 = 17u32;
global u32 d8 = 23u32;
global u32 eq = 19u32;

[[link_name("LR"), noinline]] global u32 read_symbols() {
    return S0 + x31 + V0 + d8 + eq;
}

global i32 test_main() {
    return read_symbols() == 83u32 ? 0 : 1;
}
