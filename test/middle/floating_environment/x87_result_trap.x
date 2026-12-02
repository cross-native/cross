// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile f80 tiny = -0x1p-16382f80;
global volatile f80 half = 0.5f80;

#if defined(REQUIRED)
global f80 flushed = $::eval(-0x1p-16382f80 * 0.5f80);
#endif

[[fp_exceptions(strict)]]
global u32 test_entry() {
    tiny * half;
    return 1u32;
}
