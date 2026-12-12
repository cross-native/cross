// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "debug_info_inline_ranges.h"

global u32 convert(u32 value) {
    return quantize(value) + 1u32;
}

global u32 *emit(u32 *p, u32 flag, u32 x) {
    return append(p, flag, x);
}
