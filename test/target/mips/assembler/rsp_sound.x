// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Define BUILTINS to spell the ordinary vector expressions as instructions.
typedef i16 V [[ext_vector_type(8)]];
typedef i32 L [[ext_vector_type(8)]];
#define CLIP(x) ((V)((x)>32767 ? 32767 : ((x)<-32768 ? -32768 : (x))))

#if defined(RESAMPLE)
// Lanes 0 and 4 start with their own tap and the rounding bias.
// Add the other three low halves first so the high halves can arrive
// later. Only the last result is used, after the full 48-bit sum.
#ifdef BUILTINS
#define LOAD(v,p,q) $::_ldv(v,0,p[0]); $::_ldv(v,8,q[0])
#define PRODUCT(s,w) $::_vmudh(hi,s,w,0); $::_vsar(lo,9); $::_vsar(hi,8)
#define SAVE(i,r) $::_ssv(r,0,dst[i]); $::_ssv(r,8,dst[i+1])
#else
#define LOAD(v,p,q) v=(V){p[0],p[1],p[2],p[3],q[0],q[1],q[2],q[3]}
#define PRODUCT(s,w) lo=s*w; hi=(V)(((L)s*(L)w)>>16)
#define SAVE(i,r) dst[i]=r[0]; dst[i+1]=r[4]
#endif
#define SUM(op,r,part) \
    $::_##op(r,two,part,5); $::_##op(r,two,part,6); $::_##op(r,two,part,7)
// Convert the integer part to a byte offset. The sample buffer starts
// at byte 256, within the scaled displacement of LDV.
#define SAMPLES(p) ((i16 *)(((p) >> 15) & 1022) + 128)
#define GET(s,w) { \
    i16 *a = SAMPLES(pos); \
    i16 *b = coeff + ((pos >> 8) & 252); \
    pos += pitch; \
    i16 *c = SAMPLES(pos); \
    i16 *d = coeff + ((pos >> 8) & 252); \
    pos += pitch; \
    LOAD(s,a,c); LOAD(w,b,d); \
}
#define DOT(s,w,r) { \
    V hi,lo; \
    PRODUCT(s,w); \
    $::_vmulf(r,s,w,0); \
    SUM(vmadm,r,lo); SUM(vmadh,r,hi); \
}
#define PUT(i,r) { \
    SAVE(i,r); \
}
#ifndef BLOCKS
global void run() {
    u32 *control=(u32 *)16;
    u32 pos=control[0], pitch=control[1];
    i16 *coeff=(i16 *)1024, *dst=(i16 *)2048;
    V two=(V)2;
    V x0,x1,x2,x3,y0,y1,y2,y3,z0,z1,z2,z3;
    GET(x0,y0)
    GET(x1,y1)
    DOT(x0,y0,z0)
    GET(x2,y2)
    GET(x3,y3)
    DOT(x1,y1,z1)
    DOT(x2,y2,z2)
    DOT(x3,y3,z3)
    PUT(0,z0)
    PUT(2,z1)
    PUT(4,z2)
    PUT(6,z3)
    control[0]=pos;
    $::_break();
}
#endif
#elif defined(PREDICT)
#ifndef BLOCKS
// Two rows describe the response to the last two samples. At lane i,
// residual j < i contributes with tap i-j-1 of the second row. Shift
// that row into a zero vector to start each contribution at j+1.
global void run() {
    V *table=(V *)1024;
    V *src=(V *)256;
    V history=src[0], older=table[0], newer=table[1], residual=src[1];
    V prediction, result;
    i16 *response=(i16 *)1040;
    V h0=(V)0, h1=(V)0, h2=(V)0, h3=(V)0, h4=(V)0, h5=(V)0, h6=(V)0;
    $::_lrv(h0,0,response[7]);
    $::_lrv(h1,0,response[6]);
    $::_lrv(h2,0,response[5]);
    $::_lrv(h3,0,response[4]);
    $::_lrv(h4,0,response[3]);
    $::_lrv(h5,0,response[2]);
    $::_lrv(h6,0,response[1]);
    $::_vmulf(prediction,older,history,14);
    $::_vmacf(prediction,newer,history,15);
    $::_vmacf(prediction,h0,residual,8);
    $::_vmacf(prediction,h1,residual,9);
    $::_vmacf(prediction,h2,residual,10);
    $::_vmacf(prediction,h3,residual,11);
    $::_vmacf(prediction,h4,residual,12);
    $::_vmacf(prediction,h5,residual,13);
    $::_vmacf(prediction,h6,residual,14);
#ifdef BUILTINS
    $::_ctc2(0,0);
    $::_vadd(result,prediction,residual,0);
#else
    L sum=(L)prediction+(L)residual;
    result=CLIP(sum);
#endif
    *(V *)2048=result;
    $::_break();
}
#endif
#elif defined(MIX)
// Mix one block into four buses and advance the Q15 gains for the next.
#ifdef BUILTINS
#define SCALE(i,v) $::_vmulf(v,x,gain,8+i)
#define ACCUM(a,b) $::_vadd(a,a,b,0)
#else
#define SCALE(i,v) { \
    V g=(V)gain[i]; \
    L q=((L)x*(L)g+16384)>>15; \
    v=CLIP(q); \
}
#define ACCUM(a,b) { \
    L sum=(L)a+(L)b; \
    a=CLIP(sum); \
}
#endif
#ifndef BLOCKS
global void run() {
    V *src=(V *)256, *dst=(V *)2048;
    V x=src[0], gain=src[1], step=src[2];
    V a=dst[0], b=dst[1], c=dst[2], d=dst[3];
    V u,v,w,y;
    SCALE(0,u); SCALE(1,v); SCALE(2,w); SCALE(3,y);
#ifdef BUILTINS
    $::_ctc2(0,0);
#endif
    ACCUM(a,u); ACCUM(b,v); ACCUM(c,w); ACCUM(d,y);
#ifdef BUILTINS
    $::_vaddc(gain,gain,step,0);
#else
    gain+=step;
#endif
    dst[0]=a; dst[1]=b; dst[2]=c; dst[3]=d;
    src[1]=gain;
    $::_break();
}
#endif
#endif
