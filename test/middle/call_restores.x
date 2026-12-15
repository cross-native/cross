// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 read_cells(u64 *a, u64 *b, u64 *c, u64 *d, u64 *e, u64 *f, u64 *g) {
    return *a + *b + *c + *d + *e + *f + *g;
}

[[noinline]] global u64 cells(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f, u64 g) {
    u64 first = read_cells(&a, &b, &c, &d, &e, &f, &g);
    u64 second = read_cells(&a, &b, &c, &d, &e, &f, &g);
    return first + second + a + b + c + d + e + f + g;
}

[[noinline]] global u64 sum(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f) {
    return a + b + c + d + e + f;
}

[[noinline]] global u64 constants(u64 a, u64 b, u64 c, u64 d, u64 e, u64 f) {
    u64 first = sum(0x123456789abcd0u64, 0x123456789abcd1u64, 0x123456789abcd2u64,
                    0x123456789abcd3u64, 0x123456789abcd4u64, 0x123456789abcd5u64);
    u64 second = sum(0x123456789abcd0u64, 0x123456789abcd1u64, 0x123456789abcd2u64,
                     0x123456789abcd3u64, 0x123456789abcd4u64, 0x123456789abcd5u64);
    return first + second + a + b + c + d + e + f;
}

global u32 test_entry() {
    if (cells(1, 2, 3, 4, 5, 6, 7) != 84u64) return 1;
    if (constants(1, 2, 3, 4, 5, 6) != 0x123456789abcd0u64 * 12u64 + 51u64) return 2;
    return 0;
}

global u32 test_main() { return test_entry(); }
