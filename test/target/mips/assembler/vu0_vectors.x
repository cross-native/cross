// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
typedef f32 V [[ext_vector_type(4)]];
typedef i32 I [[ext_vector_type(4)]];
typedef f32 pair [[ext_vector_type(2)]];
typedef f32 triple [[ext_vector_type(3)]];
typedef V bytes [[aligned(1)]];

[[noinline]] global void math(in V *p, in V *dst) {
    V a = p[0], b = p[1];
    dst[0] = a+b;
    dst[1] = a-b;
    dst[2] = a*b;
    dst[3] = a*b+a;
    dst[4] = a < b ? a : b;
    dst[5] = a > b ? a : b;
    V neg = -a; dst[6] = a < 0.0f32 ? neg : a;
    dst[7] = a*b[1];
    V r = {a[1], a[2], a[3], a[0]};
    dst[8] = r;
    dst[9] = a/b[2];
    dst[10] = a*$::sqrt(b[3]);
    V mix = {a[0],b[1],a[2],b[3]};
    dst[11] = mix;
}
[[noinline]] global f32 ratio(in V *p) {
    V a = p[0], b = p[1];
    return a[2]/b[2] + $::sqrt(b[3]);
}
[[noinline]] global i32 total(in V *p) {
    I a = (I)*p;
    return a[0]+a[1]+a[2]+a[3];
}
[[noinline]] global void short_add(in pair *a, in triple *b) {
    *a = *a + *a;
    *b = *b * *b;
}
[[noinline]] global void chain(in pair *a, in triple *b) {
    pair x = *a;
    triple y = *b;
    x=x*x; x=x*x; x=x*x; x=x*x; x=x*x; x=x*x;
    x=x*x; x=x*x; x=x*x; x=x*x; x=x*x; x=x*x;
    y=y*y; y=y*y; y=y*y; y=y*y;
    y=y*y; y=y*y; y=y*y; y=y*y;
    *a=x;
    *b=y;
}
[[noinline]] global void convert(in V *a, in I *b, in V *p, in I *q) {
    *p = (V)*b;
    *q = (I)*a;
}
[[noinline]] global void unaligned(in bytes *p) { *p = *p + *p; }

[[noinline]] global void manual(in V *p, in V *q) {
    $::_lqc2(1, *p);
    q[0] = p[0]+p[1];
    $::_vaddw(5,1,1,0);
    $::_sqc2(1, q[1]);
}
static V data[2] = {{-1.5f32, 2.25f32, 3.5f32, -4.75f32}, {3, -2, 2, 4}};
static V outp[12];
static pair two = {1,2};
static triple three = {3,4,5};
static I ints = {-19, 21, 4, -1024};
static I result;
static u8 raw[18] = {9,0,0,128,63,0,0,128,63,0,0,128,63,0,0,128,63,7};
global u32 run() {
    if (ratio(data)!=3.75f32 || total(data)!=0) return 10;
    short_add(&two, &three);
    if (two[0]!=2 || two[1]!=4 || three[0]!=9 || three[1]!=16 || three[2]!=25) return 1;
    pair x = {-1,0};
    triple y = {0,1,-1};
    chain(&x, &y);
    if (x[0]!=1 || x[1]!=0 || y[0]!=0 || y[1]!=1 || y[2]!=1) return 12;
    convert(data, &ints, outp, &result);
    if (result[0]!=-1 || result[1]!=2 || result[2]!=3 || result[3]!=-4) return 2;
    for (u32 j=0; j<4; ++j) if (outp[0][j] != (f32)ints[j]) return 3;
    unaligned((bytes *)(raw+1));
    if (raw[0]!=9 || raw[17]!=7 || raw[4]!=64 || raw[16]!=64) return 4;
    manual(data, outp);
    for (u32 j=0; j<4; ++j)
        if (outp[1][j] != data[0][j]+(f32)(j%2) || outp[0][j] != data[0][j]+data[1][j]) return 5;
    math(data,outp);
    for (u32 j=0; j<4; ++j) {
        f32 a = data[0][j], b = data[1][j];
        if (outp[0][j]!=a+b || outp[1][j]!=a-b || outp[2][j]!=a*b || outp[3][j]!=a*b+a) return 6;
        if (outp[4][j]!=(a<b?a:b) || outp[5][j]!=(a>b?a:b) || outp[6][j]!=$::fabs(a)) return 7;
        if (outp[7][j]!=a*(-2) || outp[8][j]!=data[0][(j+1)%4]) return 8;
        if (outp[9][j]!=a/2 || outp[10][j]!=a*2) return 9;
        if (outp[11][j] != (j%2 ? b : a)) return 11;
    }
    return 0;
}
