// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct fields {
    u32 words[3];
    f32 weight;
};

struct envelope {
    u32 guard;
    struct fields contents;
};

[[noinline]] global u32 local_fields(in u32 seed) {
    volatile struct envelope entry;
    entry.guard = seed;
    entry.contents.words[1] = seed + 7u32;
    entry.contents.weight = 2.5f32;
    return entry.guard + entry.contents.words[1] + (u32)entry.contents.weight;
}

static struct fields *remembered;

[[noinline]] static void remember(in struct fields *p) {
    remembered = p;
}

[[noinline]] static void revise() {
    remembered->words[1] += remembered->words[0];
    remembered->weight = 1.5f32;
}

[[noinline]] global u32 escaping_fields(in u32 seed) {
    struct envelope entry;
    entry.guard = seed;
    entry.contents.words[0] = seed + 1u32;
    entry.contents.words[1] = seed + 2u32;
    remember(&entry.contents);
    revise();
    const u32 after = entry.contents.words[1] + (u32)entry.contents.weight;
    remembered = (struct fields *)0;
    return entry.guard + after;
}

[[noinline]] static void update(in u32 *word) {
    *word = *word * 3u32 + 1u32;
}

[[noinline]] global u32 reused_fields(in u32 seed) {
    u32 total;
    {
        struct envelope first;
        first.contents.words[1] = seed;
        update(&first.contents.words[1]);
        total = first.contents.words[1];
    }
    {
        struct envelope second;
        second.contents.words[2] = seed + 5u32;
        update(&second.contents.words[2]);
        total += second.contents.words[2];
    }
    return total;
}

[[noinline]] global u32 indexed_fields(in u32 seed, in u32 index) {
    volatile struct fields entry;
    entry.words[0] = seed;
    entry.words[1] = seed + 5u32;
    return entry.words[index];
}

global u32 test_entry() {
    if (local_fields(10u32) != 29u32) return 1u32;
    if (escaping_fields(10u32) != 34u32) return 2u32;
    if (reused_fields(10u32) != 77u32) return 3u32;
    if (indexed_fields(10u32, 0u32) != 10u32 ||
        indexed_fields(10u32, 1u32) != 15u32) return 4u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
