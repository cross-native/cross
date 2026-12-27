// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdint>

extern "C" {
void unaligned16(uint8_t*, const uint8_t*);
struct View { uint32_t *data; uint64_t tag; };
View read_view(uint32_t *p, uint64_t tag) { return {p, tag + 17}; }
uint64_t finish_view(uint64_t tag, uint64_t sum) { return tag ^ sum; }
uint64_t consume_view(uint32_t *p, uint64_t tag);
uint32_t check_clustered(uint32_t*, uint32_t);
extern thread_local uint32_t *error_code;
extern uint32_t first, second, third, fourth;
uint32_t choose_error(uint32_t);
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
    if (choose_error(0) || error_code != &first) return 6;
    if (choose_error(6) || error_code != &second) return 7;
    if (choose_error(9) || error_code != &third) return 8;
    if (choose_error(14) || error_code != &fourth) return 9;
    if (choose_error(11) != 11 || error_code != &fourth) return 10;
    uint32_t data[1065]{};
    data[999] = 55;
    data[1064] = 63;
    if (check_clustered(data, 70) != (55 ^ 63)) return 11;
    const int indices[] = {1000, 1001, 1003, 1005, 1008, 1020, 1024, 1032, 1063};
    for (unsigned i = 0; i < 9; ++i)
        if (data[indices[i]] != 70 + i) return 12;
    for (unsigned i = 0; i < 1065; ++i) data[i] = i;
    const uint64_t tag = 0x123456789abcdef0ULL;
    if (consume_view(data, tag) != ((tag + 17) ^ 9133)) return 13;
    alignas(16) uint8_t from[19]{}, to[18]{};
    for (unsigned i = 0; i < 16; ++i) from[i + 3] = 241 - i;
    unaligned16(to + 1, from + 3);
    if (to[0] || to[17]) return 14;
    for (unsigned i = 0; i < 16; ++i)
        if (to[i + 1] != from[i + 3]) return 15;
}
