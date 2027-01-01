// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Signed Q15 gain, byte count and two work offsets at 128.
// Use both inputs before storing so the two regions may coincide.
typedef i16 V [[ext_vector_type(8)]];
#define MIX(result,old,x) \
    $::_vmulf(result,old,params,9); \
    $::_vmacf(result,x,params,8)

global void run() {
    u16 *cmd=(u16 *)128;
    i32 count=cmd[1];
    V *src=(V *)(1024+cmd[2]), *dst=(V *)(1024+cmd[3]);
    V params=*(V *)128;
    // Reuse the count lane for the weight of the old bus.
    $::_mtc2(32767,params,2);
    if (count) {
        V x=src[0], y=src[1], a=dst[0], b=dst[1];
        MIX(a,a,x);
        MIX(b,b,y);
        count-=32;
        // Store one group while scaling the next.
        if (count>0) do {
            V r=src[2], s=src[3], c=dst[2], d=dst[3];
            dst[0]=a; dst[1]=b;
            MIX(a,c,r);
            MIX(b,d,s);
            src+=2; dst+=2;
            count-=32;
        } while (count>0);
        dst[0]=a; dst[1]=b;
    }
    $::_break();
}
