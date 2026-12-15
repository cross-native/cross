// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 seen;

[[noinline, runtime_only, weak, clobber("s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7")]]
global u32 change(in u32 x) {
    seen = x;
    return x + 3u32;
}

[[noinline, runtime_only]]
static void observe(in u32 x) { seen = x; }

// The exit takes another clobber before the first read.
[[noinline, runtime_only]]
global u32 finish(in u32 x, in u32 count) {
    u32 sum = 0u32;
    do {
        sum = change(sum);
    } while (--count);
    return change(sum) ^ x;
}

// Only the loop exit reads x.
[[noinline, runtime_only]]
global u32 exit_read(in u32 x, in u32 count) {
    u32 sum = 0u32;
    do {
        sum = change(sum);
    } while (--count);
    return sum ^ x;
}

// The inputs can feed a call past a preserving call, die on one arm,
// or reach the final argument through PHI edges without another call.
[[noinline, runtime_only]]
global u32 choose(in u32 x, in u32 y, in u32 z, in u32 mode) {
    u32 sum = change(mode);
    if (sum & 1u32) {
        observe(sum);
        sum = change(sum + x + y + z);
    } else if (sum & 2u32) {
        sum = change(sum);
        x = sum;
        y = sum + 1u32;
        z = sum + 2u32;
    }
    return change(x + y + z) ^ sum;
}

[[noinline, runtime_only, weak]]
global u32 take(in u32 a, in u32 b, in u32 c) {
    seen = b;
    return a + b + c;
}

// Only one arm needs the two values, both as direct call arguments.
[[noinline, runtime_only]]
global u32 forward(in u32 mode, in u32 x, in u32 y, in u32 z) {
    u32 sum = change(mode);
    if (sum & 1u32) return take(sum, x, y) ^ z;
    return sum + z;
}

global i32 test_entry() {
    if (finish(67u32, 7u32) != 91u32 || seen != 21u32) return 1;
    if (exit_read(41u32, 5u32) != 38u32 || seen != 12u32) return 2;
    if (choose(35u32, 11u32, 13u32, 0u32) != 127u32 || seen != 59u32) return 3;
    if (choose(35u32, 11u32, 13u32, 1u32) != 58u32 || seen != 59u32) return 4;
    if (choose(35u32, 11u32, 13u32, 3u32) != 40u32 || seen != 30u32) return 5;
    if (forward(0u32, 7u32, 13u32, 5u32) != 18u32 || seen != 7u32) return 6;
    if (forward(1u32, 7u32, 13u32, 5u32) != 9u32 || seen != 1u32) return 7;
    return 0;
}
