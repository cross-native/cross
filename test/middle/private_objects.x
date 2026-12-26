// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// An object of the group whose address only accesses and comparisons use is
// out of reach of every pointer: a store through one leaves its value known,
// and a store to it leaves what pointers read known.

struct state { u32 count; u32 items[8]; f32 scale; };
struct place { u32 cells[4]; u32 *link; };

static u32 total;
static struct state state;
static u32 table[16];
static u32 compared;
static f32 rate;

// One read across the store.
[[noinline]] global u32 once_scalar(in u32 *p, in u32 v) {
    const u32 x = total;
    *p = v;
    return x + total;
}
[[noinline]] global u32 once_member(in u32 *p, in u32 v) {
    const u32 x = state.count;
    *p = v;
    return x + state.count;
}
[[noinline]] global u32 once_element(in u32 *p, in u32 i, in u32 v) {
    const u32 x = *p;
    table[i] = v;
    return x + *p;
}
[[noinline]] global u32 once_compared(in u32 *p, in u32 v) {
    const u32 x = compared;
    if (p != &compared) *p = v;
    return x + compared;
}
[[noinline]] global f32 once_float(in f32 *p, in f32 v) {
    const f32 x = rate;
    *p = v;
    return x + rate;
}

// A call that writes elsewhere leaves it known as well, and one that writes
// only private objects what pointers read.
static u32 quiet;
static u32 ticks;
[[noinline]] global void poke(in u32 *p, in u32 v) { *p = v; ticks++; }
[[noinline]] global void poke_twice(in u32 *p, in u32 v) { poke(p, v); poke(p + 1, v); }
[[noinline]] global void tick() { ticks++; }
[[noinline]] global u32 once_call(in u32 *p, in u32 v) {
    const u32 x = quiet;
    poke_twice(p, v);
    return x + quiet;
}
[[noinline]] global u32 once_tick(in const u32 *p) {
    const u32 x = *p;
    tick();
    return x + *p;
}

// The total leaves memory for the loop.
[[noinline]] global void sum(in const u32 *p, in u32 n) {
    for (u32 i = 0u32; i < n; i++) total += p[i];
}

// The loop may step a pointer through the array, which still meets the
// element that each pass reads.
static u32 stepped[8];
[[noinline]] global u32 step(in u32 n) {
    for (u32 i = 0u32; i < n; i++) stepped[i] = 1u32;
    for (u32 i = 0u32; i < n; i++) stepped[i] += stepped[2];
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; i++) sum += stepped[i];
    return sum;
}

// Two reads: a call, an initializer, a list of addresses, a choice, a
// return, a pointer that steps through the object, a second subscript,
// another file, or an attribute makes the object reachable.
static u32 passed;
static u32 linked;
static struct place place = { .link = &linked };
static u32 first;
static u32 second;
static u32 third;
static u32 fourth;
static u32 chosen;
static u32 other;
static u32 returned;
static u32 walked[8];
static u32 grid[4][4];
global u32 exported;
static u32 [[used]] kept;

[[noinline]] global void set(in u32 *p, in u32 v) { *p = v; }
[[noinline]] global void pass(in u32 v) { set(&passed, v); }
[[noinline]] global u32 *link() { return place.link; }
[[noinline]] global u32 *where() { return &returned; }

[[noinline]] global u32 twice_passed(in u32 *p, in u32 v) {
    const u32 x = passed;
    *p = v;
    return x + passed;
}
[[noinline]] global u32 twice_linked(in u32 *p, in u32 v) {
    const u32 x = linked;
    *p = v;
    return x + linked;
}
[[noinline]] global u32 twice_listed(in u32 i, in u32 v) {
    u32 *const list[4] = { &first, &second, &third, &fourth };
    u32 *p = list[i & 3u32];
    const u32 x = first;
    *p = v;
    return x + first;
}
[[noinline]] global u32 twice_chosen(in bool first, in u32 v) {
    u32 *p = first ? &chosen : &other;
    const u32 x = chosen;
    *p = v;
    return x + chosen;
}
[[noinline]] global u32 twice_returned(in u32 *p, in u32 v) {
    const u32 x = returned;
    *p = v;
    return x + returned;
}
[[noinline]] global u32 twice_tick() {
    const u32 x = ticks;
    tick();
    return x + ticks;
}
[[noinline]] global u32 twice_unknown(in void (*run)()) {
    const u32 x = ticks;
    run();
    return x + ticks;
}
[[noinline]] global void put_grid(u32 i, u32 j, u32 v) { grid[i][j] = v; }
[[noinline]] global u32 change_grid(u32 i, u32 j, u32 v) {
    const u32 before = grid[i][j];
    put_grid(i, j, v);
    return grid[i][j] - before;
}
[[noinline]] global u32 twice_grid(in u32 i, in u32 j, in u32 v) {
    const u32 x = grid[1][2];
    grid[i][j] = v;
    return x + grid[1][2];
}
[[noinline]] global u32 twice_exported(in u32 *p, in u32 v) {
    const u32 x = exported;
    *p = v;
    return x + exported;
}
[[noinline]] global u32 twice_kept(in u32 *p, in u32 v) {
    const u32 x = kept;
    *p = v;
    return x + kept;
}
// Another thread or a handler may write any object where a called function
// takes a lock, fences, or reads a volatile object.
static volatile u32 raised;
static u32 shared;
[[noinline]] static void fence() { $::atomic_signal_fence($::memory::seq_cst); }
#if $::has_feature($::feature::atomics)
static u32 [[atomic]] lock;
[[noinline]] static void acquire() { while ($::atomic_exchange(&lock, 1u32, $::memory::acquire) != 0u32) {} }
[[noinline]] static void release() { $::atomic_store(&lock, 0u32, $::memory::release); }
#else
[[noinline]] static void acquire() { $::atomic_signal_fence($::memory::acquire); }
[[noinline]] static void release() { $::atomic_signal_fence($::memory::release); }
#endif
[[noinline]] static bool look() { return raised != 0u32; }
[[noinline]] static void locked_fence() { fence(); }

[[noinline]] global u32 twice_locked() {
    acquire();
    const u32 x = shared;
    release();
    acquire();
    const u32 y = shared;
    release();
    return x + y;
}
[[noinline]] global u32 twice_fenced() {
    const u32 x = shared;
    locked_fence();
    return x + shared;
}
[[noinline]] global u32 twice_volatile() {
    const u32 x = shared;
    const bool seen = look();
    return seen ? x : x + shared;
}
// The read stays between the lock and its release.
[[noinline]] global u32 once_waiting() {
    for (;;) {
        acquire();
        const u32 seen = shared;
        release();
        if (seen != 0u32) return seen;
    }
}

[[noinline]] global u32 walk(in u32 n, in u32 v) {
    u32 x = walked[2];
    for (u32 *p = walked; p != walked + n; p++) *p += v;
    x += walked[2];
    for (u32 i = 0u32; i < n; i++) walked[i] += walked[2];
    return x + walked[2];
}

global i32 test_entry() {
    u32 cell = 5u32;
    f32 real = 1.0f32;
    const u32 list[5] = { 1u32, 2u32, 3u32, 4u32, 5u32 };
    sum(list, 0u32);
    if (total != 0u32) return 1i32;
    sum(list, 5u32);
    if (total != 15u32) return 2i32;
    if (once_scalar(&cell, 7u32) != 30u32 || cell != 7u32) return 3i32;
    state.count = 4u32;
    state.scale = 2.0f32;
    if (once_member(&cell, 8u32) != 8u32 || cell != 8u32) return 4i32;
    if (once_element(&cell, 3u32, 6u32) != 16u32 || table[3] != 6u32) return 5i32;
    compared = 9u32;
    if (once_compared(&cell, 1u32) != 18u32 || cell != 1u32) return 6i32;
    rate = 0.5f32;
    if (once_float(&real, 3.0f32) != 1.0f32 || real != 3.0f32) return 7i32;
    if (step(8u32) != 21u32) return 17i32;
    quiet = 6u32;
    u32 two[2] = { 1u32, 2u32 };
    if (once_call(two, 9u32) != 12u32 || two[0] != 9u32 || two[1] != 9u32 || ticks != 2u32) return 19i32;
    if (once_tick(two) != 18u32 || ticks != 3u32) return 20i32;
    if (twice_tick() != 7u32 || twice_unknown(tick) != 9u32) return 21i32;

    pass(3u32);
    if (twice_passed(&cell, 2u32) != 6u32) return 8i32;
    linked = 1u32;
    if (twice_linked(link(), 5u32) != 6u32) return 9i32;
    first = 3u32;
    if (twice_listed(0u32, 4u32) != 7u32 || twice_listed(1u32, 6u32) != 8u32 || second != 6u32) return 18i32;
    chosen = 2u32;
    if (twice_chosen((bool)1, 7u32) != 9u32 || twice_chosen((bool)0, 1u32) != 14u32 || other != 1u32) return 10i32;
    returned = 4u32;
    if (twice_returned(where(), 6u32) != 10u32) return 11i32;
    grid[1][2] = 3u32;
    if (twice_grid(1u32, 2u32, 8u32) != 11u32 || twice_grid(2u32, 2u32, 1u32) != 16u32) return 12i32;
    if (change_grid(1, 2, 27) != 19) return 24;
    exported = 2u32;
    if (twice_exported(&exported, 9u32) != 11u32) return 13i32;
    kept = 1u32;
    if (twice_kept(&cell, 9u32) != 2u32) return 14i32;
    if (walk(8u32, 3u32) != 9u32) return 15i32;
    shared = 5u32;
    if (twice_locked() != 10u32 || twice_fenced() != 10u32 || twice_volatile() != 10u32) return 22i32;
    if (once_waiting() != 5u32) return 23i32;
    if (state.scale != 2.0f32 || state.items[0] != 0u32) return 16i32;
    return 0i32;
}

global i32 test_main() { return test_entry(); }
