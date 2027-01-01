# A32, Arm DDI 0406C.d chapters A5, A7, A8 and B9.
# The condition suffix is an operand. al and uncond constrain the prefix.
# The shifter and address parsers return the packed fields of their modes.

# Data processing, shifts, multiply and multiply accumulate.

instruction "and/reg" {
    architecture = "arm";
    mnemonic = "and";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0000 0 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd"];
}

instruction "and/imm" {
    architecture = "arm";
    mnemonic = "and";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0000 0 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "ands/reg" {
    architecture = "arm";
    mnemonic = "ands";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0000 1 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "ands/imm" {
    architecture = "arm";
    mnemonic = "ands";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0000 1 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "eor/reg" {
    architecture = "arm";
    mnemonic = "eor";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0001 0 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd"];
}

instruction "eor/imm" {
    architecture = "arm";
    mnemonic = "eor";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0001 0 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "eors/reg" {
    architecture = "arm";
    mnemonic = "eors";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0001 1 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "eors/imm" {
    architecture = "arm";
    mnemonic = "eors";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0001 1 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sub/reg" {
    architecture = "arm";
    mnemonic = "sub";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0010 0 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd"];
}

instruction "sub/imm" {
    architecture = "arm";
    mnemonic = "sub";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0010 0 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "subs/reg" {
    architecture = "arm";
    mnemonic = "subs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0010 1 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "subs/imm" {
    architecture = "arm";
    mnemonic = "subs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0010 1 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "rsb/reg" {
    architecture = "arm";
    mnemonic = "rsb";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0011 0 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd"];
}

instruction "rsb/imm" {
    architecture = "arm";
    mnemonic = "rsb";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0011 0 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "rsbs/reg" {
    architecture = "arm";
    mnemonic = "rsbs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0011 1 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "rsbs/imm" {
    architecture = "arm";
    mnemonic = "rsbs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0011 1 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "add/reg" {
    architecture = "arm";
    mnemonic = "add";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0100 0 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd"];
}

instruction "add/imm" {
    architecture = "arm";
    mnemonic = "add";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0100 0 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "adds/reg" {
    architecture = "arm";
    mnemonic = "adds";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0100 1 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "adds/imm" {
    architecture = "arm";
    mnemonic = "adds";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0100 1 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "adc/reg" {
    architecture = "arm";
    mnemonic = "adc";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0101 0 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd"];
    builtin = false;
}

instruction "adc/imm" {
    architecture = "arm";
    mnemonic = "adc";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0101 0 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "adcs/reg" {
    architecture = "arm";
    mnemonic = "adcs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0101 1 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "adcs/imm" {
    architecture = "arm";
    mnemonic = "adcs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0101 1 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sbc/reg" {
    architecture = "arm";
    mnemonic = "sbc";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0110 0 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd"];
    builtin = false;
}

instruction "sbc/imm" {
    architecture = "arm";
    mnemonic = "sbc";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0110 0 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "sbcs/reg" {
    architecture = "arm";
    mnemonic = "sbcs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0110 1 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sbcs/imm" {
    architecture = "arm";
    mnemonic = "sbcs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0110 1 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "rsc/reg" {
    architecture = "arm";
    mnemonic = "rsc";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0111 0 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd"];
    builtin = false;
}

instruction "rsc/imm" {
    architecture = "arm";
    mnemonic = "rsc";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0111 0 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "rscs/reg" {
    architecture = "arm";
    mnemonic = "rscs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 0111 1 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "rscs/imm" {
    architecture = "arm";
    mnemonic = "rscs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 0111 1 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "tst/reg" {
    architecture = "arm";
    mnemonic = "tst";
    operands = ["cc:cond", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1000 1 rn:4 0000 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["apsr"];
    builtin = false;
}

instruction "tst/imm" {
    architecture = "arm";
    mnemonic = "tst";
    operands = ["cc:cond", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 1000 1 rn:4 0000 imm:12";
    reads = ["apsr", "rn"];
    writes = ["apsr"];
    builtin = false;
}

instruction "teq/reg" {
    architecture = "arm";
    mnemonic = "teq";
    operands = ["cc:cond", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1001 1 rn:4 0000 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["apsr"];
    builtin = false;
}

instruction "teq/imm" {
    architecture = "arm";
    mnemonic = "teq";
    operands = ["cc:cond", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 1001 1 rn:4 0000 imm:12";
    reads = ["apsr", "rn"];
    writes = ["apsr"];
    builtin = false;
}

instruction "cmp/reg" {
    architecture = "arm";
    mnemonic = "cmp";
    operands = ["cc:cond", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1010 1 rn:4 0000 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["apsr"];
    builtin = false;
}

instruction "cmp/imm" {
    architecture = "arm";
    mnemonic = "cmp";
    operands = ["cc:cond", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 1010 1 rn:4 0000 imm:12";
    reads = ["apsr", "rn"];
    writes = ["apsr"];
    builtin = false;
}

instruction "cmn/reg" {
    architecture = "arm";
    mnemonic = "cmn";
    operands = ["cc:cond", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1011 1 rn:4 0000 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["apsr"];
    builtin = false;
}

instruction "cmn/imm" {
    architecture = "arm";
    mnemonic = "cmn";
    operands = ["cc:cond", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 1011 1 rn:4 0000 imm:12";
    reads = ["apsr", "rn"];
    writes = ["apsr"];
    builtin = false;
}

instruction "orr/reg" {
    architecture = "arm";
    mnemonic = "orr";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1100 0 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd"];
}

instruction "orr/imm" {
    architecture = "arm";
    mnemonic = "orr";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 1100 0 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "orrs/reg" {
    architecture = "arm";
    mnemonic = "orrs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1100 1 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "orrs/imm" {
    architecture = "arm";
    mnemonic = "orrs";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 1100 1 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "mov/reg" {
    architecture = "arm";
    mnemonic = "mov";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1101 0 0000 rd:4 sh:8 rm:4";
    reads = ["apsr", "rm", "shift_register"];
    writes = ["rd"];
}

instruction "mov/imm" {
    architecture = "arm";
    mnemonic = "mov";
    operands = ["cc:cond", "rd:gpr", "imm:modified"];
    encoding = "cc:4 001 1101 0 0000 rd:4 imm:12";
    reads = ["apsr"];
    writes = ["rd"];
    builtin = false;
}

instruction "movs/reg" {
    architecture = "arm";
    mnemonic = "movs";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1101 1 0000 rd:4 sh:8 rm:4";
    reads = ["apsr", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "movs/imm" {
    architecture = "arm";
    mnemonic = "movs";
    operands = ["cc:cond", "rd:gpr", "imm:modified"];
    encoding = "cc:4 001 1101 1 0000 rd:4 imm:12";
    reads = ["apsr"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "bic/reg" {
    architecture = "arm";
    mnemonic = "bic";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1110 0 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd"];
}

instruction "bic/imm" {
    architecture = "arm";
    mnemonic = "bic";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 1110 0 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "bics/reg" {
    architecture = "arm";
    mnemonic = "bics";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1110 1 rn:4 rd:4 sh:8 rm:4";
    reads = ["apsr", "rn", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "bics/imm" {
    architecture = "arm";
    mnemonic = "bics";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "imm:modified"];
    encoding = "cc:4 001 1110 1 rn:4 rd:4 imm:12";
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "mvn/reg" {
    architecture = "arm";
    mnemonic = "mvn";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1111 0 0000 rd:4 sh:8 rm:4";
    reads = ["apsr", "rm", "shift_register"];
    writes = ["rd"];
}

instruction "mvn/imm" {
    architecture = "arm";
    mnemonic = "mvn";
    operands = ["cc:cond", "rd:gpr", "imm:modified"];
    encoding = "cc:4 001 1111 0 0000 rd:4 imm:12";
    reads = ["apsr"];
    writes = ["rd"];
    builtin = false;
}

instruction "mvns/reg" {
    architecture = "arm";
    mnemonic = "mvns";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "sh:shift=0"];
    encoding = "cc:4 000 1111 1 0000 rd:4 sh:8 rm:4";
    reads = ["apsr", "rm", "shift_register"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "mvns/imm" {
    architecture = "arm";
    mnemonic = "mvns";
    operands = ["cc:cond", "rd:gpr", "imm:modified"];
    encoding = "cc:4 001 1111 1 0000 rd:4 imm:12";
    reads = ["apsr"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "movw" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "imm:half"];
    encoding = "cc:4 00110000 imm[15:12] rd:4 imm[11:0]";
    features = ["v7-a"];
    reads = ["apsr"];
    writes = ["rd"];
    builtin = false;
}

instruction "movt" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "imm:half"];
    encoding = "cc:4 00110100 imm[15:12] rd:4 imm[11:0]";
    features = ["v7-a"];
    reads = ["apsr", "rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "mul" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 0000 rd:4 0000 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "muls" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 0001 rd:4 0000 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "mla" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0000 0010 rd:4 ra:4 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "mlas" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0000 0011 rd:4 ra:4 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "mls" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0000 0110 rd:4 ra:4 rm:4 1001 rn:4";
    features = ["v7-a"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "umaal" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 0100 hi:4 lo:4 rm:4 1001 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "umull" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 1000 hi:4 lo:4 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "umulls" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 1001 hi:4 lo:4 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm"];
    writes = ["lo", "hi", "apsr"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "umlal" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 1010 hi:4 lo:4 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "umlals" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 1011 hi:4 lo:4 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi", "apsr"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smull" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 1100 hi:4 lo:4 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smulls" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 1101 hi:4 lo:4 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm"];
    writes = ["lo", "hi", "apsr"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smlal" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 1110 hi:4 lo:4 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "smlals" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0000 1111 hi:4 lo:4 rm:4 1001 rn:4";
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi", "apsr"];
    constraints = ["lo-hi != 0"];
    builtin = false;
}

instruction "sdiv" {
    latency = 10;
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 01110001 rd:4 1111 rm:4 0001 rn:4";
    features = ["idiv"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "udiv" {
    latency = 10;
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 01110011 rd:4 1111 rm:4 0001 rn:4";
    features = ["idiv"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "qadd" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "rn:gpr"];
    encoding = "cc:4 00010 00 0 rn:4 rd:4 00000101 rm:4";
    features = ["v5te"];
    reads = ["apsr", "rm", "rn"];
    writes = ["rd", "apsr"];
}

instruction "qsub" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "rn:gpr"];
    encoding = "cc:4 00010 01 0 rn:4 rd:4 00000101 rm:4";
    features = ["v5te"];
    reads = ["apsr", "rm", "rn"];
    writes = ["rd", "apsr"];
}

instruction "qdadd" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "rn:gpr"];
    encoding = "cc:4 00010 10 0 rn:4 rd:4 00000101 rm:4";
    features = ["v5te"];
    reads = ["apsr", "rm", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qdsub" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "rn:gpr"];
    encoding = "cc:4 00010 11 0 rn:4 rd:4 00000101 rm:4";
    features = ["v5te"];
    reads = ["apsr", "rm", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlabb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 00010 00 0 rd:4 ra:4 rm:4 1000 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlabt" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 00010 00 0 rd:4 ra:4 rm:4 1100 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlatb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 00010 00 0 rd:4 ra:4 rm:4 1010 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlatt" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 00010 00 0 rd:4 ra:4 rm:4 1110 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlawb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 00010 01 0 rd:4 ra:4 rm:4 1000 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlawt" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 00010 01 0 rd:4 ra:4 rm:4 1100 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smulwb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 00010 01 0 rd:4 0000 rm:4 1010 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smulwt" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 00010 01 0 rd:4 0000 rm:4 1110 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smlalbb" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 00010 10 0 hi:4 lo:4 rm:4 1000 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    builtin = false;
}

instruction "smlalbt" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 00010 10 0 hi:4 lo:4 rm:4 1100 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    builtin = false;
}

instruction "smlaltb" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 00010 10 0 hi:4 lo:4 rm:4 1010 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    builtin = false;
}

instruction "smlaltt" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 00010 10 0 hi:4 lo:4 rm:4 1110 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    builtin = false;
}

instruction "smulbb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 00010 11 0 rd:4 0000 rm:4 1000 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smulbt" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 00010 11 0 rd:4 0000 rm:4 1100 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smultb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 00010 11 0 rd:4 0000 rm:4 1010 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smultt" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 00010 11 0 rd:4 0000 rm:4 1110 rn:4";
    features = ["v5te"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smlad" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0111 0000 rd:4 ra:4 rm:4 000 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smladx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0111 0000 rd:4 ra:4 rm:4 001 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smuad" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 0000 rd:4 1111 rm:4 000 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smuadx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 0000 rd:4 1111 rm:4 001 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlsd" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0111 0000 rd:4 ra:4 rm:4 010 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlsdx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0111 0000 rd:4 ra:4 rm:4 011 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smusd" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 0000 rd:4 1111 rm:4 010 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smusdx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 0000 rd:4 1111 rm:4 011 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "smlald" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 0100 hi:4 lo:4 rm:4 000 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    builtin = false;
}

instruction "smlaldx" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 0100 hi:4 lo:4 rm:4 001 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    builtin = false;
}

instruction "smlsld" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 0100 hi:4 lo:4 rm:4 010 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    builtin = false;
}

instruction "smlsldx" {
    architecture = "arm";
    operands = ["cc:cond", "lo:gpr", "hi:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 0100 hi:4 lo:4 rm:4 011 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "lo", "hi"];
    writes = ["lo", "hi"];
    builtin = false;
}

instruction "smmla" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0111 0101 rd:4 ra:4 rm:4 000 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "smmlar" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0111 0101 rd:4 ra:4 rm:4 001 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "smmul" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 0101 rd:4 1111 rm:4 000 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smmulr" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 0101 rd:4 1111 rm:4 001 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "smmls" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0111 0101 rd:4 ra:4 rm:4 110 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "smmlsr" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0111 0101 rd:4 ra:4 rm:4 111 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "usad8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0111 1000 rd:4 1111 rm:4 000 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "usada8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "ra:gpr"];
    encoding = "cc:4 0111 1000 rd:4 ra:4 rm:4 000 1 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm", "ra"];
    writes = ["rd"];
    builtin = false;
}

# Parallel arithmetic, pack, extend, reverse and bit fields.

instruction "sadd16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0001 rn:4 rd:4 1111 000 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sasx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0001 rn:4 rd:4 1111 001 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "ssax" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0001 rn:4 rd:4 1111 010 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "ssub16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0001 rn:4 rd:4 1111 011 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sadd8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0001 rn:4 rd:4 1111 100 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "ssub8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0001 rn:4 rd:4 1111 111 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "qadd16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0010 rn:4 rd:4 1111 000 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
}

instruction "qasx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0010 rn:4 rd:4 1111 001 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "qsax" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0010 rn:4 rd:4 1111 010 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "qsub16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0010 rn:4 rd:4 1111 011 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
}

instruction "qadd8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0010 rn:4 rd:4 1111 100 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
}

instruction "qsub8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0010 rn:4 rd:4 1111 111 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
}

instruction "shadd16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0011 rn:4 rd:4 1111 000 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shasx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0011 rn:4 rd:4 1111 001 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shsax" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0011 rn:4 rd:4 1111 010 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shsub16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0011 rn:4 rd:4 1111 011 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shadd8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0011 rn:4 rd:4 1111 100 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "shsub8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0011 rn:4 rd:4 1111 111 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uadd16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0101 rn:4 rd:4 1111 000 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "uasx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0101 rn:4 rd:4 1111 001 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "usax" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0101 rn:4 rd:4 1111 010 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "usub16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0101 rn:4 rd:4 1111 011 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "uadd8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0101 rn:4 rd:4 1111 100 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "usub8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0101 rn:4 rd:4 1111 111 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "uqadd16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0110 rn:4 rd:4 1111 000 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uqasx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0110 rn:4 rd:4 1111 001 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uqsax" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0110 rn:4 rd:4 1111 010 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uqsub16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0110 rn:4 rd:4 1111 011 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uqadd8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0110 rn:4 rd:4 1111 100 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uqsub8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0110 rn:4 rd:4 1111 111 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhadd16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0111 rn:4 rd:4 1111 000 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhasx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0111 rn:4 rd:4 1111 001 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhsax" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0111 rn:4 rd:4 1111 010 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhsub16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0111 rn:4 rd:4 1111 011 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhadd8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0111 rn:4 rd:4 1111 100 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uhsub8" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 0110 0111 rn:4 rd:4 1111 111 1 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sel" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr"];
    encoding = "cc:4 01101000 rn:4 rd:4 11111011 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "pkhbt" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:lsl=0"];
    encoding = "cc:4 01101000 rn:4 rd:4 sh:5 001 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "ssat" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "imm:uimm5", "rn:gpr", "sh:satshift=0"];
    encoding = "cc:4 0110101 imm:5 rd:4 sh:6 01 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "ssat16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "imm:uimm4", "rn:gpr"];
    encoding = "cc:4 01101010 imm:4 rd:4 11110011 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "sxtb16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101000 1111 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "sxtab16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101000 rn:4 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sxtb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101010 1111 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "sxtab" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101010 rn:4 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "sxth" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101011 1111 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "sxtah" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101011 rn:4 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "pkhtb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "sh:asr"];
    encoding = "cc:4 01101000 rn:4 rd:4 sh:5 101 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "usat" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "imm:uimm5", "rn:gpr", "sh:satshift=0"];
    encoding = "cc:4 0110111 imm:5 rd:4 sh:6 01 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "usat16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "imm:uimm4", "rn:gpr"];
    encoding = "cc:4 01101110 imm:4 rd:4 11110011 rn:4";
    features = ["v6"];
    reads = ["apsr", "rn"];
    writes = ["rd", "apsr"];
    builtin = false;
}

instruction "uxtb16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101100 1111 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "uxtab16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101100 rn:4 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uxtb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101110 1111 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "uxtab" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101110 rn:4 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "uxth" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101111 1111 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "uxtah" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "rm:gpr", "rot:rotation=0"];
    encoding = "cc:4 01101111 rn:4 rd:4 rot:2 000111 rm:4";
    features = ["v6"];
    reads = ["apsr", "rn", "rm"];
    writes = ["rd"];
    builtin = false;
}

instruction "rev" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr"];
    encoding = "cc:4 011010111111 rd:4 11110011 rm:4";
    features = ["v6"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "rev16" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr"];
    encoding = "cc:4 011010111111 rd:4 11111011 rm:4";
    features = ["v6"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "rbit" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr"];
    encoding = "cc:4 011011111111 rd:4 11110011 rm:4";
    features = ["v7-a"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "revsh" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr"];
    encoding = "cc:4 011011111111 rd:4 11111011 rm:4";
    features = ["v6"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "clz" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rm:gpr"];
    encoding = "cc:4 000101101111 rd:4 11110001 rm:4";
    features = ["v5t"];
    reads = ["apsr", "rm"];
    writes = ["rd"];
}

instruction "sbfx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "lsb:uimm5", "width:uimm5"];
    encoding = "cc:4 0111101 width:5 rd:4 lsb:5 101 rn:4";
    features = ["v7-a"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "ubfx" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "lsb:uimm5", "width:uimm5"];
    encoding = "cc:4 0111111 width:5 rd:4 lsb:5 101 rn:4";
    features = ["v7-a"];
    reads = ["apsr", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "bfi" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rn:gpr", "lsb:uimm5", "width:uimm5"];
    encoding = "cc:4 0111110 width:5 rd:4 lsb:5 001 rn:4";
    features = ["v7-a"];
    reads = ["apsr", "rd", "rn"];
    writes = ["rd"];
    builtin = false;
}

instruction "bfc" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "lsb:uimm5", "width:uimm5"];
    encoding = "cc:4 0111110 width:5 rd:4 lsb:5 001 1111";
    features = ["v7-a"];
    reads = ["apsr", "rd"];
    writes = ["rd"];
    builtin = false;
}

# Data transfers, register lists and synchronization.

instruction "str" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 0 mem.offset[12] 0 mem.base:4 rt:4 mem.offset[11:0]";
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "strt" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 0 mem.offset[12] 0 mem.base:4 rt:4 mem.offset[11:0]";
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "strb" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 1 mem.offset[12] 0 mem.base:4 rt:4 mem.offset[11:0]";
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "strbt" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 1 mem.offset[12] 0 mem.base:4 rt:4 mem.offset[11:0]";
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "ldr" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 0 mem.offset[12] 1 mem.base:4 rt:4 mem.offset[11:0]";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrt" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 0 mem.offset[12] 1 mem.base:4 rt:4 mem.offset[11:0]";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrb" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 1 mem.offset[12] 1 mem.base:4 rt:4 mem.offset[11:0]";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrbt" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 1 mem.offset[12] 1 mem.base:4 rt:4 mem.offset[11:0]";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "strh" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:extra"];
    encoding = "cc:4 000 mem.offset[11:8] 0 mem.base:4 rt:4 mem.offset[7:4] 1011 mem.offset[3:0]";
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "strht" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:extra"];
    encoding = "cc:4 000 mem.offset[11:8] 0 mem.base:4 rt:4 mem.offset[7:4] 1011 mem.offset[3:0]";
    features = ["v6"];
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "ldrh" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:extra"];
    encoding = "cc:4 000 mem.offset[11:8] 1 mem.base:4 rt:4 mem.offset[7:4] 1011 mem.offset[3:0]";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrht" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:extra"];
    encoding = "cc:4 000 mem.offset[11:8] 1 mem.base:4 rt:4 mem.offset[7:4] 1011 mem.offset[3:0]";
    features = ["v6"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrsb" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:extra"];
    encoding = "cc:4 000 mem.offset[11:8] 1 mem.base:4 rt:4 mem.offset[7:4] 1101 mem.offset[3:0]";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrsbt" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:extra"];
    encoding = "cc:4 000 mem.offset[11:8] 1 mem.base:4 rt:4 mem.offset[7:4] 1101 mem.offset[3:0]";
    features = ["v6"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrsh" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:extra"];
    encoding = "cc:4 000 mem.offset[11:8] 1 mem.base:4 rt:4 mem.offset[7:4] 1111 mem.offset[3:0]";
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrsht" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:extra"];
    encoding = "cc:4 000 mem.offset[11:8] 1 mem.base:4 rt:4 mem.offset[7:4] 1111 mem.offset[3:0]";
    features = ["v6"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "ldrd" {
    architecture = "arm";
    operands = ["cc:cond", "rt:pair", "mem:extra"];
    encoding = "cc:4 000 mem.offset[11:8] 0 mem.base:4 rt:4 mem.offset[7:4] 1101 mem.offset[3:0]";
    features = ["v5te"];
    reads = ["apsr", "mem.base", "index", "memory"];
    writes = ["rt", "mem.base"];
    builtin = false;
}

instruction "strd" {
    architecture = "arm";
    operands = ["cc:cond", "rt:pair", "mem:extra"];
    encoding = "cc:4 000 mem.offset[11:8] 0 mem.base:4 rt:4 mem.offset[7:4] 1111 mem.offset[3:0]";
    features = ["v5te"];
    reads = ["apsr", "mem.base", "index", "rt"];
    writes = ["memory", "mem.base"];
    builtin = false;
}

instruction "stmda" {
    architecture = "arm";
    operands = ["cc:cond", "rn:multiple", "regs:list"];
    encoding = "cc:4 100 00 regs[16] rn.offset:1 0 rn.base:4 regs[15:0]";
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "stmia" {
    architecture = "arm";
    operands = ["cc:cond", "rn:multiple", "regs:list"];
    encoding = "cc:4 100 01 regs[16] rn.offset:1 0 rn.base:4 regs[15:0]";
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "stmdb" {
    architecture = "arm";
    operands = ["cc:cond", "rn:multiple", "regs:list"];
    encoding = "cc:4 100 10 regs[16] rn.offset:1 0 rn.base:4 regs[15:0]";
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "stmib" {
    architecture = "arm";
    operands = ["cc:cond", "rn:multiple", "regs:list"];
    encoding = "cc:4 100 11 regs[16] rn.offset:1 0 rn.base:4 regs[15:0]";
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "strex" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rt:gpr", "mem:base"];
    encoding = "cc:4 00011 000 mem.base:4 rd:4 11111001 rt:4";
    features = ["v6"];
    reads = ["apsr", "mem.base", "rt", "exclusive"];
    writes = ["rd", "memory", "exclusive"];
    constraints = ["rd < 15", "rt < 15", "rd-rt != 0"];
    builtin = false;
}

instruction "strexd" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rt:pair", "mem:base"];
    encoding = "cc:4 00011 010 mem.base:4 rd:4 11111001 rt:4";
    features = ["v6k"];
    reads = ["apsr", "mem.base", "rt", "exclusive"];
    writes = ["rd", "memory", "exclusive"];
    constraints = ["rd < 15", "rt < 15", "rd-rt != 0", "rd-rt != 1"];
    builtin = false;
}

instruction "strexb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rt:gpr", "mem:base"];
    encoding = "cc:4 00011 100 mem.base:4 rd:4 11111001 rt:4";
    features = ["v6k"];
    reads = ["apsr", "mem.base", "rt", "exclusive"];
    writes = ["rd", "memory", "exclusive"];
    constraints = ["rd < 15", "rt < 15", "rd-rt != 0"];
    builtin = false;
}

instruction "strexh" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rt:gpr", "mem:base"];
    encoding = "cc:4 00011 110 mem.base:4 rd:4 11111001 rt:4";
    features = ["v6k"];
    reads = ["apsr", "mem.base", "rt", "exclusive"];
    writes = ["rd", "memory", "exclusive"];
    constraints = ["rd < 15", "rt < 15", "rd-rt != 0"];
    builtin = false;
}

instruction "swp" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rt:gpr", "mem:base"];
    encoding = "cc:4 00010000 mem.base:4 rd:4 00001001 rt:4";
    reads = ["apsr", "rt", "mem.base", "memory"];
    writes = ["rd", "memory"];
    builtin = false;
}

instruction "ldmda" {
    architecture = "arm";
    operands = ["cc:cond", "rn:multiple", "regs:list"];
    encoding = "cc:4 100 00 regs[16] rn.offset:1 1 rn.base:4 regs[15:0]";
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "ldmia" {
    architecture = "arm";
    operands = ["cc:cond", "rn:multiple", "regs:list"];
    encoding = "cc:4 100 01 regs[16] rn.offset:1 1 rn.base:4 regs[15:0]";
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "ldmdb" {
    architecture = "arm";
    operands = ["cc:cond", "rn:multiple", "regs:list"];
    encoding = "cc:4 100 10 regs[16] rn.offset:1 1 rn.base:4 regs[15:0]";
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "ldmib" {
    architecture = "arm";
    operands = ["cc:cond", "rn:multiple", "regs:list"];
    encoding = "cc:4 100 11 regs[16] rn.offset:1 1 rn.base:4 regs[15:0]";
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "ldrex" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:base"];
    encoding = "cc:4 00011 001 mem.base:4 rt:4 111110011111";
    features = ["v6"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "exclusive"];
    constraints = ["rt < 15"];
    builtin = false;
}

instruction "ldrexd" {
    architecture = "arm";
    operands = ["cc:cond", "rt:pair", "mem:base"];
    encoding = "cc:4 00011 011 mem.base:4 rt:4 111110011111";
    features = ["v6k"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "exclusive"];
    constraints = ["rt < 15"];
    builtin = false;
}

instruction "ldrexb" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:base"];
    encoding = "cc:4 00011 101 mem.base:4 rt:4 111110011111";
    features = ["v6k"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "exclusive"];
    constraints = ["rt < 15"];
    builtin = false;
}

instruction "ldrexh" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "mem:base"];
    encoding = "cc:4 00011 111 mem.base:4 rt:4 111110011111";
    features = ["v6k"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["rt", "exclusive"];
    constraints = ["rt < 15"];
    builtin = false;
}

instruction "swpb" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "rt:gpr", "mem:base"];
    encoding = "cc:4 00010100 mem.base:4 rd:4 00001001 rt:4";
    reads = ["apsr", "rt", "mem.base", "memory"];
    writes = ["rd", "memory"];
    builtin = false;
}

instruction "pld" {
    architecture = "arm";
    operands = ["cc:uncond", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 1 mem.offset[12] 1 mem.base:4 1111 mem.offset[11:0]";
    features = ["v5te"];
    reads = ["mem.base", "index"];
    builtin = false;
}

instruction "pli" {
    architecture = "arm";
    operands = ["cc:uncond", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 1 mem.offset[12] 1 mem.base:4 1111 mem.offset[11:0]";
    features = ["v7-a"];
    reads = ["mem.base", "index"];
    builtin = false;
}

# Control flow, status, hints and barriers.

instruction "b" {
    architecture = "arm";
    operands = ["cc:cond", "dest:branch"];
    encoding = "cc:4 1010 dest:24";
    reads = ["apsr"];
    writes = ["r15"];
    builtin = false;
}

instruction "bx" {
    architecture = "arm";
    operands = ["cc:cond", "rm:gpr"];
    encoding = "cc:4 00010010111111111111 0001 rm:4";
    reads = ["apsr", "rm"];
    writes = ["r15"];
    builtin = false;
}

instruction "bl" {
    architecture = "arm";
    operands = ["cc:cond", "dest:branch"];
    encoding = "cc:4 1011 dest:24";
    reads = ["apsr"];
    writes = ["r15", "r14"];
    builtin = false;
}

instruction "blx/reg" {
    architecture = "arm";
    mnemonic = "blx";
    operands = ["cc:cond", "rm:gpr"];
    encoding = "cc:4 00010010111111111111 0011 rm:4";
    features = ["v5t"];
    reads = ["apsr", "rm"];
    writes = ["r15", "r14"];
    builtin = false;
}

instruction "blx/imm" {
    architecture = "arm";
    mnemonic = "blx";
    operands = ["cc:uncond", "dest:exchange"];
    encoding = "cc:4 101 dest[0] dest[24:1]";
    features = ["v5t"];
    writes = ["r14", "r15"];
    builtin = false;
}

instruction "svc" {
    architecture = "arm";
    operands = ["cc:cond", "imm:uimm24"];
    encoding = "cc:4 1111 imm:24";
    reads = ["apsr", "memory"];
    writes = ["system", "memory"];
    volatile = true;
}

instruction "bkpt" {
    architecture = "arm";
    operands = ["cc:al", "imm:uimm16"];
    encoding = "cc:4 00010010 imm[15:4] 0111 imm[3:0]";
    features = ["v5t"];
    writes = ["trap"];
    builtin = false;
}

instruction "udf" {
    architecture = "arm";
    operands = ["cc:al", "imm:uimm16"];
    encoding = "cc:4 01111111 imm[15:4] 1111 imm[3:0]";
    writes = ["trap"];
    builtin = false;
}

instruction "mrs" {
    architecture = "arm";
    operands = ["cc:cond", "rd:gpr", "psr:status"];
    encoding = "cc:4 00010 psr:1 00 1111 rd:4 000000000000";
    reads = ["apsr", "status"];
    writes = ["rd"];
    builtin = false;
}

instruction "msr/reg" {
    architecture = "arm";
    mnemonic = "msr";
    operands = ["cc:cond", "psr:mask", "rm:gpr"];
    encoding = "cc:4 00010 psr[4] 10 psr[3:0] 1111 00000000 rm:4";
    reads = ["apsr", "rm"];
    writes = ["apsr", "status"];
    builtin = false;
}

instruction "msr/imm" {
    architecture = "arm";
    mnemonic = "msr";
    operands = ["cc:cond", "psr:mask", "imm:modified"];
    encoding = "cc:4 00110 psr[4] 10 psr[3:0] 1111 imm:12";
    reads = ["apsr"];
    writes = ["apsr", "status"];
    builtin = false;
}

instruction "nop" {
    architecture = "arm";
    operands = ["cc:cond"];
    encoding = "cc:4 0011001000001111000000000000";
    features = ["v6k"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "yield" {
    architecture = "arm";
    operands = ["cc:cond"];
    encoding = "cc:4 0011001000001111000000000001";
    features = ["v6k"];
    reads = ["apsr"];
    writes = ["system"];
}

instruction "wfe" {
    architecture = "arm";
    operands = ["cc:cond"];
    encoding = "cc:4 0011001000001111000000000010";
    features = ["v6k"];
    reads = ["apsr"];
    writes = ["system"];
}

instruction "wfi" {
    architecture = "arm";
    operands = ["cc:cond"];
    encoding = "cc:4 0011001000001111000000000011";
    features = ["v6k"];
    reads = ["apsr"];
    writes = ["system"];
}

instruction "sev" {
    architecture = "arm";
    operands = ["cc:cond"];
    encoding = "cc:4 0011001000001111000000000100";
    features = ["v6k"];
    reads = ["apsr"];
    writes = ["system"];
}

instruction "dbg" {
    architecture = "arm";
    operands = ["cc:cond", "imm:uimm4"];
    encoding = "cc:4 001100100000111100001111 imm:4";
    features = ["v7-a"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "clrex" {
    architecture = "arm";
    operands = ["cc:uncond"];
    encoding = "cc:4 0101011111111111000000011111";
    features = ["v6k"];
    writes = ["exclusive"];
}

instruction "dsb" {
    architecture = "arm";
    operands = ["cc:uncond", "option:barrier=15"];
    encoding = "cc:4 010101111111111100000100 option:4";
    features = ["v7-a"];
    reads = ["memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "dmb" {
    architecture = "arm";
    operands = ["cc:uncond", "option:barrier=15"];
    encoding = "cc:4 010101111111111100000101 option:4";
    features = ["v7-a"];
    reads = ["memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "isb" {
    architecture = "arm";
    operands = ["cc:uncond", "option:barrier=15"];
    encoding = "cc:4 010101111111111100000110 option:4";
    features = ["v7-a"];
    reads = ["memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "setend" {
    architecture = "arm";
    operands = ["cc:uncond", "order:endian"];
    encoding = "cc:4 0001000000010000 00 order:1 000000000";
    features = ["v6"];
    writes = ["status"];
    builtin = false;
}

instruction "cps" {
    architecture = "arm";
    operands = ["cc:uncond", "mode:uimm5"];
    encoding = "cc:4 00010000001000000000 000 mode:5";
    features = ["v6"];
    writes = ["status"];
    builtin = false;
}

instruction "cpsie/flags" {
    architecture = "arm";
    mnemonic = "cpsie";
    operands = ["cc:uncond", "flags:interrupts"];
    encoding = "cc:4 00010000 1000 0000000 flags:3 0 00000";
    features = ["v6"];
    writes = ["status"];
    builtin = false;
}

instruction "cpsie/mode" {
    architecture = "arm";
    mnemonic = "cpsie";
    operands = ["cc:uncond", "flags:interrupts", "mode:uimm5"];
    encoding = "cc:4 00010000 1010 0000000 flags:3 0 mode:5";
    features = ["v6"];
    writes = ["status"];
    builtin = false;
}

instruction "rfeda" {
    architecture = "arm";
    operands = ["cc:uncond", "rn:multiple"];
    encoding = "cc:4 100 00 0 rn.offset:1 1 rn.base:4 0000101000000000";
    features = ["v6"];
    reads = ["rn.base", "memory"];
    writes = ["r15", "status", "rn.base"];
    builtin = false;
}

instruction "rfeia" {
    architecture = "arm";
    operands = ["cc:uncond", "rn:multiple"];
    encoding = "cc:4 100 01 0 rn.offset:1 1 rn.base:4 0000101000000000";
    features = ["v6"];
    reads = ["rn.base", "memory"];
    writes = ["r15", "status", "rn.base"];
    builtin = false;
}

instruction "rfedb" {
    architecture = "arm";
    operands = ["cc:uncond", "rn:multiple"];
    encoding = "cc:4 100 10 0 rn.offset:1 1 rn.base:4 0000101000000000";
    features = ["v6"];
    reads = ["rn.base", "memory"];
    writes = ["r15", "status", "rn.base"];
    builtin = false;
}

instruction "rfeib" {
    architecture = "arm";
    operands = ["cc:uncond", "rn:multiple"];
    encoding = "cc:4 100 11 0 rn.offset:1 1 rn.base:4 0000101000000000";
    features = ["v6"];
    reads = ["rn.base", "memory"];
    writes = ["r15", "status", "rn.base"];
    builtin = false;
}

instruction "cpsid/flags" {
    architecture = "arm";
    mnemonic = "cpsid";
    operands = ["cc:uncond", "flags:interrupts"];
    encoding = "cc:4 00010000 1100 0000000 flags:3 0 00000";
    features = ["v6"];
    writes = ["status"];
    builtin = false;
}

instruction "cpsid/mode" {
    architecture = "arm";
    mnemonic = "cpsid";
    operands = ["cc:uncond", "flags:interrupts", "mode:uimm5"];
    encoding = "cc:4 00010000 1110 0000000 flags:3 0 mode:5";
    features = ["v6"];
    writes = ["status"];
    builtin = false;
}

instruction "srsda" {
    architecture = "arm";
    operands = ["cc:uncond", "rn:multiple", "mode:uimm5"];
    encoding = "cc:4 100 00 1 rn.offset:1 0 rn.base:4 00000101000 mode:5";
    features = ["v6"];
    reads = ["rn.base", "status", "r14"];
    writes = ["memory", "rn.base"];
    builtin = false;
}

instruction "srsia" {
    architecture = "arm";
    operands = ["cc:uncond", "rn:multiple", "mode:uimm5"];
    encoding = "cc:4 100 01 1 rn.offset:1 0 rn.base:4 00000101000 mode:5";
    features = ["v6"];
    reads = ["rn.base", "status", "r14"];
    writes = ["memory", "rn.base"];
    builtin = false;
}

instruction "srsdb" {
    architecture = "arm";
    operands = ["cc:uncond", "rn:multiple", "mode:uimm5"];
    encoding = "cc:4 100 10 1 rn.offset:1 0 rn.base:4 00000101000 mode:5";
    features = ["v6"];
    reads = ["rn.base", "status", "r14"];
    writes = ["memory", "rn.base"];
    builtin = false;
}

instruction "srsib" {
    architecture = "arm";
    operands = ["cc:uncond", "rn:multiple", "mode:uimm5"];
    encoding = "cc:4 100 11 1 rn.offset:1 0 rn.base:4 00000101000 mode:5";
    features = ["v6"];
    reads = ["rn.base", "status", "r14"];
    writes = ["memory", "rn.base"];
    builtin = false;
}

# Coprocessor transfers and operations.

instruction "cdp" {
    architecture = "arm";
    operands = ["cc:cond", "cp:coproc", "op:uimm4", "cd:creg", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "cc:4 1110 op:4 cn:4 cd:4 cp:4 op2:3 0 cm:4";
    reads = ["apsr", "coprocessor"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "mcr" {
    architecture = "arm";
    operands = ["cc:cond", "cp:coproc", "op:uimm3", "rt:gpr", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "cc:4 1110 op:3 0 cn:4 rt:4 cp:4 op2:3 1 cm:4";
    reads = ["apsr", "rt"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "mcrr" {
    architecture = "arm";
    operands = ["cc:cond", "cp:coproc", "op:uimm4", "rt:gpr", "rt2:gpr", "cm:creg"];
    encoding = "cc:4 11000100 rt2:4 rt:4 cp:4 op:4 cm:4";
    features = ["v5te"];
    reads = ["apsr", "rt", "rt2"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "stc" {
    architecture = "arm";
    operands = ["cc:cond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "cc:4 110 mem.offset[10:9] 0 mem.offset[8] 0 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    reads = ["apsr", "mem.base", "coprocessor"];
    writes = ["mem.base", "memory"];
    builtin = false;
}

instruction "stcl" {
    architecture = "arm";
    operands = ["cc:cond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "cc:4 110 mem.offset[10:9] 1 mem.offset[8] 0 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    reads = ["apsr", "mem.base", "coprocessor"];
    writes = ["mem.base", "memory"];
    builtin = false;
}

instruction "mrc" {
    architecture = "arm";
    operands = ["cc:cond", "cp:coproc", "op:uimm3", "rt:gpr", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "cc:4 1110 op:3 1 cn:4 rt:4 cp:4 op2:3 1 cm:4";
    reads = ["apsr", "coprocessor"];
    writes = ["rt"];
    builtin = false;
}

instruction "mrrc" {
    architecture = "arm";
    operands = ["cc:cond", "cp:coproc", "op:uimm4", "rt:gpr", "rt2:gpr", "cm:creg"];
    encoding = "cc:4 11000101 rt2:4 rt:4 cp:4 op:4 cm:4";
    features = ["v5te"];
    reads = ["apsr", "coprocessor"];
    writes = ["rt", "rt2"];
    builtin = false;
}

instruction "ldc" {
    architecture = "arm";
    operands = ["cc:cond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "cc:4 110 mem.offset[10:9] 0 mem.offset[8] 1 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    reads = ["apsr", "mem.base", "memory"];
    writes = ["mem.base", "coprocessor"];
    builtin = false;
}

instruction "ldcl" {
    architecture = "arm";
    operands = ["cc:cond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "cc:4 110 mem.offset[10:9] 1 mem.offset[8] 1 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    reads = ["apsr", "mem.base", "memory"];
    writes = ["mem.base", "coprocessor"];
    builtin = false;
}

instruction "cdp2" {
    architecture = "arm";
    operands = ["cc:uncond", "cp:coproc", "op:uimm4", "cd:creg", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "cc:4 1110 op:4 cn:4 cd:4 cp:4 op2:3 0 cm:4";
    features = ["v5t"];
    reads = ["coprocessor"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "mcr2" {
    architecture = "arm";
    operands = ["cc:uncond", "cp:coproc", "op:uimm3", "rt:gpr", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "cc:4 1110 op:3 0 cn:4 rt:4 cp:4 op2:3 1 cm:4";
    features = ["v5t"];
    reads = ["rt"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "mcrr2" {
    architecture = "arm";
    operands = ["cc:uncond", "cp:coproc", "op:uimm4", "rt:gpr", "rt2:gpr", "cm:creg"];
    encoding = "cc:4 11000100 rt2:4 rt:4 cp:4 op:4 cm:4";
    features = ["v6"];
    reads = ["rt", "rt2"];
    writes = ["coprocessor"];
    builtin = false;
}

instruction "stc2" {
    architecture = "arm";
    operands = ["cc:uncond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "cc:4 110 mem.offset[10:9] 0 mem.offset[8] 0 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v5t"];
    reads = ["mem.base", "coprocessor"];
    writes = ["mem.base", "memory"];
    builtin = false;
}

instruction "stc2l" {
    architecture = "arm";
    operands = ["cc:uncond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "cc:4 110 mem.offset[10:9] 1 mem.offset[8] 0 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v5t"];
    reads = ["mem.base", "coprocessor"];
    writes = ["mem.base", "memory"];
    builtin = false;
}

instruction "mrc2" {
    architecture = "arm";
    operands = ["cc:uncond", "cp:coproc", "op:uimm3", "rt:gpr", "cn:creg", "cm:creg", "op2:uimm3=0"];
    encoding = "cc:4 1110 op:3 1 cn:4 rt:4 cp:4 op2:3 1 cm:4";
    features = ["v5t"];
    reads = ["coprocessor"];
    writes = ["rt"];
    builtin = false;
}

instruction "mrrc2" {
    architecture = "arm";
    operands = ["cc:uncond", "cp:coproc", "op:uimm4", "rt:gpr", "rt2:gpr", "cm:creg"];
    encoding = "cc:4 11000101 rt2:4 rt:4 cp:4 op:4 cm:4";
    features = ["v6"];
    reads = ["coprocessor"];
    writes = ["rt", "rt2"];
    builtin = false;
}

instruction "ldc2" {
    architecture = "arm";
    operands = ["cc:uncond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "cc:4 110 mem.offset[10:9] 0 mem.offset[8] 1 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v5t"];
    reads = ["mem.base", "memory"];
    writes = ["mem.base", "coprocessor"];
    builtin = false;
}

instruction "ldc2l" {
    architecture = "arm";
    operands = ["cc:uncond", "cp:coproc", "cd:creg", "mem:caddr"];
    encoding = "cc:4 110 mem.offset[10:9] 1 mem.offset[8] 1 mem.base:4 cd:4 cp:4 mem.offset[7:0]";
    features = ["v5t"];
    reads = ["mem.base", "memory"];
    writes = ["mem.base", "coprocessor"];
    builtin = false;
}

# Scalar VFP. D16 limits double register numbers to four bits.

instruction "vmla.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "cc:4 1110 0 vd[0] 00 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmls.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "cc:4 1110 0 vd[0] 00 vn[4:1] vd[4:1] 1010 vn[0] 1 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vnmla.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "cc:4 1110 0 vd[0] 01 vn[4:1] vd[4:1] 1010 vn[0] 1 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vnmls.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "cc:4 1110 0 vd[0] 01 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmul.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "cc:4 1110 0 vd[0] 10 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
}

instruction "vnmul.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "cc:4 1110 0 vd[0] 10 vn[4:1] vd[4:1] 1010 vn[0] 1 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vadd.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "cc:4 1110 0 vd[0] 11 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
}

instruction "vsub.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "cc:4 1110 0 vd[0] 11 vn[4:1] vd[4:1] 1010 vn[0] 1 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
}

instruction "vdiv.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vn:sreg", "vm:sreg"];
    encoding = "cc:4 1110 1 vd[0] 00 vn[4:1] vd[4:1] 1010 vn[0] 0 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
}

instruction "vmov.f32/reg" {
    architecture = "arm";
    mnemonic = "vmov.f32";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 0000 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vabs.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 0000 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
}

instruction "vneg.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 0001 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
}

instruction "vsqrt.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 0001 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
}

instruction "vcmp.f32/reg" {
    architecture = "arm";
    mnemonic = "vcmp.f32";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 0100 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcmp.f32/zero" {
    architecture = "arm";
    mnemonic = "vcmp.f32";
    operands = ["cc:cond", "vd:sreg", "zero:zero"];
    encoding = "cc:4 11101 vd[0] 11 0101 vd[4:1] 1010 01 000000";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcvt.f32.u32/int" {
    architecture = "arm";
    mnemonic = "vcvt.f32.u32";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 1000 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtr.u32.f32/int" {
    architecture = "arm";
    mnemonic = "vcvtr.u32.f32";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 1100 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u32.f32/int" {
    architecture = "arm";
    mnemonic = "vcvt.u32.f32";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 1100 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f32.s16/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.f32.s16";
    operands = ["cc:cond", "vd:sreg", "scale:fixed16"];
    encoding = "cc:4 11101 vd[0] 11 1010 vd[4:1] 1010 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s16.f32/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.s16.f32";
    operands = ["cc:cond", "vd:sreg", "scale:fixed16"];
    encoding = "cc:4 11101 vd[0] 11 1110 vd[4:1] 1010 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f32.s32/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.f32.s32";
    operands = ["cc:cond", "vd:sreg", "scale:fixed32"];
    encoding = "cc:4 11101 vd[0] 11 1010 vd[4:1] 1010 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s32.f32/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.s32.f32";
    operands = ["cc:cond", "vd:sreg", "scale:fixed32"];
    encoding = "cc:4 11101 vd[0] 11 1110 vd[4:1] 1010 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcmpe.f32/reg" {
    architecture = "arm";
    mnemonic = "vcmpe.f32";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 0100 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcmpe.f32/zero" {
    architecture = "arm";
    mnemonic = "vcmpe.f32";
    operands = ["cc:cond", "vd:sreg", "zero:zero"];
    encoding = "cc:4 11101 vd[0] 11 0101 vd[4:1] 1010 11 000000";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcvt.f32.s32/int" {
    architecture = "arm";
    mnemonic = "vcvt.f32.s32";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 1000 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtr.s32.f32/int" {
    architecture = "arm";
    mnemonic = "vcvtr.s32.f32";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 1101 vd[4:1] 1010 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s32.f32/int" {
    architecture = "arm";
    mnemonic = "vcvt.s32.f32";
    operands = ["cc:cond", "vd:sreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[0] 11 1101 vd[4:1] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f32.u16/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.f32.u16";
    operands = ["cc:cond", "vd:sreg", "scale:fixed16"];
    encoding = "cc:4 11101 vd[0] 11 1011 vd[4:1] 1010 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u16.f32/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.u16.f32";
    operands = ["cc:cond", "vd:sreg", "scale:fixed16"];
    encoding = "cc:4 11101 vd[0] 11 1111 vd[4:1] 1010 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f32.u32/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.f32.u32";
    operands = ["cc:cond", "vd:sreg", "scale:fixed32"];
    encoding = "cc:4 11101 vd[0] 11 1011 vd[4:1] 1010 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u32.f32/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.u32.f32";
    operands = ["cc:cond", "vd:sreg", "scale:fixed32"];
    encoding = "cc:4 11101 vd[0] 11 1111 vd[4:1] 1010 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f64.f32" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[4] 11 0111 vd[3:0] 1010 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmov.f32/imm" {
    architecture = "arm";
    mnemonic = "vmov.f32";
    operands = ["cc:cond", "vd:sreg", "imm:vimm"];
    encoding = "cc:4 11101 vd[0] 11 imm[7:4] vd[4:1] 1010 0000 imm[3:0]";
    features = ["vfpv3-d16"];
    reads = ["apsr"];
    writes = ["vd"];
    builtin = false;
}

instruction "vstr/f32" {
    architecture = "arm";
    mnemonic = "vstr";
    operands = ["cc:cond", "vd:sreg", "mem:vaddr"];
    encoding = "cc:4 1101 mem.offset[8] vd[0] 00 mem.base:4 vd[4:1] 1010 mem.offset[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "mem.base", "vd"];
    writes = ["memory"];
    builtin = false;
}

instruction "vstmia/f32" {
    architecture = "arm";
    mnemonic = "vstmia";
    operands = ["cc:cond", "rn:multiple", "regs:slist"];
    encoding = "cc:4 110 01 regs[8] rn.offset:1 0 rn.base:4 regs[12:9] 1010 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "vstmdb/f32" {
    architecture = "arm";
    mnemonic = "vstmdb";
    operands = ["cc:cond", "rn:multiple", "regs:slist"];
    encoding = "cc:4 110 10 regs[8] rn.offset:1 0 rn.base:4 regs[12:9] 1010 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "vmov/f32-write" {
    architecture = "arm";
    mnemonic = "vmov";
    operands = ["cc:cond", "vm:spair", "rt:gpr", "rt2:gpr"];
    encoding = "cc:4 11000100 rt2:4 rt:4 1010 00 vm[0] 1 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "rt", "rt2"];
    writes = ["vm"];
    builtin = false;
}

instruction "vldr/f32" {
    architecture = "arm";
    mnemonic = "vldr";
    operands = ["cc:cond", "vd:sreg", "mem:vaddr"];
    encoding = "cc:4 1101 mem.offset[8] vd[0] 01 mem.base:4 vd[4:1] 1010 mem.offset[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["vd"];
    builtin = false;
}

instruction "vldmia/f32" {
    architecture = "arm";
    mnemonic = "vldmia";
    operands = ["cc:cond", "rn:multiple", "regs:slist"];
    encoding = "cc:4 110 01 regs[8] rn.offset:1 1 rn.base:4 regs[12:9] 1010 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "vldmdb/f32" {
    architecture = "arm";
    mnemonic = "vldmdb";
    operands = ["cc:cond", "rn:multiple", "regs:slist"];
    encoding = "cc:4 110 10 regs[8] rn.offset:1 1 rn.base:4 regs[12:9] 1010 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "vmov/f32-read" {
    architecture = "arm";
    mnemonic = "vmov";
    operands = ["cc:cond", "rt:gpr", "rt2:gpr", "vm:spair"];
    encoding = "cc:4 11000101 rt2:4 rt:4 1010 00 vm[0] 1 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "vm"];
    writes = ["rt", "rt2"];
    builtin = false;
}

instruction "vmla.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "cc:4 1110 0 vd[4] 00 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmls.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "cc:4 1110 0 vd[4] 00 vn[3:0] vd[3:0] 1011 vn[4] 1 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vnmla.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "cc:4 1110 0 vd[4] 01 vn[3:0] vd[3:0] 1011 vn[4] 1 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vnmls.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "cc:4 1110 0 vd[4] 01 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr", "vd"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmul.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "cc:4 1110 0 vd[4] 10 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
}

instruction "vnmul.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "cc:4 1110 0 vd[4] 10 vn[3:0] vd[3:0] 1011 vn[4] 1 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vadd.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "cc:4 1110 0 vd[4] 11 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
}

instruction "vsub.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "cc:4 1110 0 vd[4] 11 vn[3:0] vd[3:0] 1011 vn[4] 1 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
}

instruction "vdiv.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vn:dreg", "vm:dreg"];
    encoding = "cc:4 1110 1 vd[4] 00 vn[3:0] vd[3:0] 1011 vn[4] 0 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vn", "vm", "fpscr"];
    writes = ["vd", "fpscr"];
}

instruction "vmov.f64/reg" {
    architecture = "arm";
    mnemonic = "vmov.f64";
    operands = ["cc:cond", "vd:dreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[4] 11 0000 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vabs.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[4] 11 0000 vd[3:0] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
}

instruction "vneg.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[4] 11 0001 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
}

instruction "vsqrt.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:dreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[4] 11 0001 vd[3:0] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
}

instruction "vcmp.f64/reg" {
    architecture = "arm";
    mnemonic = "vcmp.f64";
    operands = ["cc:cond", "vd:dreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[4] 11 0100 vd[3:0] 1011 01 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcmp.f64/zero" {
    architecture = "arm";
    mnemonic = "vcmp.f64";
    operands = ["cc:cond", "vd:dreg", "zero:zero"];
    encoding = "cc:4 11101 vd[4] 11 0101 vd[3:0] 1011 01 000000";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcvt.f64.u32/int" {
    architecture = "arm";
    mnemonic = "vcvt.f64.u32";
    operands = ["cc:cond", "vd:dreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[4] 11 1000 vd[3:0] 1011 01 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtr.u32.f64/int" {
    architecture = "arm";
    mnemonic = "vcvtr.u32.f64";
    operands = ["cc:cond", "vd:sreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[0] 11 1100 vd[4:1] 1011 01 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u32.f64/int" {
    architecture = "arm";
    mnemonic = "vcvt.u32.f64";
    operands = ["cc:cond", "vd:sreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[0] 11 1100 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f64.s16/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.f64.s16";
    operands = ["cc:cond", "vd:dreg", "scale:fixed16"];
    encoding = "cc:4 11101 vd[4] 11 1010 vd[3:0] 1011 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s16.f64/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.s16.f64";
    operands = ["cc:cond", "vd:dreg", "scale:fixed16"];
    encoding = "cc:4 11101 vd[4] 11 1110 vd[3:0] 1011 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f64.s32/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.f64.s32";
    operands = ["cc:cond", "vd:dreg", "scale:fixed32"];
    encoding = "cc:4 11101 vd[4] 11 1010 vd[3:0] 1011 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s32.f64/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.s32.f64";
    operands = ["cc:cond", "vd:dreg", "scale:fixed32"];
    encoding = "cc:4 11101 vd[4] 11 1110 vd[3:0] 1011 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcmpe.f64/reg" {
    architecture = "arm";
    mnemonic = "vcmpe.f64";
    operands = ["cc:cond", "vd:dreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[4] 11 0100 vd[3:0] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcmpe.f64/zero" {
    architecture = "arm";
    mnemonic = "vcmpe.f64";
    operands = ["cc:cond", "vd:dreg", "zero:zero"];
    encoding = "cc:4 11101 vd[4] 11 0101 vd[3:0] 1011 11 000000";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vd"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vcvt.f64.s32/int" {
    architecture = "arm";
    mnemonic = "vcvt.f64.s32";
    operands = ["cc:cond", "vd:dreg", "vm:sreg"];
    encoding = "cc:4 11101 vd[4] 11 1000 vd[3:0] 1011 11 vm[0] 0 vm[4:1]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvtr.s32.f64/int" {
    architecture = "arm";
    mnemonic = "vcvtr.s32.f64";
    operands = ["cc:cond", "vd:sreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[0] 11 1101 vd[4:1] 1011 01 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.s32.f64/int" {
    architecture = "arm";
    mnemonic = "vcvt.s32.f64";
    operands = ["cc:cond", "vd:sreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[0] 11 1101 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f64.u16/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.f64.u16";
    operands = ["cc:cond", "vd:dreg", "scale:fixed16"];
    encoding = "cc:4 11101 vd[4] 11 1011 vd[3:0] 1011 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u16.f64/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.u16.f64";
    operands = ["cc:cond", "vd:dreg", "scale:fixed16"];
    encoding = "cc:4 11101 vd[4] 11 1111 vd[3:0] 1011 01 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f64.u32/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.f64.u32";
    operands = ["cc:cond", "vd:dreg", "scale:fixed32"];
    encoding = "cc:4 11101 vd[4] 11 1011 vd[3:0] 1011 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.u32.f64/fixed" {
    architecture = "arm";
    mnemonic = "vcvt.u32.f64";
    operands = ["cc:cond", "vd:dreg", "scale:fixed32"];
    encoding = "cc:4 11101 vd[4] 11 1111 vd[3:0] 1011 11 scale[0] 0 scale[4:1]";
    features = ["vfpv3-d16"];
    reads = ["apsr", "vd", "fpscr"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vcvt.f32.f64" {
    architecture = "arm";
    operands = ["cc:cond", "vd:sreg", "vm:dreg"];
    encoding = "cc:4 11101 vd[0] 11 0111 vd[4:1] 1011 11 vm[4] 0 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr", "vm"];
    writes = ["vd", "fpscr"];
    builtin = false;
}

instruction "vmov.f64/imm" {
    architecture = "arm";
    mnemonic = "vmov.f64";
    operands = ["cc:cond", "vd:dreg", "imm:vimm"];
    encoding = "cc:4 11101 vd[4] 11 imm[7:4] vd[3:0] 1011 0000 imm[3:0]";
    features = ["vfpv3-d16"];
    reads = ["apsr"];
    writes = ["vd"];
    builtin = false;
}

instruction "vstr/f64" {
    architecture = "arm";
    mnemonic = "vstr";
    operands = ["cc:cond", "vd:dreg", "mem:vaddr"];
    encoding = "cc:4 1101 mem.offset[8] vd[4] 00 mem.base:4 vd[3:0] 1011 mem.offset[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "mem.base", "vd"];
    writes = ["memory"];
    builtin = false;
}

instruction "vstmia/f64" {
    architecture = "arm";
    mnemonic = "vstmia";
    operands = ["cc:cond", "rn:multiple", "regs:dlist"];
    encoding = "cc:4 110 01 regs[12] rn.offset:1 0 rn.base:4 regs[11:8] 1011 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "vstmdb/f64" {
    architecture = "arm";
    mnemonic = "vstmdb";
    operands = ["cc:cond", "rn:multiple", "regs:dlist"];
    encoding = "cc:4 110 10 regs[12] rn.offset:1 0 rn.base:4 regs[11:8] 1011 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "registers"];
    writes = ["rn.base", "memory"];
    builtin = false;
}

instruction "vmov/f64-write" {
    architecture = "arm";
    mnemonic = "vmov";
    operands = ["cc:cond", "vm:dreg", "rt:gpr", "rt2:gpr"];
    encoding = "cc:4 11000100 rt2:4 rt:4 1011 00 vm[4] 1 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rt", "rt2"];
    writes = ["vm"];
    builtin = false;
}

instruction "vldr/f64" {
    architecture = "arm";
    mnemonic = "vldr";
    operands = ["cc:cond", "vd:dreg", "mem:vaddr"];
    encoding = "cc:4 1101 mem.offset[8] vd[4] 01 mem.base:4 vd[3:0] 1011 mem.offset[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "mem.base", "memory"];
    writes = ["vd"];
    builtin = false;
}

instruction "vldmia/f64" {
    architecture = "arm";
    mnemonic = "vldmia";
    operands = ["cc:cond", "rn:multiple", "regs:dlist"];
    encoding = "cc:4 110 01 regs[12] rn.offset:1 1 rn.base:4 regs[11:8] 1011 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "vldmdb/f64" {
    architecture = "arm";
    mnemonic = "vldmdb";
    operands = ["cc:cond", "rn:multiple", "regs:dlist"];
    encoding = "cc:4 110 10 regs[12] rn.offset:1 1 rn.base:4 regs[11:8] 1011 regs[7:0]";
    features = ["vfpv2"];
    reads = ["apsr", "rn.base", "memory"];
    writes = ["rn.base", "registers"];
    builtin = false;
}

instruction "vmov/f64-read" {
    architecture = "arm";
    mnemonic = "vmov";
    operands = ["cc:cond", "rt:gpr", "rt2:gpr", "vm:dreg"];
    encoding = "cc:4 11000101 rt2:4 rt:4 1011 00 vm[4] 1 vm[3:0]";
    features = ["vfpv2"];
    reads = ["apsr", "vm"];
    writes = ["rt", "rt2"];
    builtin = false;
}

instruction "vmov/single-write" {
    architecture = "arm";
    mnemonic = "vmov";
    operands = ["cc:cond", "vn:sreg", "rt:gpr"];
    encoding = "cc:4 11100000 vn[4:1] rt:4 1010 vn[0] 0010000";
    features = ["vfpv2"];
    reads = ["apsr", "rt"];
    writes = ["vn"];
    builtin = false;
}

instruction "vmov.32/write" {
    architecture = "arm";
    mnemonic = "vmov.32";
    operands = ["cc:cond", "vn:lane", "rt:gpr"];
    encoding = "cc:4 111000 vn[4] 0 vn[3:0] rt:4 1011 vn[5] 0010000";
    features = ["vfpv2"];
    reads = ["apsr", "rt"];
    writes = ["registers"];
    builtin = false;
}

instruction "vmsr" {
    architecture = "arm";
    operands = ["cc:cond", "sys:vfpsys", "rt:gpr"];
    encoding = "cc:4 11101110 sys:4 rt:4 101000010000";
    features = ["vfpv2"];
    reads = ["apsr", "rt"];
    writes = ["fpscr"];
    builtin = false;
}

instruction "vmov/single-read" {
    architecture = "arm";
    mnemonic = "vmov";
    operands = ["cc:cond", "rt:gpr", "vn:sreg"];
    encoding = "cc:4 11100001 vn[4:1] rt:4 1010 vn[0] 0010000";
    features = ["vfpv2"];
    reads = ["apsr", "vn"];
    writes = ["rt"];
    builtin = false;
}

instruction "vmov.32/read" {
    architecture = "arm";
    mnemonic = "vmov.32";
    operands = ["cc:cond", "rt:gpr", "vn:lane"];
    encoding = "cc:4 111000 vn[4] 1 vn[3:0] rt:4 1011 vn[5] 0010000";
    features = ["vfpv2"];
    reads = ["apsr", "registers"];
    writes = ["rt"];
    builtin = false;
}

instruction "vmrs" {
    architecture = "arm";
    operands = ["cc:cond", "rt:gpr", "sys:vfpsys"];
    encoding = "cc:4 11101111 sys:4 rt:4 101000010000";
    features = ["vfpv2"];
    reads = ["apsr", "fpscr"];
    writes = ["rt"];
    builtin = false;
}

# Jazelle, multiprocessing, security and virtualization extensions.

instruction "bxj" {
    architecture = "arm";
    operands = ["cc:cond", "rm:gpr"];
    encoding = "cc:4 000100101111111111110010 rm:4";
    features = ["v6"];
    reads = ["apsr", "rm"];
    writes = ["r15"];
    builtin = false;
}

instruction "pldw" {
    architecture = "arm";
    operands = ["cc:uncond", "mem:addr"];
    encoding = "cc:4 01 mem.offset[15:13] 0 mem.offset[12] 1 mem.base:4 1111 mem.offset[11:0]";
    features = ["mp"];
    reads = ["mem.base", "index"];
    builtin = false;
}

instruction "smc" {
    architecture = "arm";
    operands = ["cc:cond", "imm:uimm4"];
    encoding = "cc:4 000101100000000000000111 imm:4";
    features = ["sec"];
    reads = ["apsr"];
    writes = ["system"];
    builtin = false;
}

instruction "hvc" {
    architecture = "arm";
    operands = ["cc:al", "imm:uimm16"];
    encoding = "cc:4 00010100 imm[15:4] 0111 imm[3:0]";
    features = ["virt"];
    writes = ["system"];
    builtin = false;
}

instruction "eret" {
    architecture = "arm";
    operands = ["cc:cond"];
    encoding = "cc:4 0001011000000000000001101110";
    features = ["virt"];
    reads = ["apsr", "system"];
    writes = ["r15", "status"];
    builtin = false;
}

instruction "mrs/banked" {
    architecture = "arm";
    mnemonic = "mrs";
    operands = ["cc:cond", "rd:gpr", "sys:banked"];
    encoding = "cc:4 00010 sys[5] 00 sys[3:0] rd:4 001 sys[4] 00000000";
    features = ["virt"];
    reads = ["apsr", "system"];
    writes = ["rd"];
    builtin = false;
}

instruction "msr/banked" {
    architecture = "arm";
    mnemonic = "msr";
    operands = ["cc:cond", "sys:banked", "rn:gpr"];
    encoding = "cc:4 00010 sys[5] 10 sys[3:0] 1111 001 sys[4] 0000 rn:4";
    features = ["virt"];
    reads = ["apsr", "rn"];
    writes = ["system"];
    builtin = false;
}

# Unconditional spellings for built-ins. The assembler accepts nop on
# every CPU and uses mov r0,r0 on cores without hints.
instruction "nop/al" {
    architecture = "arm";
    mnemonic = "nop";
    operands = ["cc:al"];
    encoding = "cc:4 0001101000000000000000000000";
    writes = ["system"];
}

instruction "ret" {
    architecture = "arm";
    operands = ["cc:al"];
    encoding = "cc:4 0001001011111111111100011110";
    reads = ["r14"];
    control = "exit";
}
