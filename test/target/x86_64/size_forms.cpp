// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdint>

extern "C" {
int feed(int64_t x, int n) { return static_cast<int>(x >> 32) + n; }
int negative_call(int64_t);
uint64_t zero_extended();
uint64_t low_mask(uint64_t);
uint32_t keep_both(uint32_t);
uint64_t last_arg(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t);
}

int main() {
    if (low_mask(~0ULL) != 0xfffffffcULL) return 1;
    if (keep_both(0xabcdef01) != (0xabcdef01 ^ 0xabcdef)) return 2;
    if (last_arg(1, 2, 3, 4, 0x123456789abcdef0ULL) != 0x123456789abcdef0ULL) return 3;
    if (negative_call(INT64_C(0x300000001)) != 2) return 4;
    if (zero_extended() != UINT32_MAX - 1) return 5;
}
