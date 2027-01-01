// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef f32 V [[ext_vector_type(4)]];

[[noinline]] global void transform(in V *outp, in V *columns, in V *vector) {
    V v = *vector;
    *outp = columns[0]*v[0] + columns[1]*v[1] + columns[2]*v[2] + columns[3]*v[3];
}

[[noinline]] global void product(in V *outp, in V *left, in V *right) {
    V a = left[0], b = left[1], c = left[2], d = left[3];
    V p = right[0], q = right[1], r = right[2], s = right[3];
    outp[0] = a*p[0] + b*p[1] + c*p[2] + d*p[3];
    outp[1] = a*q[0] + b*q[1] + c*q[2] + d*q[3];
    outp[2] = a*r[0] + b*r[1] + c*r[2] + d*r[3];
    outp[3] = a*s[0] + b*s[1] + c*s[2] + d*s[3];
}

[[noinline]] global void normalize(in V *outp, in V *invec) {
    V v = *invec, p = v*v;
    V n = v * (1.0f32 / $::sqrt(p[0] + p[1] + p[2]));
    n[3] = 0.0f32;
    *outp = n;
}

[[noinline]] global void cross3(in V *outp, in V *left, in V *right) {
    V a = *left, b = *right;
    V ay = {a[1], a[2], a[0], a[3]}, az = {a[2], a[0], a[1], a[3]};
    V by = {b[1], b[2], b[0], b[3]}, bz = {b[2], b[0], b[1], b[3]};
    *outp = ay*bz - az*by;
}

[[noinline]] global void lerp(in V *outp, in V *left, in V *right, in V *weights) {
    V a = *left, b = *right, t = *weights;
    *outp = a + (b-a)*t[0];
}

[[noinline]] global void bounds(in V *outp, in V *left, in V *right) {
    V a = *left, b = *right;
    outp[0] = a < b ? a : b;
    outp[1] = a > b ? a : b;
}

static V matrix[4] = {{1,2,3,4}, {2,3,-4,-1}, {-1,4,2,3}, {3,-5,7,1}};
static V other[4] = {{3,4,0,2}, {5,6,7,1}, {-3,2,4,-1}, {3,1,-2,5}};
static V result[4];
static V weight = {0.25f32,0,0,0};

global u32 run() {
    product(result, matrix, other);
    for (u32 i=0; i<4; ++i) {
        for (u32 j=0; j<4; ++j) {
            f32 x = 0;
            for (u32 k=0; k<4; ++k) x += matrix[k][j]*other[i][k];
            if (result[i][j]!=x) return 1;
        }
    }
    V v;
    transform(&v, matrix, other);
    for (u32 i=0; i<4; ++i) if (v[i]!=result[0][i]) return 2;
    normalize(&v, other);
    if ($::fabs(v[0]-0.6f32)>0.0000001f32 || $::fabs(v[1]-0.8f32)>0.0000001f32 ||
        v[2]!=0 || v[3]!=0) return 3;
    cross3(&v, other, matrix);
    if (v[0]!=12 || v[1]!=-9 || v[2]!=2 || v[3]!=0) return 4;
    lerp(&v, other, matrix, &weight);
    bounds(result, other, matrix);
    for (u32 i=0; i<4; ++i) {
        f32 a=other[0][i], b=matrix[0][i];
        if (v[i]!=a+0.25f32*(b-a)) return 5;
        if (result[0][i]!=(a<b?a:b) || result[1][i]!=(a>b?a:b)) return 6;
    }
    return 0;
}
