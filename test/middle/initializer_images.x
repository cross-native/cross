// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// At size goals one local starts as a copy of a constant image and another
// is read from its image, while a record before them goes away in between.
struct Words { u32 at[24]; };
struct Pair { u32 a, b; };

[[noinline]] global void change(struct Words* p, u32 i) { p->at[i % 24] += 7; }

[[noinline]] global u32 pick(u32 i) {
    struct Pair pair = { i, i * 3 };
    pair.a += pair.b;
    struct Words changing = {{ 0x1a2b3c, 0x2b3c4d, 0x3c4d5e, 0x4d5e6f, 0x5e6f70, 0x6f7081, 0x708192, 0x8192a3,
                               0x92a3b4, 0xa3b4c5, 0xb4c5d6, 0xc5d6e7, 0xd6e7f8, 0xe7f809, 0xf8091a, 0x091a2b,
                               0x112233, 0x223344, 0x334455, 0x445566, 0x556677, 0x667788, 0x778899, 0x8899aa }};
    change(&changing, pair.a);
    const u32 fixed[24] = { 0x71, 0x6182, 0x5193a4, 0x41a4b5c6, 0x31, 0x2142, 0x115364, 0x01758697,
                            0x72, 0x6283, 0x5294a5, 0x42a5b6c7, 0x32, 0x2243, 0x125465, 0x02768798,
                            0x73, 0x6384, 0x5395a6, 0x43a6b7c8, 0x33, 0x2344, 0x135566, 0x03778899 };
    return fixed[pair.b % 24] * 3 + changing.at[pair.a % 24] + changing.at[(pair.a + 1) % 24];
}

global i32 test_entry() {
    if (pick(1) != 0x41a4b5c6u32 * 3 + 0x5e6f70 + 7 + 0x6f7081) return 1;
    if (pick(2) != 0x115364 * 3 + 0x92a3b4 + 7 + 0xa3b4c5) return 2;
    if (pick(6) != 0x5395a6 * 3 + 0x1a2b3c + 7 + 0x2b3c4d) return 3;
    return pick(1) == 0x41a4b5c6u32 * 3 + 0x5e6f70 + 7 + 0x6f7081 ? 0 : 4;
}

global i32 test_main() { return test_entry(); }
