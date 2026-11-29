// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("o32")]] global u32 change_word(in u32 *p);

global u32 test_entry() {
    u32 word = 35u32;
    if (change_word(&word) != 1u32 || word != 42u32) return 1u32;
    return 0u32;
}
