# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

cpu "rsp" {
    architecture = "mips";
    features = ["mips1", "soft-float", "rsp", "load-interlocks",
                "fpu-transfer-interlocks", "unaligned-access"];
    memory "imem" { size = 4096; holds = ["code"]; }
    memory "dmem" { size = 4096; holds = ["data"]; }
    operand_names = [
        "rspcp0.sp.mem_addr=0", "rspcp0.sp_mem_addr=0",
        "rspcp0.sp.dram_addr=1", "rspcp0.sp_dram_addr=1",
        "rspcp0.sp.rd_len=2", "rspcp0.sp_rd_len=2",
        "rspcp0.sp.wr_len=3", "rspcp0.sp_wr_len=3",
        "rspcp0.sp.status=4", "rspcp0.sp_status=4",
        "rspcp0.sp.dma_full=5", "rspcp0.sp_dma_full=5",
        "rspcp0.sp.dma_busy=6", "rspcp0.sp_dma_busy=6",
        "rspcp0.sp.semaphore=7", "rspcp0.sp_semaphore=7",
        "rspcp0.dpc.start=8", "rspcp0.dpc_start=8",
        "rspcp0.dpc.end=9", "rspcp0.dpc_end=9",
        "rspcp0.dpc.current=10", "rspcp0.dpc_current=10",
        "rspcp0.dpc.status=11", "rspcp0.dpc_status=11",
        "rspcp0.dpc.clock=12", "rspcp0.dpc_clock=12",
        "rspcp0.dpc.bufbusy=13", "rspcp0.dpc_bufbusy=13",
        "rspcp0.dpc.pipebusy=14", "rspcp0.dpc_pipebusy=14",
        "rspcp0.dpc.tmem=15", "rspcp0.dpc_tmem=15",
        "rspflag.vco=0", "rspflag.vcc=1", "rspflag.vce=2"
    ];
    instruction "mfc0" { latency = 3; }
    instruction "mfc2" { latency = 3; }
    instruction "cfc2" { latency = 3; }
    instruction "mtc2" { latency = 4; }
    instruction "vmulf" { latency = 4; }
    instruction "vmulu" { latency = 4; }
    instruction "vrndp" { latency = 4; }
    instruction "vmulq" { latency = 4; }
    instruction "vmudl" { latency = 4; }
    instruction "vmudm" { latency = 4; }
    instruction "vmudn" { latency = 4; }
    instruction "vmudh" { latency = 4; }
    instruction "vmacf" { latency = 4; }
    instruction "vmacu" { latency = 4; }
    instruction "vrndn" { latency = 4; }
    instruction "vmacq" { latency = 4; }
    instruction "vmadl" { latency = 4; }
    instruction "vmadm" { latency = 4; }
    instruction "vmadn" { latency = 4; }
    instruction "vmadh" { latency = 4; }
    instruction "vadd" { latency = 4; }
    instruction "vsub" { latency = 4; }
    instruction "vabs" { latency = 4; }
    instruction "vaddc" { latency = 4; }
    instruction "vsubc" { latency = 4; }
    instruction "vsar" { latency = 4; }
    instruction "vlt" { latency = 4; }
    instruction "veq" { latency = 4; }
    instruction "vne" { latency = 4; }
    instruction "vge" { latency = 4; }
    instruction "vcl" { latency = 4; }
    instruction "vch" { latency = 4; }
    instruction "vcr" { latency = 4; }
    instruction "vmrg" { latency = 4; }
    instruction "vand" { latency = 4; }
    instruction "vnand" { latency = 4; }
    instruction "vor" { latency = 4; }
    instruction "vnor" { latency = 4; }
    instruction "vxor" { latency = 4; }
    instruction "vnxor" { latency = 4; }
    instruction "vrcp" { latency = 4; }
    instruction "vrcpl" { latency = 4; }
    instruction "vrcph" { latency = 4; }
    instruction "vmov" { latency = 4; }
    instruction "vrsq" { latency = 4; }
    instruction "vrsql" { latency = 4; }
    instruction "vrsqh" { latency = 4; }
    instruction "lbv" { latency = 4; }
    instruction "lsv" { latency = 4; }
    instruction "llv" { latency = 4; }
    instruction "ldv" { latency = 4; }
    instruction "lqv" { latency = 4; }
    instruction "lrv" { latency = 4; }
    instruction "lpv" { latency = 4; }
    instruction "luv" { latency = 4; }
    instruction "lhv" { latency = 4; }
    instruction "lfv" { latency = 4; }
    instruction "ltv" { latency = 4; }
}

# Transfers. The vector element here is a byte index.

instruction "mfc0/rsp" {
    architecture = "mips";
    mnemonic = "mfc0";
    features = ["rsp"];
    operands = ["rt:gpr32", "rd:rspcp0"];
    encoding = "010000 00000 rt:5 rd:5 00000000000";
    reads = ["cp0", "memory"];
    writes = ["rt"];
    volatile = true;
}

instruction "mfc2/rsp" {
    architecture = "mips";
    mnemonic = "mfc2";
    features = ["rsp"];
    operands = ["rt:gpr32", "vd:rspv", "e:uimm4"];
    encoding = "010010 00000 rt:5 vd:5 e:4 0000000";
    reads = ["vd"];
    writes = ["rt"];
}

instruction "cfc2/rsp" {
    architecture = "mips";
    mnemonic = "cfc2";
    features = ["rsp"];
    operands = ["rt:gpr32", "rd:rspflag"];
    encoding = "010010 00010 rt:5 rd:5 00000000000";
    reads = ["vco", "vcc", "vce"];
    writes = ["rt"];
}

instruction "mtc0/rsp" {
    architecture = "mips";
    mnemonic = "mtc0";
    features = ["rsp"];
    operands = ["rt:gpr32", "rd:rspcp0"];
    encoding = "010000 00100 rt:5 rd:5 00000000000";
    reads = ["rt", "memory"];
    writes = ["cp0", "memory"];
    volatile = true;
}

instruction "mtc2/rsp" {
    architecture = "mips";
    mnemonic = "mtc2";
    features = ["rsp"];
    operands = ["rt:gpr32", "vd:rspv", "e:uimm4"];
    encoding = "010010 00100 rt:5 vd:5 e:4 0000000";
    reads = ["rt"];
    writes = ["vd"];
    keeps = ["vd"];
}

instruction "ctc2/rsp" {
    architecture = "mips";
    mnemonic = "ctc2";
    features = ["rsp"];
    operands = ["rt:gpr32", "rd:rspflag"];
    encoding = "010010 00110 rt:5 rd:5 00000000000";
    reads = ["rt"];
    writes = ["vco", "vcc", "vce"];
}

# Eight lanes. Only the last source goes through the element selector.

instruction "vmulf/rsp" {
    architecture = "mips";
    mnemonic = "vmulf";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 000000";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmulu/rsp" {
    architecture = "mips";
    mnemonic = "vmulu";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 000001";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vrndp/rsp" {
    architecture = "mips";
    mnemonic = "vrndp";
    features = ["rsp"];
    operands = ["vd:rspv", "shift:uimm5", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 shift:5 vd:5 000010";
    reads = ["vt", "acc-hi", "acc-md", "acc-lo"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmulq/rsp" {
    architecture = "mips";
    mnemonic = "vmulq";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 000011";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmudl/rsp" {
    architecture = "mips";
    mnemonic = "vmudl";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 000100";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmudm/rsp" {
    architecture = "mips";
    mnemonic = "vmudm";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 000101";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmudn/rsp" {
    architecture = "mips";
    mnemonic = "vmudn";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 000110";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmudh/rsp" {
    architecture = "mips";
    mnemonic = "vmudh";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 000111";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmacf/rsp" {
    architecture = "mips";
    mnemonic = "vmacf";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 001000";
    reads = ["vs", "vt", "acc-hi", "acc-md", "acc-lo"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmacu/rsp" {
    architecture = "mips";
    mnemonic = "vmacu";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 001001";
    reads = ["vs", "vt", "acc-hi", "acc-md", "acc-lo"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vrndn/rsp" {
    architecture = "mips";
    mnemonic = "vrndn";
    features = ["rsp"];
    operands = ["vd:rspv", "shift:uimm5", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 shift:5 vd:5 001010";
    reads = ["vt", "acc-hi", "acc-md", "acc-lo"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmacq/rsp" {
    architecture = "mips";
    mnemonic = "vmacq";
    features = ["rsp"];
    operands = ["vd:rspv"];
    encoding = "010010 1 0000 00000 00000 vd:5 001011";
    reads = ["acc-hi", "acc-md"];
    writes = ["vd", "acc-hi", "acc-md"];
}

instruction "vmadl/rsp" {
    architecture = "mips";
    mnemonic = "vmadl";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 001100";
    reads = ["vs", "vt", "acc-hi", "acc-md", "acc-lo"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmadm/rsp" {
    architecture = "mips";
    mnemonic = "vmadm";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 001101";
    reads = ["vs", "vt", "acc-hi", "acc-md", "acc-lo"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmadn/rsp" {
    architecture = "mips";
    mnemonic = "vmadn";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 001110";
    reads = ["vs", "vt", "acc-hi", "acc-md", "acc-lo"];
    writes = ["vd", "acc-hi", "acc-md", "acc-lo"];
}

instruction "vmadh/rsp" {
    architecture = "mips";
    mnemonic = "vmadh";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 001111";
    reads = ["vs", "vt", "acc-hi", "acc-md"];
    writes = ["vd", "acc-hi", "acc-md"];
}

instruction "vadd/rsp" {
    architecture = "mips";
    mnemonic = "vadd";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 010000";
    reads = ["vs", "vt", "vco"];
    writes = ["vd", "acc-lo", "vco"];
}

instruction "vsub/rsp" {
    architecture = "mips";
    mnemonic = "vsub";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 010001";
    reads = ["vs", "vt", "vco"];
    writes = ["vd", "acc-lo", "vco"];
}

instruction "vabs/rsp" {
    architecture = "mips";
    mnemonic = "vabs";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 010011";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo"];
}

instruction "vaddc/rsp" {
    architecture = "mips";
    mnemonic = "vaddc";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 010100";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo", "vco"];
}

instruction "vsubc/rsp" {
    architecture = "mips";
    mnemonic = "vsubc";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 010101";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo", "vco"];
}

instruction "vsar/rsp" {
    architecture = "mips";
    mnemonic = "vsar";
    features = ["rsp"];
    operands = ["vd:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 00000 00000 vd:5 011101";
    reads = ["acc-hi", "acc-md", "acc-lo"];
    writes = ["vd"];
}

instruction "vlt/rsp" {
    architecture = "mips";
    mnemonic = "vlt";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 100000";
    reads = ["vs", "vt", "vco"];
    writes = ["vd", "acc-lo", "vco", "vcc"];
}

instruction "veq/rsp" {
    architecture = "mips";
    mnemonic = "veq";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 100001";
    reads = ["vs", "vt", "vco"];
    writes = ["vd", "acc-lo", "vco", "vcc"];
}

instruction "vne/rsp" {
    architecture = "mips";
    mnemonic = "vne";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 100010";
    reads = ["vs", "vt", "vco"];
    writes = ["vd", "acc-lo", "vco", "vcc"];
}

instruction "vge/rsp" {
    architecture = "mips";
    mnemonic = "vge";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 100011";
    reads = ["vs", "vt", "vco"];
    writes = ["vd", "acc-lo", "vco", "vcc"];
}

instruction "vcl/rsp" {
    architecture = "mips";
    mnemonic = "vcl";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 100100";
    reads = ["vs", "vt", "vco", "vcc", "vce"];
    writes = ["vd", "acc-lo", "vco", "vcc", "vce"];
}

instruction "vch/rsp" {
    architecture = "mips";
    mnemonic = "vch";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 100101";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo", "vco", "vcc", "vce"];
}

instruction "vcr/rsp" {
    architecture = "mips";
    mnemonic = "vcr";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 100110";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo", "vco", "vcc", "vce"];
}

instruction "vmrg/rsp" {
    architecture = "mips";
    mnemonic = "vmrg";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 100111";
    reads = ["vs", "vt", "vcc"];
    writes = ["vd", "acc-lo", "vco"];
}

instruction "vand/rsp" {
    architecture = "mips";
    mnemonic = "vand";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 101000";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo"];
}

instruction "vnand/rsp" {
    architecture = "mips";
    mnemonic = "vnand";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 101001";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo"];
}

instruction "vor/rsp" {
    architecture = "mips";
    mnemonic = "vor";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 101010";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo"];
}

instruction "vnor/rsp" {
    architecture = "mips";
    mnemonic = "vnor";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 101011";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo"];
}

instruction "vxor/rsp" {
    architecture = "mips";
    mnemonic = "vxor";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 101100";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo"];
}

instruction "vnxor/rsp" {
    architecture = "mips";
    mnemonic = "vnxor";
    features = ["rsp"];
    operands = ["vd:rspv", "vs:rspv", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 vs:5 vd:5 101101";
    reads = ["vs", "vt"];
    writes = ["vd", "acc-lo"];
}

instruction "vrcp/rsp" {
    architecture = "mips";
    mnemonic = "vrcp";
    features = ["rsp"];
    operands = ["vd:rspv", "de:uimm3", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 01 de:3 vd:5 110000";
    reads = ["vt"];
    writes = ["vd", "acc-lo", "divider"];
    keeps = ["vd"];
}

instruction "vrcpl/rsp" {
    architecture = "mips";
    mnemonic = "vrcpl";
    features = ["rsp"];
    operands = ["vd:rspv", "de:uimm3", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 01 de:3 vd:5 110001";
    reads = ["vt", "divider"];
    writes = ["vd", "acc-lo", "divider"];
    keeps = ["vd"];
}

instruction "vrcph/rsp" {
    architecture = "mips";
    mnemonic = "vrcph";
    features = ["rsp"];
    operands = ["vd:rspv", "de:uimm3", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 01 de:3 vd:5 110010";
    reads = ["vt", "divider"];
    writes = ["vd", "acc-lo", "divider"];
    keeps = ["vd"];
}

instruction "vmov/rsp" {
    architecture = "mips";
    mnemonic = "vmov";
    features = ["rsp"];
    operands = ["vd:rspv", "de:uimm3", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 01 de:3 vd:5 110011";
    reads = ["vt"];
    writes = ["vd", "acc-lo"];
    keeps = ["vd"];
}

instruction "vrsq/rsp" {
    architecture = "mips";
    mnemonic = "vrsq";
    features = ["rsp"];
    operands = ["vd:rspv", "de:uimm3", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 01 de:3 vd:5 110100";
    reads = ["vt"];
    writes = ["vd", "acc-lo", "divider"];
    keeps = ["vd"];
}

instruction "vrsql/rsp" {
    architecture = "mips";
    mnemonic = "vrsql";
    features = ["rsp"];
    operands = ["vd:rspv", "de:uimm3", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 01 de:3 vd:5 110101";
    reads = ["vt", "divider"];
    writes = ["vd", "acc-lo", "divider"];
    keeps = ["vd"];
}

instruction "vrsqh/rsp" {
    architecture = "mips";
    mnemonic = "vrsqh";
    features = ["rsp"];
    operands = ["vd:rspv", "de:uimm3", "vt:rspv", "e:uimm4"];
    encoding = "010010 1 e:4 vt:5 01 de:3 vd:5 110110";
    reads = ["vt", "divider"];
    writes = ["vd", "acc-lo", "divider"];
    keeps = ["vd"];
}

instruction "vnop/rsp" {
    architecture = "mips";
    mnemonic = "vnop";
    features = ["rsp"];
    encoding = "010010 1 0000 00000 00000 00000 110111";
    volatile = true;
}

instruction "vnull/rsp" {
    architecture = "mips";
    mnemonic = "vnull";
    features = ["rsp"];
    encoding = "010010 1 0000 00000 00000 00000 111111";
    volatile = true;
}

# Signed seven-bit displacements in units of the access scale.

instruction "lbv/rsp" {
    architecture = "mips";
    mnemonic = "lbv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 00000 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
    keeps = ["vt"];
}

instruction "lsv/rsp" {
    architecture = "mips";
    mnemonic = "lsv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 00001 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
    keeps = ["vt"];
}

instruction "llv/rsp" {
    architecture = "mips";
    mnemonic = "llv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 00010 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
    keeps = ["vt"];
}

instruction "ldv/rsp" {
    architecture = "mips";
    mnemonic = "ldv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 00011 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
    keeps = ["vt"];
}

instruction "lqv/rsp" {
    architecture = "mips";
    mnemonic = "lqv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 00100 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
    keeps = ["vt"];
}

instruction "lrv/rsp" {
    architecture = "mips";
    mnemonic = "lrv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 00101 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
    keeps = ["vt"];
}

instruction "lpv/rsp" {
    architecture = "mips";
    mnemonic = "lpv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 00110 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
}

instruction "luv/rsp" {
    architecture = "mips";
    mnemonic = "luv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 00111 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
}

instruction "lhv/rsp" {
    architecture = "mips";
    mnemonic = "lhv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 01000 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
}

instruction "lfv/rsp" {
    architecture = "mips";
    mnemonic = "lfv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 01001 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
    keeps = ["vt"];
}

instruction "ltv/rsp" {
    architecture = "mips";
    mnemonic = "ltv";
    features = ["rsp"];
    operands = ["vt:rspgroup", "e:uimm4", "address:mem_simm7"];
    encoding = "110010 address.base:5 vt:5 01011 e:4 address.offset:7";
    reads = ["memory"];
    writes = ["vt"];
    keeps = ["vt"];
}

instruction "sbv/rsp" {
    architecture = "mips";
    mnemonic = "sbv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 00000 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "ssv/rsp" {
    architecture = "mips";
    mnemonic = "ssv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 00001 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "slv/rsp" {
    architecture = "mips";
    mnemonic = "slv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 00010 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "sdv/rsp" {
    architecture = "mips";
    mnemonic = "sdv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 00011 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "sqv/rsp" {
    architecture = "mips";
    mnemonic = "sqv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 00100 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "srv/rsp" {
    architecture = "mips";
    mnemonic = "srv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 00101 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "spv/rsp" {
    architecture = "mips";
    mnemonic = "spv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 00110 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "suv/rsp" {
    architecture = "mips";
    mnemonic = "suv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 00111 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "shv/rsp" {
    architecture = "mips";
    mnemonic = "shv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 01000 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "sfv/rsp" {
    architecture = "mips";
    mnemonic = "sfv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 01001 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "swv/rsp" {
    architecture = "mips";
    mnemonic = "swv";
    features = ["rsp"];
    operands = ["vt:rspv", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 01010 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}

instruction "stv/rsp" {
    architecture = "mips";
    mnemonic = "stv";
    features = ["rsp"];
    operands = ["vt:rspgroup", "e:uimm4", "address:mem_simm7"];
    encoding = "111010 address.base:5 vt:5 01011 e:4 address.offset:7";
    reads = ["vt"];
    writes = ["memory"];
}
