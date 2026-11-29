// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef SIGNED_LANES
typedef i128 Pair [[vector_size(32)]];
#else
typedef u128 Pair [[ext_vector_type(2)]];
#endif

global u64 mix(in u64 seed) {
    Pair data;
    data[0] = seed;
    data[1] = seed + 1u64;
    Pair doubled = data + data;
    return (u64)(doubled ^ data)[1];
}
