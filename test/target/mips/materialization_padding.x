// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 materialization_padding(in u32 value, in u32 divisor) {
    u32 quotient = value / divisor;
    u32 rem = value % divisor;
    return (rem * 0x9e3779b1u32) ^ quotient;
}
