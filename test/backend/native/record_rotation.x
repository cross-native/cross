// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct sample { u32 word, more[4]; };
static struct sample input[6], output[6];

// Both records cross the back edge. The older one takes the newer
// one's previous contents before the next record is loaded.
[[noinline]] static void shift(in u32 count) {
    struct sample older = input[0], newer = input[1];
    for (u32 i = 2; i < count; ++i) {
        output[i] = older;
        older = newer;
        newer = input[i];
    }
}

global i32 test_entry() {
    for (u32 i = 0; i < 6; ++i) input[i].word = (u32)(i + 7);
    shift(6);
    for (u32 i = 2; i < 6; ++i)
        if (output[i].word != (u32)(i + 5)) return 1;
    return 0;
}

global i32 test_main() { return test_entry(); }
