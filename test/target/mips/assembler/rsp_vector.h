// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Scalar model of the signal processor's vector unit and its memory, which
// holds big-endian bytes and wraps around.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { int16_t x[8]; } V;

static uint8_t d[4096];
static int64_t acc[8];
static unsigned vco, vcc, vce;

static int sign16(unsigned x) {
    return (int)(x & 32767) - (int)(x & 32768);
}

static int clip(int64_t x) {
    return x < -32768 ? -32768 : x > 32767 ? 32767 : (int)x;
}

static int64_t floor_div(int64_t x, int divisor) {
    return x / divisor - (x % divisor < 0);
}

static int64_t sign48(int64_t x) {
    const int64_t top = INT64_C(1) << 47;
    return (x & (top - 1)) - (x & top);
}

static unsigned byte(unsigned addr) {
    return d[addr & 4095];
}

static unsigned half(unsigned addr) {
    return byte(addr) * 256u + byte(addr + 1);
}

static uint32_t word(unsigned addr) {
    return (uint32_t)half(addr) << 16 | half(addr + 2);
}

static void put(unsigned addr, unsigned value) {
    d[addr & 4095] = value >> 8;
    d[(addr + 1) & 4095] = value;
}

static void store(unsigned addr, uint32_t value) {
    put(addr, value >> 16);
    put(addr + 2, value);
}

static V vector(unsigned addr) {
    V v;
    for (int i = 0; i < 8; i++) v.x[i] = sign16(half(addr + 2*i));
    return v;
}

static void put_vector(unsigned addr, V v) {
    for (int i = 0; i < 8; i++) put(addr + 2*i, v.x[i]);
}

// N bytes between memory and the register bytes from AT on. A load stops
// at the register's end, and a store goes on at its start.
static void load(V *v, int at, unsigned addr, int n) {
    for (int i = at; i < at + n && i < 16; i++) {
        unsigned old = v->x[i/2], b = byte(addr + i - at);
        v->x[i/2] = sign16(i & 1 ? (old & 0xff00) | b : (old & 255) | b << 8);
    }
}

static void save(V v, int at, unsigned addr, int n) {
    for (int i = at; i < at + n; i++)
        d[(addr + i - at) & 4095] = (uint16_t)v.x[(i & 15)/2] >> (i & 1 ? 0 : 8);
}

// The source lane that element E selects for lane I.
static int element(int e, int i) {
    if (e < 2) return i;
    if (e < 4) return (i & 6) + (e & 1);
    if (e < 8) return (i & 4) + (e & 3);
    return e - 8;
}

static unsigned flags(int number) {
    return number == 0 ? vco : number == 1 ? vcc : vce;
}

static void set_flags(unsigned value, int number) {
    if (number == 0) vco = value & 65535;
    else if (number == 1) vcc = value & 65535;
    else vce = value & 255;
}

static V slice(int e) {
    V r;
    for (int i = 0; i < 8; i++) r.x[i] = sign16((uint64_t)acc[i] >> (10 - e)*16);
    return r;
}

// An operation by its six-bit function. R holds the lanes that VMOV keeps.
static V operate(unsigned op, V r, V s, V t, int e, int lane) {
    unsigned carry = 0, cond = 0, extra = 0;
    for (int i = 0; i < 8; i++) {
        unsigned bit = 1u << i;
        int x = s.x[i], y = t.x[element(e, i)];
        unsigned u = x & 65535, v = y & 65535;
        int c = !!(vco & bit), ne = !!(vco & (bit << 8));
        int a = 0, dst, select;
        if (op < 16) {
            int64_t term = 0;
            switch (op & 7) {
            case 0: case 1: term = 2LL*x*y + (op < 8 ? 32768 : 0); break;
            case 4: term = u*v >> 16; break;
            case 5: term = (int64_t)x*v; break;
            case 6: term = (int64_t)u*y; break;
            case 7: term = 65536LL*x*y; break;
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
            }
            acc[i] = acc[i] - (acc[i] & 65535) + (a & 65535);
            dst = op == 51 && i != lane ? r.x[i] : op <= 19 ? clip(a) : a;
        }
        r.x[i] = sign16(dst);
    }
    if (op == 16 || op == 17 || op == 20 || op == 21 || (op >= 32 && op <= 39)) vco = carry;
    if (op >= 32 && op <= 38) vcc = cond;
    if (op >= 36 && op <= 38) vce = extra;
    return r;
}
