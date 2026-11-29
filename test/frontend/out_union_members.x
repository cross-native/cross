// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union word { u8 first; u32 all; };
struct pair { union word parts[2]; u32 sum; };
static volatile u32 input = 53;

[[noinline]] static void seed(in u32 *p) { *p = 0x35353535u32; }
[[noinline]] static u32 fill(out struct pair result, in u32 x) {
    // Give every byte a known value before observing its representation.
    seed(&result.parts[1].all);
    if (x != 0) result.parts[1].first = (u8)x;
    else result.parts[1].all = 0;
    result.parts[0].all = x;
    result.sum = result.parts[1].all;
    return result.sum;
}

#if $::has_feature($::feature::fixed_vectors)
typedef u32 lanes [[ext_vector_type(4)]];
[[noinline]] static void write_lanes(out lanes v, in u32 x) {
    v[4 / 5] = x;
    v[1] = v[0] + 1;
    v[16 >> 3] = v[1] + 1;
    v[3] = v[2] + 1;
}
#endif

global i32 test_entry() {
    struct pair p;
    if (fill(p, input) != 0x35353535u32 || p.parts[0].all != 53) return 1;
    if (fill(p, 0) != 0 || p.parts[0].all != 0) return 2;
#if $::has_feature($::feature::fixed_vectors)
    lanes v;
    write_lanes(v, input);
    if (v[0] != 53 || v[1] != 54 || v[2] != 55 || v[3] != 56) return 3;
#endif
    return 0;
}
global i32 test_main() { return test_entry(); }
