// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Scalar reference for the kernels and the random instruction streams.
// Operate on the same big-endian bytes as the signal processor.
#include "rsp_vector.h"

static int sample(unsigned start, unsigned i) {
    return sign16(half(start + i * 2));
}

static int rounded(int64_t dot) {
    return clip(floor_div(dot + 16384, 32768));
}

static void resample(unsigned blocks) {
    uint32_t pos = word(16), pitch = word(20);
    for (unsigned i = 0; i < 8*blocks; i++, pos += pitch) {
        unsigned phase = pos >> 10 & 63;
        int64_t dot = 0;
        for (int j = 0; j < 4; j++)
            dot += sample(256, (pos >> 16) + j) * sample(1024, phase * 4 + j);
        put(2048 + 2*i, rounded(dot));
    }
    store(16, pos);
}

// The phase advances in units of 1/65536 of a sample. Compute all
// outputs before writing any of them over the history prefix.
static void filter(void) {
    unsigned start = 1016 + half(134), dest = 1024 + half(136);
    unsigned phase = half(128) ? 0 : half(152), step = 2 * half(130);
    unsigned length = half(132) ? (half(132) + 15) & ~15u : 16;
    int result[160];
    if (half(128)) memset(d + start, 0, 8);
    else memcpy(d + start, d + 144, 8);
    for (unsigned i = 0; i < length / 2; ++i, phase += step) {
        unsigned row = (phase >> 10) & 63;
        int p[4];
        for (unsigned k = 0; k < 4; ++k)
            p[k] = rounded(sample(start, (phase >> 16) + k) * sample(256, 4 * row + k));
        result[i] = clip(clip(p[0] + p[1]) + clip(p[2] + p[3]));
    }
    memcpy(d + 144, d + start + 2 * (phase >> 16), 8);
    put(152, phase);
    for (unsigned i = 0; i < length / 2; ++i) put(dest + 2 * i, result[i]);
    for (unsigned i = 0; i < 8; ++i, phase += step) {
        put(160 + 2 * i, start + 2 * (phase >> 16));
        put(176 + 2 * i, (phase >> 7) & 504);
    }
}

static int64_t clamp32(int64_t x) {
    return x < INT32_MIN ? INT32_MIN : x > INT32_MAX ? INT32_MAX : x;
}

static void add_bus(unsigned address, int x, int gain) {
    int64_t dot = (int64_t)sample(address, 0)*32767 + (int64_t)x*gain;
    put(address, rounded(dot));
}

static void mix_gain(void) {
    unsigned bytes = (half(130)+31) & ~31u;
    for (unsigned i = 0; i < bytes; i += 2) {
        unsigned base = 1024+i;
        add_bus(base+half(134), sample(base+half(132), 0), sample(128, 0));
    }
}

static void envelope(void) {
    unsigned reset = half(128), blocks = (half(130)+15)/16;
    if (blocks < 1+reset) blocks = 1+reset;
    if (reset) memcpy(d+224, d+240, 16);
    for (unsigned side = 0; side < 2; side++) {
        unsigned params = 224 + 6*side, state = 160 + 32*side;
        int target = sample(params, 0);
        int64_t rate = word(params+2), start = sample(144, side);
        int64_t goal = clamp32(start*rate);
        for (unsigned lane = 0; lane < 8; lane++) {
            int64_t volume = (int64_t)sample(state, lane)*65536 + half(state+16+2*lane);
            for (unsigned b = 0; b < blocks; b++) {
                if (reset && !b) {
                    int part = lane == 7 ? 65535 : 8192*(lane+1);
                    volume = start*65536 + floor_div((goal-start*65536)*part, 65536);
                } else {
                    volume = clamp32(floor_div(volume*rate, 65536));
                }
                int whole = floor_div(volume, 65536);
                if (rate >= 65536 ? whole > target : whole < target) {
                    volume += (int64_t)(target-whole)*65536;
                    whole = target;
                }
                unsigned offset = 1024 + 16*b + 2*lane;
                int x = sample(offset+half(132), 0);
                for (int bus = 0; bus < 2; bus++) {
                    int gain = rounded(whole*sample(236, bus));
                    add_bus(offset+half(134+2*side+4*bus), x, gain);
                }
            }
            put(state+2*lane, floor_div(volume, 65536));
            put(state+16+2*lane, volume);
        }
    }
}

static void predict(unsigned block) {
    unsigned history = block ? 2048 + 16*(block-1) : 256;
    unsigned residual = 272 + 16*block;
    int first = sample(history, 6), last = sample(history, 7);
    for (int i = 0; i < 8; i++) {
        int64_t dot = (int64_t)first * sample(1024, i) + (int64_t)last * sample(1040, i);
        for (int j = 0; j < i; j++)
            dot += (int64_t)sample(residual, j) * sample(1040, i-j-1);
        put(2048 + 16*block + 2*i, clip(rounded(dot) + sample(residual, i)));
    }
}

static void mix(unsigned src, unsigned dst) {
    for (int channel = 0; channel < 4; channel++) {
        int gain = sample(272, channel);
        unsigned base = dst + 16*channel;
        for (int i = 0; i < 8; i++) {
            int scaled = rounded(gain * sample(src, i));
            put(base + 2*i, clip(scaled + sample(base, i)));
        }
    }
    for (int i = 0; i < 8; i++)
        put(272 + 2*i, sample(272, i) + sample(288, i));
}

static void matrix(void) {
    unsigned mask = 0;
    for (int i = 0; i < 8; i++) {
        int v[4];
        for (int row = 0; row < 4; row++) {
            int64_t dot = 0;
            for (int k = 0; k < 4; k++)
                dot += sample(256, k*8+i) * sample(1024, row*4+k);
            v[row] = rounded(dot);
            put(2048 + 16*row + 2*i, v[row]);
        }
        if (v[2] > v[3]) mask |= 1u << i;
    }
    store(2112, mask);
}

// Powers of four all use the first significand of the lookup table.
// This isolates the exponent and high/low latch from the approximation.
static void divider(void) {
    for (unsigned i = 0; i < 4; i++) {
        unsigned input = i == 1 ? word(258) : i == 2 ? word(262) : half(256);
        unsigned value = 0x7fffc000;
        while (input > 1) {
            input /= 4;
            value >>= i < 2 ? 2 : 1;
        }
        put(512 + 4*i, value);
        put(514 + 4*i, value >> 16);
    }
}

// A stream descriptor contains the six-bit function, source vector,
// selector and destination lane. Record result and ACC_LO at each step,
// and all three flag registers, then all three slices of the accumulator.
static void stream(void) {
    V r = vector(256);
    for (int step = 0; step < d[32]; step++) {
        const uint8_t *p = d + 64 + 4*step;
        r = operate(p[0], r, r, vector(256 + 16*p[1]), p[2], p[3]);
        put_vector(1536 + 32*step, r);
        put_vector(1552 + 32*step, slice(10));
        for (int i = 0; i < 3; i++) put(512 + 6*step + 2*i, flags(i));
    }
    for (int i = 0; i < 3; i++) put_vector(3584 + 16*i, slice(8 + i));
}

int main(int argc, char **argv) {
    if (argc != 2 || fread(d, 1, sizeof d, stdin) != sizeof d) return 1;
    if (!strcmp(argv[1], "resample") || !strcmp(argv[1], "RESAMPLE")) resample(1);
    else if (!strcmp(argv[1], "filter")) filter();
    else if (!strcmp(argv[1], "envelope")) envelope();
    else if (!strcmp(argv[1], "mix")) mix_gain();
    else if (!strcmp(argv[1], "PREDICT")) predict(0);
    else if (!strcmp(argv[1], "MIX")) mix(256, 2048);
    else if (!strcmp(argv[1], "blocks_RESAMPLE")) resample(word(24));
    else if (!strcmp(argv[1], "blocks_PREDICT")) {
        for (unsigned i = 0; i < word(24); i++) predict(i);
    } else if (!strcmp(argv[1], "blocks_MIX")) {
        for (unsigned i = 0; i < word(24); i++) mix(320 + 16*i, 2048 + 64*i);
    } else if (!strcmp(argv[1], "matrix")) matrix();
    else if (!strcmp(argv[1], "divider")) divider();
    else if (!strcmp(argv[1], "stream")) stream();
    else return 3;
    return fwrite(d, 1, sizeof d, stdout) != sizeof d;
}
