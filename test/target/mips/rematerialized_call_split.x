// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef CALL_ABI
#define CALL_ABI "o32"
#endif

static volatile u32 sink;

[[abi(CALL_ABI), noinline]]
static void touch(in u32 value) {
    sink = sink ^ value;
}

// On 32-bit GPR targets, the expanded division puts pressure on registers
// before the call. A short spill reload can borrow the register holding 41
// and merge its restored value at the division's join.
[[abi(CALL_ABI), noinline]]
global u32 split_value(in u32 a, in u32 b, in u32 c) {
    u64 divisor = ((u64)a << 32) | (u64)a;
    u64 dividend = ((u64)c << 29) ^ (u64)b ^ 1u64;
    u32 high = a >> 17;
    u64 product = a + (u64)c * (divisor >> 49);
    u32 constant = 41u32;
    i64 quotient = (i64)dividend / (i64)divisor;
    u64 folded = ((u64)quotient >> 27) & 1u64;
    touch(a);
    folded += dividend;
    u32 chosen = a != 0u32 ? constant : (u32)(dividend >> 5) + 1u32;
    u32 mix = (a & (b * a + c * chosen)) >> 6;
    return high ^ constant ^ mix ^ (u32)(product ^ (product >> 32))
         ^ (u32)folded;
}

[[abi(CALL_ABI)]]
global u32 test_entry() {
    if (split_value(3u32, 7u32, 5u32) != 0xa000002cu32) return 1u32;
    if (split_value(1u32, 2u32, 0xffffffffu32) != 0xe000002cu32) return 2u32;
    if (split_value(0x87654321u32, 0xdeadbeefu32, 0x13572468u32) != 0x14222611u32)
        return 3u32;
    return sink == 0x87654323u32 ? 0u32 : 4u32;
}
