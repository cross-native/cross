// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Word 24 is the number of eight-sample blocks (1 to 16).
#ifndef RESAMPLE
#define BUILTINS
#endif
#define BLOCKS
#include "rsp_sound.x"

#if defined(RESAMPLE)
global void run() {
    u32 *control=(u32 *)16;
    u32 pos=control[0], pitch=control[1], n=control[2];
    i16 *coeff=(i16 *)1024, *dst=(i16 *)2048;
    V two=(V)2, z0,z1,z2,z3;
    {
        V x0,x1,x2,x3,y0,y1,y2,y3;
        GET(x0,y0) GET(x1,y1) DOT(x0,y0,z0)
        GET(x2,y2) DOT(x1,y1,z1) GET(x3,y3)
        DOT(x2,y2,z2) DOT(x3,y3,z3)
    }
    // Drain the previous four dots under the next two pairs of loads.
    // Test the number of later iterations before decrementing it.
    if (n>1) {
        n-=2;
        do {
            V x0,x1,x2,x3,y0,y1,y2,y3;
            GET(x0,y0) GET(x1,y1)
            PUT(0,z0) PUT(2,z1)
            DOT(x0,y0,z0)
            GET(x2,y2) GET(x3,y3)
            PUT(4,z2) PUT(6,z3)
            DOT(x1,y1,z1) DOT(x2,y2,z2) DOT(x3,y3,z3)
            dst+=8;
            if (n==0) break;
            --n;
        } while (1);
    }
    PUT(0,z0) PUT(2,z1) PUT(4,z2) PUT(6,z3)
    control[0]=pos;
    $::_break();
}
#elif defined(PREDICT)
#define PREDICT_ONE { \
    $::_vmulf(prediction,h0,residual,8); \
    $::_vmacf(prediction,h1,residual,9); \
    $::_vmacf(prediction,h2,residual,10); \
    $::_vmacf(prediction,h3,residual,11); \
    $::_vmacf(prediction,h4,residual,12); \
    $::_vmacf(prediction,h5,residual,13); \
    $::_vmacf(prediction,h6,residual,14); \
    $::_vmacf(prediction,older,history,14); \
    $::_vmacf(prediction,newer,history,15); \
}
global void run() {
    V *table=(V *)1024, *src=(V *)272, *dst=(V *)2048;
    V history=*(V *)256, older=table[0], newer=table[1];
    u32 n=*(u32 *)24;
    i16 *response=(i16 *)1040;
    V h0=(V)0, h1=(V)0, h2=(V)0, h3=(V)0, h4=(V)0, h5=(V)0, h6=(V)0;
    $::_lrv(h0,0,response[7]);
    $::_lrv(h1,0,response[6]);
    $::_lrv(h2,0,response[5]);
    $::_lrv(h3,0,response[4]);
    $::_lrv(h4,0,response[3]);
    $::_lrv(h5,0,response[2]);
    $::_lrv(h6,0,response[1]);
    if (n) {
        V residual=*src++,prediction;
        $::_ctc2(0,0);
        PREDICT_ONE
        if (!(n&1)) {
            $::_vadd(history,prediction,residual,0);
            residual=*src++;
            PREDICT_ONE
            *dst++=history;
        }
        // The last two lanes of the previous result supply the next
        // history. Start each dot with the independent residuals.
        n=(n-1)>>1;
        if (n) {
            V next=*src++;
            --n;
            do {
                V odd=src[0];
                $::_vadd(history,prediction,residual,0);
                residual=next;
                PREDICT_ONE
                *dst++=history;
                $::_vadd(history,prediction,residual,0);
                residual=odd;
                PREDICT_ONE
                *dst++=history;
                // The last lookahead reads one unused vector in DMEM.
                next=src[1];
                src+=2;
                if (n==0) break;
                --n;
            } while (1);
        }
        $::_vadd(history,prediction,residual,0);
        *dst=history;
    }
    $::_break();
}
#elif defined(MIX)
#define MUL { \
    SCALE(0,u); SCALE(1,v); SCALE(2,w); SCALE(3,y); \
}
#define ADD { \
    $::_ctc2(0,0); \
    ACCUM(a,u); ACCUM(b,v); ACCUM(c,w); ACCUM(d,y); \
    $::_vaddc(gain,gain,step,0); \
}
#define SAVE_BUS { \
    dst[0]=a; dst[1]=b; dst[2]=c; dst[3]=d; \
}
global void run() {
    V *src=(V *)320, *dst=(V *)2048;
    V gain=*(V *)272, step=*(V *)288;
    u32 n=*(u32 *)24;
    V x=*src++;
    V a=dst[0], b=dst[1], c=dst[2], d=dst[3];
    V u,v,w,y;
    // Carry the scaled contributions across the branch. The next
    // bus loads can issue during the current saturating adds.
    MUL
    if (n>1) {
        // The write pointer counts blocks up to the penultimate one.
        V *end=dst+4*(n-2);
        do {
            x=*src++;
            ADD
            V e=dst[4], f=dst[5], g=dst[6], h=dst[7];
            SAVE_BUS
            MUL
            a=e; b=f; c=g; d=h;
            if (dst==end) break;
            dst+=4;
        } while (1);
        dst=end+4;
    }
    ADD
    SAVE_BUS
    *(V *)272=gain;
    $::_break();
}
#endif
