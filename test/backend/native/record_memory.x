// SPDX-License-Identifier: GPL-3.0-or-later
#include "record_boundaries.x"

struct pair_f64 { f64 a, b; };
typedef struct pair_f64 bytes_f64 [[aligned(1)]];
struct frame_f64 { u8 head; bytes_f64 pair; };

[[noinline]] global f64 difference(struct pair_f64 p) { return p.a - p.b; }
[[noinline]] global struct pair_f64 get_pair(const struct frame_f64 *p) { return p->pair; }
[[noinline]] global f64 give_pair(const struct frame_f64 *p) { return difference(p->pair); }

global i32 record_memory_entry() {
    struct frame_f64 f = { 7u8, { 3.75f64, -2.5f64 } };
    struct pair_f64 result = get_pair(&f);
    if (result.a != 3.75f64 || result.b != -2.5f64) return 91;
    if (give_pair(&f) != 6.25f64 || f.head != 7u8) return 92;
    return record_boundaries_entry();
}
