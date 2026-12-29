// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef f32 Pair [[vector_size(8)]];
typedef i32 IntPair [[vector_size(8)]];
typedef u8 Two [[vector_size(2)]];
typedef u16 Four [[vector_size(4)]];
typedef u8 Eight [[vector_size(8)]];
typedef u32 Words [[vector_size(16)]];

global Pair divide_pair(in Pair x, in Pair y) { return x / y; }
global Pair multiply_pair(in Pair x, in Pair y) { return x * y; }
global IntPair truncate_pair(in Pair x) { return (IntPair)x; }
global Pair convert_pair(in IntPair x) { return (Pair)x; }

global void sum_two(in Two *p, in Two *q) { *p = *p + *q; }
global void sum_four(in Four *p, in Four *q) { *p = *p + *q; }
global void sum_eight(in Eight *p, in Eight *q) { *p = *p + *q; }

global Words fill_words(in u32 k) {
    Words v;
    for (u32 i = 0; i < 4; ++i) v[i] = k;
    return v;
}

global Words set_word(Words v, in u32 k) {
    v[1] = k;
    return v;
}

global u32 get_word(in Words v) { return v[2]; }

typedef u8 Bytes [[vector_size(4)]];
global void quotient_bytes(Bytes *p, const Bytes *q, u8 k) {
    Bytes x = *p / *q;
    x[1] = k;
    *p = x;
}
