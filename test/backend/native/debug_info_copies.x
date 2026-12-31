// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 observed;
global u32 samples[64];

[[noinline]] global u32 peeled(in u32 seed) {
    u32 total = seed;
    for (u32 step = 0; step < 4; ++step) {
        total = total * 3 + step;
        observed = total;
    }
    return total;
}

[[noinline]] global u32 unrolled(in u32 seed, in u32 count) {
    u32 total = seed;
    for (u32 step = 0; step < count; ++step) {
        total = total * 3 + step;
        samples[step] = total;
    }
    return total;
}

[[noinline]] global u32 packed(in u32 count) {
    u32 total = 0;
    for (u32 step = 0; step < count; ++step)
        total += samples[step];
    return total;
}

[[noinline]] global u32 threaded(in u32 input, in u32 bias) {
    u32 value = 17;
    if (input < 8) value = samples[input] + bias;
    observed = value;
    if (value == 17) return bias + value;
    return value;
}

global u32 entry(in u32 seed) {
    return peeled(seed) + unrolled(seed, 7) + packed(19) + threaded(seed, 3);
}

// The product is carried from pass to pass, and its step runs beside the
// counter's, where the product's line would show the next counter.
global u32 carried(const u32 *p, u32 n, u32 scale) {
    u32 sum = 0;
    for (u32 step = 1; step != n; step += 1) {
        sum ^= p[step & 3];
        sum += step * scale;
    }
    return sum;
}
