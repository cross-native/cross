// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef WORD_VIEWS
typedef u32 Sample;
#else
typedef u64 Sample;
#endif

// These hard bindings cover the volatile integer argument candidates.
// This entry does not call either private function.
[[naked, clobber("memory")]]
global void snapshot(Sample *dst "a0", Sample tag "a1") {
#define READ(i, r) register Sample reg##i r; dst[i] = reg##i
    dst[0] = tag;
    READ(1, "a2");
    READ(2, "a3");
    READ(3, "v0");
    READ(4, "v1");
    READ(5, "t4");
    READ(6, "t5");
    READ(7, "t6");
    READ(8, "t7");
    READ(9, "t8");
    READ(10, "t9");
#undef READ
    register uptr link "ra";
    goto (label)link;
}

[[weak, noinline]] global u32 increment(u32 n) { return n + 1u32; }
[[noinline]] static u32 relay(u32 n) { return increment(n) + 3u32; }
[[noinline]] static u32 transit(u32 n) { return relay(n) + 5u32; }

static volatile u32 source = 26u32;
static Sample samples[11];
global u32 test_entry() {
    const Sample tag = (Sample)0x12345678abcdef01u64;
    snapshot(samples, tag);
    if (samples[0] != tag) return 1u32;
    return transit(source) - 35u32;
}
