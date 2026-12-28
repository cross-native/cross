// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Regions { u8 **slots; i32 used, slow; };
static u8 memory[64];

[[runtime_only, noinline, weak, clobber("s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7")]]
global void reset(struct Regions *r) { r->used = 0; }

[[runtime_only, noinline, weak]]
global u8 *reserve(i64 n) { return n == 12 ? memory : 0; }

[[runtime_only, noinline, weak]]
global u8 *extend(i64 n, i32 at) { return n == 12 ? memory + at : 0; }

// The slow path splits count before it shares a register with the
// wider loop bound. Each call in the loop preserves only the low word.
[[runtime_only, noinline]]
global void fill(struct Regions *r, i32 step, i32 count, i32 want) {
    if (r->slow) goto slow;
join:
    want = (want + count) / count * count;
    while (r->used < want) {
        u8 *mem;
        if (r->slow) mem = reserve((i64)step * count);
        else mem = extend((i64)step * count, r->used);
        if (!mem) return;
        for (i64 i = 0; i < count; ++i)
            r->slots[r->used + i] = mem + step * i;
        r->used += count;
    }
    return;
slow:
    reset(r);
    goto join;
}

global i32 test_entry() {
    u8 *slots[6];
    struct Regions r = {slots, 0, 0};
    fill(&r, 4, 3, 5);
    if (r.used != 6 || slots[2] != memory + 8 || slots[5] != memory + 11) return 1;
    r.slow = 1;
    fill(&r, 4, 3, 5);
    if (r.used != 6 || slots[5] != memory + 8) return 2;
    return 0;
}
