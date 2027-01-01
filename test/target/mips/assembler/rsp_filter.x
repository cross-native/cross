// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Four taps, each rounded to Q15 before two levels of saturating
// addition. The command at 128 holds five unsigned halfwords:
// reset, Q15 pitch, byte count, input and output byte offsets.
// Work starts at 1024. Reserve eight bytes before the input for
// history. The state at 144 holds four samples and a Q16 fraction.
// Rows of four coefficients start at 256, with 64 phases.
//
// Address vectors pass through scratch at 160 and 176. Each LDV
// displacement includes its table base. An input can be unaligned.
typedef i16 V [[ext_vector_type(8)]];
#define READ(i,x,w) { \
    i16 *aa=(i16 *)(i32)buf[i], *bb=(i16 *)(i32)buf[i+8]; \
    i16 *cc=(i16 *)(i32)buf[i+1], *dd=(i16 *)(i32)buf[i+9]; \
    $::_ldv(x,0,aa[0]); $::_ldv(w,0,bb[128]); \
    $::_ldv(x,8,cc[0]); $::_ldv(w,8,dd[128]); \
}
#define PAIR(r) $::_vadd(r,r,r,3)
#define QUAD(r) $::_vadd(r,r,r,6)
#define PUT(i,r) $::_ssv(r,0,dst[i]); $::_ssv(r,8,dst[i+1])

global V indices={0,2,4,6,8,10,12,14};
global void run() {
    u16 *cmd=(u16 *)128;
    i16 *state=(i16 *)144, *buf=(i16 *)160;
    u32 pitch=cmd[1];
    i32 count=cmd[2];
    i32 base=1016+cmd[3];
    i16 *dst=(i16 *)(1024+(i32)cmd[4]);
    V history=*(V *)144, pars;
    if (cmd[0]) history=(V)0;
    $::_sdv(history,0,*(i16 *)base);

    // Capture the next history before the last output can overlap
    // the previous history. Even a zero count produces eight samples.
    V next;
    u16 bytes=count<=16 ? 16 : (u16)((count+15)&~15);
    u32 last=(u16)history[4]+(u32)(u16)pitch*(u32)bytes;
    $::_ldv(next,0,*(i16 *)(base+((last>>15)&4094)));

    // The low and high halves track fractional position and absolute
    // halfword address. VADDC supplies the carry for the next VADD.
    $::_mtc2(pitch,pars,0);
    $::_mtc2(base>>1,pars,2);
    $::_mtc2(pitch<<4,pars,4);
    $::_mtc2(pitch>>12,pars,6);
    $::_mtc2(512,pars,8);
    $::_mtc2(504,pars,10);
    V lo,hi;
    $::_vmudn(lo,indices,pars,8);
    $::_vmudl(hi,indices,pars,8);
    $::_vaddc(lo,lo,history,12);
    $::_vadd(hi,hi,pars,9);
    V addr,row;
    $::_vmudl(row,lo,pars,12);
    $::_vadd(addr,hi,hi,0);
    $::_vand(row,row,pars,13);
    *(V *)160=addr;
    *(V *)176=row;

    // Form the next eight addresses while consuming the previous
    // ones. Selectors 3 and 6 reduce the pairs and then the halves.
    do {
        $::_vaddc(lo,lo,pars,10);
        $::_vadd(hi,hi,pars,11);
        V a,b,c,d,e,f,g,h;
        $::_vmudl(row,lo,pars,12);
        $::_vadd(addr,hi,hi,0);
        $::_vand(row,row,pars,13);
        READ(0,a,b)
        READ(2,c,d)
        READ(4,e,f)
        READ(6,g,h)
        $::_vmulf(a,a,b,0); PAIR(a);
        $::_vmulf(c,c,d,0); PAIR(c);
        QUAD(a);
        $::_vmulf(e,e,f,0);
        QUAD(c);
        *(V *)160=addr;
        *(V *)176=row;
        $::_vmulf(g,g,h,0);
        PAIR(e);
        PAIR(g);
        QUAD(e); QUAD(g);
        PUT(0,a); PUT(2,c); PUT(4,e); PUT(6,g);
        dst+=8;
        count-=16;
    } while(count>0);
    $::_sdv(next,0,state[0]);
    $::_ssv(lo,0,state[4]);
    $::_break();
}
