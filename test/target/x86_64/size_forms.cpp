// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdint>

extern "C" {
uint64_t low_mask(uint64_t);
uint32_t keep_both(uint32_t);
uint64_t last_arg(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
}

int main() {
    if (low_mask(~0ULL) != 0xfffffffcULL) return 1;
    if (keep_both(0xabcdef01) != (0xabcdef01 ^ 0xabcdef)) return 2;
    if (last_arg(1, 2, 3, 4, 0x123456789abcdef0ULL) != 0x123456789abcdef0ULL) return 3;
}
