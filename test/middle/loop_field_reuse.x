// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Cell { u32 value; u32 tag; };
struct Unaligned [[packed]] { u8 head; u32 value; };

global struct Cell cells[32];
global struct Unaligned packed_cells[32];
global volatile u32 volatile_value;
global u32 [[atomic]] atomic_value;

[[noinline]]
global u32 bounded_field(in uptr i, in uptr n) {
    const struct Cell *p = &cells[i & 31];
    u32 total = 0;
    for (uptr j = 0; j < n; ++j) {
        if ((j & 3) == 1) continue;
        total += p->tag + (u32)j;
    }
    return total;
}

[[noinline]]
global u32 unbounded_field(in uptr i, in uptr n) {
    const struct Cell *p = &cells[i];
    u32 total = 0;
    for (uptr j = 0; j < n; ++j) {
        if ((j & 3) == 0) continue;
        total += p->tag + (u32)j;
    }
    return total;
}

[[noinline]]
global u32 unaligned_field(in uptr i, in uptr n) {
    const struct Unaligned *p = &packed_cells[i & 31];
    u32 total = 0;
    for (uptr j = 0; j < n; ++j) {
        if ((j & 3) == 1) continue;
        total += p->value + (u32)j;
    }
    return total;
}

[[noinline]]
global u32 different_element(in uptr i, in uptr n) {
    i &= 31;
    u32 total = 0;
    for (uptr j = 0; j < n; ++j) {
        uptr at = j & 31;
        if (at == i) continue;
        cells[at].value += 3;
        total += cells[i].value + (u32)j;
    }
    return total;
}

[[noinline]]
global u32 possibly_same_element(in uptr i, in uptr n) {
    i &= 31;
    u32 total = 0;
    for (uptr j = 0; j < n; ++j) {
        cells[j & 31].value += 3;
        total += cells[i].value + (u32)j;
    }
    return total;
}

[[noinline]]
global u32 exact_store(in uptr i, in uptr n, in u32 step) {
    struct Cell *p = &cells[i & 31];
    u32 total = 0;
    for (uptr j = 0; j < n; ++j) {
        if ((j & 3) == 1) continue;
        u32 value = p->value;
        total += value;
        if ((j & 1) != 0) p->value = value + step;
    }
    return total;
}

[[noinline]]
global u32 pointer_clobber(in uptr i, in uptr n, in u32 *q, in u32 step) {
    const struct Cell *p = &cells[i & 31];
    u32 total = 0;
    for (uptr j = 0; j < n; ++j) {
        if ((j & 3) == 1) continue;
        total += p->value;
        *q += step;
    }
    return total;
}

[[noinline]]
static void adjust(in u32 *p, in u32 step) {
    *p += step;
}

[[noinline]]
global u32 call_clobber(in uptr i, in uptr n, in u32 *q, in u32 step) {
    struct Cell *p = &cells[i & 31];
    u32 total = 0;
    for (uptr j = 0; j < n; ++j) {
        if ((j & 3) == 1) continue;
        total += p->value;
        if ((j & 1) != 0) ++p->value;
        adjust(q, step);
    }
    return total;
}

[[noinline]]
global u32 observe_volatile(in uptr n) {
    u32 total = 0;
    for (uptr j = 0; j < n; ++j) {
        u32 value = volatile_value;
        total += value;
        volatile_value = value + 1;
    }
    return total;
}

[[noinline]]
global u32 observe_atomic(in uptr n) {
    u32 total = 0;
    for (uptr j = 0; j < n; ++j) {
        u32 value = $::atomic_load(&atomic_value, $::memory::acquire);
        total += value;
        $::atomic_store(&atomic_value, value + 1, $::memory::release);
    }
    return total;
}

global i32 test_entry() {
    for (uptr i = 0; i < 32; ++i) {
        cells[i].value = 100 + (u32)i;
        cells[i].tag = 7;
    }
    packed_cells[3].value = 17;
    uptr i = $::runtime(3uptr);
    uptr n = $::runtime(8uptr);
    if (bounded_field(i, n) != 64) return 1;
    if (unbounded_field(32, 1) != 0 || unbounded_field(i, n) != 66) return 2;
    if (unaligned_field(i, 6) != 77) return 3;
    if (different_element(i, n) != 746 || cells[3].value != 103) return 4;
    if (possibly_same_element(i, n) != 867 || cells[3].value != 106) return 5;
    cells[3].value = 103;
    if (exact_store(i, n, 5) != 633 || cells[3].value != 113) return 6;
    cells[3].value = 103;
    if (pointer_clobber(i, n, &cells[3].value, 5) != 693 || cells[3].value != 133) return 7;
    cells[3].value = 103;
    if (call_clobber(i, n, &cells[3].value, 5) != 696 || cells[3].value != 135) return 8;
    volatile_value = 10;
    $::atomic_store(&atomic_value, 10u32, $::memory::release);
    if (observe_volatile(n) != 108 || observe_atomic(n) != 108) return 9;
    if (bounded_field(i, 0) != 0 || unbounded_field(32, 0) != 0 ||
        exact_store(i, 0, 5) != 0 || cells[3].value != 135) return 10;
    return 0;
}

global i32 test_main() {
    return test_entry();
}
