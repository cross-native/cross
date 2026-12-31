// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A fixed vector is aligned to its size, as in C: records, objects, locals
// and copies that cross a call.
typedef f32 pair [[vector_size(8)]];
typedef u32 quad [[vector_size(16)]];
typedef u16 wide [[vector_size(32)]];
typedef u8 bytes [[vector_size(64)]];
typedef i32 triple [[ext_vector_type(3)]];

struct Behind { u8 first; wide lanes; u8 last; };
struct Nested { u16 first; struct { u8 second; bytes lanes; } inner; };

#ifdef LIMIT
#define ALIGNED(type) ($::alignof(type) == (sizeof(type) < LIMIT ? sizeof(type) : LIMIT))
$::static_assert(ALIGNED(pair) && ALIGNED(quad) && ALIGNED(wide) && ALIGNED(bytes) && $::alignof(triple) == 4, "types");
$::static_assert($::offsetof(struct Behind, lanes) == $::alignof(wide) && $::alignof(struct Behind) == $::alignof(wide), "a record");
$::static_assert($::offsetof(struct Nested, inner.lanes) == 2 * $::alignof(bytes), "a nested record");
#endif

static wide shared;
static struct Nested table[3];

[[noinline]] static u32 misplaced(const void *p, uptr alignment) { return (u32)((uptr)p & (alignment - 1)); }

[[noinline]] static struct Behind change(struct Behind value, u16 n) {
    if (misplaced(&value.lanes, $::alignof(wide))) value.last = 0;
    value.lanes += n;
    value.first += 1;
    return value;
}

[[noinline]] static u32 sum(const struct Nested *p) {
    u32 total = p->first + p->inner.second;
    for (u32 i = 0; i < 64; ++i) total += p->inner.lanes[i];
    return total;
}

global i32 test_main() {
    struct Behind value = {};
    bytes local = {};
    value.first = 6;
    value.last = 9;
    for (u32 i = 0; i < 16; ++i) value.lanes[i] = (u16)(i * 3);
    for (u32 i = 0; i < 64; ++i) local[i] = (u8)i;
    const struct Behind next = change(value, 5);
    if (next.first != 7 || next.last != 9) return 1;
    for (u32 i = 0; i < 16; ++i) if (next.lanes[i] != i * 3 + 5) return 2;
    if (misplaced(&shared, $::alignof(wide)) || misplaced(&local, $::alignof(bytes))) return 3;
    for (u32 i = 0; i < 3; ++i) {
        if (misplaced(&table[i].inner.lanes, $::alignof(bytes))) return 4;
        table[i].first = (u16)i;
        table[i].inner.second = 2;
        table[i].inner.lanes = local + (u8)i;
    }
    if (sum(&table[2]) != 2016 + 4 + 128) return 5;
    return 0;
}

global i32 test_entry() { return test_main(); }
