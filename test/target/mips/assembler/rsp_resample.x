// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// For each of eight outputs, take samples floor(pos)..floor(pos)+3.
// Bits 15..10 of unsigned 16.16 pos select a row of four Q15 weights.
// With signed 16-bit samples, output clamp16(floor((sum + 16384)/32768))
// for the exact dot product, then advance pos by the unsigned 16.16 pitch.
typedef i16 V [[ext_vector_type(8)]];
[[section(".text.start")]]
global void run() {
    u32 *control = (u32 *)16;
    u32 pos = control[0], pitch = control[1];
    i16 *samples = (i16 *)256;
    i16 *coeff = (i16 *)1024;
    V s0, s1, s2, s3, w0, w1, w2, w3, result;
#define GATHER(I) { \
    i16 *s = samples + (pos >> 16); \
    i16 *w = coeff + ((pos >> 8) & 252); \
    $::_lsv(s0, 2*I, s[0]); $::_lsv(w0, 2*I, w[0]); \
    $::_lsv(s1, 2*I, s[1]); $::_lsv(w1, 2*I, w[1]); \
    $::_lsv(s2, 2*I, s[2]); $::_lsv(w2, 2*I, w[2]); \
    $::_lsv(s3, 2*I, s[3]); $::_lsv(w3, 2*I, w[3]); \
    pos += pitch; \
}
    GATHER(0) GATHER(1) GATHER(2) GATHER(3)
    GATHER(4) GATHER(5) GATHER(6) GATHER(7)
    $::_vmulf(result, s0, w0, 0);
    $::_vmacf(result, s1, w1, 0);
    $::_vmacf(result, s2, w2, 0);
    $::_vmacf(result, s3, w3, 0);
    *(V *)2048 = result;
    control[0] = pos;
    $::_break();
}
