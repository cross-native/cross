// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[effects(reads(inaccessible), writes(inaccessible))]]
u32 next_number() {
    static u32 state = 1;
    state = state * 1103515245 + 12345;
    return state >> 16;
}

global u32 use2() { return next_number() + next_number(); }

const u8 table[4] = {3, 1, 4, 1};

[[effects(none)]] u32 lookup(u32 i) {
    return table[i & 3];
}

[[effects(none)]] u32 lookup2(u32 i) {
    static const u8 t2[4] = {2, 7, 1, 8};
    return t2[i & 3];
}

global u32 use(u32 i) { return lookup(i) + lookup2(i); }

struct Pair { u32 first; u32 second; };
static const struct Pair values = {11, 13};

[[effects(none), noinline]]
static u32 combined(u32 i) {
    const u32 *p = &values.second;
    const u8 *text = "ACE";
    return *p + text[i];
}

[[effects(reads(inaccessible), writes(inaccessible))]]
static u32 tick<T>(u32 i) {
    static u32 buckets[2];
    u32 *p = &buckets[i];
    *p += 1;
    return buckets[i];
}

global u32 test_entry() {
    if (use2() != 55364 || use2() != 60396) return 1;
    if (use(0) != 5 || use(1) != 8 || use(2) != 5 || use(7) != 9) return 2;
    if (combined(1) != 80) return 3;
    if (tick::<u8>(0) != 1 || tick::<u32>(0) != 1) return 4;
    if (tick::<u8>(0) != 2 || tick::<u8>(1) != 1) return 5;
    return 0;
}

global u32 test_main() { return test_entry(); }
