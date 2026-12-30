// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Each side of the choice reads again what the condition has read, some way
// into a record. test_entry returns zero when every choice is right.

struct Row { i64 id; i32 item[10]; f32 part[6]; };

[[noinline, runtime_only]] global i32 least(const struct Row *a, const struct Row *b, u32 i) {
    return a->item[i] < b->item[i] ? a->item[i] : b->item[i];
}
[[noinline, runtime_only]] global i32 fourth(const struct Row *a, const struct Row *b) {
    return a->item[3] > b->item[3] ? a->item[3] : b->item[3];
}
[[noinline, runtime_only]] global void lower(struct Row *a, const struct Row *b, u32 i) {
    a->part[i] = a->part[i] < b->part[i] ? a->part[i] : b->part[i];
}
[[noinline, runtime_only]] global i32 larger(const struct Row *a, const struct Row *b, u32 i) {
    i32 result;
    if (a->item[i + 1] > b->item[i]) result = a->item[i + 1]; else result = b->item[i];
    return result;
}

global i32 test_entry() {
    struct Row a, b;
    for (u32 i = 0; i < 10u32; ++i) {
        a.item[i] = (i32)i * 3 - 9;
        b.item[i] = 7 - (i32)i;
    }
    for (u32 i = 0; i < 6u32; ++i) {
        a.part[i] = (f32)(i32)i;
        b.part[i] = 2.5f32;
    }
    if (least(&a, &b, 1u32) != -6 || least(&a, &b, 8u32) != -1) return 1;
    if (fourth(&a, &b) != 4) return 2;
    lower(&a, &b, 1u32);
    lower(&a, &b, 5u32);
    if (a.part[1] != 1.0f32 || a.part[5] != 2.5f32 || a.part[4] != 4.0f32) return 3;
    if (larger(&a, &b, 1u32) != 6 || larger(&a, &b, 6u32) != 12) return 4;
    return 0;
}

global i32 test_main() { return test_entry(); }
