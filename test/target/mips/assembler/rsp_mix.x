// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Signed Q15 gain, byte count and two work offsets at 128.
// Use both inputs before storing so the two regions may coincide.
typedef i16 V [[ext_vector_type(8)]];
global void run() {
    u16 *cmd=(u16 *)128;
    i32 count=cmd[1];
    V *src=(V *)(1024+cmd[2]), *dst=(V *)(1024+cmd[3]);
    V params=*(V *)128, unit=(V)32767;
    if (count) do {
        V x=src[0], y=src[1], a=dst[0], b=dst[1];
        $::_vmulf(a,a,unit,0);
        $::_vmacf(a,x,params,8);
        $::_vmulf(b,b,unit,0);
        $::_vmacf(b,y,params,8);
        dst[0]=a; dst[1]=b;
        src+=2; dst+=2;
        count-=32;
    } while (count>0);
    $::_break();
}
