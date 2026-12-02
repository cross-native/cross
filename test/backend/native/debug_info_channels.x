// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Pair { i32 first; i32 second; };

global i32 inspect(in i32 value);

[[noinline]] global i32 channels(out struct Pair result, inout i32 running) {
    i32 seen = inspect(running);
    struct Pair filled = {running + seen, 89};
    result = filled;
    running += seen;
    return running;
}

[[noinline]] global i32 stack_channels(in i32 a, in i32 b, in i32 c, in i32 d,
                                       in i32 e, in i32 f, in i32 g, in i32 h,
                                       out struct Pair result, inout i32 running) {
    i32 seen = inspect(a + b + c + d + e + f + g + h);
    struct Pair filled = {running + seen, 97};
    result = filled;
    running += seen;
    return running;
}

[[runtime_only, noinline]] static void returned_cell(in u32 bits, out u32 delivered) {
    delivered = bits >> 1;
}

global u32 use_returned_cell(in u32 bits) {
    u32 value;
    returned_cell(bits, value);
    return value + 1;
}
