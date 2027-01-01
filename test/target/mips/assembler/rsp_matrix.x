// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Multiply eight column vectors in parallel by a row-major 4x4 Q15
// matrix. Round each full dot product as in resample.x. Flag vertices
// beyond the far plane (z > w) in the low eight bits of VCC.
typedef i16 V [[ext_vector_type(8)]];
[[section(".text.start")]]
global void run() {
    V *input = (V *)256;
    V *rows = (V *)1024;
    V *output = (V *)2048;
    V x = input[0], y = input[1], z = input[2], w = input[3];
    V a = rows[0], b = rows[1], r, s, t;
#define ROW(D,M,E) \
    $::_vmulf(D, x, M, E); \
    $::_vmacf(D, y, M, E+1); \
    $::_vmacf(D, z, M, E+2); \
    $::_vmacf(D, w, M, E+3)
    ROW(r, a, 8);
    output[0] = r;
    ROW(r, a, 12);
    output[1] = r;
    ROW(r, b, 8);
    output[2] = r;
    ROW(s, b, 12);
    output[3] = s;
    u32 flags;
    $::_ctc2(0, 0);
    $::_vlt(t, s, r, 0);
    $::_cfc2(flags, 1);
    *(u32 *)2112 = flags & 255;
    $::_break();
}
