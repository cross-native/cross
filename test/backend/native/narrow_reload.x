// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A byte lives in a slot of its own size, and a word that calls overwrite
// starts from its reload.
struct Pair { bool on[2]; u64 word; };
struct Entry { bool on[7]; u8 code; bool last; u16 kind; i32 value; };
static i8 marks[20];
static i32 sums[16] = { 0 };
static struct Pair pairs[4] = { { { 0 } }, { { 0 } }, { { 2 } }, { { 0 } } };
static struct Entry entries[3][2];
static const i32 factors[25] = { 0 };

static struct Pair passed(struct Pair pair, u32 x) {
    x &= pair.word;
    return pair;
}

static u32 again(u32 n, u32 x, i64 y) {
    if (n == 0) return x;
    {
        i8 found = marks[0];
        u32 at = 0;
        for (u32 i = 1; i < 19; i++) if (marks[i]) { found = marks[i]; at = i; }
        x += at + (u32)found;
    }
    return again(n - 1, x, y) + x;
}
static u32 descend(u32 n, u32 x, i64 y) { return again(n & 7, x, y); }

[[noinline]] global u32 mixed(u32 a, u32 b, u32 c) {
    u8 local[8] = { 1, 2, 3, 0, 5 };
    u8 zeros[24] = { 0 };
    struct Pair pair = passed(pairs[2], 1);
    for (i16 i = 0; i < 6; i += 4) {
        marks[i] = (i32)((u32)factors[i] * (u32)zeros[i * 2 + 2]);
        u8 k = 0;
        while (k != 2) {
            entries[pairs[2].word & 1][k] = (struct Entry){ .on = { (c), (c * i) }, .last = 1, .kind = 1 };
            pairs[k + 1] = passed(pair, (i32)i);
            sums[3] = (local[k] * local[k]);
            k++;
        }
        if (local[i]) a = 1;
    }
    switch (entries[0][0].code) {
    default: {
        i64 i = 0;
        do {
            sums[i] = (sums[i + 1] | factors[i]);
            pairs[0].word = (($::rotl((u32)(entries[0][0].last), (u32)(29))) - (a));
            b--;
            a = descend((c * 3), local[1], (i32)((u32)sums[10 - i]));
            i++;
        } while (i < 3);
    }
    }
    return ((u32)b) ^ a * 16 ^ (u32)(i32)local[4] ^ (u32)(i32)zeros[11];
}

global i32 test_entry() {
    return mixed(5, 7, 3) == 65 && mixed(9, 2, 8) == 4294967258 ? 0 : 1;
}

global i32 test_main() { return test_entry(); }
