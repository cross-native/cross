// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The unsigned conversion and the two operations on it fold to two
// distinct literals. The recurrence still has to evaluate all four terms.
[[noinline]] global f32 weighted_steps(in f32 base) {
    f32 value = base;
    for (u32 i = 0; i < 4; ++i)
        value = value * base + ((f32)(i & 1u32) * 2.0f32 + 1.0f32);
    return value;
}

// Two must-execute reads supply two distinct products in four copies.
// A possibly aliasing write makes the later read and product live.
[[noinline]] global u32 repeated_terms(in u32 *p, in u32 seed) {
    u32 h = seed;
    for (u32 i = 0; i < 4; ++i)
        h = h * seed + p[i & 1u32] * (3u32 + (i & 1u32));
    return h;
}

[[noinline]] global u32 changed_terms(in u32 *p, in u32 *q, in u32 seed) {
    u32 h = seed;
    for (u32 i = 0; i < 4; ++i) {
        h = h * seed + p[i & 1u32] * (3u32 + (i & 1u32));
        *q = h;
    }
    return h;
}

[[noinline]] global u32 literal_steps(in u32 base) {
    u32 h = base;
    for (u32 i = 0; i < 4; ++i)
        h = h * base + (i + 1u32) * 0x1234567u32;
    return h;
}

// The index folds in every copy. Its byte displacement need not fit
// in a memory operand.
[[noinline]] global u32 distant_steps(in u32 *p, in u32 factor) {
    u32 h = 0;
    for (u32 i = 0; i < 4; ++i) h = h * factor + p[i * 16384u32];
    return h;
}

// The stores absorb their indices. The pointers they store still need
// three nonzero displacements.
[[noinline]] global void pointer_steps(in u32 **dest, in u32 *base) {
    for (u32 i = 0; i < 4; ++i) dest[i] = &base[i];
}

// Reading the same two fields of the first cell on every pass, which only
// the copies tell from the stored cells, saves enough work to form the
// stored addresses. An explicit operation limit stays hard.
struct triplet { u32 x; u32 y; u32 z; };
struct positions {
    struct triplet *addresses[16];
    struct triplet cells[17];
};

[[noinline]] global void copy_rows(in struct positions *p, in u32 y) {
    for (u32 i = 0; i < 16; ++i) {
        p->addresses[i] = &p->cells[i + 1];
        p->cells[i + 1].x = p->cells[0].x;
        p->cells[i + 1].y = y;
        p->cells[i + 1].z = p->cells[0].z;
    }
}

struct source_row { u32 x[4]; };
struct row_pair { struct source_row first; struct source_row second; };
struct loose_row [[may_alias]] { u32 words[4]; };

[[noinline]] global u32 disjoint_sum(in struct row_pair *p, in u32 n) {
    for (u32 i = 0; i < 4; ++i) p->first.x[i] = i + 1;
    u32 sum = 0;
    for (u32 j = 0; j < n; ++j) {
        for (u32 i = 0; i < 4; ++i) {
            p->second.x[i] = j + i;
            sum += p->first.x[i];
        }
    }
    return sum;
}

[[noinline]] global u32 row_sum(in struct source_row *p, in struct row_pair *q, in u32 n) {
    for (u32 i = 0; i < 4; ++i) p->x[i] = i + 1;
    u32 sum = 0;
    for (u32 j = 0; j < n; ++j) {
        for (u32 i = 0; i < 4; ++i) {
            q->second.x[i] = j + i;
            sum += p->x[i];
        }
    }
    return sum;
}

[[noinline]] global u32 loose_sum(in struct source_row *p, in struct loose_row *q, in u32 n) {
    for (u32 i = 0; i < 4; ++i) p->x[i] = i + 1;
    u32 sum = 0;
    for (u32 j = 0; j < n; ++j) {
        for (u32 i = 0; i < 4; ++i) {
            sum += p->x[i];
            q->words[i] = j + i;
        }
    }
    return sum;
}

[[storage, aligned(4)]] static u8 scratch_row[16];

[[noinline]] global u32 storage_sum(in struct source_row *q, in u32 n) {
    struct source_row *p = (struct source_row *)&scratch_row[0];
    for (u32 i = 0; i < 4; ++i) p->x[i] = i + 1;
    u32 sum = 0;
    for (u32 j = 0; j < n; ++j) {
        for (u32 i = 0; i < 4; ++i) {
            sum += p->x[i];
            q->x[i] = j + i;
        }
    }
    return sum;
}

// A known-length checksum in a runtime parent and a fully decided
// initializer can each repay more than the preset number of passes.
[[noinline]] global u32 stream_hash(in u16 *p, in u32 n) {
    u32 h = 0;
    for (u32 j = 0; j < n; ++j) {
        p[1] = (u16)(j + 1);
        for (u32 i = 0; i < 40; ++i)
            h = h * 31u32 + (u32)p[i];
    }
    return h;
}

[[noinline]] global void fill_keys(in u16 *p) {
    for (u32 i = 0; i < 40; ++i)
        p[i] = (u16)((i / 5u32) * 7u32 + i % 5u32);
}

static u32 distant[49153];

global u32 test_entry() {
    if (weighted_steps(2.0f32) != 57.0f32) return 61;
    u32 terms[2] = {5, 7};
    if (repeated_terms(terms, 2) != 322) return 72;
    if (changed_terms(terms, terms, 2) != 688 || terms[0] != 688) return 73;
    if (literal_steps(2) != 32u32 + 26u32 * 0x1234567u32) return 62;
    distant[0] = 1;
    distant[16384] = 2;
    distant[32768] = 3;
    distant[49152] = 4;
    if (distant_steps(distant, 2) != 26) return 63;
    u32 *addresses[4];
    pointer_steps(addresses, distant);
    if (addresses[0] != distant || addresses[3] != &distant[3]) return 70;
    struct positions points;
    points.cells[0].x = 17;
    points.cells[0].z = 31;
    copy_rows(&points, 23);
    if (points.addresses[9] != &points.cells[10] || points.cells[1].x != 17 ||
        points.cells[2].y != 23 || points.addresses[9]->z != 31) return 71;
    struct row_pair pair;
    if (row_sum(&pair.first, &pair, 3) != 30) return 64;
    if (row_sum(&pair.second, &pair, 4) != 48 || pair.second.x[2] != 5) return 65;
    if (loose_sum(&pair.first, (struct loose_row *)&pair.first, 5) != 58) return 66;
    if (storage_sum((struct source_row *)&scratch_row[0], 5) != 58) return 67;
    if (disjoint_sum(&pair, 5) != 50 || pair.second.x[2] != 6) return 68;
    u16 keys[40];
    fill_keys(keys);
    if (keys[39] != 53 || stream_hash(keys, 3) != 0xf26f5f17u32) return 69;
    return 0;
}

global u32 test_main() { return test_entry(); }
