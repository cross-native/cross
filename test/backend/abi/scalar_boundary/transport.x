// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef BOUNDARY_ABI
#define BOUNDARY_ABI "sysv_abi"
#endif

[[abi(BOUNDARY_ABI), link_name("host_integer")]]
global i64 host_integer(
    in u64 a, in f64 x, in u64 b, in f64 y, in u64 c, in f64 z,
    in u64 d, in f64 w, in u64 e, in f64 p, in u64 f, in f64 q,
    in i8 g, in f64 r, in f64 s, in f64 t);

[[abi(BOUNDARY_ABI), link_name("host_float")]]
global f64 host_float(
    in u64 a, in f64 x, in u64 b, in f64 y, in u64 c, in f64 z,
    in u64 d, in f64 w, in u64 e, in f64 p, in u64 f, in f64 q,
    in i8 g, in f64 r, in f64 s, in f64 t);

[[abi(BOUNDARY_ABI), link_name("cross_transport")]]
global i64 cross_transport(
    in u64 a, in f64 x, in u64 b, in f64 y, in u64 c, in f64 z,
    in u64 d, in f64 w, in u64 e, in f64 p, in u64 f, in f64 q,
    in i8 g, in f64 r, in f64 s, in f64 t) {
    stack volatile i64 scratch[a];
    scratch[a - 1] = (i64)b + (i64)y;
    i64 i = host_integer(c, z, a, x, b, y, d, w, e, p, f, q, g, r, s, t);
    f64 v = host_float(b, y, c, z, a, x, d, w, e, p, f, q, g, r, s, t);
    return i + (i64)v + scratch[a - 1];
}
