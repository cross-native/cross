// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The first hardware update needs a byte even when its data is already
// mixed into the state. A reserved staging register rules that form out.
global u32 update(u32 state, u64 data) {
    for (u8 i = 0; i < 16; ++i) {
        u32 b = (state ^ (u32)data) & 1;
        state = (state >> 1) ^ (0x82f63b78u32 & (0u32 - b));
        data >>= 1;
    }
    return state;
}
