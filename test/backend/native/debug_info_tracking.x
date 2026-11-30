// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 sample = 37u32;
global volatile u32 trace;

[[noinline]] global u32 choose(in u32 flag) {
    u32 saved = sample;
    trace = saved;
    if (flag) {
        trace = 11u32;
    } else {
        trace = 23u32;
    }
    return trace;
}

[[always_inline]] u32 adjust(in u32 bias, in u32 flag) {
    u32 copy = flag + 2u32;
    trace = copy;
    if (flag) {
        trace = bias;
        trace = 9u32;
    }
    return trace;
}

[[noinline]] global u32 inspect(in u32 unused, in u32 count, in u64 wide) {
    trace = count;
    trace = trace + 3u32;
    return trace;
}

global u32 entry(in u32 flag) {
    u32 a = choose(flag);
    u32 b = adjust(17u32, flag);
    u32 c = inspect(41u32, b, 0x1122334455667788u64);
    return a + b + c;
}

global u32 caller(in u32 flag) {
    u32 saved_argument = sample + flag;
    u32 result = inspect(saved_argument, flag, 0u64);
    return result + saved_argument;
}
