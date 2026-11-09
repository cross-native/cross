// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A caller that required inlining makes large still takes a function that it
// calls once: called-once inlining limits growth from the bodies that
// ordinary and required inlining leave, not from the source bodies.

#define STEP2(x) x x
#define STEP4(x) STEP2(x) STEP2(x)
#define STEP16(x) STEP4(x) STEP4(x) STEP4(x) STEP4(x)
#define STEP64(x) STEP16(x) STEP16(x) STEP16(x) STEP16(x)
#define STEP256(x) STEP64(x) STEP64(x) STEP64(x) STEP64(x)
#define STEP1024(x) STEP256(x) STEP256(x) STEP256(x) STEP256(x)

[[always_inline]] static u32 stirred(in u32 value) {
    u32 acc = value;
    STEP1024(acc = (acc ^ 2654435769u32) * 3u32 + 1u32;)
    return acc;
}

static u32 finished(in u32 value) {
    u32 sum = value;
    for (u32 index = 0u32; index < (value & 7u32); index += 1u32) sum = sum * 5u32 + index;
    return sum ^ (sum >> 7u32);
}

global u32 grown(in u32 value) {
    return stirred(value) + finished(value);
}
