// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Scalar reference for the kernels and the random instruction streams.
// Operate on the same big-endian bytes as the signal processor.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static uint8_t d[4096];

static unsigned half(unsigned addr) {
    return d[addr] * 256u + d[addr + 1];
}

static int sign16(unsigned x) {
    return (int)(x & 32767) - (int)(x & 32768);
}

static int sample(unsigned start, unsigned i) {
    return sign16(half(start + i * 2));
}

static uint32_t word(unsigned addr) {
    return (uint32_t)half(addr) << 16 | half(addr + 2);
}

static void put(unsigned addr, unsigned value) {
    d[addr] = value >> 8;
    d[addr + 1] = value;
}

static void store(unsigned addr, uint32_t value) {
    put(addr, value >> 16);
    put(addr + 2, value);
}

static int clip(int64_t x) {
    return x < -32768 ? -32768 : x > 32767 ? 32767 : (int)x;
}

static int64_t floor_div(int64_t x, int divisor) {
    return x / divisor - (x % divisor < 0);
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

static int element(int e, int i) {
    if (e < 2) return i;
    if (e < 4) return (i & 6) + (e & 1);
    if (e < 8) return (i & 4) + (e & 3);
    return e - 8;
}

static int64_t sign48(int64_t x) {
    const int64_t top = INT64_C(1) << 47;
    return (x & (top - 1)) - (x & top);
}

// A stream descriptor contains the six-bit function, source vector,
// selector and destination lane. Record result and ACC_LO at each step,
// and all three flag registers, then all three slices of the accumulator.
static int stream(void) {
    int64_t acc[8] = {0};
    unsigned vco = 0, vcc = 0, vce = 0;
    int r[8];
    for (int i = 0; i < 8; i++) r[i] = sample(256, i);
    for (int step = 0; step < d[32]; step++) {
        const uint8_t *p = d + 64 + 4*step;
        unsigned op = p[0], carry = 0, cond = 0, extra = 0;
        for (int i = 0; i < 8; i++) {
            unsigned bit = 1u << i;
            int x = r[i], y = sample(256 + 16*p[1], element(p[2], i));
            unsigned u = x & 65535, v = y & 65535;
            int c = !!(vco & bit), ne = !!(vco & (bit << 8));
            int a, dst, select;
            if (op < 16) {
                int64_t term;
                switch (op & 7) {
                case 0: case 1: term = 2LL*x*y + (op < 8 ? 32768 : 0); break;
                case 4: term = u*v >> 16; break;
                case 5: term = (int64_t)x*v; break;
                case 6: term = (int64_t)u*y; break;
                case 7: term = 65536LL*x*y; break;
                default: return 2;
                }
                acc[i] = sign48(term + (op >= 8 ? acc[i] : 0));
                int64_t middle = floor_div(acc[i], 65536);
                if (op == 1 || op == 9)
                    dst = middle < 0 ? 0 : middle > 32767 ? 65535 : middle;
                else if (op == 4 || op == 6) dst = acc[i] & 65535;
                else if (op == 12 || op == 14)
                    dst = middle != clip(middle) ? (middle < 0 ? 0 : 65535) : acc[i] & 65535;
                else dst = clip(middle);
            } else {
                switch (op) {
                case 16: a = x+y+c; break;
                case 17: a = x-y-c; break;
                case 19: a = x < 0 ? -y : x > 0 ? y : 0; break;
                case 20:
                    a = x+y;
                    if (u+v > 65535) carry |= bit;
                    break;
                case 21:
                    a = x-y;
                    if (u < v) carry |= bit;
                    if (u != v) carry |= bit << 8;
                    break;
                case 32: case 33: case 34: case 35:
                    select = op == 32 ? x < y || (x == y && c && ne) :
                             op == 33 ? x == y && !ne :
                             op == 34 ? x != y || ne : x > y || (x == y && !(c && ne));
                    if (select) cond |= bit;
                    a = select ? x : y;
                    break;
                case 36: {
                    // Finish a double-width comparison with unsigned low halves.
                    int lo = !!(vcc & bit), hi = !!(vcc & (bit << 8));
                    if (!ne) {
                        if (c) lo = u+v <= (vce & bit ? 65536u : 0u);
                        else hi = u >= v;
                    }
                    if (lo) cond |= bit;
                    if (hi) cond |= bit << 8;
                    a = c ? (lo ? -y : x) : (hi ? y : x);
                    break;
                }
                case 37: case 38: {
                    int opposite = (x < 0) != (y < 0);
                    int lo = opposite ? x+y <= (op == 37 ? 0 : -1) : y < 0;
                    int hi = opposite ? y < 0 : x >= y;
                    if (op == 37) {
                        if (opposite) carry |= bit;
                        if (opposite && x+y == -1) extra |= bit;
                        else if (opposite ? x+y != 0 : x != y) carry |= bit << 8;
                    }
                    if (lo) cond |= bit;
                    if (hi) cond |= bit << 8;
                    a = opposite ? (lo ? (op == 37 ? -y : ~y) : x) : (hi ? y : x);
                    break;
                }
                case 39: a = vcc & bit ? x : y; break;
                case 40: a = x & y; break;
                case 41: a = ~(x & y); break;
                case 42: a = x | y; break;
                case 43: a = ~(x | y); break;
                case 44: a = x ^ y; break;
                case 45: a = ~(x ^ y); break;
                case 51: a = y; break;
                default: return 3;
                }
                acc[i] = acc[i] - (acc[i] & 65535) + (a & 65535);
                dst = op == 51 && i != p[3] ? x : op <= 19 ? clip(a) : a;
            }
            r[i] = sign16(dst);
            put(1536 + step*32 + i*2, dst);
            put(1552 + step*32 + i*2, acc[i]);
        }
        if (op == 16 || op == 17 || op == 20 || op == 21 ||
            (op >= 32 && op <= 39)) vco = carry;
        if (op >= 32 && op <= 38) vcc = cond;
        if (op >= 36 && op <= 38) vce = extra;
        put(512 + 6*step, vco);
        put(514 + 6*step, vcc);
        put(516 + 6*step, vce);
    }
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 3; j++)
            put(3584 + 16*j + 2*i, (uint64_t)acc[i] >> (32 - j*16));
    return 0;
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
    else if (!strcmp(argv[1], "stream")) {
        if (stream()) return 2;
    } else return 3;
    return fwrite(d, 1, sizeof d, stdout) != sizeof d;
}
