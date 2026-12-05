// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

namespace edge_scan {
// The entry callback can change the first bound. A mask rejection is clean.
// A byte store may overlap the bound or verification word. Both callbacks
// are indirect, so neither their reads nor their writes are known here.
global i32 auditing;
global volatile i32 marked;
global void (*notify)(i32 *, i32);
[[noinline]] global i32 scan(in i32 *bound, in const u32 *tags, in u8 *overlap, in u32 mask) {
    if (*bound <= 0) return -1;
    notify(bound, -1);
    i32 total = 0;
    for (i32 i = 0; i < *bound; ++i) {
        u32 tag = tags[i * 3];
        if ((tag & mask) == 0) {
            if (!auditing) continue;
            marked = i;
        }
        if (tag == 1) *overlap = 0;
        else if (tag == 2) notify(bound, i);
        total += i + 1;
    }
    return total;
}

static i32 initial, revised, calls;
static u32 tags[18] = {0, 7, 7, 0, 7, 7, 2, 7, 7, 0, 7, 7, 1, 7, 7, 0, 7, 7};
static u32 immediate[12] = {2, 7, 7, 1, 7, 7, 0, 7, 7, 0, 7, 7};
static i32 [[atomic]] signal_word;

[[noinline]] static void change(in i32 *bound, in i32 index) {
    ++calls;
    if (index < 0) {
        *bound = initial;
        auditing = 0;
    } else {
        *bound = revised;
        auditing = 1;
    }
}

#if $::has_feature($::feature::atomics)
[[noinline]] static i32 ordered(in i32 *bound) {
    i32 sum = 0;
    for (i32 i = 0; i < *bound; ++i) {
        sum += marked + $::atomic_load(&signal_word, $::memory::relaxed);
        if (i == 1) {
            marked = 3;
            $::atomic_store(&signal_word, 5, $::memory::relaxed);
        }
    }
    return sum;
}

#endif

global i32 cases() {
    i32 b = 0;
    i32 one = 1;
    u32 low = ((u8 *)&one)[0] ? 0 : 3;
    calls = 0;
    notify = &change;
    if ($::runtime(scan(&b, (u32 *)1uptr, (u8 *)1uptr, 3)) != -1 || calls != 0)
        return 0;
    b = 1;
    initial = 0;
    if ($::runtime(scan(&b, (u32 *)1uptr, (u8 *)1uptr, 3)) != 0 || calls != 1)
        return 0;
    b = 1;
    initial = 3;
    revised = 6;
    marked = -1;
    if ($::runtime(scan(&b, tags, (u8 *)&b + low, 3)) != 12 ||
        marked != 3 || b != 0 || calls != 3) return 0;
    // The first pass calls a writer of both public objects. The second
    // clears the flag via a byte pointer. The remaining passes reject.
    b = 1;
    initial = 1;
    revised = 4;
    marked = -1;
    if ($::runtime(scan(&b, immediate, (u8 *)&auditing + low, 3)) != 3 ||
        marked != -1 || auditing != 0 || calls != 5 || b != 4) return 0;
#if $::has_feature($::feature::atomics)
    marked = 1;
    $::atomic_store(&signal_word, 2, $::memory::relaxed);
    return $::runtime(ordered(&b)) == 22;
#else
    return 1;
#endif
}
}
