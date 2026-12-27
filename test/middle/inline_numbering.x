// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The inliner's size estimate counts an address or a load that value
// numbering finds already computed only once: probe forms the address of
// entries[index] and loads its key in two blocks, then forms the address
// again after the loop, so it is estimated at about 16 instructions
// rather than 26, and inlines into probe_all's loop within
// -finline-limit=20.

struct Entry {
    u32 key;
    u32 value;
    u32 hits;
};

global struct Entry entries[64];

global u32 probe(in u32 key) {
    u32 index = key & 63u32;
    while (entries[index].key != key && entries[index].key != 0u32)
        index = (index + 1u32) & 63u32;
    entries[index].hits += 1u32;
    return entries[index].value + entries[index].hits;
}

global u32 probe_all(in u32 first, in u32 count) {
    u32 total = 0u32;
    for (u32 index = 0u32; index < count; index += 1u32)
        total += probe(first + index);
    return total;
}

// After inlining, the parameter copies and their fixed field accesses
// use scalarizable local records. The arithmetic costs four multiplies.
typedef struct Quad { f32 a, b, c, d; } Quad;

global Quad products(in Quad x, in Quad y) {
    return (Quad){x.a * y.a, x.b * y.b, x.c * y.c, x.d * y.d};
}

global f32 dot(in Quad x, in Quad y) {
    Quad r = products(x, y);
    return (r.a + r.b) + (r.c + r.d);
}

global u32 test_entry() {
    Quad x = {$::runtime(2.0f32), -3.0f32, 5.0f32, 7.0f32};
    Quad y = {11.0f32, 13.0f32, 17.0f32, 19.0f32};
    if (dot(x, y) != 201.0f32) return 4u32;
    for (u32 index = 0u32; index < 64u32; index += 1u32) {
        entries[index].key = index * 3u32 + 1u32;
        entries[index].value = index * 7u32;
        entries[index].hits = 0u32;
    }
    entries[5].key = 0u32;
    if (probe_all($::runtime(1u32), $::runtime(8u32)) != 288u32) return 1u32;
    if (probe_all($::runtime(70u32), $::runtime(5u32)) != 463u32) return 2u32;
    if (entries[5].hits != 10u32) return 3u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
