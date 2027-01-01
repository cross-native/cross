// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// At 128: reset, byte count, input, four bus offsets, padding,
// left and right starting volumes (halfwords). Work starts at 1024.
// The 80-byte state at 160 ends in the two target/rate triples and
// dry/wet. Reset takes those eight halfwords from 240 instead.
typedef i16 V [[ext_vector_type(8)]];
global V parts={8192,16384,24576,-32768,-24576,-16384,-8192,-1};

// VMADH clips the whole part. Adding zero with VMADN gets the
// fraction with the same signed 32-bit saturation.
#define STEP(hi,lo,k) { \
    V t; \
    $::_vmudl(t,lo,p,k+1); \
    $::_vmadm(t,hi,p,k+1); \
    $::_vmadn(t,lo,p,k); \
    $::_vmadh(hi,hi,p,k); \
    $::_vmadn(lo,zero,zero,0); \
}
#define RAMP(hi,lo,k,v) { \
    V start=(V)(i16)cmd[v], delta,t; \
    $::_vmudm(t,start,p,k+1); \
    $::_vmadh(delta,start,p,k); \
    $::_vmadn(lo,zero,zero,0); \
    $::_vsub(delta,delta,start,0); \
    $::_vmudl(t,lo,part,0); \
    $::_vmadm(t,delta,part,0); \
    $::_vmadh(hi,one,start,0); \
    $::_vmadn(lo,zero,zero,0); \
}
// Complementing both operands reverses their signed order for a
// falling envelope. Leave the low halves alone at the target.
#define LIMIT(hi,mask,target) \
    $::_vxor(hi,hi,mask,0); \
    $::_vlt(hi,hi,target,0); \
    $::_vxor(hi,hi,mask,0)
#define ADD(bus,gain) \
    $::_vmulf(bus,bus,unit,0); \
    $::_vmacf(bus,x,gain,0)
#define MIX { \
    V x=*src++, a=*main_l,b=*main_r,c=*aux_l,d=*aux_r; \
    V l,r,u,v; \
    LIMIT(lh,lmask,lt); LIMIT(rh,rmask,rt); \
    $::_vmulf(l,lh,p,14); $::_vmulf(r,rh,p,14); \
    $::_vmulf(u,lh,p,15); $::_vmulf(v,rh,p,15); \
    ADD(a,l); ADD(b,r); ADD(c,u); ADD(d,v); \
    *main_l++=a; *main_r++=b; *aux_l++=c; *aux_r++=d; \
    count-=16; \
}

global void run() {
    u16 *cmd=(u16 *)128;
    i32 count=cmd[1], first=cmd[0];
    V *src=(V *)(1024+cmd[2]);
    V *main_l=(V *)(1024+cmd[3]), *main_r=(V *)(1024+cmd[4]);
    V *aux_l=(V *)(1024+cmd[5]), *aux_r=(V *)(1024+cmd[6]);
    V *state=(V *)160;
    i16 *params=(i16 *)(first ? 240 : 224);
    V p=*(V *)params, zero=(V)0, unit=(V)32767;
    V lmask=(V)(i16)-(params[1]==0), rmask=(V)(i16)-(params[4]==0);
    V lt,rt,lh,ll,rh,rl;
    $::_vxor(lt,lmask,p,8);
    $::_vxor(rt,rmask,p,11);
    $::_ctc2(0,0);
    if (first) {
        V one=(V)1, part=parts;
        RAMP(lh,ll,9,8)
        RAMP(rh,rl,12,9)
        MIX
    } else {
        lh=state[0]; ll=state[1]; rh=state[2]; rl=state[3];
    }
    // Always mix at least one group after the optional ramp.
    do {
        STEP(lh,ll,9)
        STEP(rh,rl,12)
        MIX
    } while (count>0);
    state[0]=lh; state[1]=ll; state[2]=rh; state[3]=rl; state[4]=p;
    $::_break();
}
