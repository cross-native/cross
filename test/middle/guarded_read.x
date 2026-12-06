// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

namespace guarded_read {
global i32 enabled;
global volatile i32 observed;
global void (*update)(i32);

[[noinline]] global i32 scan(in const u8 *tags, in i32 n, in u8 *other, in i32 check) {
    i32 score = 0;
    i32 i = 0;
    while (i < n) {
        if (check) {
            do {
                if (tags[i] & 1) break;
                if (enabled) { score += 8; break; }
                ++i;
                if (i == n) return score;
            } while (1);
        }
        observed = tags[i];
        if (tags[i] == 1) *other = 0;
        if (tags[i] == 3) update(1);
        score += 1;
        ++i;
    }
    return score;
}

[[noinline]] global i32 guarded_pointer(in const i32 *p, in const u8 *tags, in i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i)
        if (tags[i] == 0) sum += *p;
    return sum;
}

[[noinline]] static void publish(in i32 v) { enabled = v; observed = v; }

static u8 sample[8] = {1,0,0,3,0,1,0,0};
static u8 bypass[3] = {1,1,1};
global i32 cases() {
    i32 one = 1;
    u32 low = ((u8 *)&one)[0] ? 0 : 3;
    observed = 0;
    enabled = 1;
    update = &publish;
    // The first pass bypasses the flag and aliases it through a byte.
    // The callback sets it again. A later byte store clears it on re-entry.
    if ($::runtime(scan(sample, 8, (u8 *)&enabled + low, 1)) != 12 ||
        observed != 1 || enabled != 0) return 0;
    if ($::runtime(guarded_pointer((i32 *)1uptr, bypass, 3)) != 0) return 0;
    if ($::runtime(scan((u8 *)1uptr, 0, (u8 *)1uptr, 1)) != 0) return 0;
    return 1;
}
}
