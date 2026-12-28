# Thumb, Arm DDI 0406C.d chapters A6, A7, A8 and B9.
# The first halfword comes first. Conditions come from IT except on B.
# Flag-setting narrow arithmetic changes spelling and effects under IT.

# Shifts, add, subtract, move and compare.

instruction "lsls/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsls";
    operands = ["cc:outside", "rd:low", "rm:low", "amount:uimm5"];
    encoding = "00000 amount:5 rm:3 rd:3";
    reads = ["rm", "apsr"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "lsl/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsl";
    operands = ["cc:then", "rd:low", "rm:low", "amount:uimm5"];
    encoding = "00000 amount:5 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "lsrs/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsrs";
    operands = ["cc:outside", "rd:low", "rm:low", "amount:right"];
    encoding = "00001 amount:5 rm:3 rd:3";
    reads = ["rm", "apsr"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "lsr/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsr";
    operands = ["cc:then", "rd:low", "rm:low", "amount:right"];
    encoding = "00001 amount:5 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "asrs/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "asrs";
    operands = ["cc:outside", "rd:low", "rm:low", "amount:right"];
    encoding = "00010 amount:5 rm:3 rd:3";
    reads = ["rm", "apsr"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "asr/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "asr";
    operands = ["cc:then", "rd:low", "rm:low", "amount:right"];
    encoding = "00010 amount:5 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "adds/t16/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adds";
    operands = ["cc:outside", "rd:low", "rn:tied", "imm:uimm8"];
    encoding = "00110 rd:3 imm:8";
    reads = ["rn"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "add/t16/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "add";
    operands = ["cc:then", "rd:low", "rn:tied", "imm:uimm8"];
    encoding = "00110 rd:3 imm:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "adds/t16/imm3" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adds";
    operands = ["cc:outside", "rd:low", "rn:low", "imm:uimm3"];
    encoding = "0001110 imm:3 rn:3 rd:3";
    reads = ["rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "add/t16/imm3" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "add";
    operands = ["cc:then", "rd:low", "rn:low", "imm:uimm3"];
    encoding = "0001110 imm:3 rn:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "adds/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adds";
    operands = ["cc:outside", "rd:low", "rn:low", "rm:low"];
    encoding = "0001100 rm:3 rn:3 rd:3";
    reads = ["rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "add/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "add";
    operands = ["cc:then", "rd:low", "rn:low", "rm:low"];
    encoding = "0001100 rm:3 rn:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "subs/t16/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "subs";
    operands = ["cc:outside", "rd:low", "rn:tied", "imm:uimm8"];
    encoding = "00111 rd:3 imm:8";
    reads = ["rn"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "sub/t16/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sub";
    operands = ["cc:then", "rd:low", "rn:tied", "imm:uimm8"];
    encoding = "00111 rd:3 imm:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "subs/t16/imm3" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "subs";
    operands = ["cc:outside", "rd:low", "rn:low", "imm:uimm3"];
    encoding = "0001111 imm:3 rn:3 rd:3";
    reads = ["rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sub/t16/imm3" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sub";
    operands = ["cc:then", "rd:low", "rn:low", "imm:uimm3"];
    encoding = "0001111 imm:3 rn:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "subs/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "subs";
    operands = ["cc:outside", "rd:low", "rn:low", "rm:low"];
    encoding = "0001101 rm:3 rn:3 rd:3";
    reads = ["rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sub/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sub";
    operands = ["cc:then", "rd:low", "rn:low", "rm:low"];
    encoding = "0001101 rm:3 rn:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "movs/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "movs";
    operands = ["cc:outside", "rd:low", "rm:low"];
    encoding = "0000000000 rm:3 rd:3";
    reads = ["rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "movs/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "movs";
    operands = ["cc:outside", "rd:low", "imm:uimm8"];
    encoding = "00100 rd:3 imm:8";
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "mov/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mov";
    operands = ["cc:then", "rd:low", "imm:uimm8"];
    encoding = "00100 rd:3 imm:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["rd"];
    builtin = false;
}

instruction "cmp/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cmp";
    operands = ["cc:itcond", "rn:low", "imm:uimm8"];
    encoding = "00101 rn:3 imm:8";
    reads = ["apsr", "rn"];
    writes = ["apsr"];
    builtin = false;
}

instruction "ands/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ands";
    operands = ["cc:outside", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0000 rm:3 rd:3";
    reads = ["rn", "rm"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "and/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "and";
    operands = ["cc:then", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0000 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "eors/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "eors";
    operands = ["cc:outside", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0001 rm:3 rd:3";
    reads = ["rn", "rm"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "eor/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "eor";
    operands = ["cc:then", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0001 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "lsls/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsls";
    operands = ["cc:outside", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0010 rm:3 rd:3";
    reads = ["rn", "rm", "apsr"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "lsl/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsl";
    operands = ["cc:then", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0010 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "lsrs/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsrs";
    operands = ["cc:outside", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0011 rm:3 rd:3";
    reads = ["rn", "rm", "apsr"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "lsr/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsr";
    operands = ["cc:then", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0011 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "asrs/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "asrs";
    operands = ["cc:outside", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0100 rm:3 rd:3";
    reads = ["rn", "rm", "apsr"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "asr/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "asr";
    operands = ["cc:then", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0100 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "adcs/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adcs";
    operands = ["cc:outside", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0101 rm:3 rd:3";
    reads = ["rn", "rm", "apsr"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "adc/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adc";
    operands = ["cc:then", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0101 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "sbcs/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sbcs";
    operands = ["cc:outside", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0110 rm:3 rd:3";
    reads = ["rn", "rm", "apsr"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "sbc/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sbc";
    operands = ["cc:then", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0110 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "rors/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rors";
    operands = ["cc:outside", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0111 rm:3 rd:3";
    reads = ["rn", "rm", "apsr"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "ror/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ror";
    operands = ["cc:then", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 0111 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "tst/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "tst";
    operands = ["cc:itcond", "rn:low", "rm:low"];
    encoding = "010000 1000 rm:3 rn:3";
    reads = ["apsr", "rn", "rm"];
    writes = ["apsr"];
    builtin = false;
}

instruction "rsbs/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rsbs";
    operands = ["cc:outside", "rd:low", "rm:low", "imm:zero"];
    encoding = "010000 1001 rm:3 rd:3";
    reads = ["rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "rsb/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rsb";
    operands = ["cc:then", "rd:low", "rm:low", "imm:zero"];
    encoding = "010000 1001 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "cmp/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cmp";
    operands = ["cc:itcond", "rn:low", "rm:low"];
    encoding = "010000 1010 rm:3 rn:3";
    reads = ["apsr", "rn", "rm"];
    writes = ["apsr"];
    builtin = false;
}

instruction "cmn/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cmn";
    operands = ["cc:itcond", "rn:low", "rm:low"];
    encoding = "010000 1011 rm:3 rn:3";
    reads = ["apsr", "rn", "rm"];
    writes = ["apsr"];
    builtin = false;
}

instruction "orrs/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "orrs";
    operands = ["cc:outside", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 1100 rm:3 rd:3";
    reads = ["rn", "rm"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "orr/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "orr";
    operands = ["cc:then", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 1100 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "muls/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "muls";
    operands = ["cc:outside", "rd:low", "rm:low", "rn:tied"];
    encoding = "010000 1101 rm:3 rd:3";
    reads = ["rn", "rm"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "mul/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mul";
    operands = ["cc:then", "rd:low", "rm:low", "rn:tied"];
    encoding = "010000 1101 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "bics/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bics";
    operands = ["cc:outside", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 1110 rm:3 rd:3";
    reads = ["rn", "rm"];
    writes = ["rd", "apsr"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "bic/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bic";
    operands = ["cc:then", "rd:low", "rn:tied", "rm:low"];
    encoding = "010000 1110 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "mvns/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mvns";
    operands = ["cc:outside", "rd:low", "rm:low"];
    encoding = "010000 1111 rm:3 rd:3";
    reads = ["rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "mvn/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mvn";
    operands = ["cc:then", "rd:low", "rm:low"];
    encoding = "010000 1111 rm:3 rd:3";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "add/t16/high" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "add";
    operands = ["cc:itcond", "rd:gpr", "rn:tied", "rm:gpr"];
    encoding = "01000100 rd[3] rm:4 rd[2:0]";
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    constraints = ["rd-rn == 0"];
    builtin = false;
}

instruction "cmp/t16/high" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cmp";
    operands = ["cc:itcond", "rn:gpr", "rm:gpr"];
    encoding = "01000101 rn[3] rm:4 rn[2:0]";
    reads = ["apsr", "rn", "rm"];
    writes = ["apsr"];
    constraints = ["rn < 15", "rm < 15"];
    builtin = false;
}

instruction "mov/t16/high" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mov";
    operands = ["cc:itcond", "rd:gpr", "rm:gpr"];
    encoding = "01000110 rd[3] rm:4 rd[2:0]";
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "bx/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bx";
    operands = ["cc:itcond", "rm:gpr"];
    encoding = "010001110 rm:4 000";
    reads = ["apsr", "rm"];
    writes = ["r15"];
    builtin = false;
}

instruction "blx/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "blx";
    operands = ["cc:itcond", "rm:gpr"];
    encoding = "010001111 rm:4 000";
    features = ["v5t"];
    reads = ["apsr", "rm"];
    writes = ["r14", "r15"];
    constraints = ["rm < 15"];
    builtin = false;
}

# Narrow transfers and stack operations.

instruction "ldr/t16/literal" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldr";
    operands = ["cc:itcond", "rt:low", "mem:pclit"];
    encoding = "01001 rt:3 mem.offset:8";
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "str/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "str";
    operands = ["cc:itcond", "rt:low", "mem:lowreg"];
    encoding = "0101 000 mem.offset:3 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "strh/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strh";
    operands = ["cc:itcond", "rt:low", "mem:lowreg"];
    encoding = "0101 001 mem.offset:3 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "strb/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strb";
    operands = ["cc:itcond", "rt:low", "mem:lowreg"];
    encoding = "0101 010 mem.offset:3 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "ldrsb/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsb";
    operands = ["cc:itcond", "rt:low", "mem:lowreg"];
    encoding = "0101 011 mem.offset:3 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldr/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldr";
    operands = ["cc:itcond", "rt:low", "mem:lowreg"];
    encoding = "0101 100 mem.offset:3 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrh/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrh";
    operands = ["cc:itcond", "rt:low", "mem:lowreg"];
    encoding = "0101 101 mem.offset:3 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrb/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrb";
    operands = ["cc:itcond", "rt:low", "mem:lowreg"];
    encoding = "0101 110 mem.offset:3 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrsh/t16/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsh";
    operands = ["cc:itcond", "rt:low", "mem:lowreg"];
    encoding = "0101 111 mem.offset:3 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "str/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "str";
    operands = ["cc:itcond", "rt:low", "mem:lowaddr"];
    encoding = "01100 mem.offset:5 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "ldr/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldr";
    operands = ["cc:itcond", "rt:low", "mem:lowaddr"];
    encoding = "01101 mem.offset:5 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "strb/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strb";
    operands = ["cc:itcond", "rt:low", "mem:lowaddr"];
    encoding = "01110 mem.offset:5 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "ldrb/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrb";
    operands = ["cc:itcond", "rt:low", "mem:lowaddr"];
    encoding = "01111 mem.offset:5 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "strh/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strh";
    operands = ["cc:itcond", "rt:low", "mem:lowaddr"];
    encoding = "10000 mem.offset:5 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "ldrh/t16/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrh";
    operands = ["cc:itcond", "rt:low", "mem:lowaddr"];
    encoding = "10001 mem.offset:5 mem.base:3 rt:3";
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "str/t16/sp" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "str";
    operands = ["cc:itcond", "rt:low", "mem:stack"];
    encoding = "10010 rt:3 mem.offset:8";
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "stmia/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "stmia";
    operands = ["cc:itcond", "rn:lowbase", "regs:lowlist"];
    encoding = "11000 rn.base:3 regs:8";
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "push/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "push";
    operands = ["cc:itcond", "regs:stacklist"];
    encoding = "1011010 regs:9";
    reads = ["apsr", "r13", "registers"];
    writes = ["r13", "memory"];
    builtin = false;
}

instruction "add/t16/sp" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "add";
    operands = ["cc:itcond", "rd:sp", "rn:sp", "imm:words7"];
    encoding = "101100000 imm:7";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "ldr/t16/sp" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldr";
    operands = ["cc:itcond", "rt:low", "mem:stack"];
    encoding = "10011 rt:3 mem.offset:8";
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldmia/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldmia";
    operands = ["cc:itcond", "rn:lowbase", "regs:lowlist"];
    encoding = "11001 rn.base:3 regs:8";
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "pop/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pop";
    operands = ["cc:itcond", "regs:stacklist"];
    encoding = "1011110 regs:9";
    reads = ["apsr", "r13", "memory"];
    writes = ["r13", "registers"];
    builtin = false;
}

instruction "sub/t16/sp" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sub";
    operands = ["cc:itcond", "rd:sp", "rn:sp", "imm:words7"];
    encoding = "101100001 imm:7";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "add/t16/from-sp" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "add";
    operands = ["cc:itcond", "rd:low", "rn:sp", "imm:words8"];
    encoding = "10101 rd:3 imm:8";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "adr/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adr";
    operands = ["cc:itcond", "rd:low", "dest:adr8"];
    encoding = "10100 rd:3 dest:8";
    reads = ["apsr", "r15"];
    writes = ["rd"];
    builtin = false;
}

instruction "sxth/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sxth";
    operands = ["cc:itcond", "rd:low", "rm:low"];
    encoding = "10110010 00 rm:3 rd:3";
    features = ["v6", "v6-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sxtb/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sxtb";
    operands = ["cc:itcond", "rd:low", "rm:low"];
    encoding = "10110010 01 rm:3 rd:3";
    features = ["v6", "v6-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uxth/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uxth";
    operands = ["cc:itcond", "rd:low", "rm:low"];
    encoding = "10110010 10 rm:3 rd:3";
    features = ["v6", "v6-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uxtb/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uxtb";
    operands = ["cc:itcond", "rd:low", "rm:low"];
    encoding = "10110010 11 rm:3 rd:3";
    features = ["v6", "v6-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "rev/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rev";
    operands = ["cc:itcond", "rd:low", "rm:low"];
    encoding = "10111010 00 rm:3 rd:3";
    features = ["v6", "v6-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "rev16/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rev16";
    operands = ["cc:itcond", "rd:low", "rm:low"];
    encoding = "10111010 01 rm:3 rd:3";
    features = ["v6", "v6-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "revsh/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "revsh";
    operands = ["cc:itcond", "rd:low", "rm:low"];
    encoding = "10111010 11 rm:3 rd:3";
    features = ["v6", "v6-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

# Control flow, hints and system instructions.

instruction "it/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "it";
    operands = ["cc:outside", "block:itstate"];
    encoding = "10111111 block:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["itstate"];
    builtin = false;
}

instruction "nop/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "nop";
    operands = ["cc:itcond"];
    encoding = "10111111 0000 0000";
    features = ["v6t2", "v6-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "yield/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "yield";
    operands = ["cc:itcond"];
    encoding = "10111111 0001 0000";
    features = ["v7-a", "v6-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "wfe/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "wfe";
    operands = ["cc:itcond"];
    encoding = "10111111 0010 0000";
    features = ["v7-a", "v6-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "wfi/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "wfi";
    operands = ["cc:itcond"];
    encoding = "10111111 0011 0000";
    features = ["v7-a", "v6-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "sev/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sev";
    operands = ["cc:itcond"];
    encoding = "10111111 0100 0000";
    features = ["v7-a", "v6-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "cpsie/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cpsie";
    operands = ["cc:outside", "flags:interrupts"];
    encoding = "1011011001100 flags:3";
    features = ["v6", "v6-m"];
    writes = ["status"];
    builtin = false;
}

instruction "cpsid/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cpsid";
    operands = ["cc:outside", "flags:interrupts"];
    encoding = "1011011001110 flags:3";
    features = ["v6", "v6-m"];
    writes = ["status"];
    builtin = false;
}

instruction "setend/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "setend";
    operands = ["cc:outside", "order:endian"];
    encoding = "101101100101 order:1 000";
    features = ["v6"];
    excludes = ["v6-m"];
    writes = ["status"];
    builtin = false;
}

instruction "bkpt/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bkpt";
    operands = ["cc:al", "imm:uimm8"];
    encoding = "10111110 imm:8";
    features = ["v5t"];
    writes = ["trap"];
    builtin = false;
}

instruction "udf/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "udf";
    operands = ["cc:itcond", "imm:uimm8"];
    encoding = "11011110 imm:8";
    reads = ["apsr"];
    writes = ["trap"];
    builtin = false;
}

instruction "svc/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "svc";
    operands = ["cc:itcond", "imm:uimm8"];
    encoding = "11011111 imm:8";
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "cbz/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cbz";
    operands = ["cc:outside", "rn:low", "dest:cb"];
    encoding = "1011 0 0 dest[5] 1 dest[4:0] rn:3";
    features = ["v6t2", "v7-m"];
    reads = ["rn"];
    writes = ["r15"];
    builtin = false;
}

instruction "cbnz/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cbnz";
    operands = ["cc:outside", "rn:low", "dest:cb"];
    encoding = "1011 1 0 dest[5] 1 dest[4:0] rn:3";
    features = ["v6t2", "v7-m"];
    reads = ["rn"];
    writes = ["r15"];
    builtin = false;
}

instruction "b/t16/cond" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "b";
    operands = ["cc:bcond", "dest:jump8"];
    encoding = "1101 cc:4 dest:8";
    reads = ["apsr"];
    writes = ["r15"];
    builtin = false;
}

instruction "b/t16" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "b";
    operands = ["cc:itcond", "dest:jump11"];
    encoding = "11100 dest:11";
    reads = ["apsr"];
    writes = ["r15"];
    builtin = false;
}

instruction "b/t32/cond" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "b";
    operands = ["cc:bcond", "dest:jump19"];
    encoding = "11110 dest[19] cc:4 dest[16:11] 10 dest[17] 0 dest[18] dest[10:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["r15"];
    builtin = false;
}

instruction "b/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "b";
    operands = ["cc:itcond", "dest:jump24"];
    encoding = "11110 dest[23] dest[20:11] 10 dest[22] 1 dest[21] dest[10:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["r15"];
    builtin = false;
}

instruction "bl/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bl";
    operands = ["cc:itcond", "dest:jump24"];
    encoding = "11110 dest[23] dest[20:11] 11 dest[22] 1 dest[21] dest[10:0]";
    reads = ["apsr"];
    writes = ["r15", "r14"];
    builtin = false;
}

instruction "blx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "blx";
    operands = ["cc:itcond", "dest:jump24"];
    encoding = "11110 dest[23] dest[20:11] 11 dest[22] 0 dest[21] dest[10:0]";
    features = ["v5t"];
    excludes = ["v6-m"];
    reads = ["apsr"];
    writes = ["r15", "r14"];
    builtin = false;
}

instruction "tbb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "tbb";
    operands = ["cc:itcond", "mem:table"];
    encoding = "111010001101 mem.base:4 111100000000 mem.offset:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["r15"];
    builtin = false;
}

instruction "tbh/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "tbh";
    operands = ["cc:itcond", "mem:table"];
    encoding = "111010001101 mem.base:4 111100000001 mem.offset:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["r15"];
    builtin = false;
}

# Data processing with modified immediate or shifted register.

instruction "and/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "and";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0000 0 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "and/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "and";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0000 0 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "ands/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ands";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0000 1 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "ands/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ands";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0000 1 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "tst/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "tst";
    operands = ["cc:itcond", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0000 1 rn:4 0 imm[10:8] 1111 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["apsr"];
    builtin = false;
}

instruction "tst/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "tst";
    operands = ["cc:itcond", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0000 1 rn:4 0 sh[6:4] 1111 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["apsr"];
    builtin = false;
}

instruction "bic/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bic";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0001 0 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "bic/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bic";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0001 0 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "bics/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bics";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0001 1 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "bics/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bics";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0001 1 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "orr/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "orr";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0010 0 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "orr/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "orr";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0010 0 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "orrs/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "orrs";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0010 1 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "orrs/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "orrs";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0010 1 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "mov/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mov";
    operands = ["cc:itcond", "rd:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0010 0 1111 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["rd"];
    builtin = false;
}

instruction "mov/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mov";
    operands = ["cc:itcond", "rd:core_sp", "rm:core_sp", "sh:tshift=0"];
    encoding = "1110101 0010 0 1111 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "movs/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "movs";
    operands = ["cc:itcond", "rd:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0010 1 1111 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "movs/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "movs";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0010 1 1111 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "orn/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "orn";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0011 0 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "orn/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "orn";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0011 0 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "orns/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "orns";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0011 1 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "orns/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "orns";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0011 1 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "mvn/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mvn";
    operands = ["cc:itcond", "rd:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0011 0 1111 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["rd"];
    builtin = false;
}

instruction "mvn/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mvn";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0011 0 1111 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "mvns/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mvns";
    operands = ["cc:itcond", "rd:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0011 1 1111 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "mvns/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mvns";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0011 1 1111 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "eor/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "eor";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0100 0 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "eor/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "eor";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0100 0 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "eors/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "eors";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0100 1 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "eors/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "eors";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0100 1 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "teq/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "teq";
    operands = ["cc:itcond", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 0100 1 rn:4 0 imm[10:8] 1111 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["apsr"];
    builtin = false;
}

instruction "teq/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "teq";
    operands = ["cc:itcond", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 0100 1 rn:4 0 sh[6:4] 1111 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["apsr"];
    builtin = false;
}

instruction "add/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "add";
    operands = ["cc:itcond", "rd:core_sp", "rn:core_sp", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1000 0 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "add/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "add";
    operands = ["cc:itcond", "rd:core_sp", "rn:core_sp", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1000 0 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "adds/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adds";
    operands = ["cc:itcond", "rd:core_sp", "rn:core_sp", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1000 1 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "adds/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adds";
    operands = ["cc:itcond", "rd:core_sp", "rn:core_sp", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1000 1 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "cmn/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cmn";
    operands = ["cc:itcond", "rn:core_sp", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1000 1 rn:4 0 imm[10:8] 1111 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["apsr"];
    builtin = false;
}

instruction "cmn/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cmn";
    operands = ["cc:itcond", "rn:core_sp", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1000 1 rn:4 0 sh[6:4] 1111 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["apsr"];
    builtin = false;
}

instruction "adc/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adc";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1010 0 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "adc/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adc";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1010 0 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "adcs/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adcs";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1010 1 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "adcs/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adcs";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1010 1 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sbc/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sbc";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1011 0 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "sbc/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sbc";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1011 0 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sbcs/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sbcs";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1011 1 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sbcs/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sbcs";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1011 1 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sub/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sub";
    operands = ["cc:itcond", "rd:core_sp", "rn:core_sp", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1101 0 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "sub/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sub";
    operands = ["cc:itcond", "rd:core_sp", "rn:core_sp", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1101 0 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "subs/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "subs";
    operands = ["cc:itcond", "rd:core_sp", "rn:core_sp", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1101 1 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "subs/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "subs";
    operands = ["cc:itcond", "rd:core_sp", "rn:core_sp", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1101 1 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "cmp/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cmp";
    operands = ["cc:itcond", "rn:core_sp", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1101 1 rn:4 0 imm[10:8] 1111 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["apsr"];
    builtin = false;
}

instruction "cmp/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cmp";
    operands = ["cc:itcond", "rn:core_sp", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1101 1 rn:4 0 sh[6:4] 1111 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["apsr"];
    builtin = false;
}

instruction "rsb/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rsb";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1110 0 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "rsb/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rsb";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1110 0 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "rsbs/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rsbs";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "imm:tmodified"];
    encoding = "11110 imm[11] 0 1110 1 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "rsbs/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rsbs";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:tshift=0"];
    encoding = "1110101 1110 1 rn:4 0 sh[6:4] rd:4 sh[3:0] rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "addw/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "addw";
    operands = ["cc:itcond", "rd:core_sp", "rn:gpr", "imm:uimm12"];
    encoding = "11110 imm[11] 100000 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "movw/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "movw";
    operands = ["cc:itcond", "rd:treg", "imm:half"];
    encoding = "11110 imm[11] 100100 imm[15:12] 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["rd"];
    builtin = false;
}

instruction "subw/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "subw";
    operands = ["cc:itcond", "rd:core_sp", "rn:gpr", "imm:uimm12"];
    encoding = "11110 imm[11] 101010 rn:4 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "movt/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "movt";
    operands = ["cc:itcond", "rd:treg", "imm:half"];
    encoding = "11110 imm[11] 101100 imm[15:12] 0 imm[10:8] rd:4 imm[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "adr/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "adr";
    operands = ["cc:itcond", "rd:treg", "dest:adr12"];
    encoding = "11110 dest[11] 100000 1111 0 dest[10:8] rd:4 dest[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "r15"];
    writes = ["rd"];
    builtin = false;
}

instruction "lsl/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsl";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "11111010 0000 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "lsl/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsl";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "amount:uimm5"];
    encoding = "111010100100 1111 0 amount[4:2] rd:4 amount[1:0] 00 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "lsls/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsls";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "11111010 0001 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "lsls/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsls";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "amount:uimm5"];
    encoding = "111010100101 1111 0 amount[4:2] rd:4 amount[1:0] 00 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "lsr/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsr";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "11111010 0010 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "lsr/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsr";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "amount:right"];
    encoding = "111010100100 1111 0 amount[4:2] rd:4 amount[1:0] 01 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "lsrs/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsrs";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "11111010 0011 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "lsrs/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "lsrs";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "amount:right"];
    encoding = "111010100101 1111 0 amount[4:2] rd:4 amount[1:0] 01 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "asr/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "asr";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "11111010 0100 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "asr/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "asr";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "amount:right"];
    encoding = "111010100100 1111 0 amount[4:2] rd:4 amount[1:0] 10 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "asrs/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "asrs";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "11111010 0101 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "asrs/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "asrs";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "amount:right"];
    encoding = "111010100101 1111 0 amount[4:2] rd:4 amount[1:0] 10 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "ror/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ror";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "11111010 0110 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "ror/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ror";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "amount:uimm5"];
    encoding = "111010100100 1111 0 amount[4:2] rd:4 amount[1:0] 11 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    constraints = ["amount != 0"];
    builtin = false;
}

instruction "rrx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rrx";
    operands = ["cc:itcond", "rd:treg", "rm:treg"];
    encoding = "111010100100 1111 0000 rd:4 0011 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "rors/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rors";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "11111010 0111 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "rors/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rors";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "amount:uimm5"];
    encoding = "111010100101 1111 0 amount[4:2] rd:4 amount[1:0] 11 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd", "apsr"];
    constraints = ["amount != 0"];
    builtin = false;
}

instruction "rrxs/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rrxs";
    operands = ["cc:itcond", "rd:treg", "rm:treg"];
    encoding = "111010100101 1111 0000 rd:4 0011 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "pkhbt/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pkhbt";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:lsl=0"];
    encoding = "111010101100 rn:4 0 sh[4:2] rd:4 sh[1:0] 00 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "ssat/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ssat";
    operands = ["cc:itcond", "rd:treg", "imm:uimm5", "rn:treg", "sh:satshift=0"];
    encoding = "11110011 00 sh[0] 0 rn:4 0 sh[5:3] rd:4 sh[2:1] 0 imm:5";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "ssat16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ssat16";
    operands = ["cc:itcond", "rd:treg", "imm:uimm4", "rn:treg"];
    encoding = "11110011 0010 rn:4 0000 rd:4 0000 imm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "pkhtb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pkhtb";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "sh:asr"];
    encoding = "111010101100 rn:4 0 sh[4:2] rd:4 sh[1:0] 10 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "usat/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "usat";
    operands = ["cc:itcond", "rd:treg", "imm:uimm5", "rn:treg", "sh:satshift=0"];
    encoding = "11110011 10 sh[0] 0 rn:4 0 sh[5:3] rd:4 sh[2:1] 0 imm:5";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "usat16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "usat16";
    operands = ["cc:itcond", "rd:treg", "imm:uimm4", "rn:treg"];
    encoding = "11110011 1010 rn:4 0000 rd:4 0000 imm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sbfx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sbfx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "lsb:uimm5", "width:uimm5"];
    encoding = "11110011 0100 rn:4 0 lsb[4:2] rd:4 lsb[1:0] 0 width:5";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "ubfx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ubfx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "lsb:uimm5", "width:uimm5"];
    encoding = "11110011 1100 rn:4 0 lsb[4:2] rd:4 lsb[1:0] 0 width:5";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "bfi/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bfi";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "lsb:uimm5", "width:uimm5"];
    encoding = "11110011 0110 rn:4 0 lsb[4:2] rd:4 lsb[1:0] 0 width:5";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rd", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "bfc/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bfc";
    operands = ["cc:itcond", "rd:treg", "lsb:uimm5", "width:uimm5"];
    encoding = "11110011 0110 1111 0 lsb[4:2] rd:4 lsb[1:0] 0 width:5";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rd"];
    writes = ["rd"];
    builtin = false;
}

# Extension, parallel arithmetic and bit operations.

instruction "sxth/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sxth";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0000 1111 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sxtah/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sxtah";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0000 rn:4 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uxth/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uxth";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0001 1111 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uxtah/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uxtah";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0001 rn:4 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sxtb16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sxtb16";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0010 1111 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sxtab16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sxtab16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0010 rn:4 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uxtb16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uxtb16";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0011 1111 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uxtab16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uxtab16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0011 rn:4 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sxtb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sxtb";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0100 1111 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sxtab/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sxtab";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0100 rn:4 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uxtb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uxtb";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0101 1111 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uxtab/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uxtab";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "rot:rotation=0"];
    encoding = "11111010 0101 rn:4 1111 rd:4 10 rot:2 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sadd8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sadd8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 000 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qadd8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "qadd8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 000 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shadd8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "shadd8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 000 rn:4 1111 rd:4 0010 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uadd8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uadd8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 000 rn:4 1111 rd:4 0100 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "uqadd8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uqadd8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 000 rn:4 1111 rd:4 0101 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhadd8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uhadd8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 000 rn:4 1111 rd:4 0110 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sadd16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sadd16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 001 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qadd16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "qadd16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 001 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shadd16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "shadd16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 001 rn:4 1111 rd:4 0010 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uadd16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uadd16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 001 rn:4 1111 rd:4 0100 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "uqadd16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uqadd16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 001 rn:4 1111 rd:4 0101 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhadd16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uhadd16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 001 rn:4 1111 rd:4 0110 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sasx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sasx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 010 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qasx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "qasx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 010 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shasx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "shasx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 010 rn:4 1111 rd:4 0010 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uasx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uasx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 010 rn:4 1111 rd:4 0100 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "uqasx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uqasx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 010 rn:4 1111 rd:4 0101 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhasx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uhasx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 010 rn:4 1111 rd:4 0110 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "ssub8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ssub8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 100 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qsub8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "qsub8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 100 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shsub8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "shsub8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 100 rn:4 1111 rd:4 0010 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "usub8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "usub8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 100 rn:4 1111 rd:4 0100 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "uqsub8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uqsub8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 100 rn:4 1111 rd:4 0101 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhsub8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uhsub8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 100 rn:4 1111 rd:4 0110 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "ssub16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ssub16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 101 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qsub16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "qsub16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 101 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shsub16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "shsub16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 101 rn:4 1111 rd:4 0010 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "usub16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "usub16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 101 rn:4 1111 rd:4 0100 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "uqsub16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uqsub16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 101 rn:4 1111 rd:4 0101 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhsub16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uhsub16";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 101 rn:4 1111 rd:4 0110 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "ssax/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ssax";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 110 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qsax/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "qsax";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 110 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shsax/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "shsax";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 110 rn:4 1111 rd:4 0010 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "usax/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "usax";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 110 rn:4 1111 rd:4 0100 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "uqsax/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uqsax";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 110 rn:4 1111 rd:4 0101 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhsax/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "uhsax";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101 110 rn:4 1111 rd:4 0110 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "qadd/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "qadd";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "rn:treg"];
    encoding = "111110101000 rn:4 1111 rd:4 1000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rm", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qdadd/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "qdadd";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "rn:treg"];
    encoding = "111110101000 rn:4 1111 rd:4 1001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rm", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qsub/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "qsub";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "rn:treg"];
    encoding = "111110101000 rn:4 1111 rd:4 1010 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rm", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qdsub/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "qdsub";
    operands = ["cc:itcond", "rd:treg", "rm:treg", "rn:treg"];
    encoding = "111110101000 rn:4 1111 rd:4 1011 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rm", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "rev/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rev";
    operands = ["cc:itcond", "rd:treg", "rm:treg"];
    encoding = "111110101001 rm:4 1111 rd:4 1000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "rev16/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rev16";
    operands = ["cc:itcond", "rd:treg", "rm:treg"];
    encoding = "111110101001 rm:4 1111 rd:4 1001 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "rbit/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rbit";
    operands = ["cc:itcond", "rd:treg", "rm:treg"];
    encoding = "111110101001 rm:4 1111 rd:4 1010 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "revsh/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "revsh";
    operands = ["cc:itcond", "rd:treg", "rm:treg"];
    encoding = "111110101001 rm:4 1111 rd:4 1011 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "clz/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "clz";
    operands = ["cc:itcond", "rd:treg", "rm:treg"];
    encoding = "111110101011 rm:4 1111 rd:4 1000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sel/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sel";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110101010 rn:4 1111 rd:4 1000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

# Multiply, accumulate, absolute difference and divide.

instruction "mul/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mul";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 000 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "mla/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mla";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 000 rn:4 ra:4 rd:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "mls/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mls";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 000 rn:4 ra:4 rd:4 0001 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "smulbb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smulbb";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 001 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smulbt/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smulbt";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 001 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smultb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smultb";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 001 rn:4 1111 rd:4 0010 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smultt/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smultt";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 001 rn:4 1111 rd:4 0011 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smlabb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlabb";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 001 rn:4 ra:4 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlabt/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlabt";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 001 rn:4 ra:4 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlatb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlatb";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 001 rn:4 ra:4 rd:4 0010 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlatt/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlatt";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 001 rn:4 ra:4 rd:4 0011 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smuad/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smuad";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 010 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smuadx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smuadx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 010 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlad/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlad";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 010 rn:4 ra:4 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smladx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smladx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 010 rn:4 ra:4 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smulwb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smulwb";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 011 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smulwt/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smulwt";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 011 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smlawb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlawb";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 011 rn:4 ra:4 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlawt/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlawt";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 011 rn:4 ra:4 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smusd/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smusd";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 100 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smusdx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smusdx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 100 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smlsd/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlsd";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 100 rn:4 ra:4 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlsdx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlsdx";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 100 rn:4 ra:4 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smmul/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smmul";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 101 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smmulr/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smmulr";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 101 rn:4 1111 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smmla/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smmla";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 101 rn:4 ra:4 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "smmlar/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smmlar";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 101 rn:4 ra:4 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "smmls/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smmls";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 110 rn:4 ra:4 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "smmlsr/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smmlsr";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 110 rn:4 ra:4 rd:4 0001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "usad8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "usad8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110110 111 rn:4 1111 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "usada8/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "usada8";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg", "ra:treg"];
    encoding = "111110110 111 rn:4 ra:4 rd:4 0000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "smull/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smull";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 000 rn:4 lo:4 hi:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "sdiv/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sdiv";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 001 rn:4 1111 rd:4 1111 rm:4";
    features = ["idiv"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "umull/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "umull";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 010 rn:4 lo:4 hi:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "udiv/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "udiv";
    operands = ["cc:itcond", "rd:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 011 rn:4 1111 rd:4 1111 rm:4";
    features = ["idiv"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smlal/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlal";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 100 rn:4 lo:4 hi:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smlalbb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlalbb";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 100 rn:4 lo:4 hi:4 1000 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smlalbt/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlalbt";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 100 rn:4 lo:4 hi:4 1001 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smlaltb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlaltb";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 100 rn:4 lo:4 hi:4 1010 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smlaltt/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlaltt";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 100 rn:4 lo:4 hi:4 1011 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smlald/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlald";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 100 rn:4 lo:4 hi:4 1100 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smlaldx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlaldx";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 100 rn:4 lo:4 hi:4 1101 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smlsld/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlsld";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 101 rn:4 lo:4 hi:4 1100 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smlsldx/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smlsldx";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 101 rn:4 lo:4 hi:4 1101 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "umlal/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "umlal";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 110 rn:4 lo:4 hi:4 0000 rm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "umaal/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "umaal";
    operands = ["cc:itcond", "lo:treg", "hi:treg", "rn:treg", "rm:treg"];
    encoding = "111110111 110 rn:4 lo:4 hi:4 0110 rm:4";
    features = ["v6t2", "v7e-m"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

# Wide transfers, prefetch and synchronization.

instruction "strb/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strb";
    operands = ["cc:itcond", "rt:treg", "mem:taddr"];
    encoding = "11111000 1 000 mem.base:4 rt:4 mem.offset:12";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "strb/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strb";
    operands = ["cc:itcond", "rt:treg", "mem:tupdate"];
    encoding = "11111000 0 000 mem.base:4 rt:4 1 mem.offset:11";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "strb/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strb";
    operands = ["cc:itcond", "rt:treg", "mem:tindex"];
    encoding = "11111000 0 000 mem.base:4 rt:4 000000 mem.offset:6";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "strbt/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strbt";
    operands = ["cc:itcond", "rt:treg", "mem:tuser"];
    encoding = "11111000 0 000 mem.base:4 rt:4 1110 mem.offset:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "ldrb/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrb";
    operands = ["cc:itcond", "rt:treg", "mem:taddr"];
    encoding = "11111000 1 001 mem.base:4 rt:4 mem.offset:12";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrb/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrb";
    operands = ["cc:itcond", "rt:treg", "mem:tupdate"];
    encoding = "11111000 0 001 mem.base:4 rt:4 1 mem.offset:11";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrb/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrb";
    operands = ["cc:itcond", "rt:treg", "mem:tindex"];
    encoding = "11111000 0 001 mem.base:4 rt:4 000000 mem.offset:6";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrb/t32/literal" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrb";
    operands = ["cc:itcond", "rt:treg", "mem:tliteral"];
    encoding = "11111000 mem.offset[12] 001 1111 rt:4 mem.offset[11:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrbt/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrbt";
    operands = ["cc:itcond", "rt:treg", "mem:tuser"];
    encoding = "11111000 0 001 mem.base:4 rt:4 1110 mem.offset:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "strh/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strh";
    operands = ["cc:itcond", "rt:treg", "mem:taddr"];
    encoding = "11111000 1 010 mem.base:4 rt:4 mem.offset:12";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "strh/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strh";
    operands = ["cc:itcond", "rt:treg", "mem:tupdate"];
    encoding = "11111000 0 010 mem.base:4 rt:4 1 mem.offset:11";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "strh/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strh";
    operands = ["cc:itcond", "rt:treg", "mem:tindex"];
    encoding = "11111000 0 010 mem.base:4 rt:4 000000 mem.offset:6";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "strht/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strht";
    operands = ["cc:itcond", "rt:treg", "mem:tuser"];
    encoding = "11111000 0 010 mem.base:4 rt:4 1110 mem.offset:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "ldrh/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrh";
    operands = ["cc:itcond", "rt:treg", "mem:taddr"];
    encoding = "11111000 1 011 mem.base:4 rt:4 mem.offset:12";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrh/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrh";
    operands = ["cc:itcond", "rt:treg", "mem:tupdate"];
    encoding = "11111000 0 011 mem.base:4 rt:4 1 mem.offset:11";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrh/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrh";
    operands = ["cc:itcond", "rt:treg", "mem:tindex"];
    encoding = "11111000 0 011 mem.base:4 rt:4 000000 mem.offset:6";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrh/t32/literal" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrh";
    operands = ["cc:itcond", "rt:treg", "mem:tliteral"];
    encoding = "11111000 mem.offset[12] 011 1111 rt:4 mem.offset[11:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrht/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrht";
    operands = ["cc:itcond", "rt:treg", "mem:tuser"];
    encoding = "11111000 0 011 mem.base:4 rt:4 1110 mem.offset:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "str/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "str";
    operands = ["cc:itcond", "rt:core_sp", "mem:taddr"];
    encoding = "11111000 1 100 mem.base:4 rt:4 mem.offset:12";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "str/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "str";
    operands = ["cc:itcond", "rt:core_sp", "mem:tupdate"];
    encoding = "11111000 0 100 mem.base:4 rt:4 1 mem.offset:11";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "str/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "str";
    operands = ["cc:itcond", "rt:core_sp", "mem:tindex"];
    encoding = "11111000 0 100 mem.base:4 rt:4 000000 mem.offset:6";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "strt/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strt";
    operands = ["cc:itcond", "rt:treg", "mem:tuser"];
    encoding = "11111000 0 100 mem.base:4 rt:4 1110 mem.offset:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt"];
    writes = ["memory"];
    builtin = false;
}

instruction "ldr/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldr";
    operands = ["cc:itcond", "rt:gpr", "mem:taddr"];
    encoding = "11111000 1 101 mem.base:4 rt:4 mem.offset:12";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldr/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldr";
    operands = ["cc:itcond", "rt:gpr", "mem:tupdate"];
    encoding = "11111000 0 101 mem.base:4 rt:4 1 mem.offset:11";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldr/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldr";
    operands = ["cc:itcond", "rt:gpr", "mem:tindex"];
    encoding = "11111000 0 101 mem.base:4 rt:4 000000 mem.offset:6";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldr/t32/literal" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldr";
    operands = ["cc:itcond", "rt:gpr", "mem:tliteral"];
    encoding = "11111000 mem.offset[12] 101 1111 rt:4 mem.offset[11:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrt/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrt";
    operands = ["cc:itcond", "rt:treg", "mem:tuser"];
    encoding = "11111000 0 101 mem.base:4 rt:4 1110 mem.offset:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrsb/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsb";
    operands = ["cc:itcond", "rt:treg", "mem:taddr"];
    encoding = "11111001 1 001 mem.base:4 rt:4 mem.offset:12";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrsb/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsb";
    operands = ["cc:itcond", "rt:treg", "mem:tupdate"];
    encoding = "11111001 0 001 mem.base:4 rt:4 1 mem.offset:11";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrsb/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsb";
    operands = ["cc:itcond", "rt:treg", "mem:tindex"];
    encoding = "11111001 0 001 mem.base:4 rt:4 000000 mem.offset:6";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrsb/t32/literal" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsb";
    operands = ["cc:itcond", "rt:treg", "mem:tliteral"];
    encoding = "11111001 mem.offset[12] 001 1111 rt:4 mem.offset[11:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrsbt/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsbt";
    operands = ["cc:itcond", "rt:treg", "mem:tuser"];
    encoding = "11111001 0 001 mem.base:4 rt:4 1110 mem.offset:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrsh/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsh";
    operands = ["cc:itcond", "rt:treg", "mem:taddr"];
    encoding = "11111001 1 011 mem.base:4 rt:4 mem.offset:12";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrsh/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsh";
    operands = ["cc:itcond", "rt:treg", "mem:tupdate"];
    encoding = "11111001 0 011 mem.base:4 rt:4 1 mem.offset:11";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrsh/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsh";
    operands = ["cc:itcond", "rt:treg", "mem:tindex"];
    encoding = "11111001 0 011 mem.base:4 rt:4 000000 mem.offset:6";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrsh/t32/literal" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsh";
    operands = ["cc:itcond", "rt:treg", "mem:tliteral"];
    encoding = "11111001 mem.offset[12] 011 1111 rt:4 mem.offset[11:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrsht/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrsht";
    operands = ["cc:itcond", "rt:treg", "mem:tuser"];
    encoding = "11111001 0 011 mem.base:4 rt:4 1110 mem.offset:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "pld/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pld";
    operands = ["cc:itcond", "mem:taddr"];
    encoding = "11111000 1 001 mem.base:4 1111 mem.offset:12";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base"];
    builtin = false;
}

instruction "pld/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pld";
    operands = ["cc:itcond", "mem:tupdate"];
    encoding = "11111000 0 001 mem.base:4 1111 1 mem.offset:11";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base"];
    builtin = false;
}

instruction "pld/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pld";
    operands = ["cc:itcond", "mem:tindex"];
    encoding = "11111000 0 001 mem.base:4 1111 000000 mem.offset:6";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "index"];
    builtin = false;
}

instruction "pld/t32/literal" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pld";
    operands = ["cc:itcond", "mem:tliteral"];
    encoding = "11111000 mem.offset[12] 001 1111 1111 mem.offset[11:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base"];
    builtin = false;
}

instruction "pldw/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pldw";
    operands = ["cc:itcond", "mem:taddr"];
    encoding = "11111000 1 011 mem.base:4 1111 mem.offset:12";
    features = ["mp"];
    reads = ["apsr", "mem.base"];
    builtin = false;
}

instruction "pldw/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pldw";
    operands = ["cc:itcond", "mem:tupdate"];
    encoding = "11111000 0 011 mem.base:4 1111 1 mem.offset:11";
    features = ["mp"];
    reads = ["apsr", "mem.base"];
    builtin = false;
}

instruction "pldw/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pldw";
    operands = ["cc:itcond", "mem:tindex"];
    encoding = "11111000 0 011 mem.base:4 1111 000000 mem.offset:6";
    features = ["mp"];
    reads = ["apsr", "mem.base", "index"];
    builtin = false;
}

instruction "pli/t32/imm12" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pli";
    operands = ["cc:itcond", "mem:taddr"];
    encoding = "11111001 1 001 mem.base:4 1111 mem.offset:12";
    features = ["v7-a", "v7-m"];
    reads = ["apsr", "mem.base"];
    builtin = false;
}

instruction "pli/t32/imm8" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pli";
    operands = ["cc:itcond", "mem:tupdate"];
    encoding = "11111001 0 001 mem.base:4 1111 1 mem.offset:11";
    features = ["v7-a", "v7-m"];
    reads = ["apsr", "mem.base"];
    builtin = false;
}

instruction "pli/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pli";
    operands = ["cc:itcond", "mem:tindex"];
    encoding = "11111001 0 001 mem.base:4 1111 000000 mem.offset:6";
    features = ["v7-a", "v7-m"];
    reads = ["apsr", "mem.base", "index"];
    builtin = false;
}

instruction "pli/t32/literal" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "pli";
    operands = ["cc:itcond", "mem:tliteral"];
    encoding = "11111001 mem.offset[12] 001 1111 1111 mem.offset[11:0]";
    features = ["v7-a", "v7-m"];
    reads = ["apsr", "mem.base"];
    builtin = false;
}

instruction "strd/t32/pair" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strd";
    operands = ["cc:itcond", "rt:treg", "rt2:treg", "mem:tdual"];
    encoding = "1110100 mem.offset[10:9] 1 mem.offset[8] 0 mem.base:4 rt:4 rt2:4 mem.offset[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt", "rt2"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "strex/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strex";
    operands = ["cc:itcond", "rd:treg", "rt:treg", "mem:texcl"];
    encoding = "111010000100 mem.base:4 rt:4 rd:4 mem.offset:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "rt", "exclusive"];
    writes = ["rd", "memory", "exclusive"];
    constraints = ["rd-rt != 0"];
    builtin = false;
}

instruction "strexb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strexb";
    operands = ["cc:itcond", "rd:treg", "rt:treg", "mem:base"];
    encoding = "111010001100 mem.base:4 rt:4 1111 0100 rd:4";
    features = ["v7-a", "v7-m"];
    reads = ["apsr", "mem.base", "rt", "exclusive"];
    writes = ["rd", "memory", "exclusive"];
    constraints = ["rd-rt != 0"];
    builtin = false;
}

instruction "strexh/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strexh";
    operands = ["cc:itcond", "rd:treg", "rt:treg", "mem:base"];
    encoding = "111010001100 mem.base:4 rt:4 1111 0101 rd:4";
    features = ["v7-a", "v7-m"];
    reads = ["apsr", "mem.base", "rt", "exclusive"];
    writes = ["rd", "memory", "exclusive"];
    constraints = ["rd-rt != 0"];
    builtin = false;
}

instruction "strexd/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "strexd";
    operands = ["cc:itcond", "rd:treg", "rt:treg", "rt2:treg", "mem:base"];
    encoding = "111010001100 mem.base:4 rt:4 rt2:4 0111 rd:4";
    features = ["v7-a"];
    reads = ["apsr", "mem.base", "rt", "exclusive", "rt2"];
    writes = ["rd", "memory", "exclusive"];
    constraints = ["rd-rt != 0", "rd-rt2 != 0", "rt-rt2 != 0"];
    builtin = false;
}

instruction "stmia/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "stmia";
    operands = ["cc:itcond", "rn:multiple", "regs:tlist"];
    encoding = "1110100 01 0 rn.offset:1 0 rn.base:4 regs:16";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "srsia/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "srsia";
    operands = ["cc:itcond", "rn:multiple", "mode:uimm5"];
    encoding = "1110100 11 0 rn.offset:1 0 rn.base:4 11000000000 mode:5";
    features = ["v6t2"];
    reads = ["apsr", "rn.base", "r14", "status"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "stmdb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "stmdb";
    operands = ["cc:itcond", "rn:multiple", "regs:tlist"];
    encoding = "1110100 10 0 rn.offset:1 0 rn.base:4 regs:16";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "srsdb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "srsdb";
    operands = ["cc:itcond", "rn:multiple", "mode:uimm5"];
    encoding = "1110100 00 0 rn.offset:1 0 rn.base:4 11000000000 mode:5";
    features = ["v6t2"];
    reads = ["apsr", "rn.base", "r14", "status"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "ldrd/t32/pair" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrd";
    operands = ["cc:itcond", "rt:treg", "rt2:treg", "mem:tdual"];
    encoding = "1110100 mem.offset[10:9] 1 mem.offset[8] 1 mem.base:4 rt:4 rt2:4 mem.offset[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "rt2", "mem.base"];
    builtin = false;
}

instruction "ldrex/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrex";
    operands = ["cc:itcond", "rt:treg", "mem:texcl"];
    encoding = "111010000101 mem.base:4 rt:4 1111 mem.offset:8";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "exclusive"];
    builtin = false;
}

instruction "ldrexb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrexb";
    operands = ["cc:itcond", "rt:treg", "mem:base"];
    encoding = "111010001101 mem.base:4 rt:4 1111 0100 1111";
    features = ["v7-a", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "exclusive"];
    builtin = false;
}

instruction "ldrexh/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrexh";
    operands = ["cc:itcond", "rt:treg", "mem:base"];
    encoding = "111010001101 mem.base:4 rt:4 1111 0101 1111";
    features = ["v7-a", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "exclusive"];
    builtin = false;
}

instruction "ldrexd/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldrexd";
    operands = ["cc:itcond", "rt:treg", "rt2:treg", "mem:base"];
    encoding = "111010001101 mem.base:4 rt:4 rt2:4 0111 1111";
    features = ["v7-a"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "exclusive", "rt2"];
    constraints = ["rt-rt2 != 0"];
    builtin = false;
}

instruction "ldmia/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldmia";
    operands = ["cc:itcond", "rn:multiple", "regs:tlist"];
    encoding = "1110100 01 0 rn.offset:1 1 rn.base:4 regs:16";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "rfeia/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rfeia";
    operands = ["cc:itcond", "rn:multiple"];
    encoding = "1110100 11 0 rn.offset:1 1 rn.base:4 11000000000 00000";
    features = ["v6t2"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "r15", "status"];
    builtin = false;
}

instruction "ldmdb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldmdb";
    operands = ["cc:itcond", "rn:multiple", "regs:tlist"];
    encoding = "1110100 10 0 rn.offset:1 1 rn.base:4 regs:16";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "rfedb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "rfedb";
    operands = ["cc:itcond", "rn:multiple"];
    encoding = "1110100 00 0 rn.offset:1 1 rn.base:4 11000000000 00000";
    features = ["v6t2"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "r15", "status"];
    builtin = false;
}

# System, hints and barriers.

instruction "nop/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "nop";
    operands = ["cc:itcond"];
    encoding = "11110011101011111000000000000000";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "yield/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "yield";
    operands = ["cc:itcond"];
    encoding = "11110011101011111000000000000001";
    features = ["v7-a", "v7-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "wfe/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "wfe";
    operands = ["cc:itcond"];
    encoding = "11110011101011111000000000000010";
    features = ["v7-a", "v7-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "wfi/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "wfi";
    operands = ["cc:itcond"];
    encoding = "11110011101011111000000000000011";
    features = ["v7-a", "v7-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "sev/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "sev";
    operands = ["cc:itcond"];
    encoding = "11110011101011111000000000000100";
    features = ["v7-a", "v7-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "dbg/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "dbg";
    operands = ["cc:itcond", "imm:uimm4"];
    encoding = "1111001110101111100000001111 imm:4";
    features = ["v7-a", "v7-m"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "clrex/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "clrex";
    operands = ["cc:itcond"];
    encoding = "11110011101111111000111100101111";
    features = ["v7-a", "v7-m"];
    reads = ["apsr"];
    writes = ["exclusive"];
    builtin = false;
}

instruction "dsb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "dsb";
    operands = ["cc:itcond", "option:barrier=15"];
    encoding = "1111001110111111100011110100 option:4";
    features = ["v7-a", "v6-m"];
    reads = ["apsr", "memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "dmb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "dmb";
    operands = ["cc:itcond", "option:barrier=15"];
    encoding = "1111001110111111100011110101 option:4";
    features = ["v7-a", "v6-m"];
    reads = ["apsr", "memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "isb/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "isb";
    operands = ["cc:itcond", "option:barrier=15"];
    encoding = "1111001110111111100011110110 option:4";
    features = ["v7-a", "v6-m"];
    reads = ["apsr", "memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "cps/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cps";
    operands = ["cc:outside", "mode:uimm5"];
    encoding = "1111001110101111 10000001000 mode:5";
    features = ["v6t2"];
    writes = ["status"];
    builtin = false;
}

instruction "cpsie/t32/flags" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cpsie";
    operands = ["cc:outside", "flags:interrupts"];
    encoding = "1111001110101111 10000100 flags:3 00000";
    features = ["v6t2"];
    writes = ["status"];
    builtin = false;
}

instruction "cpsie/t32/mode" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cpsie";
    operands = ["cc:outside", "flags:interrupts", "mode:uimm5"];
    encoding = "1111001110101111 10000101 flags:3 mode:5";
    features = ["v6t2"];
    writes = ["status"];
    builtin = false;
}

instruction "cpsid/t32/flags" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cpsid";
    operands = ["cc:outside", "flags:interrupts"];
    encoding = "1111001110101111 10000110 flags:3 00000";
    features = ["v6t2"];
    writes = ["status"];
    builtin = false;
}

instruction "cpsid/t32/mode" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cpsid";
    operands = ["cc:outside", "flags:interrupts", "mode:uimm5"];
    encoding = "1111001110101111 10000111 flags:3 mode:5";
    features = ["v6t2"];
    writes = ["status"];
    builtin = false;
}

instruction "mrs/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mrs";
    operands = ["cc:itcond", "rd:treg", "psr:status"];
    encoding = "11110011111 psr:1 1111 1000 rd:4 00000000";
    features = ["v6t2"];
    reads = ["apsr", "status"];
    writes = ["rd"];
    builtin = false;
}

instruction "msr/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "msr";
    operands = ["cc:itcond", "psr:mask", "rn:treg"];
    encoding = "11110011100 psr[4] rn:4 1000 psr[3:0] 00000000";
    features = ["v6t2"];
    reads = ["apsr", "rn"];
    writes = ["status", "apsr"];
    builtin = false;
}

instruction "mrs/t32/banked" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mrs";
    operands = ["cc:itcond", "rd:treg", "sys:banked"];
    encoding = "11110011111 sys[5] sys[3:0] 1000 rd:4 001 sys[4] 0000";
    features = ["virt"];
    reads = ["apsr", "system"];
    writes = ["rd"];
    builtin = false;
}

instruction "msr/t32/banked" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "msr";
    operands = ["cc:itcond", "sys:banked", "rn:treg"];
    encoding = "11110011100 sys[5] rn:4 1000 sys[3:0] 001 sys[4] 0000";
    features = ["virt"];
    reads = ["apsr", "rn"];
    writes = ["system"];
    builtin = false;
}

instruction "hvc/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "hvc";
    operands = ["cc:outside", "imm:uimm16"];
    encoding = "111101111110 imm[15:12] 1000 imm[11:0]";
    features = ["virt"];
    writes = ["system"];
    builtin = false;
}

instruction "smc/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "smc";
    operands = ["cc:itcond", "imm:uimm4"];
    encoding = "111101111111 imm:4 1000000000000000";
    features = ["sec"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "udf/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "udf";
    operands = ["cc:itcond", "imm:uimm16"];
    encoding = "111101111111 imm[15:12] 1010 imm[11:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr"];
    writes = ["trap"];
    builtin = false;
}

instruction "bxj/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "bxj";
    operands = ["cc:itcond", "rm:treg"];
    encoding = "111100111100 rm:4 1000111100000000";
    features = ["v6t2"];
    reads = ["apsr", "rm"];
    writes = ["r15"];
    builtin = false;
}

instruction "eret/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "eret";
    operands = ["cc:itcond"];
    encoding = "11110011110111101000111100000000";
    features = ["virt"];
    reads = ["apsr", "system"];
    writes = ["r15", "status"];
    builtin = false;
}

instruction "subs/t32/return" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "subs";
    operands = ["cc:itcond", "rd:pc", "rn:lr", "imm:uimm8"];
    encoding = "111100111101111010001111 imm:8";
    features = ["v6t2"];
    reads = ["apsr", "rn", "status"];
    writes = ["rd", "apsr"];
    builtin = false;
}

# Coprocessor operations and scalar VFP. The T1 prefix fixes the top nibble.

instruction "cdp/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cdp";
    operands = ["cc:itcond", "cp:coproc", "op:uimm4", "cd:creg", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "1110 1110 op:4 cn:4 cd:4 cp:4 op2:3 0 cm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "coprocessor"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "mcr/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mcr";
    operands = ["cc:itcond", "cp:coproc", "op:uimm3", "rt:gpr", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "1110 1110 op:3 0 cn:4 rt:4 cp:4 op2:3 1 cm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rt"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "mcrr/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mcrr";
    operands = ["cc:itcond", "cp:coproc", "op:uimm4", "rt:gpr", "rt2:gpr", "cm:creg"];
    encoding = "1110 11000100 rt2:4 rt:4 cp:4 op:4 cm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rt", "rt2"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "stc/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "stc";
    operands = ["cc:itcond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "1110 110 mem.offset[10:9] 0 mem.offset[8] 0 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "coprocessor"];
    writes = ["mem.base", "memory"];
    builtin = false;
}

instruction "stcl/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "stcl";
    operands = ["cc:itcond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "1110 110 mem.offset[10:9] 1 mem.offset[8] 0 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "coprocessor"];
    writes = ["mem.base", "memory"];
    builtin = false;
}

instruction "mrc/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mrc";
    operands = ["cc:itcond", "cp:coproc", "op:uimm3", "rt:gpr", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "1110 1110 op:3 1 cn:4 rt:4 cp:4 op2:3 1 cm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "coprocessor"];
    writes = ["rt"];
    builtin = false;
}

instruction "mrrc/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mrrc";
    operands = ["cc:itcond", "cp:coproc", "op:uimm4", "rt:gpr", "rt2:gpr", "cm:creg"];
    encoding = "1110 11000101 rt2:4 rt:4 cp:4 op:4 cm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "coprocessor"];
    writes = ["rt", "rt2"];
    builtin = false;
}

instruction "ldc/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldc";
    operands = ["cc:itcond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "1110 110 mem.offset[10:9] 0 mem.offset[8] 1 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["mem.base", "coprocessor"];
    builtin = false;
}

instruction "ldcl/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldcl";
    operands = ["cc:itcond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "1110 110 mem.offset[10:9] 1 mem.offset[8] 1 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["mem.base", "coprocessor"];
    builtin = false;
}

instruction "cdp2/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "cdp2";
    operands = ["cc:itcond", "cp:coproc", "op:uimm4", "cd:creg", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "1111 1110 op:4 cn:4 cd:4 cp:4 op2:3 0 cm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "coprocessor"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "mcr2/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mcr2";
    operands = ["cc:itcond", "cp:coproc", "op:uimm3", "rt:gpr", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "1111 1110 op:3 0 cn:4 rt:4 cp:4 op2:3 1 cm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rt"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "mcrr2/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mcrr2";
    operands = ["cc:itcond", "cp:coproc", "op:uimm4", "rt:gpr", "rt2:gpr", "cm:creg"];
    encoding = "1111 11000100 rt2:4 rt:4 cp:4 op:4 cm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "rt", "rt2"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "stc2/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "stc2";
    operands = ["cc:itcond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "1111 110 mem.offset[10:9] 0 mem.offset[8] 0 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "coprocessor"];
    writes = ["mem.base", "memory"];
    builtin = false;
}

instruction "stc2l/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "stc2l";
    operands = ["cc:itcond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "1111 110 mem.offset[10:9] 1 mem.offset[8] 0 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "coprocessor"];
    writes = ["mem.base", "memory"];
    builtin = false;
}

instruction "mrc2/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mrc2";
    operands = ["cc:itcond", "cp:coproc", "op:uimm3", "rt:gpr", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "1111 1110 op:3 1 cn:4 rt:4 cp:4 op2:3 1 cm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "coprocessor"];
    writes = ["rt"];
    builtin = false;
}

instruction "mrrc2/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mrrc2";
    operands = ["cc:itcond", "cp:coproc", "op:uimm4", "rt:gpr", "rt2:gpr", "cm:creg"];
    encoding = "1111 11000101 rt2:4 rt:4 cp:4 op:4 cm:4";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "coprocessor"];
    writes = ["rt", "rt2"];
    builtin = false;
}

instruction "ldc2/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldc2";
    operands = ["cc:itcond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "1111 110 mem.offset[10:9] 0 mem.offset[8] 1 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["mem.base", "coprocessor"];
    builtin = false;
}

instruction "ldc2l/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "ldc2l";
    operands = ["cc:itcond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "1111 110 mem.offset[10:9] 1 mem.offset[8] 1 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v6t2", "v7-m"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["mem.base", "coprocessor"];
    builtin = false;
}

instruction "vmla.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmla.f32";
    operands = ["cc:itcond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1110 1110 0 vd[0] 00 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmls.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmls.f32";
    operands = ["cc:itcond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1110 1110 0 vd[0] 00 vn[4:1] vd[4:1] 1010 vn[0] 1 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vnmla.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vnmla.f32";
    operands = ["cc:itcond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1110 1110 0 vd[0] 01 vn[4:1] vd[4:1] 1010 vn[0] 1 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vnmls.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vnmls.f32";
    operands = ["cc:itcond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1110 1110 0 vd[0] 01 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmul.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmul.f32";
    operands = ["cc:itcond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1110 1110 0 vd[0] 10 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vnmul.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vnmul.f32";
    operands = ["cc:itcond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1110 1110 0 vd[0] 10 vn[4:1] vd[4:1] 1010 vn[0] 1 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vadd.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vadd.f32";
    operands = ["cc:itcond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1110 1110 0 vd[0] 11 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vsub.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vsub.f32";
    operands = ["cc:itcond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1110 1110 0 vd[0] 11 vn[4:1] vd[4:1] 1010 vn[0] 1 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vdiv.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vdiv.f32";
    operands = ["cc:itcond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1110 1110 1 vd[0] 00 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmov.f32/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 0000 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vabs.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vabs.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 0000 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vneg.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vneg.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 0001 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vsqrt.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vsqrt.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 0001 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcmp.f32/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcmp.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 0100 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcmp.f32/t32/zero" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcmp.f32";
    operands = ["cc:itcond", "vd:sreg", "zero:zero"];
    encoding = "1110 11101 vd[0] 11 0101 vd[4:1] 1010 01 000000";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcvt.f32.u32/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f32.u32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 1000 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtr.u32.f32/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtr.u32.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 1100 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u32.f32/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.u32.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 1100 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f32.s16/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f32.s16";
    operands = ["cc:itcond", "vd:sreg", "scale:fixed16"];
    encoding = "1110 11101 vd[0] 11 1010 vd[4:1] 1010 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s16.f32/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.s16.f32";
    operands = ["cc:itcond", "vd:sreg", "scale:fixed16"];
    encoding = "1110 11101 vd[0] 11 1110 vd[4:1] 1010 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f32.s32/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f32.s32";
    operands = ["cc:itcond", "vd:sreg", "scale:fixed32"];
    encoding = "1110 11101 vd[0] 11 1010 vd[4:1] 1010 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s32.f32/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.s32.f32";
    operands = ["cc:itcond", "vd:sreg", "scale:fixed32"];
    encoding = "1110 11101 vd[0] 11 1110 vd[4:1] 1010 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcmpe.f32/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcmpe.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 0100 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcmpe.f32/t32/zero" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcmpe.f32";
    operands = ["cc:itcond", "vd:sreg", "zero:zero"];
    encoding = "1110 11101 vd[0] 11 0101 vd[4:1] 1010 11 000000";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcvt.f32.s32/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f32.s32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 1000 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtr.s32.f32/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtr.s32.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 1101 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s32.f32/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.s32.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 1101 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f32.u16/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f32.u16";
    operands = ["cc:itcond", "vd:sreg", "scale:fixed16"];
    encoding = "1110 11101 vd[0] 11 1011 vd[4:1] 1010 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u16.f32/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.u16.f32";
    operands = ["cc:itcond", "vd:sreg", "scale:fixed16"];
    encoding = "1110 11101 vd[0] 11 1111 vd[4:1] 1010 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f32.u32/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f32.u32";
    operands = ["cc:itcond", "vd:sreg", "scale:fixed32"];
    encoding = "1110 11101 vd[0] 11 1011 vd[4:1] 1010 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u32.f32/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.u32.f32";
    operands = ["cc:itcond", "vd:sreg", "scale:fixed32"];
    encoding = "1110 11101 vd[0] 11 1111 vd[4:1] 1010 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f64.f32/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f64.f32";
    operands = ["cc:itcond", "vd:dreg", "vm:sreg"];
    encoding = "1110 11101 vd[4] 11 0111 vd[3:0] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmov.f32/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov.f32";
    operands = ["cc:itcond", "vd:sreg", "imm:vimm"];
    encoding = "1110 11101 vd[0] 11 imm[7:4] vd[4:1] 1010 0000 imm[3:0]";
    features = ["vfpv3-d16"];
    reads = ["apsr"];
    writes = ["vd"];
    builtin = false;
}

instruction "vstr/t32/f32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vstr";
    operands = ["cc:itcond", "vd:sreg", "mem:vaddr"];
    encoding = "1110 1101 mem.offset[8] vd[0] 00 mem.base:4 vd[4:1] 1010 mem.offset[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "mem.base", "vd"];
    writes = ["memory"];
    builtin = false;
}

instruction "vstmia/t32/f32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vstmia";
    operands = ["cc:itcond", "rn:multiple", "regs:slist"];
    encoding = "1110 110 01 regs[8] rn.offset:1 0 rn.base:4 regs[12:9] 1010 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "vstmdb/t32/f32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vstmdb";
    operands = ["cc:itcond", "rn:multiple", "regs:slist"];
    encoding = "1110 110 10 regs[8] rn.offset:1 0 rn.base:4 regs[12:9] 1010 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "vmov/t32/f32-write" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov";
    operands = ["cc:itcond", "vm:spair", "rt:gpr", "rt2:gpr"];
    encoding = "1110 11000100 rt2:4 rt:4 1010 00 vm[0] 1 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "rt", "rt2"];
    writes = ["vm"];
    builtin = false;
}

instruction "vldr/t32/f32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vldr";
    operands = ["cc:itcond", "vd:sreg", "mem:vaddr"];
    encoding = "1110 1101 mem.offset[8] vd[0] 01 mem.base:4 vd[4:1] 1010 mem.offset[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["vd"];
    builtin = false;
}

instruction "vldmia/t32/f32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vldmia";
    operands = ["cc:itcond", "rn:multiple", "regs:slist"];
    encoding = "1110 110 01 regs[8] rn.offset:1 1 rn.base:4 regs[12:9] 1010 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "vldmdb/t32/f32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vldmdb";
    operands = ["cc:itcond", "rn:multiple", "regs:slist"];
    encoding = "1110 110 10 regs[8] rn.offset:1 1 rn.base:4 regs[12:9] 1010 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "vmov/t32/f32-read" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov";
    operands = ["cc:itcond", "rt:gpr", "rt2:gpr", "vm:spair"];
    encoding = "1110 11000101 rt2:4 rt:4 1010 00 vm[0] 1 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vm"];
    writes = ["rt", "rt2"];
    builtin = false;
}

instruction "vmla.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmla.f64";
    operands = ["cc:itcond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1110 1110 0 vd[4] 00 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmls.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmls.f64";
    operands = ["cc:itcond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1110 1110 0 vd[4] 00 vn[3:0] vd[3:0] 1011 vn[4] 1 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vnmla.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vnmla.f64";
    operands = ["cc:itcond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1110 1110 0 vd[4] 01 vn[3:0] vd[3:0] 1011 vn[4] 1 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vnmls.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vnmls.f64";
    operands = ["cc:itcond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1110 1110 0 vd[4] 01 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmul.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmul.f64";
    operands = ["cc:itcond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1110 1110 0 vd[4] 10 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vnmul.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vnmul.f64";
    operands = ["cc:itcond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1110 1110 0 vd[4] 10 vn[3:0] vd[3:0] 1011 vn[4] 1 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vadd.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vadd.f64";
    operands = ["cc:itcond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1110 1110 0 vd[4] 11 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vsub.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vsub.f64";
    operands = ["cc:itcond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1110 1110 0 vd[4] 11 vn[3:0] vd[3:0] 1011 vn[4] 1 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vdiv.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vdiv.f64";
    operands = ["cc:itcond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1110 1110 1 vd[4] 00 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmov.f64/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov.f64";
    operands = ["cc:itcond", "vd:dreg", "vm:dreg"];
    encoding = "1110 11101 vd[4] 11 0000 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vabs.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vabs.f64";
    operands = ["cc:itcond", "vd:dreg", "vm:dreg"];
    encoding = "1110 11101 vd[4] 11 0000 vd[3:0] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vneg.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vneg.f64";
    operands = ["cc:itcond", "vd:dreg", "vm:dreg"];
    encoding = "1110 11101 vd[4] 11 0001 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vsqrt.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vsqrt.f64";
    operands = ["cc:itcond", "vd:dreg", "vm:dreg"];
    encoding = "1110 11101 vd[4] 11 0001 vd[3:0] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcmp.f64/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcmp.f64";
    operands = ["cc:itcond", "vd:dreg", "vm:dreg"];
    encoding = "1110 11101 vd[4] 11 0100 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcmp.f64/t32/zero" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcmp.f64";
    operands = ["cc:itcond", "vd:dreg", "zero:zero"];
    encoding = "1110 11101 vd[4] 11 0101 vd[3:0] 1011 01 000000";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcvt.f64.u32/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f64.u32";
    operands = ["cc:itcond", "vd:dreg", "vm:sreg"];
    encoding = "1110 11101 vd[4] 11 1000 vd[3:0] 1011 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtr.u32.f64/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtr.u32.f64";
    operands = ["cc:itcond", "vd:sreg", "vm:dreg"];
    encoding = "1110 11101 vd[0] 11 1100 vd[4:1] 1011 01 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u32.f64/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.u32.f64";
    operands = ["cc:itcond", "vd:sreg", "vm:dreg"];
    encoding = "1110 11101 vd[0] 11 1100 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f64.s16/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f64.s16";
    operands = ["cc:itcond", "vd:dreg", "scale:fixed16"];
    encoding = "1110 11101 vd[4] 11 1010 vd[3:0] 1011 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s16.f64/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.s16.f64";
    operands = ["cc:itcond", "vd:dreg", "scale:fixed16"];
    encoding = "1110 11101 vd[4] 11 1110 vd[3:0] 1011 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f64.s32/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f64.s32";
    operands = ["cc:itcond", "vd:dreg", "scale:fixed32"];
    encoding = "1110 11101 vd[4] 11 1010 vd[3:0] 1011 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s32.f64/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.s32.f64";
    operands = ["cc:itcond", "vd:dreg", "scale:fixed32"];
    encoding = "1110 11101 vd[4] 11 1110 vd[3:0] 1011 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcmpe.f64/t32/reg" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcmpe.f64";
    operands = ["cc:itcond", "vd:dreg", "vm:dreg"];
    encoding = "1110 11101 vd[4] 11 0100 vd[3:0] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcmpe.f64/t32/zero" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcmpe.f64";
    operands = ["cc:itcond", "vd:dreg", "zero:zero"];
    encoding = "1110 11101 vd[4] 11 0101 vd[3:0] 1011 11 000000";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcvt.f64.s32/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f64.s32";
    operands = ["cc:itcond", "vd:dreg", "vm:sreg"];
    encoding = "1110 11101 vd[4] 11 1000 vd[3:0] 1011 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtr.s32.f64/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtr.s32.f64";
    operands = ["cc:itcond", "vd:sreg", "vm:dreg"];
    encoding = "1110 11101 vd[0] 11 1101 vd[4:1] 1011 01 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s32.f64/t32/int" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.s32.f64";
    operands = ["cc:itcond", "vd:sreg", "vm:dreg"];
    encoding = "1110 11101 vd[0] 11 1101 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f64.u16/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f64.u16";
    operands = ["cc:itcond", "vd:dreg", "scale:fixed16"];
    encoding = "1110 11101 vd[4] 11 1011 vd[3:0] 1011 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u16.f64/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.u16.f64";
    operands = ["cc:itcond", "vd:dreg", "scale:fixed16"];
    encoding = "1110 11101 vd[4] 11 1111 vd[3:0] 1011 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f64.u32/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f64.u32";
    operands = ["cc:itcond", "vd:dreg", "scale:fixed32"];
    encoding = "1110 11101 vd[4] 11 1011 vd[3:0] 1011 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u32.f64/t32/fixed" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.u32.f64";
    operands = ["cc:itcond", "vd:dreg", "scale:fixed32"];
    encoding = "1110 11101 vd[4] 11 1111 vd[3:0] 1011 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f32.f64/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvt.f32.f64";
    operands = ["cc:itcond", "vd:sreg", "vm:dreg"];
    encoding = "1110 11101 vd[0] 11 0111 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmov.f64/t32/imm" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov.f64";
    operands = ["cc:itcond", "vd:dreg", "imm:vimm"];
    encoding = "1110 11101 vd[4] 11 imm[7:4] vd[3:0] 1011 0000 imm[3:0]";
    features = ["vfpv3-d16"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr"];
    writes = ["vd"];
    builtin = false;
}

instruction "vstr/t32/f64" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vstr";
    operands = ["cc:itcond", "vd:dreg", "mem:vaddr"];
    encoding = "1110 1101 mem.offset[8] vd[4] 00 mem.base:4 vd[3:0] 1011 mem.offset[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "mem.base", "vd"];
    writes = ["memory"];
    builtin = false;
}

instruction "vstmia/t32/f64" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vstmia";
    operands = ["cc:itcond", "rn:multiple", "regs:dlist"];
    encoding = "1110 110 01 regs[12] rn.offset:1 0 rn.base:4 regs[11:8] 1011 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "vstmdb/t32/f64" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vstmdb";
    operands = ["cc:itcond", "rn:multiple", "regs:dlist"];
    encoding = "1110 110 10 regs[12] rn.offset:1 0 rn.base:4 regs[11:8] 1011 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "vmov/t32/f64-write" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov";
    operands = ["cc:itcond", "vm:dreg", "rt:gpr", "rt2:gpr"];
    encoding = "1110 11000100 rt2:4 rt:4 1011 00 vm[4] 1 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rt", "rt2"];
    writes = ["vm"];
    builtin = false;
}

instruction "vldr/t32/f64" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vldr";
    operands = ["cc:itcond", "vd:dreg", "mem:vaddr"];
    encoding = "1110 1101 mem.offset[8] vd[4] 01 mem.base:4 vd[3:0] 1011 mem.offset[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["vd"];
    builtin = false;
}

instruction "vldmia/t32/f64" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vldmia";
    operands = ["cc:itcond", "rn:multiple", "regs:dlist"];
    encoding = "1110 110 01 regs[12] rn.offset:1 1 rn.base:4 regs[11:8] 1011 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "vldmdb/t32/f64" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vldmdb";
    operands = ["cc:itcond", "rn:multiple", "regs:dlist"];
    encoding = "1110 110 10 regs[12] rn.offset:1 1 rn.base:4 regs[11:8] 1011 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "vmov/t32/f64-read" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov";
    operands = ["cc:itcond", "rt:gpr", "rt2:gpr", "vm:dreg"];
    encoding = "1110 11000101 rt2:4 rt:4 1011 00 vm[4] 1 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vm"];
    writes = ["rt", "rt2"];
    builtin = false;
}

instruction "vmov/t32/single-write" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov";
    operands = ["cc:itcond", "vn:sreg", "rt:gpr"];
    encoding = "1110 11100000 vn[4:1] rt:4 1010 vn[0] 0010000";
    features = ["vfpv2"];
    reads = ["apsr", "rt"];
    writes = ["vn"];
    builtin = false;
}

instruction "vmov.32/t32/write" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov.32";
    operands = ["cc:itcond", "vn:lane", "rt:gpr"];
    encoding = "1110 111000 vn[4] 0 vn[3:0] rt:4 1011 vn[5] 0010000";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "rt"];
    writes = ["registers"];
    builtin = false;
}

instruction "vmsr/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmsr";
    operands = ["cc:itcond", "sys:vfpsys", "rt:gpr"];
    encoding = "1110 11101110 sys:4 rt:4 101000010000";
    features = ["vfpv2"];
    reads = ["apsr", "rt"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vmov/t32/single-read" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov";
    operands = ["cc:itcond", "rt:gpr", "vn:sreg"];
    encoding = "1110 11100001 vn[4:1] rt:4 1010 vn[0] 0010000";
    features = ["vfpv2"];
    reads = ["apsr", "vn"];
    writes = ["rt"];
    builtin = false;
}

instruction "vmov.32/t32/read" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmov.32";
    operands = ["cc:itcond", "rt:gpr", "vn:lane"];
    encoding = "1110 111000 vn[4] 1 vn[3:0] rt:4 1011 vn[5] 0010000";
    features = ["vfpv2"];
    excludes = ["fpv4-sp-d16", "fpv5-sp-d16"];
    reads = ["apsr", "registers"];
    writes = ["rt"];
    builtin = false;
}

instruction "vmrs/t32" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmrs";
    operands = ["cc:itcond", "rt:gpr", "sys:vfpsys"];
    encoding = "1110 11101111 sys:4 rt:4 101000010000";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr"];
    writes = ["rt"];
    builtin = false;
}

# M-profile system registers, DDI 0419 B4 and DDI 0403 B5.

instruction "mrs/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "mrs";
    operands = ["cc:itcond", "rd:treg", "sys:mspecial"];
    encoding = "1111001111101111 1000 rd:4 sys:8";
    features = ["v6-m"];
    reads = ["apsr", "status"];
    writes = ["rd"];
    builtin = false;
}

instruction "msr/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "msr";
    operands = ["cc:itcond", "sys:mspecial_mask", "rn:treg"];
    encoding = "111100111000 rn:4 1000 sys[9:8] 00 sys[7:0]";
    features = ["v6-m"];
    reads = ["apsr", "rn"];
    writes = ["status", "apsr"];
    builtin = false;
}

# FPv5, DDI 0403E.c A7.7.224, 228, 234 and 250-253. The directed
# rounding, numeric extrema and selection forms are outside IT blocks.

instruction "vrinta.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrinta.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1000 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvta.u32.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvta.u32.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1100 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvta.s32.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvta.s32.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1100 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintn.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintn.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1001 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtn.u32.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtn.u32.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1101 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtn.s32.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtn.s32.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1101 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintp.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintp.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1010 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtp.u32.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtp.u32.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1110 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtp.s32.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtp.s32.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1110 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintm.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintm.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1011 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtm.u32.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtm.u32.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1111 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtm.s32.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtm.s32.f32";
    operands = ["cc:outside", "vd:sreg", "vm:sreg"];
    encoding = "1111 11101 vd[0] 11 1111 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintr.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintr.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 0110 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintz.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintz.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 0110 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintx.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintx.f32";
    operands = ["cc:itcond", "vd:sreg", "vm:sreg"];
    encoding = "1110 11101 vd[0] 11 0111 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmaxnm.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmaxnm.f32";
    operands = ["cc:outside", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1111 1110 1 vd[0] 00 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vn", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vminnm.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vminnm.f32";
    operands = ["cc:outside", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1111 1110 1 vd[0] 00 vn[4:1] vd[4:1] 1010 vn[0] 1 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["fpscr", "vn", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vseleq.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vseleq.f32";
    operands = ["cc:outside", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1111 1110 0 vd[0] 00 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["apsr", "vn", "vm"];
    writes = ["vd"];
    builtin = false;
}

instruction "vselvs.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vselvs.f32";
    operands = ["cc:outside", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1111 1110 0 vd[0] 01 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["apsr", "vn", "vm"];
    writes = ["vd"];
    builtin = false;
}

instruction "vselge.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vselge.f32";
    operands = ["cc:outside", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1111 1110 0 vd[0] 10 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["apsr", "vn", "vm"];
    writes = ["vd"];
    builtin = false;
}

instruction "vselgt.f32/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vselgt.f32";
    operands = ["cc:outside", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "1111 1110 0 vd[0] 11 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["fpv5-sp-d16", "fpv5-d16"];
    reads = ["apsr", "vn", "vm"];
    writes = ["vd"];
    builtin = false;
}

instruction "vrinta.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrinta.f64";
    operands = ["cc:outside", "vd:dreg", "vm:dreg"];
    encoding = "1111 11101 vd[4] 11 1000 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvta.u32.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvta.u32.f64";
    operands = ["cc:outside", "vd:sreg", "vm:dreg"];
    encoding = "1111 11101 vd[0] 11 1100 vd[4:1] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvta.s32.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvta.s32.f64";
    operands = ["cc:outside", "vd:sreg", "vm:dreg"];
    encoding = "1111 11101 vd[0] 11 1100 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintn.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintn.f64";
    operands = ["cc:outside", "vd:dreg", "vm:dreg"];
    encoding = "1111 11101 vd[4] 11 1001 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtn.u32.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtn.u32.f64";
    operands = ["cc:outside", "vd:sreg", "vm:dreg"];
    encoding = "1111 11101 vd[0] 11 1101 vd[4:1] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtn.s32.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtn.s32.f64";
    operands = ["cc:outside", "vd:sreg", "vm:dreg"];
    encoding = "1111 11101 vd[0] 11 1101 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintp.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintp.f64";
    operands = ["cc:outside", "vd:dreg", "vm:dreg"];
    encoding = "1111 11101 vd[4] 11 1010 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtp.u32.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtp.u32.f64";
    operands = ["cc:outside", "vd:sreg", "vm:dreg"];
    encoding = "1111 11101 vd[0] 11 1110 vd[4:1] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtp.s32.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtp.s32.f64";
    operands = ["cc:outside", "vd:sreg", "vm:dreg"];
    encoding = "1111 11101 vd[0] 11 1110 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintm.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintm.f64";
    operands = ["cc:outside", "vd:dreg", "vm:dreg"];
    encoding = "1111 11101 vd[4] 11 1011 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtm.u32.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtm.u32.f64";
    operands = ["cc:outside", "vd:sreg", "vm:dreg"];
    encoding = "1111 11101 vd[0] 11 1111 vd[4:1] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtm.s32.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtm.s32.f64";
    operands = ["cc:outside", "vd:sreg", "vm:dreg"];
    encoding = "1111 11101 vd[0] 11 1111 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintr.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintr.f64";
    operands = ["cc:itcond", "vd:dreg", "vm:dreg"];
    encoding = "1110 11101 vd[4] 11 0110 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintz.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintz.f64";
    operands = ["cc:itcond", "vd:dreg", "vm:dreg"];
    encoding = "1110 11101 vd[4] 11 0110 vd[3:0] 1011 11 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vrintx.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vrintx.f64";
    operands = ["cc:itcond", "vd:dreg", "vm:dreg"];
    encoding = "1110 11101 vd[4] 11 0111 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmaxnm.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vmaxnm.f64";
    operands = ["cc:outside", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1111 1110 1 vd[4] 00 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vn", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vminnm.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vminnm.f64";
    operands = ["cc:outside", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1111 1110 1 vd[4] 00 vn[3:0] vd[3:0] 1011 vn[4] 1 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["fpscr", "vn", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vseleq.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vseleq.f64";
    operands = ["cc:outside", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1111 1110 0 vd[4] 00 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["apsr", "vn", "vm"];
    writes = ["vd"];
    builtin = false;
}

instruction "vselvs.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vselvs.f64";
    operands = ["cc:outside", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1111 1110 0 vd[4] 01 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["apsr", "vn", "vm"];
    writes = ["vd"];
    builtin = false;
}

instruction "vselge.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vselge.f64";
    operands = ["cc:outside", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1111 1110 0 vd[4] 10 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["apsr", "vn", "vm"];
    writes = ["vd"];
    builtin = false;
}

instruction "vselgt.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vselgt.f64";
    operands = ["cc:outside", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "1111 1110 0 vd[4] 11 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["apsr", "vn", "vm"];
    writes = ["vd"];
    builtin = false;
}

instruction "vcvtb.f64.f16/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtb.f64.f16";
    operands = ["cc:itcond", "vd:dreg", "vm:sreg"];
    encoding = "1110 11101 vd[4] 11 0010 vd[3:0] 1011 01 vm[0] 0 vm[4:1]";
    features = ["fpv5-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtb.f16.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtb.f16.f64";
    operands = ["cc:itcond", "vd:sreg", "vm:dreg"];
    encoding = "1110 11101 vd[0] 11 0011 vd[4:1] 1011 01 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["apsr", "fpscr", "vd", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtt.f64.f16/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtt.f64.f16";
    operands = ["cc:itcond", "vd:dreg", "vm:sreg"];
    encoding = "1110 11101 vd[4] 11 0010 vd[3:0] 1011 11 vm[0] 0 vm[4:1]";
    features = ["fpv5-d16"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtt.f16.f64/t32/m" {
    architecture = "arm";
    isa_mode = "thumb";
    mnemonic = "vcvtt.f16.f64";
    operands = ["cc:itcond", "vd:sreg", "vm:dreg"];
    encoding = "1110 11101 vd[0] 11 0011 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["fpv5-d16"];
    reads = ["apsr", "fpscr", "vd", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}
