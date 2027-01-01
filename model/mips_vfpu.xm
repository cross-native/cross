# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Register transfers and condition branches.

instruction "mfv" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["rt:gpr32", "v:vs"];
    encoding = "01001000011 rt:5 00000000 0 v:7";
    reads = ["vfpu"];
    writes = ["rt"];
    volatile = true;
}

instruction "mfvc" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["rt:gpr32", "v:vcontrol"];
    encoding = "01001000011 rt:5 00000000 1 v:7";
    reads = ["vfpu"];
    writes = ["rt"];
    volatile = true;
    hazard_uses = ["vcc@1 if v=3"];
}

instruction "mtv" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["rt:gpr32", "v:vs"];
    encoding = "01001000111 rt:5 00000000 0 v:7";
    reads = ["rt"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "mtvc" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["rt:gpr32", "v:vcontrol"];
    encoding = "01001000111 rt:5 00000000 1 v:7";
    reads = ["rt"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "vmfvc" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "c:vcontrol"];
    encoding = "1101000001010000 1 c:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    hazard_uses = ["vcc@1 if c=3"];
}

instruction "vmtvc" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["c:vcontrol", "s:vs"];
    encoding = "1101000001010001 0 s:7 1 c:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "bvf" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["cc:uimm3", "target:branch"];
    encoding = "010010 01000 cc:3 00 target:16";
    reads = ["vcc"];
    latency = 4;
    control = "branch";
    condition = "fcc-false";
    delay_slot = true;
}

instruction "bvt" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["cc:uimm3", "target:branch"];
    encoding = "010010 01000 cc:3 01 target:16";
    reads = ["vcc"];
    latency = 4;
    control = "branch";
    condition = "fcc-true";
    delay_slot = true;
}

instruction "bvfl" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["cc:uimm3", "target:branch"];
    encoding = "010010 01000 cc:3 10 target:16";
    reads = ["vcc"];
    latency = 4;
    control = "branch";
    condition = "fcc-false";
    delay_slot = true;
    likely = true;
}

instruction "bvtl" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["cc:uimm3", "target:branch"];
    encoding = "010010 01000 cc:3 11 target:16";
    reads = ["vcc"];
    latency = 4;
    control = "branch";
    condition = "fcc-true";
    delay_slot = true;
    likely = true;
}

# Memory offsets encode words. The low bits select the rest of the register.

instruction "lv.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["v:vs", "addr:vmem32"];
    encoding = "110010 addr.base:5 v[4:0] addr.offset:14 v[6:5]";
    reads = ["memory", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "lv.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["v:vq", "addr:vmem128"];
    encoding = "110110 addr.base:5 v[4:0] addr.offset:14 0 v[5]";
    reads = ["memory", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "lvl.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["v:vq", "addr:vmem"];
    encoding = "110101 addr.base:5 v[4:0] addr.offset:14 0 v[5]";
    reads = ["memory", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "lvr.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["v:vq", "addr:vmem"];
    encoding = "110101 addr.base:5 v[4:0] addr.offset:14 1 v[5]";
    reads = ["memory", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "sv.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["v:vs", "addr:vmem32"];
    encoding = "111010 addr.base:5 v[4:0] addr.offset:14 v[6:5]";
    reads = ["vfpu"];
    writes = ["memory"];
    volatile = true;
}

instruction "sv.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["v:vq", "addr:vmem128"];
    encoding = "111110 addr.base:5 v[4:0] addr.offset:14 0 v[5]";
    reads = ["vfpu"];
    writes = ["memory"];
    volatile = true;
}

instruction "vwb.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["v:vq", "addr:vmem128"];
    encoding = "111110 addr.base:5 v[4:0] addr.offset:14 1 v[5]";
    reads = ["vfpu"];
    writes = ["memory"];
    volatile = true;
}

instruction "svl.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["v:vq", "addr:vmem"];
    encoding = "111101 addr.base:5 v[4:0] addr.offset:14 0 v[5]";
    reads = ["vfpu"];
    writes = ["memory"];
    volatile = true;
}

instruction "svr.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["v:vq", "addr:vmem"];
    encoding = "111101 addr.base:5 v[4:0] addr.offset:14 1 v[5]";
    reads = ["vfpu"];
    writes = ["memory"];
    volatile = true;
}

# Arithmetic on two inputs.

instruction "vadd.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "t:vs"];
    encoding = "011000000 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vadd.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "t:vp"];
    encoding = "011000000 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vadd.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "011000000 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vadd.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vq"];
    encoding = "011000000 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsub.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "t:vs"];
    encoding = "011000001 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsub.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "t:vp"];
    encoding = "011000001 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsub.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "011000001 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsub.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vq"];
    encoding = "011000001 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vdiv.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "t:vs"];
    encoding = "011000111 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 14;
    latency = 17;
}

instruction "vdiv.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "t:vp"];
    encoding = "011000111 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 28;
    latency = 31;
}

instruction "vdiv.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "011000111 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 42;
    latency = 45;
}

instruction "vdiv.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vq"];
    encoding = "011000111 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 56;
    latency = 59;
}

instruction "vmul.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "t:vs"];
    encoding = "011001000 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmul.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "t:vp"];
    encoding = "011001000 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmul.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "011001000 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmul.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vq"];
    encoding = "011001000 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmin.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "t:vs"];
    encoding = "011011010 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmin.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "t:vp"];
    encoding = "011011010 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmin.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "011011010 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmin.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vq"];
    encoding = "011011010 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmax.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "t:vs"];
    encoding = "011011011 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmax.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "t:vp"];
    encoding = "011011011 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmax.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "011011011 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vmax.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vq"];
    encoding = "011011011 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vscmp.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "t:vs"];
    encoding = "011011101 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vscmp.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "t:vp"];
    encoding = "011011101 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vscmp.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "011011101 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vscmp.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vq"];
    encoding = "011011101 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsge.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "t:vs"];
    encoding = "011011110 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsge.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "t:vp"];
    encoding = "011011110 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsge.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "011011110 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsge.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vq"];
    encoding = "011011110 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vslt.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "t:vs"];
    encoding = "011011111 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vslt.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "t:vp"];
    encoding = "011011111 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vslt.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "011011111 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vslt.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vq"];
    encoding = "011011111 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsbn.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "t:vs"];
    encoding = "011000010 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vdot.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vp", "t:vp"];
    encoding = "011001001 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vdot.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vt", "t:vt"];
    encoding = "011001001 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vdot.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vq", "t:vq"];
    encoding = "011001001 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vscl.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "t:vs"];
    encoding = "011001010 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vscl.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vs"];
    encoding = "011001010 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vscl.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vs"];
    encoding = "011001010 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vhdp.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vp", "t:vp"];
    encoding = "011001100 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vhdp.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vt", "t:vt"];
    encoding = "011001100 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vhdp.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vq", "t:vq"];
    encoding = "011001100 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vcrs.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "011001101 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vdet.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vp", "t:vp"];
    encoding = "011001110 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vcrsp.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "t:vt"];
    encoding = "111100101 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vqmul.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "t:vq"];
    encoding = "111100101 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

# Comparison and conditional move.

instruction "vcmp.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["cond:vcond", "s:vs=0", "t:vs=0"];
    encoding = "011011000 t:7 0 s:7 0 000 cond:4";
    reads = ["vfpu"];
    writes = ["vfpu", "vcc"];
    volatile = true;
    latency = 8;
    hazard_writes = ["vcc@3"];
}

instruction "vcmovt.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "cc:uimm3"];
    encoding = "110100101010 0 cc:3 0 s:7 0 d:7";
    reads = ["vcc", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vcmovf.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "cc:uimm3"];
    encoding = "110100101010 1 cc:3 0 s:7 0 d:7";
    reads = ["vcc", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vcmp.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["cond:vcond", "s:vp=0", "t:vp=0"];
    encoding = "011011000 t:7 0 s:7 1 000 cond:4";
    reads = ["vfpu"];
    writes = ["vfpu", "vcc"];
    volatile = true;
    latency = 8;
    hazard_writes = ["vcc@3"];
}

instruction "vcmovt.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "cc:uimm3"];
    encoding = "110100101010 0 cc:3 0 s:7 1 d:7";
    reads = ["vcc", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vcmovf.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "cc:uimm3"];
    encoding = "110100101010 1 cc:3 0 s:7 1 d:7";
    reads = ["vcc", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vcmp.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["cond:vcond", "s:vt=0", "t:vt=0"];
    encoding = "011011000 t:7 1 s:7 0 000 cond:4";
    reads = ["vfpu"];
    writes = ["vfpu", "vcc"];
    volatile = true;
    latency = 8;
    hazard_writes = ["vcc@3"];
}

instruction "vcmovt.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "cc:uimm3"];
    encoding = "110100101010 0 cc:3 1 s:7 0 d:7";
    reads = ["vcc", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vcmovf.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "cc:uimm3"];
    encoding = "110100101010 1 cc:3 1 s:7 0 d:7";
    reads = ["vcc", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vcmp.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["cond:vcond", "s:vq=0", "t:vq=0"];
    encoding = "011011000 t:7 1 s:7 1 000 cond:4";
    reads = ["vfpu"];
    writes = ["vfpu", "vcc"];
    volatile = true;
    latency = 8;
    hazard_writes = ["vcc@3"];
}

instruction "vcmovt.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "cc:uimm3"];
    encoding = "110100101010 0 cc:3 1 s:7 1 d:7";
    reads = ["vcc", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vcmovf.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "cc:uimm3"];
    encoding = "110100101010 1 cc:3 1 s:7 1 d:7";
    reads = ["vcc", "vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

# Unary operations and constants.

instruction "vmov.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000000000 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vmov.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000000000 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vmov.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000000000 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vmov.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000000000 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vabs.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000000001 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vabs.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000000001 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vabs.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000000001 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vabs.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000000001 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vneg.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000000010 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vneg.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000000010 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vneg.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000000010 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vneg.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000000010 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vidt.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp"];
    encoding = "1101000000000011 0 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vidt.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq"];
    encoding = "1101000000000011 1 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vsat0.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000000100 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vsat0.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000000100 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vsat0.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000000100 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vsat0.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000000100 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vsat1.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000000101 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vsat1.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000000101 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vsat1.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000000101 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vsat1.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000000101 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vzero.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs"];
    encoding = "1101000000000110 0 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vzero.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp"];
    encoding = "1101000000000110 0 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vzero.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt"];
    encoding = "1101000000000110 1 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vzero.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq"];
    encoding = "1101000000000110 1 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vone.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs"];
    encoding = "1101000000000111 0 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vone.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp"];
    encoding = "1101000000000111 0 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vone.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt"];
    encoding = "1101000000000111 1 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vone.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq"];
    encoding = "1101000000000111 1 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vrcp.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000010000 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vrcp.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000010000 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vrcp.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000010000 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vrcp.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000010000 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vrsq.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000010001 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vrsq.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000010001 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vrsq.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000010001 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vrsq.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000010001 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vsin.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000010010 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vsin.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000010010 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vsin.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000010010 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vsin.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000010010 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vcos.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000010011 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vcos.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000010011 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vcos.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000010011 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vcos.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000010011 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vexp2.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000010100 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vexp2.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000010100 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vexp2.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000010100 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vexp2.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000010100 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vlog2.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000010101 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vlog2.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000010101 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vlog2.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000010101 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vlog2.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000010101 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vsqrt.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000010110 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vsqrt.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000010110 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vsqrt.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000010110 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vsqrt.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000010110 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vasin.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000010111 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vasin.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000010111 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vasin.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000010111 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vasin.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000010111 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vnrcp.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000011000 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vnrcp.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000011000 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vnrcp.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000011000 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vnrcp.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000011000 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vnsin.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000011010 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vnsin.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000011010 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vnsin.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000011010 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vnsin.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000011010 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vrexp2.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000011100 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vrexp2.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000000011100 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vrexp2.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000000011100 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vrexp2.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000000011100 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vrnds.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["s:vs"];
    encoding = "1101000000100000 00000000 0 s:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "vrndi.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs"];
    encoding = "1101000000100001 0 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 5;
}

instruction "vrndi.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp"];
    encoding = "1101000000100001 0 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 6;
    latency = 8;
}

instruction "vrndi.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt"];
    encoding = "1101000000100001 1 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 9;
    latency = 11;
}

instruction "vrndi.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq"];
    encoding = "1101000000100001 1 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 12;
    latency = 14;
}

instruction "vrndf1.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs"];
    encoding = "1101000000100010 0 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 5;
}

instruction "vrndf1.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp"];
    encoding = "1101000000100010 0 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 6;
    latency = 8;
}

instruction "vrndf1.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt"];
    encoding = "1101000000100010 1 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 9;
    latency = 11;
}

instruction "vrndf1.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq"];
    encoding = "1101000000100010 1 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 12;
    latency = 14;
}

instruction "vrndf2.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs"];
    encoding = "1101000000100011 0 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 5;
}

instruction "vrndf2.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp"];
    encoding = "1101000000100011 0 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 6;
    latency = 8;
}

instruction "vrndf2.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt"];
    encoding = "1101000000100011 1 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 9;
    latency = 11;
}

instruction "vrndf2.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq"];
    encoding = "1101000000100011 1 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 12;
    latency = 14;
}

instruction "vsrt1.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000001000000 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsrt2.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000001000001 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vbfy1.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000001000010 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vbfy1.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000001000010 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vbfy2.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000001000011 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vocp.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000001000100 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vocp.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000001000100 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vocp.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000001000100 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vocp.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000001000100 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsocp.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vs"];
    encoding = "1101000001000101 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsocp.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vp"];
    encoding = "1101000001000101 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vfad.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vp"];
    encoding = "1101000001000110 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vfad.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vt"];
    encoding = "1101000001000110 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vfad.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vq"];
    encoding = "1101000001000110 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vavg.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vp"];
    encoding = "1101000001000111 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vavg.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vt"];
    encoding = "1101000001000111 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vavg.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vq"];
    encoding = "1101000001000111 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 7;
}

instruction "vsrt3.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000001001000 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsrt4.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000001001001 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsgn.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000001001010 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsgn.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp"];
    encoding = "1101000001001010 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsgn.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt"];
    encoding = "1101000001001010 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vsgn.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq"];
    encoding = "1101000001001010 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vcst.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "k:vconstant"];
    encoding = "11010000011 k:5 0 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vcst.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "k:vconstant"];
    encoding = "11010000011 k:5 0 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vcst.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "k:vconstant"];
    encoding = "11010000011 k:5 1 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vcst.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "k:vconstant"];
    encoding = "11010000011 k:5 1 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "viim.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "imm:-32768..32767"];
    encoding = "110111110 d:7 imm:16";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vfim.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "imm:vhalf"];
    encoding = "110111111 d:7 imm:16";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

# Conversions and packing.

instruction "vf2in.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "k:uimm5"];
    encoding = "11010010000 k:5 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2in.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "k:uimm5"];
    encoding = "11010010000 k:5 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2in.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "k:uimm5"];
    encoding = "11010010000 k:5 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2in.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "k:uimm5"];
    encoding = "11010010000 k:5 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2iz.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "k:uimm5"];
    encoding = "11010010001 k:5 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2iz.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "k:uimm5"];
    encoding = "11010010001 k:5 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2iz.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "k:uimm5"];
    encoding = "11010010001 k:5 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2iz.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "k:uimm5"];
    encoding = "11010010001 k:5 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2iu.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "k:uimm5"];
    encoding = "11010010010 k:5 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2iu.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "k:uimm5"];
    encoding = "11010010010 k:5 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2iu.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "k:uimm5"];
    encoding = "11010010010 k:5 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2iu.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "k:uimm5"];
    encoding = "11010010010 k:5 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2id.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "k:uimm5"];
    encoding = "11010010011 k:5 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2id.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "k:uimm5"];
    encoding = "11010010011 k:5 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2id.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "k:uimm5"];
    encoding = "11010010011 k:5 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2id.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "k:uimm5"];
    encoding = "11010010011 k:5 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vi2f.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "k:uimm5"];
    encoding = "11010010100 k:5 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vi2f.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vp", "k:uimm5"];
    encoding = "11010010100 k:5 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vi2f.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vt", "k:uimm5"];
    encoding = "11010010100 k:5 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vi2f.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vq", "k:uimm5"];
    encoding = "11010010100 k:5 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vwbn.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs", "k:uimm8"];
    encoding = "11010011 k:8 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vrot.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vs", "k:vrotation"];
    encoding = "11110011101 k:5 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vrot.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vs", "k:vrotation"];
    encoding = "11110011101 k:5 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vrot.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vs", "k:vrotation"];
    encoding = "11110011101 k:5 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vsbz.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000110110 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vlgb.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vs"];
    encoding = "1101000000110111 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2h.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vp"];
    encoding = "1101000000110010 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vf2h.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vq"];
    encoding = "1101000000110010 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vi2us.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vp"];
    encoding = "1101000000111110 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vi2us.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vq"];
    encoding = "1101000000111110 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vi2s.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vp"];
    encoding = "1101000000111111 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vi2s.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vq"];
    encoding = "1101000000111111 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vh2f.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vs"];
    encoding = "1101000000110011 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vh2f.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vp"];
    encoding = "1101000000110011 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 5;
}

instruction "vus2i.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vs"];
    encoding = "1101000000111010 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vus2i.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vp"];
    encoding = "1101000000111010 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vs2i.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vs"];
    encoding = "1101000000111011 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vs2i.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vp"];
    encoding = "1101000000111011 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vuc2i.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vs"];
    encoding = "1101000000111000 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vuc2ifs.s" {
    architecture = "mips";
    alias = "vuc2i.s";
}

instruction "vc2i.s" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vs"];
    encoding = "1101000000111001 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vi2uc.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vq"];
    encoding = "1101000000111100 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vi2c.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vs", "s:vq"];
    encoding = "1101000000111101 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vt4444.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vq"];
    encoding = "1101000001011001 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vt5551.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vq"];
    encoding = "1101000001011010 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

instruction "vt5650.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vq"];
    encoding = "1101000001011011 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    latency = 3;
}

# Matrix operations. Matrix multiplication transposes its first source.

instruction "vmmul.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmp", "s:vep", "t:vmp"];
    encoding = "111100000 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vmscl.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmp", "s:vmp", "t:vs"];
    encoding = "111100100 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 6;
}

instruction "vmmov.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmp", "s:vmp"];
    encoding = "1111001110000000 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 4;
}

instruction "vmidt.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmp"];
    encoding = "1111001110000011 0 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 4;
}

instruction "vmzero.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmp"];
    encoding = "1111001110000110 0 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 4;
}

instruction "vmone.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmp"];
    encoding = "1111001110000111 0 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 4;
}

instruction "vtfm2.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vmp", "t:vp"];
    encoding = "111100001 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vhtfm2.p" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vp", "s:vmp", "t:vp"];
    encoding = "111100001 t:7 0 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 2;
    latency = 8;
}

instruction "vmmul.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmt", "s:vet", "t:vmt"];
    encoding = "111100000 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 9;
    latency = 15;
}

instruction "vmscl.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmt", "s:vmt", "t:vs"];
    encoding = "111100100 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 7;
}

instruction "vmmov.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmt", "s:vmt"];
    encoding = "1111001110000000 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 5;
}

instruction "vmidt.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmt"];
    encoding = "1111001110000011 1 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 5;
}

instruction "vmzero.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmt"];
    encoding = "1111001110000110 1 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 5;
}

instruction "vmone.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmt"];
    encoding = "1111001110000111 1 0000000 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 5;
}

instruction "vtfm3.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vmt", "t:vt"];
    encoding = "111100010 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vhtfm3.t" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vt", "s:vmt", "t:vt"];
    encoding = "111100010 t:7 0 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 3;
    latency = 9;
}

instruction "vmmul.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmq", "s:veq", "t:vmq"];
    encoding = "111100000 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 16;
    latency = 22;
}

instruction "vmscl.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmq", "s:vmq", "t:vs"];
    encoding = "111100100 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 8;
}

instruction "vmmov.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmq", "s:vmq"];
    encoding = "1111001110000000 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 6;
}

instruction "vmidt.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmq"];
    encoding = "1111001110000011 1 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 6;
}

instruction "vmzero.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmq"];
    encoding = "1111001110000110 1 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 6;
}

instruction "vmone.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vmq"];
    encoding = "1111001110000111 1 0000000 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 6;
}

instruction "vtfm4.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vmq", "t:vq"];
    encoding = "111100011 t:7 1 s:7 1 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

instruction "vhtfm4.q" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["d:vq", "s:vmq", "t:vq"];
    encoding = "111100011 t:7 1 s:7 0 d:7";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
    issue = 4;
    latency = 10;
}

# Prefixes and synchronization.

instruction "vpfxs" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["imm:vpfx"];
    encoding = "11011100 imm:24";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "vpfxt" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["imm:vpfx"];
    encoding = "11011101 imm:24";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "vpfxd" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["imm:vpfxd"];
    encoding = "11011110 imm:24";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "vnop" {
    architecture = "mips";
    features = ["vfpu"];
    operands = [];
    encoding = "1111111111111111 0000000000000000";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "vsync" {
    architecture = "mips";
    features = ["vfpu"];
    operands = ["imm:uimm16=800"];
    encoding = "1111111111111111 imm:16";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
}

instruction "vflush" {
    architecture = "mips";
    features = ["vfpu"];
    operands = [];
    encoding = "1111111111111111 0000010000001101";
    reads = ["vfpu"];
    writes = ["vfpu"];
    volatile = true;
}
