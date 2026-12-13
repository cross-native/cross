// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 residual_dispatch(in u8 key, in u32 value) {
    switch (key) {
    case 0: return value + 11u32;
    case 1: return value * 5u32;
    case 2: return value ^ 21u32;
    case 3: return value - 17u32;
    case 4: return value >> 2;
    case 5: return value | 128u32;
    case 6: return value / 3u32;
    case 7: return value & 31u32;
    case 8: return ~value;
    case 9: return value * 7u32;
    case 10: return value ^ 75u32;
    case 11: return value + 23u32;
    default: return 101u32;
    }
}

global u32 residual_exhaustive_dispatch(in u32 key, in u32 value) {
    switch (key & 7u32) {
    case 0: return value + 11u32;
    case 1: return value * 5u32;
    case 2: return value ^ 21u32;
    case 3: return value - 17u32;
    case 4: return value >> 2;
    case 5: return value | 128u32;
    case 6: return value / 3u32;
    default: return value & 31u32;
    }
}
