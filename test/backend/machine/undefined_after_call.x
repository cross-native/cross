// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Compile only. The uninitialized read needs a register at its use.
// It owns no bits across the call or its argument setup.
global i32 palette(i32, i32, i32);
global i32 sample() {
    i32 use;
    i32 index = palette(255, 255, 255);
    if (!use) return 1;
    return index;
}
