// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 short_sum(in const u64 *buffer, in u32 count) {
    u64 sum = 0;
    for (u32 i = 0; i < (count & 1u32); ++i) sum += buffer[i];
    return sum;
}

#ifndef NO_VECTOR
typedef u32 Lanes [[vector_size(16)]];

[[noinline]] global Lanes replace_lane(in Lanes original, in u32 index) {
    Lanes lanes = original;
    lanes[index] = lanes[index];
    return lanes;
}
#endif

#ifdef AARCH64
[[abi("aapcs64")]]
#endif
global u32 test_main() {
    u64 entries[2] = {71, 89};
    if (short_sum(entries, 26) != 0 || short_sum(entries, 27) != 71) return 1;
#ifndef NO_VECTOR
    Lanes before = 34u32;
    before[2] = 19;
    before[3] = 42;
    Lanes after = replace_lane(before, 2);
    if (after[0] != 34 || after[1] != 34 || after[2] != 19 || after[3] != 42) return 2;
#endif
    return 0;
}
