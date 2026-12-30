// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 marker;
[[noinline]] static u32 double_it(u32 input) { return input * 2; }

global u32 overwritten(u32 arg) {
    u32 (*call)(u32) = double_it;
    marker = arg;
    arg = 172;
    marker = 29;
    arg = marker;
    return call(arg);
}

global volatile u32 observation;

[[noinline]] static u32 compute(u32 value) {
    observation = value;
    return value + 17;
}

global u32 ignore(u32 argument) {
    u32 unused = compute(argument);
    observation = 97;
    return argument;
}

global u32 forward(u32 limit, u32 cut) {
    u32 index = 0;
    u32 previous;
    do {
        previous = index;
        u32 next = index + 2;
        if (next == cut) {
            marker = next;
        }
        index += 2;
    } while (index < limit);
    return marker + previous;
}

global u32 mem[16];
static u32 adjust(u32 x, u32 y) { return x > y ? x - y : (y - x) * 3; }
global u32 recurrence(u32 a, u32 b, u32 c) {
    u32 h = 91;
    u32 stride = (b * (u32)720);
    u32 guard = (mem[(a + 14) & 15] * (u32)383);
    u32 seed = (mem[(a + 12) & 15] * (u32)486);
    u32 total = (b * (u32)231);
    u32 early = (b * (u32)567);
    u32 limit = (c * (u32)343);
    u32 bias = (mem[(a + 2) & 15] ^ (u32)282);
    u32 delta = (c ^ (u32)296);
    for (u32 warm = 7; (warm & 15) != 9; warm += 1) {
    }
    for (u32 counter = 2; (counter & 15) != 9; counter += 3) {
        total = (adjust((adjust(total, bias) + delta), limit) + total) + counter;
        total = (total + stride) + counter;
    }
    for (u32 check = 1; (check & 15) != 9; check += 1) {
        if (((guard + check) & 1) == 1) {
            return h + early;
        }
    }
    h = h * 31 + seed;
    h = h * 31 + total;
    return h;
}

global u32 table[32];
global u32 count_down(u32 total, u32 limit, u32 seed) {
    for (u32 left = limit; left-- != 0;) {
        total += table[seed & 31] ^ left;
    }
    return total;
}

global volatile u32 trace;
global u32 preserve(u32 a, u32 b, u32 c) {
    u32 sum = 19;
    trace = a;
    for (u32 i = 0; i < 3; ++i) {
        trace = i + b;
    }
    sum += a;
    trace = c;
    sum = b + c;
    trace = sum;
    return sum;
}

global u32 sink_value(u32 a, u32 b, u32 steps) {
    u32 late = a * 53 + b;
    u32 acc = 1;
    while (steps-- != 0) {
        acc = acc * 37 + steps;
        if (acc == 4913) return steps;
    }
    return acc + late;
}

global u32 common(u32 a, u32 b, f64 x) {
    u32 h = a * 31;
    if (b & 1) {
        h ^= b;
        marker = (u32)x + h;
    } else {
        h += b;
        marker = (u32)x ^ h;
    }
    return h;
}

global volatile u32 other;
global u32 cells[4];
global u32 collect(u32 seed, u32 stride) {
    u32 collected = 1;
    for (u32 i = 0; i < 4; i++) cells[i] = seed + i * stride;
    for (u32 count = 0; count < 3; count++) {
    }
    collected += 64;
    u32 value = other;
    collected = collected * 17 + value;
    return collected;
}
