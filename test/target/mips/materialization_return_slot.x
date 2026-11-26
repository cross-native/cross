// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

u32 materialization_fallback(in u32 value);

global u32 materialization_early_word(in u32 value) {
    if (value == 0u32) return 0x1234abcdu32;
    return materialization_fallback(value) + 1u32;
}
