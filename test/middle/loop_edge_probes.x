// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Batch { i32 size, checksum; };
global void file_record(struct Batch *r, i32 k);
global i32 logger;

[[noinline]] global i32 review_batch(struct Batch *r, u32 *filter, u32 *default_filter) {
    i32 score = 0;
    for (i32 k = 0; k < r->size; ++k) {
        if (filter && (filter == default_filter || (filter[k] & 32))) {
            if (!logger) continue;
        }
        file_record(r, k);
        score += r->checksum;
    }
    return score;
}

// Where the box is known, neither test of its address repeats.
[[noinline]] global i32 sweep(struct Batch *r, const u32 *box, const u32 *all, u32 mask) {
    i32 score = 0;
    for (i32 k = 0; k < r->size; ++k) {
        if (box && (box == all || (box[k] & mask))) continue;
        file_record(r, k);
        score += r->checksum;
    }
    return score;
}

struct Level { f32 left, right; };

[[noinline]] global f32 limiter(const struct Level *v, f32 reference, f32 ceiling) {
    f32 credit = (v[0].left - reference) + (v[0].right - reference);
    for (i32 j = 0; j < 2; ++j) {
        f32 a = v[j].left - reference, b = v[j].right - reference;
        f32 c = v[j+1].left - reference, d = v[j+1].right - reference;
        f32 score = a*c + b*d;
        if (score > ceiling) return credit;
        credit += score;
    }
    return credit;
}
