# MIPS instructions: the table that the assembler (as and cc -c), the
# machine instruction built-ins ($::_name), cpu entries, and cc
# --print-costs share. Each entry is one form of an instruction; forms of a
# mnemonic are tried in the order they appear. Features list the ISA levels
# that have an instruction; an entry without features is in every MIPS
# CPU. Effects follow the reorder rules of GNU as, and hazard facts the
# coprocessor 0 pipeline of the R4000 that the VR4300 keeps: CP0 data
# written by MTC0 is available at stage 7, TLB writes at stage 8, and MFC0
# reads at stage 4.

instruction "addu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 100001";
    reads = ["rs", "rt"];
    writes = ["rd"];
    operation = "add";
}

instruction "addu/immediate" {
    architecture = "mips";
    mnemonic = "addu";
    operands = ["rd:gpr32", "rs:gpr32", "value:imm"];
    expands = ["addiu rd, rs, value"];
    otherwise = ["addu rd, rs, $at"];
}

instruction "addiu" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "imm:simm16"];
    encoding = "001001 rs:5 rt:5 imm:16";
    reads = ["rs"];
    writes = ["rt"];
}

instruction "daddu" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 101101";
    features = ["mips3"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    operation = "add";
}

instruction "daddu/immediate" {
    architecture = "mips";
    mnemonic = "daddu";
    operands = ["rd:gpr64", "rs:gpr64", "value:imm"];
    expands = ["daddiu rd, rs, value"];
    otherwise = ["daddu rd, rs, $at"];
    features = ["mips3"];
}

instruction "daddiu" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "imm:simm16"];
    encoding = "011001 rs:5 rt:5 imm:16";
    features = ["mips3"];
    reads = ["rs"];
    writes = ["rt"];
}

instruction "subu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 100011";
    reads = ["rs", "rt"];
    writes = ["rd"];
    operation = "subtract";
}

instruction "subu/immediate" {
    architecture = "mips";
    mnemonic = "subu";
    operands = ["rd:gpr32", "rs:gpr32", "value:imm"];
    expands = ["addiu rd, rs, -value"];
    otherwise = ["subu rd, rs, $at"];
}

instruction "dsubu" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 101111";
    features = ["mips3"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    operation = "subtract";
}

instruction "dsubu/immediate" {
    architecture = "mips";
    mnemonic = "dsubu";
    operands = ["rd:gpr64", "rs:gpr64", "value:imm"];
    expands = ["daddiu rd, rs, -value"];
    otherwise = ["dsubu rd, rs, $at"];
    features = ["mips3"];
}

instruction "and" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 100100";
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "and/immediate" {
    architecture = "mips";
    mnemonic = "and";
    operands = ["rd:gpr", "rs:gpr", "value:imm"];
    expands = ["andi rd, rs, value"];
    otherwise = ["and rd, rs, $at"];
}

instruction "andi" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "imm:uimm16"];
    encoding = "001100 rs:5 rt:5 imm:16";
    reads = ["rs"];
    writes = ["rt"];
}

instruction "or" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 100101";
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "or/immediate" {
    architecture = "mips";
    mnemonic = "or";
    operands = ["rd:gpr", "rs:gpr", "value:imm"];
    expands = ["ori rd, rs, value"];
    otherwise = ["or rd, rs, $at"];
}

instruction "ori" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "imm:uimm16"];
    encoding = "001101 rs:5 rt:5 imm:16";
    reads = ["rs"];
    writes = ["rt"];
}

instruction "xor" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 100110";
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "xor/immediate" {
    architecture = "mips";
    mnemonic = "xor";
    operands = ["rd:gpr", "rs:gpr", "value:imm"];
    expands = ["xori rd, rs, value"];
    otherwise = ["xor rd, rs, $at"];
}

instruction "xori" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "imm:uimm16"];
    encoding = "001110 rs:5 rt:5 imm:16";
    reads = ["rs"];
    writes = ["rt"];
}

instruction "nor" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 100111";
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "nor/immediate" {
    architecture = "mips";
    mnemonic = "nor";
    operands = ["rd:gpr", "rs:gpr", "value:imm"];
    expands = ["ori rd, rs, value", "nor rd, rd, $zero"];
    otherwise = ["nor rd, rs, $at"];
}

instruction "lui" {
    architecture = "mips";
    operands = ["rt:gpr32", "imm:uimm16"];
    encoding = "001111 00000 rt:5 imm:16";
    writes = ["rt"];
}

instruction "li" {
    architecture = "mips";
    operands = ["rt:gpr32", "value:imm"];
    macro = "li";
}

instruction "move" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rs:5 zero:5 rd:5 00000 100101";
    reads = ["rs"];
    writes = ["rd"];
}

instruction "slt" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 101010";
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "slt/immediate" {
    architecture = "mips";
    mnemonic = "slt";
    operands = ["rd:gpr", "rs:gpr", "value:imm"];
    expands = ["slti rd, rs, value"];
    otherwise = ["slt rd, rs, $at"];
}

instruction "slti" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "imm:simm16"];
    encoding = "001010 rs:5 rt:5 imm:16";
    reads = ["rs"];
    writes = ["rt"];
}

instruction "sltu" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 101011";
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "sltu/immediate" {
    architecture = "mips";
    mnemonic = "sltu";
    operands = ["rd:gpr", "rs:gpr", "value:imm"];
    expands = ["sltiu rd, rs, value"];
    otherwise = ["sltu rd, rs, $at"];
}

instruction "sltiu" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "imm:simm16"];
    encoding = "001011 rs:5 rt:5 imm:16";
    reads = ["rs"];
    writes = ["rt"];
}

instruction "sll" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm5"];
    encoding = "000000 00000 rt:5 rd:5 sa:5 000000";
    reads = ["rt"];
    writes = ["rd"];
    operation = "shift-left";
}

instruction "sll/variable" {
    architecture = "mips";
    mnemonic = "sll";
    alias = "sllv";
}

instruction "srl" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm5"];
    encoding = "000000 00000 rt:5 rd:5 sa:5 000010";
    reads = ["rt"];
    writes = ["rd"];
}

instruction "srl/variable" {
    architecture = "mips";
    mnemonic = "srl";
    alias = "srlv";
}

instruction "sra" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm5"];
    encoding = "000000 00000 rt:5 rd:5 sa:5 000011";
    reads = ["rt"];
    writes = ["rd"];
}

instruction "sra/variable" {
    architecture = "mips";
    mnemonic = "sra";
    alias = "srav";
}

instruction "sllv" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 000100";
    reads = ["rt", "rs"];
    writes = ["rd"];
    operation = "shift-left";
}

instruction "srlv" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 000110";
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "srav" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 000111";
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "dsll" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "sa:uimm6"];
    encoding = "000000 00000 rt:5 rd:5 sa[4:0] 111 sa[5] 00";
    features = ["mips3"];
    reads = ["rt"];
    writes = ["rd"];
    operation = "shift-left";
}

instruction "dsll/variable" {
    architecture = "mips";
    mnemonic = "dsll";
    alias = "dsllv";
}

instruction "dsrl" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "sa:uimm6"];
    encoding = "000000 00000 rt:5 rd:5 sa[4:0] 111 sa[5] 10";
    features = ["mips3"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "dsrl/variable" {
    architecture = "mips";
    mnemonic = "dsrl";
    alias = "dsrlv";
}

instruction "dsra" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "sa:uimm6"];
    encoding = "000000 00000 rt:5 rd:5 sa[4:0] 111 sa[5] 11";
    features = ["mips3"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "dsra/variable" {
    architecture = "mips";
    mnemonic = "dsra";
    alias = "dsrav";
}

instruction "dsll32" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "sa:uimm5"];
    encoding = "000000 00000 rt:5 rd:5 sa:5 111100";
    features = ["mips3"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "dsrl32" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "sa:uimm5"];
    encoding = "000000 00000 rt:5 rd:5 sa:5 111110";
    features = ["mips3"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "dsra32" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "sa:uimm5"];
    encoding = "000000 00000 rt:5 rd:5 sa:5 111111";
    features = ["mips3"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "dsllv" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "rs:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 010100";
    features = ["mips3"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    operation = "shift-left";
}

instruction "dsrlv" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "rs:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 010110";
    features = ["mips3"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "dsrav" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "rs:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 010111";
    features = ["mips3"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "rotrv" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00001 000110";
    features = ["mips32r2", "mips64r2", "allegrex"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "rorv" {
    architecture = "mips";
    alias = "rotrv";
}

instruction "rotr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm5"];
    encoding = "000000 00001 rt:5 rd:5 sa:5 000010";
    features = ["mips32r2", "mips64r2", "allegrex"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "rotr/variable" {
    architecture = "mips";
    mnemonic = "rotr";
    alias = "rotrv";
}

instruction "ror" {
    architecture = "mips";
    alias = "rotr";
}

instruction "ror/variable" {
    architecture = "mips";
    mnemonic = "ror";
    alias = "rotrv";
}

instruction "clz" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32"];
    encoding = "011100 rs:5 rd:5 rd:5 00000 100000";
    features = ["mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "clz/allegrex" {
    architecture = "mips";
    mnemonic = "clz";
    operands = ["rd:gpr32", "rs:gpr32"];
    encoding = "000000 rs:5 00000 rd:5 00000 010110";
    features = ["allegrex"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "clo" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32"];
    encoding = "011100 rs:5 rd:5 rd:5 00000 100001";
    features = ["mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "clo/allegrex" {
    architecture = "mips";
    mnemonic = "clo";
    operands = ["rd:gpr32", "rs:gpr32"];
    encoding = "000000 rs:5 00000 rd:5 00000 010111";
    features = ["allegrex"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "dclz" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64"];
    encoding = "011100 rs:5 rd:5 rd:5 00000 100100";
    features = ["mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "dclo" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64"];
    encoding = "011100 rs:5 rd:5 rd:5 00000 100101";
    features = ["mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "wsbh" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 00010 100000";
    features = ["mips32r2", "mips64r2", "allegrex"];
    reads = ["rt"];
    writes = ["rd"];
}

# The thread pointer of TLS code is hardware register 29 (UserLocal); CPUs
# before Release 2 trap on the instruction, and a system may emulate it.
instruction "rdhwr" {
    architecture = "mips";
    operands = ["rt:gpr", "rd:hwr"];
    encoding = "011111 00000 rt:5 rd:5 00000 111011";
    features = ["mips32r2", "mips64r2"];
    writes = ["rt"];
    volatile = true;
}

instruction "wsbw" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 00011 100000";
    features = ["allegrex"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "movn" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 001011";
    features = ["mips4", "mips32", "mips64", "allegrex"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "mult" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 00000 00000 011000";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["hi", "lo"];
    latency = 7;
}

instruction "multu" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 00000 00000 011001";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["hi", "lo"];
    latency = 7;
}

instruction "dmult" {
    architecture = "mips";
    operands = ["rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 00000 00000 011100";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["hi", "lo"];
    latency = 7;
}

instruction "dmultu" {
    architecture = "mips";
    operands = ["rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 00000 00000 011101";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["hi", "lo"];
    latency = 7;
}

instruction "div" {
    architecture = "mips";
    operands = ["$zero", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 00000 00000 011010";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["hi", "lo"];
    latency = 35;
}

instruction "divu" {
    architecture = "mips";
    operands = ["$zero", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 00000 00000 011011";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["hi", "lo"];
    latency = 35;
}

instruction "ddiv" {
    architecture = "mips";
    operands = ["$zero", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 00000 00000 011110";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["hi", "lo"];
    latency = 35;
}

instruction "ddivu" {
    architecture = "mips";
    operands = ["$zero", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 00000 00000 011111";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["hi", "lo"];
    latency = 35;
}

instruction "mfhi" {
    architecture = "mips";
    operands = ["rd:gpr"];
    encoding = "000000 00000 00000 rd:5 00000 010000";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["hi"];
    writes = ["rd"];
}

instruction "mflo" {
    architecture = "mips";
    operands = ["rd:gpr"];
    encoding = "000000 00000 00000 rd:5 00000 010010";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["lo"];
    writes = ["rd"];
}

instruction "mthi" {
    architecture = "mips";
    operands = ["rs:gpr"];
    encoding = "000000 rs:5 00000 00000 00000 010001";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["hi"];
}

instruction "mtlo" {
    architecture = "mips";
    operands = ["rs:gpr"];
    encoding = "000000 rs:5 00000 00000 00000 010011";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["lo"];
}

instruction "lb" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem8"];
    encoding = "100000 address.base:5 rt:5 address.offset:16";
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "lbu" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem8"];
    encoding = "100100 address.base:5 rt:5 address.offset:16";
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "lh" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem16"];
    encoding = "100001 address.base:5 rt:5 address.offset:16";
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "lhu" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem16"];
    encoding = "100101 address.base:5 rt:5 address.offset:16";
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "lw" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem32"];
    encoding = "100011 address.base:5 rt:5 address.offset:16";
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "lwu" {
    architecture = "mips";
    operands = ["rt:gpr64", "address:mem32"];
    encoding = "100111 address.base:5 rt:5 address.offset:16";
    features = ["mips3"];
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "ld" {
    architecture = "mips";
    operands = ["rt:gpr64", "address:mem64"];
    encoding = "110111 address.base:5 rt:5 address.offset:16";
    features = ["mips3"];
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "lwl" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem32"];
    encoding = "100010 address.base:5 rt:5 address.offset:16";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    writes = ["rt"];
    keeps = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "lwr" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem32"];
    encoding = "100110 address.base:5 rt:5 address.offset:16";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    writes = ["rt"];
    keeps = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "ldl" {
    architecture = "mips";
    operands = ["rt:gpr64", "address:mem64"];
    encoding = "011010 address.base:5 rt:5 address.offset:16";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    writes = ["rt"];
    keeps = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "ldr" {
    architecture = "mips";
    operands = ["rt:gpr64", "address:mem64"];
    encoding = "011011 address.base:5 rt:5 address.offset:16";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    writes = ["rt"];
    keeps = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "lwc1" {
    architecture = "mips";
    operands = ["ft:cpr", "address:mem32"];
    encoding = "110001 address.base:5 ft:5 address.offset:16";
    reads = ["memory"];
    writes = ["ft"];
    hazards = ["load", "coprocessor-load"];
    latency = 3;
}

instruction "ldc1" {
    architecture = "mips";
    operands = ["ft:cpr64", "address:mem64"];
    encoding = "110101 address.base:5 ft:5 address.offset:16";
    features = ["mips2"];
    reads = ["memory"];
    writes = ["ft"];
    hazards = ["load", "coprocessor-load"];
    latency = 3;
}

instruction "ll" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem32"];
    encoding = "110000 address.base:5 rt:5 address.offset:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "lld" {
    architecture = "mips";
    operands = ["rt:gpr64", "address:mem64"];
    encoding = "110100 address.base:5 rt:5 address.offset:16";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
    latency = 3;
}

instruction "sb" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem8"];
    encoding = "101000 address.base:5 rt:5 address.offset:16";
    reads = ["rt"];
    writes = ["memory"];
}

instruction "sh" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem16"];
    encoding = "101001 address.base:5 rt:5 address.offset:16";
    reads = ["rt"];
    writes = ["memory"];
}

instruction "sw" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem32"];
    encoding = "101011 address.base:5 rt:5 address.offset:16";
    reads = ["rt"];
    writes = ["memory"];
}

instruction "sd" {
    architecture = "mips";
    operands = ["rt:gpr64", "address:mem64"];
    encoding = "111111 address.base:5 rt:5 address.offset:16";
    features = ["mips3"];
    reads = ["rt"];
    writes = ["memory"];
}

instruction "swl" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem32"];
    encoding = "101010 address.base:5 rt:5 address.offset:16";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rt"];
    writes = ["memory"];
}

instruction "swr" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem32"];
    encoding = "101110 address.base:5 rt:5 address.offset:16";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rt"];
    writes = ["memory"];
}

instruction "sdl" {
    architecture = "mips";
    operands = ["rt:gpr64", "address:mem64"];
    encoding = "101100 address.base:5 rt:5 address.offset:16";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rt"];
    writes = ["memory"];
}

instruction "sdr" {
    architecture = "mips";
    operands = ["rt:gpr64", "address:mem64"];
    encoding = "101101 address.base:5 rt:5 address.offset:16";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rt"];
    writes = ["memory"];
}

instruction "swc1" {
    architecture = "mips";
    operands = ["ft:cpr", "address:mem32"];
    encoding = "111001 address.base:5 ft:5 address.offset:16";
    reads = ["ft"];
    writes = ["memory"];
}

instruction "sdc1" {
    architecture = "mips";
    operands = ["ft:cpr64", "address:mem64"];
    encoding = "111101 address.base:5 ft:5 address.offset:16";
    features = ["mips2"];
    reads = ["ft"];
    writes = ["memory"];
}

instruction "sc" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem32"];
    encoding = "111000 address.base:5 rt:5 address.offset:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rt", "memory"];
    writes = ["rt", "memory"];
}

instruction "scd" {
    architecture = "mips";
    operands = ["rt:gpr64", "address:mem64"];
    encoding = "111100 address.base:5 rt:5 address.offset:16";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rt", "memory"];
    writes = ["rt", "memory"];
}

instruction "b" {
    architecture = "mips";
    operands = ["target:branch"];
    encoding = "000100 zero:5 zero:5 target:16";
    control = "jump";
    delay_slot = true;
    builtin = "b";
}

instruction "nal" {
    architecture = "mips";
    encoding = "000001 00000 10000 0000000000000000";
    writes = ["ra"];
    control = "branch";
    delay_slot = true;
}

instruction "bal" {
    architecture = "mips";
    operands = ["target:branch"];
    encoding = "000001 zero:5 10001 target:16";
    writes = ["ra"];
    control = "jump";
    delay_slot = true;
}

instruction "beq" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "000100 rs:5 rt:5 target:16";
    reads = ["rs", "rt"];
    control = "branch";
    delay_slot = true;
    condition = "equal";
    builtin = "beq";
}

instruction "bne" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "000101 rs:5 rt:5 target:16";
    reads = ["rs", "rt"];
    control = "branch";
    delay_slot = true;
    condition = "not-equal";
    builtin = "bne";
}

instruction "beqz" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "000100 rs:5 zero:5 target:16";
    reads = ["rs"];
    control = "branch";
    delay_slot = true;
    condition = "equal";
    builtin = "beqz";
}

instruction "bnez" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "000101 rs:5 zero:5 target:16";
    reads = ["rs"];
    control = "branch";
    delay_slot = true;
    condition = "not-equal";
    builtin = "bnez";
}

instruction "bltz" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "000001 rs:5 00000 target:16";
    reads = ["rs"];
    control = "branch";
    delay_slot = true;
    condition = "less-than-zero";
    builtin = "bltz";
}

instruction "bgez" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "000001 rs:5 00001 target:16";
    reads = ["rs"];
    control = "branch";
    delay_slot = true;
    condition = "greater-equal-zero";
    builtin = "bgez";
}

instruction "blez" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "000110 rs:5 00000 target:16";
    reads = ["rs"];
    control = "branch";
    delay_slot = true;
    condition = "less-equal-zero";
    builtin = "blez";
}

instruction "bgtz" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "000111 rs:5 00000 target:16";
    reads = ["rs"];
    control = "branch";
    delay_slot = true;
    condition = "greater-than-zero";
    builtin = "bgtz";
}

instruction "bltzal" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "000001 rs:5 10000 target:16";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["ra"];
    control = "branch";
    delay_slot = true;
}

instruction "bgezal" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "000001 rs:5 10001 target:16";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["ra"];
    control = "branch";
    delay_slot = true;
}

instruction "bc1t" {
    architecture = "mips";
    operands = ["target:branch"];
    encoding = "010001 01000 00001 target:16";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fcsr"];
    hazards = ["condition-read"];
    control = "branch";
    condition = "fcc-true";
    delay_slot = true;
}

instruction "bc1t/cc" {
    architecture = "mips";
    mnemonic = "bc1t";
    operands = ["cc:fcc", "target:branch"];
    encoding = "010001 01000 cc:3 01 target:16";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fcsr"];
    hazards = ["condition-read"];
    control = "branch";
    condition = "fcc-true";
    delay_slot = true;
}

instruction "bc1f" {
    architecture = "mips";
    operands = ["target:branch"];
    encoding = "010001 01000 00000 target:16";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fcsr"];
    hazards = ["condition-read"];
    control = "branch";
    condition = "fcc-false";
    delay_slot = true;
}

instruction "bc1f/cc" {
    architecture = "mips";
    mnemonic = "bc1f";
    operands = ["cc:fcc", "target:branch"];
    encoding = "010001 01000 cc:3 00 target:16";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fcsr"];
    hazards = ["condition-read"];
    control = "branch";
    condition = "fcc-false";
    delay_slot = true;
}

instruction "beql" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "010100 rs:5 rt:5 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "equal";
    delay_slot = true;
    likely = true;
}

instruction "bnel" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "010101 rs:5 rt:5 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "not-equal";
    delay_slot = true;
    likely = true;
}

instruction "beqzl" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "010100 rs:5 zero:5 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    control = "branch";
    condition = "equal";
    delay_slot = true;
    likely = true;
}

instruction "bnezl" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "010101 rs:5 zero:5 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    control = "branch";
    condition = "not-equal";
    delay_slot = true;
    likely = true;
}

instruction "bltzl" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "000001 rs:5 00010 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    control = "branch";
    condition = "less-than-zero";
    delay_slot = true;
    likely = true;
}

instruction "bgezl" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "000001 rs:5 00011 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    control = "branch";
    condition = "greater-equal-zero";
    delay_slot = true;
    likely = true;
}

instruction "blezl" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "010110 rs:5 00000 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    control = "branch";
    condition = "less-equal-zero";
    delay_slot = true;
    likely = true;
}

instruction "bgtzl" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch"];
    encoding = "010111 rs:5 00000 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    control = "branch";
    condition = "greater-than-zero";
    delay_slot = true;
    likely = true;
}

instruction "bc1tl" {
    architecture = "mips";
    operands = ["target:branch"];
    encoding = "010001 01000 00011 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fcsr"];
    hazards = ["condition-read"];
    control = "branch";
    condition = "fcc-true";
    delay_slot = true;
    likely = true;
}

instruction "bc1tl/cc" {
    architecture = "mips";
    mnemonic = "bc1tl";
    operands = ["cc:fcc", "target:branch"];
    encoding = "010001 01000 cc:3 11 target:16";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fcsr"];
    hazards = ["condition-read"];
    control = "branch";
    condition = "fcc-true";
    delay_slot = true;
    likely = true;
}

instruction "bc1fl" {
    architecture = "mips";
    operands = ["target:branch"];
    encoding = "010001 01000 00010 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fcsr"];
    hazards = ["condition-read"];
    control = "branch";
    condition = "fcc-false";
    delay_slot = true;
    likely = true;
}

instruction "bc1fl/cc" {
    architecture = "mips";
    mnemonic = "bc1fl";
    operands = ["cc:fcc", "target:branch"];
    encoding = "010001 01000 cc:3 10 target:16";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fcsr"];
    hazards = ["condition-read"];
    control = "branch";
    condition = "fcc-false";
    delay_slot = true;
    likely = true;
}

instruction "j" {
    architecture = "mips";
    operands = ["target:jump"];
    encoding = "000010 target:26";
    control = "jump";
    delay_slot = true;
}

instruction "jal" {
    architecture = "mips";
    operands = ["target:jump"];
    encoding = "000011 target:26";
    writes = ["ra"];
    control = "jump";
    delay_slot = true;
}

instruction "jr" {
    architecture = "mips";
    operands = ["rs:gpr"];
    encoding = "000000 rs:5 00000 00000 00000 001000";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    control = "exit";
    delay_slot = true;
    builtin = "jr";
}

instruction "jr/rfe" {
    architecture = "mips";
    mnemonic = "jr";
    operands = ["rs:gpr32"];
    encoding = "000000 rs:5 00000 00000 00000 001000";
    excludes = ["mips3", "mips32"];
    reads = ["rs", "cp0"];
    writes = ["cp0"];
    control = "exit";
    delay_slot = true;
    privileged = true;
    volatile = true;
    builtin = "rfe";
}

instruction "jalr" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rs:5 00000 rd:5 00000 001001";
    reads = ["rs"];
    writes = ["rd"];
    control = "jump";
    delay_slot = true;
}

instruction "jalr/ra" {
    architecture = "mips";
    mnemonic = "jalr";
    operands = ["rs:gpr"];
    encoding = "000000 rs:5 00000 ra:5 00000 001001";
    reads = ["rs"];
    writes = ["ra"];
    control = "jump";
    delay_slot = true;
}

instruction "add.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 000000";
    reads = ["fs", "ft"];
    writes = ["fd"];
    latency = 4;
}

instruction "add.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 000000";
    reads = ["fs", "ft"];
    writes = ["fd"];
    latency = 4;
}

instruction "sub.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 000001";
    reads = ["fs", "ft"];
    writes = ["fd"];
    latency = 4;
}

instruction "sub.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 000001";
    reads = ["fs", "ft"];
    writes = ["fd"];
    latency = 4;
}

instruction "mul.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 000010";
    reads = ["fs", "ft"];
    writes = ["fd"];
    latency = 4;
}

instruction "mul.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 000010";
    reads = ["fs", "ft"];
    writes = ["fd"];
    latency = 7;
}

instruction "div.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 000011";
    reads = ["fs", "ft"];
    writes = ["fd"];
    latency = 20;
}

instruction "div.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 000011";
    reads = ["fs", "ft"];
    writes = ["fd"];
    latency = 36;
}

instruction "sqrt.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 000100";
    features = ["mips2"];
    reads = ["fs"];
    writes = ["fd"];
    builtin = "sqrt";
}

instruction "sqrt.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 000100";
    features = ["mips2"];
    reads = ["fs"];
    writes = ["fd"];
    builtin = "sqrt";
}

instruction "abs.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 000101";
    reads = ["fs"];
    writes = ["fd"];
    builtin = "abs";
}

instruction "abs.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 000101";
    reads = ["fs"];
    writes = ["fd"];
    builtin = "abs";
}

instruction "neg.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 000111";
    reads = ["fs"];
    writes = ["fd"];
    builtin = "neg";
}

instruction "neg.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 000111";
    reads = ["fs"];
    writes = ["fd"];
    builtin = "neg";
}

instruction "mov.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 000110";
    reads = ["fs"];
    writes = ["fd"];
}

instruction "mov.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 000110";
    reads = ["fs"];
    writes = ["fd"];
}

instruction "cvt.s.d" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 100000";
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "cvt.d.s" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 100001";
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "cvt.s.w" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10100 00000 fs:5 fd:5 100000";
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "cvt.d.w" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr32"];
    encoding = "010001 10100 00000 fs:5 fd:5 100001";
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "cvt.s.l" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr64"];
    encoding = "010001 10101 00000 fs:5 fd:5 100000";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "cvt.d.l" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10101 00000 fs:5 fd:5 100001";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "trunc.w.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 001101";
    features = ["mips2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "trunc.w.d" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 001101";
    features = ["mips2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "trunc.l.s" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 001001";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "trunc.l.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 001001";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "c.eq.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 110010";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.eq.s/cc" {
    architecture = "mips";
    mnemonic = "c.eq.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 110010";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.eq.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 110010";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.eq.d/cc" {
    architecture = "mips";
    mnemonic = "c.eq.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 110010";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.lt.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 111100";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.lt.s/cc" {
    architecture = "mips";
    mnemonic = "c.lt.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 111100";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.lt.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 111100";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.lt.d/cc" {
    architecture = "mips";
    mnemonic = "c.lt.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 111100";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.le.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 111110";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.le.s/cc" {
    architecture = "mips";
    mnemonic = "c.le.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 111110";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.le.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 111110";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.le.d/cc" {
    architecture = "mips";
    mnemonic = "c.le.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 111110";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.olt.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 110100";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.olt.s/cc" {
    architecture = "mips";
    mnemonic = "c.olt.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 110100";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.olt.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 110100";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.olt.d/cc" {
    architecture = "mips";
    mnemonic = "c.olt.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 110100";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.un.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 110001";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.un.s/cc" {
    architecture = "mips";
    mnemonic = "c.un.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 110001";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.un.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 110001";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.un.d/cc" {
    architecture = "mips";
    mnemonic = "c.un.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 110001";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "mfc1" {
    architecture = "mips";
    operands = ["rt:gpr32", "fs:cpr"];
    encoding = "010001 00000 rt:5 fs:5 00000 000000";
    reads = ["fs"];
    writes = ["rt"];
    hazards = ["from-coprocessor"];
}

instruction "mtc1" {
    architecture = "mips";
    operands = ["rt:gpr32", "fs:cpr"];
    encoding = "010001 00100 rt:5 fs:5 00000 000000";
    reads = ["rt"];
    writes = ["fs"];
    hazards = ["to-coprocessor"];
}

instruction "dmfc1" {
    architecture = "mips";
    operands = ["rt:gpr64", "fs:cpr64"];
    encoding = "010001 00001 rt:5 fs:5 00000 000000";
    features = ["mips3"];
    reads = ["fs"];
    writes = ["rt"];
    hazards = ["from-coprocessor"];
}

instruction "dmtc1" {
    architecture = "mips";
    operands = ["rt:gpr64", "fs:cpr64"];
    encoding = "010001 00101 rt:5 fs:5 00000 000000";
    features = ["mips3"];
    reads = ["rt"];
    writes = ["fs"];
    hazards = ["to-coprocessor"];
}

instruction "mfhc1" {
    architecture = "mips";
    operands = ["rt:gpr32", "fs:cpr64"];
    encoding = "010001 00011 rt:5 fs:5 00000 000000";
    features = ["mips32r2", "mips64r2"];
    reads = ["fs"];
    writes = ["rt"];
    hazards = ["from-coprocessor"];
}

instruction "mthc1" {
    architecture = "mips";
    operands = ["rt:gpr32", "fs:cpr64"];
    encoding = "010001 00111 rt:5 fs:5 00000 000000";
    features = ["mips32r2", "mips64r2"];
    reads = ["rt"];
    writes = ["fs"];
    keeps = ["fs"];
    hazards = ["to-coprocessor"];
}

instruction "cfc1" {
    architecture = "mips";
    operands = ["rt:gpr32", "fs:fcr"];
    encoding = "010001 00010 rt:5 fs:5 00000 000000";
    reads = ["fcsr"];
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
    volatile = true;
    builtin = "cfc1";
}

instruction "ctc1" {
    architecture = "mips";
    operands = ["rt:gpr32", "fs:fcr"];
    encoding = "010001 00110 rt:5 fs:5 00000 000000";
    reads = ["rt"];
    writes = ["fcsr"];
    hazards = ["to-coprocessor", "condition-write"];
    volatile = true;
    builtin = "ctc1";
}

instruction "nop" {
    architecture = "mips";
    encoding = "000000 00000 zero:5 zero:5 00000 000000";
    builtin = "nop";
}

instruction "sync" {
    architecture = "mips";
    encoding = "000000 00000 00000 00000 00000 001111";
    features = ["mips2"];
    reads = ["memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
    builtin = "sync";
}

instruction "sync/type" {
    architecture = "mips";
    mnemonic = "sync";
    operands = ["stype:uimm5"];
    encoding = "000000 00000 00000 00000 stype:5 001111";
    features = ["mips32", "mips64"];
    reads = ["memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "break" {
    architecture = "mips";
    operands = ["code:uimm10=0", "code2:uimm10=0"];
    encoding = "000000 code:10 code2:10 001101";
    reads = ["memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
    builtin = "break";
}

instruction "syscall" {
    architecture = "mips";
    operands = ["code:uimm20=0"];
    encoding = "000000 code:20 001100";
    reads = ["memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
    builtin = "syscall";
}

instruction "ehb" {
    architecture = "mips";
    encoding = "000000 00000 00000 00000 00011 000000";
}

instruction "eret" {
    architecture = "mips";
    encoding = "010000 10000 00000 00000 00000 011000";
    features = ["mips3", "mips32", "allegrex"];
    reads = ["cp0", "tlb"];
    writes = ["cp0"];
    hazards = ["no-delay-slot"];
    control = "exit";
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0.14@4", "cp0.30@4", "tlb@4", "cp0.12@3"];
    builtin = "eret";
}

instruction "cache" {
    architecture = "mips";
    operands = ["op:uimm5", "address:mem"];
    encoding = "101111 address.base:5 op:5 address.offset:16";
    features = ["mips3", "mips32", "allegrex"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["memory", "cp0", "tlb"];
    writes = ["memory", "cp0"];
    privileged = true;
    volatile = true;
    hazard_uses = ["tlb@4", "dcache.line@3"];
    hazard_writes = ["cp0.28@8 if op=4|5|6|7", "cp0.29@8 if op=4|5|6|7"];
    builtin = "cache";
}

instruction "mfc2" {
    architecture = "mips";
    operands = ["rt:gpr32", "rd:cp2"];
    encoding = "010010 00000 rt:5 rd:5 00000000 000";
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
}

instruction "mfc2/select" {
    architecture = "mips";
    mnemonic = "mfc2";
    operands = ["rt:gpr32", "rd:cp2", "sel:uimm3"];
    encoding = "010010 00000 rt:5 rd:5 00000000 sel:3";
    features = ["mips32", "mips64"];
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
}

instruction "mtc2" {
    architecture = "mips";
    operands = ["rt:gpr32", "rd:cp2"];
    encoding = "010010 00100 rt:5 rd:5 00000000 000";
    reads = ["rt"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
}

instruction "mtc2/select" {
    architecture = "mips";
    mnemonic = "mtc2";
    operands = ["rt:gpr32", "rd:cp2", "sel:uimm3"];
    encoding = "010010 00100 rt:5 rd:5 00000000 sel:3";
    features = ["mips32", "mips64"];
    reads = ["rt"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
}

instruction "cfc2" {
    architecture = "mips";
    operands = ["rt:gpr32", "rd:cp2"];
    encoding = "010010 00010 rt:5 rd:5 00000000 000";
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
}

instruction "ctc2" {
    architecture = "mips";
    operands = ["rt:gpr32", "rd:cp2"];
    encoding = "010010 00110 rt:5 rd:5 00000000 000";
    reads = ["rt"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
}

instruction "dmfc2" {
    architecture = "mips";
    operands = ["rt:gpr64", "rd:cp2"];
    encoding = "010010 00001 rt:5 rd:5 00000000 000";
    features = ["mips3"];
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
}

instruction "dmfc2/select" {
    architecture = "mips";
    mnemonic = "dmfc2";
    operands = ["rt:gpr64", "rd:cp2", "sel:uimm3"];
    encoding = "010010 00001 rt:5 rd:5 00000000 sel:3";
    features = ["mips64"];
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
}

instruction "dmtc2" {
    architecture = "mips";
    operands = ["rt:gpr64", "rd:cp2"];
    encoding = "010010 00101 rt:5 rd:5 00000000 000";
    features = ["mips3"];
    reads = ["rt"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
}

instruction "dmtc2/select" {
    architecture = "mips";
    mnemonic = "dmtc2";
    operands = ["rt:gpr64", "rd:cp2", "sel:uimm3"];
    encoding = "010010 00101 rt:5 rd:5 00000000 sel:3";
    features = ["mips64"];
    reads = ["rt"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
}

instruction "lwc2" {
    architecture = "mips";
    operands = ["rt:cp2", "address:mem32"];
    encoding = "110010 address.base:5 rt:5 address.offset:16";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    hazards = ["load", "coprocessor-load", "coprocessor"];
}

instruction "lwc2/r6" {
    architecture = "mips";
    mnemonic = "lwc2";
    operands = ["rt:cp2", "address:mem32_simm11"];
    encoding = "010010 01010 rt:5 address.base:5 address.offset:11";
    features = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    hazards = ["load", "coprocessor-load", "coprocessor"];
}

instruction "swc2" {
    architecture = "mips";
    operands = ["rt:cp2", "address:mem32"];
    encoding = "111010 address.base:5 rt:5 address.offset:16";
    excludes = ["mips32r6", "mips64r6"];
    writes = ["memory"];
    hazards = ["coprocessor"];
}

instruction "swc2/r6" {
    architecture = "mips";
    mnemonic = "swc2";
    operands = ["rt:cp2", "address:mem32_simm11"];
    encoding = "010010 01011 rt:5 address.base:5 address.offset:11";
    features = ["mips32r6", "mips64r6"];
    writes = ["memory"];
    hazards = ["coprocessor"];
}

instruction "ldc2" {
    architecture = "mips";
    operands = ["rt:cp2", "address:mem64"];
    encoding = "110110 address.base:5 rt:5 address.offset:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    hazards = ["load", "coprocessor-load", "coprocessor"];
}

instruction "ldc2/r6" {
    architecture = "mips";
    mnemonic = "ldc2";
    operands = ["rt:cp2", "address:mem64_simm11"];
    encoding = "010010 01110 rt:5 address.base:5 address.offset:11";
    features = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    hazards = ["load", "coprocessor-load", "coprocessor"];
}

instruction "sdc2" {
    architecture = "mips";
    operands = ["rt:cp2", "address:mem64"];
    encoding = "111110 address.base:5 rt:5 address.offset:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    writes = ["memory"];
    hazards = ["coprocessor"];
}

instruction "sdc2/r6" {
    architecture = "mips";
    mnemonic = "sdc2";
    operands = ["rt:cp2", "address:mem64_simm11"];
    encoding = "010010 01111 rt:5 address.base:5 address.offset:11";
    features = ["mips32r6", "mips64r6"];
    writes = ["memory"];
    hazards = ["coprocessor"];
}

instruction "bc2f" {
    architecture = "mips";
    operands = ["target:branch"];
    encoding = "010010 01000 000 00 target:16";
    excludes = ["mips32r6", "mips64r6"];
    hazards = ["coprocessor", "condition-read"];
    control = "branch";
    delay_slot = true;
}

instruction "bc2f/cc" {
    architecture = "mips";
    mnemonic = "bc2f";
    operands = ["cc:cc2", "target:branch"];
    encoding = "010010 01000 cc:3 00 target:16";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    hazards = ["coprocessor", "condition-read"];
    control = "branch";
    delay_slot = true;
}

instruction "bc2fl" {
    architecture = "mips";
    operands = ["target:branch"];
    encoding = "010010 01000 000 10 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    hazards = ["coprocessor", "condition-read"];
    control = "branch";
    delay_slot = true;
    likely = true;
}

instruction "bc2fl/cc" {
    architecture = "mips";
    mnemonic = "bc2fl";
    operands = ["cc:cc2", "target:branch"];
    encoding = "010010 01000 cc:3 10 target:16";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    hazards = ["coprocessor", "condition-read"];
    control = "branch";
    delay_slot = true;
    likely = true;
}

instruction "bc2t" {
    architecture = "mips";
    operands = ["target:branch"];
    encoding = "010010 01000 000 01 target:16";
    excludes = ["mips32r6", "mips64r6"];
    hazards = ["coprocessor", "condition-read"];
    control = "branch";
    delay_slot = true;
}

instruction "bc2t/cc" {
    architecture = "mips";
    mnemonic = "bc2t";
    operands = ["cc:cc2", "target:branch"];
    encoding = "010010 01000 cc:3 01 target:16";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    hazards = ["coprocessor", "condition-read"];
    control = "branch";
    delay_slot = true;
}

instruction "bc2tl" {
    architecture = "mips";
    operands = ["target:branch"];
    encoding = "010010 01000 000 11 target:16";
    features = ["mips2"];
    excludes = ["mips32r6", "mips64r6"];
    hazards = ["coprocessor", "condition-read"];
    control = "branch";
    delay_slot = true;
    likely = true;
}

instruction "bc2tl/cc" {
    architecture = "mips";
    mnemonic = "bc2tl";
    operands = ["cc:cc2", "target:branch"];
    encoding = "010010 01000 cc:3 11 target:16";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    hazards = ["coprocessor", "condition-read"];
    control = "branch";
    delay_slot = true;
    likely = true;
}

instruction "cop2" {
    architecture = "mips";
    operands = ["operation:uimm25"];
    encoding = "010010 1 operation:25";
    hazards = ["coprocessor", "condition-write"];
    volatile = true;
}

instruction "mfc0" {
    architecture = "mips";
    operands = ["rt:gpr32", "rd:cp0"];
    encoding = "010000 00000 rt:5 rd:5 00000 000000";
    reads = ["cp0"];
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0[rd]@4"];
    builtin = "mfc0";
}

instruction "mfc0/select" {
    architecture = "mips";
    mnemonic = "mfc0";
    operands = ["rt:gpr32", "rd:cp0", "sel:uimm3"];
    encoding = "010000 00000 rt:5 rd:5 00000 000 sel:3";
    features = ["mips32", "mips64"];
    reads = ["cp0"];
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0[rd]@4"];
    builtin = "mfc0";
}

instruction "mtc0" {
    architecture = "mips";
    operands = ["rt:gpr32", "rd:cp0"];
    encoding = "010000 00100 rt:5 rd:5 00000 000000";
    reads = ["rt"];
    writes = ["cp0"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
    privileged = true;
    volatile = true;
    hazard_writes = ["cp0[rd]@7"];
    builtin = "mtc0";
}

instruction "mtc0/select" {
    architecture = "mips";
    mnemonic = "mtc0";
    operands = ["rt:gpr32", "rd:cp0", "sel:uimm3"];
    encoding = "010000 00100 rt:5 rd:5 00000 000 sel:3";
    features = ["mips32", "mips64"];
    reads = ["rt"];
    writes = ["cp0"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
    privileged = true;
    volatile = true;
    hazard_writes = ["cp0[rd]@7"];
    builtin = "mtc0";
}

instruction "dmfc0" {
    architecture = "mips";
    operands = ["rt:gpr64", "rd:cp0"];
    encoding = "010000 00001 rt:5 rd:5 00000 000000";
    features = ["mips3"];
    reads = ["cp0"];
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0[rd]@4"];
    builtin = "dmfc0";
}

instruction "dmfc0/select" {
    architecture = "mips";
    mnemonic = "dmfc0";
    operands = ["rt:gpr64", "rd:cp0", "sel:uimm3"];
    encoding = "010000 00001 rt:5 rd:5 00000 000 sel:3";
    features = ["mips64"];
    reads = ["cp0"];
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0[rd]@4"];
    builtin = "dmfc0";
}

instruction "dmtc0" {
    architecture = "mips";
    operands = ["rt:gpr64", "rd:cp0"];
    encoding = "010000 00101 rt:5 rd:5 00000 000000";
    features = ["mips3"];
    reads = ["rt"];
    writes = ["cp0"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
    privileged = true;
    volatile = true;
    hazard_writes = ["cp0[rd]@7"];
    builtin = "dmtc0";
}

instruction "dmtc0/select" {
    architecture = "mips";
    mnemonic = "dmtc0";
    operands = ["rt:gpr64", "rd:cp0", "sel:uimm3"];
    encoding = "010000 00101 rt:5 rd:5 00000 000 sel:3";
    features = ["mips64"];
    reads = ["rt"];
    writes = ["cp0"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
    privileged = true;
    volatile = true;
    hazard_writes = ["cp0[rd]@7"];
    builtin = "dmtc0";
}

instruction "tlbp" {
    architecture = "mips";
    encoding = "010000 10000 00000 00000 00000 001000";
    reads = ["cp0", "tlb"];
    writes = ["cp0"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0.5@3", "cp0.10@3", "tlb@4"];
    hazard_writes = ["cp0.0@7"];
    builtin = "tlbp";
}

instruction "tlbr" {
    architecture = "mips";
    encoding = "010000 10000 00000 00000 00000 000001";
    reads = ["cp0", "tlb"];
    writes = ["cp0"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0.0@5", "tlb@5"];
    hazard_writes = ["cp0.5@8", "cp0.10@8", "cp0.2@8", "cp0.3@8"];
    builtin = "tlbr";
}

instruction "tlbwi" {
    architecture = "mips";
    encoding = "010000 10000 00000 00000 00000 000010";
    reads = ["cp0"];
    writes = ["tlb"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0.0@5", "cp0.5@5", "cp0.10@5", "cp0.2@5", "cp0.3@5"];
    hazard_writes = ["tlb@8"];
    builtin = "tlbwi";
}

instruction "tlbwr" {
    architecture = "mips";
    encoding = "010000 10000 00000 00000 00000 000110";
    reads = ["cp0"];
    writes = ["tlb"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0.1@5", "cp0.5@5", "cp0.10@5", "cp0.2@5", "cp0.3@5"];
    hazard_writes = ["tlb@8"];
    builtin = "tlbwr";
}

instruction "rfe" {
    architecture = "mips";
    encoding = "010000 10000 00000 00000 00000 010000";
    excludes = ["mips3", "mips32"];
    reads = ["cp0"];
    writes = ["cp0"];
    privileged = true;
}

instruction "movn.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "rt:gpr"];
    encoding = "010001 10000 rt:5 fs:5 fd:5 010011";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "rt"];
    writes = ["fd"];
    keeps = ["fd"];
}

instruction "movn.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "rt:gpr"];
    encoding = "010001 10001 rt:5 fs:5 fd:5 010011";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "rt"];
    writes = ["fd"];
    keeps = ["fd"];
}

instruction "movz.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "rt:gpr"];
    encoding = "010001 10000 rt:5 fs:5 fd:5 010010";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "rt"];
    writes = ["fd"];
    keeps = ["fd"];
}

instruction "movz.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "rt:gpr"];
    encoding = "010001 10001 rt:5 fs:5 fd:5 010010";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "rt"];
    writes = ["fd"];
    keeps = ["fd"];
}

instruction "movt.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "cc:fcc"];
    encoding = "010001 10000 cc:3 01 fs:5 fd:5 010001";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "fcsr"];
    writes = ["fd"];
    keeps = ["fd"];
    hazards = ["condition-read"];
}

instruction "movt.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "cc:fcc"];
    encoding = "010001 10001 cc:3 01 fs:5 fd:5 010001";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "fcsr"];
    writes = ["fd"];
    keeps = ["fd"];
    hazards = ["condition-read"];
}

instruction "movf.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "cc:fcc"];
    encoding = "010001 10000 cc:3 00 fs:5 fd:5 010001";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "fcsr"];
    writes = ["fd"];
    keeps = ["fd"];
    hazards = ["condition-read"];
}

instruction "movf.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "cc:fcc"];
    encoding = "010001 10001 cc:3 00 fs:5 fd:5 010001";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "fcsr"];
    writes = ["fd"];
    keeps = ["fd"];
    hazards = ["condition-read"];
}

instruction "movz" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 001010";
    features = ["mips4", "mips32", "mips64", "allegrex"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "movf" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "cc:fcc"];
    encoding = "000000 rs:5 cc:3 00 rd:5 00000 000001";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "fcsr"];
    writes = ["rd"];
    keeps = ["rd"];
    hazards = ["condition-read"];
}

instruction "movt" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "cc:fcc"];
    encoding = "000000 rs:5 cc:3 01 rd:5 00000 000001";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "fcsr"];
    writes = ["rd"];
    keeps = ["rd"];
    hazards = ["condition-read"];
}

instruction "add" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 100000";
    reads = ["rs", "rt", "memory"];
    writes = ["rd", "memory"];
    volatile = true;
}

instruction "add/immediate" {
    architecture = "mips";
    mnemonic = "add";
    operands = ["rd:gpr32", "rs:gpr32", "value:imm"];
    expands = ["addi rd, rs, value"];
    otherwise = ["add rd, rs, $at"];
    excludes = ["mips32r6", "mips64r6"];
}

instruction "addi" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "imm:simm16"];
    encoding = "001000 rs:5 rt:5 imm:16";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "sub" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 100010";
    reads = ["rs", "rt", "memory"];
    writes = ["rd", "memory"];
    volatile = true;
}

instruction "sub/immediate" {
    architecture = "mips";
    mnemonic = "sub";
    operands = ["rd:gpr32", "rs:gpr32", "value:imm"];
    expands = ["addi rd, rs, -value"];
    otherwise = ["sub rd, rs, $at"];
    excludes = ["mips32r6", "mips64r6"];
}

instruction "dadd" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 101100";
    features = ["mips3"];
    reads = ["rs", "rt", "memory"];
    writes = ["rd", "memory"];
    volatile = true;
}

instruction "dadd/immediate" {
    architecture = "mips";
    mnemonic = "dadd";
    operands = ["rd:gpr64", "rs:gpr64", "value:imm"];
    expands = ["daddi rd, rs, value"];
    otherwise = ["dadd rd, rs, $at"];
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
}

instruction "daddi" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "imm:simm16"];
    encoding = "011000 rs:5 rt:5 imm:16";
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "dsub" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 101110";
    features = ["mips3"];
    reads = ["rs", "rt", "memory"];
    writes = ["rd", "memory"];
    volatile = true;
}

instruction "dsub/immediate" {
    architecture = "mips";
    mnemonic = "dsub";
    operands = ["rd:gpr64", "rs:gpr64", "value:imm"];
    expands = ["daddi rd, rs, -value"];
    otherwise = ["dsub rd, rs, $at"];
    features = ["mips3"];
    excludes = ["mips32r6", "mips64r6"];
}

instruction "negu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32=rd"];
    encoding = "000000 zero:5 rs:5 rd:5 00000 100011";
    reads = ["rs"];
    writes = ["rd"];
}

instruction "neg" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32=rd"];
    encoding = "000000 zero:5 rs:5 rd:5 00000 100010";
    reads = ["rs", "memory"];
    writes = ["rd", "memory"];
    volatile = true;
}

instruction "not" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr=rd"];
    encoding = "000000 rs:5 zero:5 rd:5 00000 100111";
    reads = ["rs"];
    writes = ["rd"];
}

instruction "dli" {
    architecture = "mips";
    operands = ["rt:gpr64", "value:imm"];
    macro = "dli";
    features = ["mips3"];
}

instruction "ssnop" {
    architecture = "mips";
    encoding = "000000 00000 00000 00000 00001 000000";
}

instruction "wait" {
    architecture = "mips";
    encoding = "010000 10000 00000 00000 00000 100000";
    features = ["mips32", "mips64"];
    reads = ["memory"];
    writes = ["memory"];
    privileged = true;
    volatile = true;
    builtin = "wait";
}

instruction "wait/mips3" {
    architecture = "mips";
    mnemonic = "wait";
    encoding = "010000 10000 00000 00000 00000 100000";
    features = ["mips3"];
    reads = ["memory"];
    writes = ["memory"];
    privileged = true;
    volatile = true;
    builtin = false;
}

instruction "teq" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "code:uimm10=0"];
    encoding = "000000 rs:5 rt:5 code:10 110100";
    features = ["mips2"];
    excludes = ["allegrex"];
    reads = ["rs", "rt", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "teq/immediate" {
    architecture = "mips";
    mnemonic = "teq";
    operands = ["rs:gpr", "value:imm"];
    expands = ["teqi rs, value"];
    otherwise = ["teq rs, $at"];
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
}

instruction "tne" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "code:uimm10=0"];
    encoding = "000000 rs:5 rt:5 code:10 110110";
    features = ["mips2"];
    excludes = ["allegrex"];
    reads = ["rs", "rt", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "tne/immediate" {
    architecture = "mips";
    mnemonic = "tne";
    operands = ["rs:gpr", "value:imm"];
    expands = ["tnei rs, value"];
    otherwise = ["tne rs, $at"];
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
}

instruction "tge" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "code:uimm10=0"];
    encoding = "000000 rs:5 rt:5 code:10 110000";
    features = ["mips2"];
    excludes = ["allegrex"];
    reads = ["rs", "rt", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "tge/immediate" {
    architecture = "mips";
    mnemonic = "tge";
    operands = ["rs:gpr", "value:imm"];
    expands = ["tgei rs, value"];
    otherwise = ["tge rs, $at"];
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
}

instruction "tgeu" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "code:uimm10=0"];
    encoding = "000000 rs:5 rt:5 code:10 110001";
    features = ["mips2"];
    excludes = ["allegrex"];
    reads = ["rs", "rt", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "tgeu/immediate" {
    architecture = "mips";
    mnemonic = "tgeu";
    operands = ["rs:gpr", "value:imm"];
    expands = ["tgeiu rs, value"];
    otherwise = ["tgeu rs, $at"];
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
}

instruction "tlt" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "code:uimm10=0"];
    encoding = "000000 rs:5 rt:5 code:10 110010";
    features = ["mips2"];
    excludes = ["allegrex"];
    reads = ["rs", "rt", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "tlt/immediate" {
    architecture = "mips";
    mnemonic = "tlt";
    operands = ["rs:gpr", "value:imm"];
    expands = ["tlti rs, value"];
    otherwise = ["tlt rs, $at"];
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
}

instruction "tltu" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "code:uimm10=0"];
    encoding = "000000 rs:5 rt:5 code:10 110011";
    features = ["mips2"];
    excludes = ["allegrex"];
    reads = ["rs", "rt", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "tltu/immediate" {
    architecture = "mips";
    mnemonic = "tltu";
    operands = ["rs:gpr", "value:imm"];
    expands = ["tltiu rs, value"];
    otherwise = ["tltu rs, $at"];
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
}

instruction "teqi" {
    architecture = "mips";
    operands = ["rs:gpr", "imm:simm16"];
    encoding = "000001 rs:5 01100 imm:16";
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "tnei" {
    architecture = "mips";
    operands = ["rs:gpr", "imm:simm16"];
    encoding = "000001 rs:5 01110 imm:16";
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "tgei" {
    architecture = "mips";
    operands = ["rs:gpr", "imm:simm16"];
    encoding = "000001 rs:5 01000 imm:16";
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "tgeiu" {
    architecture = "mips";
    operands = ["rs:gpr", "imm:simm16"];
    encoding = "000001 rs:5 01001 imm:16";
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "tlti" {
    architecture = "mips";
    operands = ["rs:gpr", "imm:simm16"];
    encoding = "000001 rs:5 01010 imm:16";
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "tltiu" {
    architecture = "mips";
    operands = ["rs:gpr", "imm:simm16"];
    encoding = "000001 rs:5 01011 imm:16";
    features = ["mips2"];
    excludes = ["allegrex", "mips32r6", "mips64r6"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "mul" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 000010";
    features = ["mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
    latency = 7;
}

instruction "mul/immediate" {
    architecture = "mips";
    mnemonic = "mul";
    operands = ["rd:gpr32", "rs:gpr32", "value:imm"];
    otherwise = ["mult rs, $at", "mflo rd"];
    excludes = ["mips32r6", "mips64r6"];
}

instruction "mul/macro" {
    architecture = "mips";
    mnemonic = "mul";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    expands = ["multu rs, rt", "mflo rd"];
    excludes = ["mips32r6", "mips64r6"];
}

instruction "madd" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 00000 00000 000000";
    features = ["mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
}

instruction "madd/allegrex" {
    architecture = "mips";
    mnemonic = "madd";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 00000 00000 011100";
    features = ["allegrex"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
}

instruction "maddu" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 00000 00000 000001";
    features = ["mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
}

instruction "maddu/allegrex" {
    architecture = "mips";
    mnemonic = "maddu";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 00000 00000 011101";
    features = ["allegrex"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
}

instruction "msub" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 00000 00000 000100";
    features = ["mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
}

instruction "msub/allegrex" {
    architecture = "mips";
    mnemonic = "msub";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 00000 00000 101110";
    features = ["allegrex"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
}

instruction "msubu" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 00000 00000 000101";
    features = ["mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
}

instruction "msubu/allegrex" {
    architecture = "mips";
    mnemonic = "msubu";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 00000 00000 101111";
    features = ["allegrex"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
}

instruction "ext" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "pos:0..31", "size:1..32"];
    encoding = "011111 rs:5 rt:5 size-1:5 pos:5 000000";
    features = ["mips32r2", "mips64r2", "allegrex"];
    reads = ["rs"];
    writes = ["rt"];
    constraints = ["pos+size <= 32"];
}

instruction "ins" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "pos:0..31", "size:1..32"];
    encoding = "011111 rs:5 rt:5 pos+size-1:5 pos:5 000100";
    features = ["mips32r2", "mips64r2", "allegrex"];
    reads = ["rt", "rs"];
    writes = ["rt"];
    constraints = ["pos+size <= 32"];
}

instruction "seb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 10000 100000";
    features = ["mips32r2", "mips64r2", "allegrex"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "seh" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 11000 100000";
    features = ["mips32r2", "mips64r2", "allegrex"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "pref" {
    architecture = "mips";
    operands = ["op:uimm5", "address:mem"];
    encoding = "110011 address.base:5 op:5 address.offset:16";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
}

instruction "max" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 101100";
    features = ["allegrex"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "min" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 101101";
    features = ["allegrex"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "bitrev" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 10100 100000";
    features = ["allegrex"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "mfic" {
    architecture = "mips";
    operands = ["rt:gpr32", "rd:cp0"];
    encoding = "011100 00000 rt:5 rd:5 00000 100100";
    features = ["allegrex"];
    reads = ["ic"];
    writes = ["rt"];
    volatile = true;
}

instruction "mtic" {
    architecture = "mips";
    operands = ["rt:gpr32", "rd:cp0"];
    encoding = "011100 00000 rt:5 rd:5 00000 100110";
    features = ["allegrex"];
    reads = ["rt"];
    writes = ["ic"];
    volatile = true;
}

instruction "cvt.w.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 100100";
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "cvt.w.d" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 100100";
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "cvt.l.s" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 100101";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "cvt.l.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 100101";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "round.w.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 001100";
    features = ["mips2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "round.w.d" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 001100";
    features = ["mips2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "ceil.w.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 001110";
    features = ["mips2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "ceil.w.d" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 001110";
    features = ["mips2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "floor.w.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 001111";
    features = ["mips2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "floor.w.d" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 001111";
    features = ["mips2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "round.l.s" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 001000";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "round.l.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 001000";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "ceil.l.s" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 001010";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "ceil.l.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 001010";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "floor.l.s" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 001011";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "floor.l.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 001011";
    features = ["mips3", "mips32r2"];
    reads = ["fs"];
    writes = ["fd"];
    latency = 5;
}

instruction "c.f.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 110000";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.f.s/cc" {
    architecture = "mips";
    mnemonic = "c.f.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 110000";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.f.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 110000";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.f.d/cc" {
    architecture = "mips";
    mnemonic = "c.f.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 110000";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ueq.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 110011";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ueq.s/cc" {
    architecture = "mips";
    mnemonic = "c.ueq.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 110011";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ueq.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 110011";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ueq.d/cc" {
    architecture = "mips";
    mnemonic = "c.ueq.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 110011";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ult.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 110101";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ult.s/cc" {
    architecture = "mips";
    mnemonic = "c.ult.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 110101";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ult.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 110101";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ult.d/cc" {
    architecture = "mips";
    mnemonic = "c.ult.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 110101";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ole.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 110110";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ole.s/cc" {
    architecture = "mips";
    mnemonic = "c.ole.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 110110";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ole.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 110110";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ole.d/cc" {
    architecture = "mips";
    mnemonic = "c.ole.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 110110";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ule.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 110111";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ule.s/cc" {
    architecture = "mips";
    mnemonic = "c.ule.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 110111";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ule.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 110111";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ule.d/cc" {
    architecture = "mips";
    mnemonic = "c.ule.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 110111";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.sf.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 111000";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.sf.s/cc" {
    architecture = "mips";
    mnemonic = "c.sf.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 111000";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.sf.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 111000";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.sf.d/cc" {
    architecture = "mips";
    mnemonic = "c.sf.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 111000";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngle.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 111001";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngle.s/cc" {
    architecture = "mips";
    mnemonic = "c.ngle.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 111001";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngle.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 111001";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngle.d/cc" {
    architecture = "mips";
    mnemonic = "c.ngle.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 111001";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.seq.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 111010";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.seq.s/cc" {
    architecture = "mips";
    mnemonic = "c.seq.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 111010";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.seq.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 111010";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.seq.d/cc" {
    architecture = "mips";
    mnemonic = "c.seq.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 111010";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngl.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 111011";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngl.s/cc" {
    architecture = "mips";
    mnemonic = "c.ngl.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 111011";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngl.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 111011";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngl.d/cc" {
    architecture = "mips";
    mnemonic = "c.ngl.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 111011";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.nge.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 111101";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.nge.s/cc" {
    architecture = "mips";
    mnemonic = "c.nge.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 111101";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.nge.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 111101";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.nge.d/cc" {
    architecture = "mips";
    mnemonic = "c.nge.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 111101";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngt.s" {
    architecture = "mips";
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 111111";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngt.s/cc" {
    architecture = "mips";
    mnemonic = "c.ngt.s";
    operands = ["cc:fcc", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 cc:3 00 111111";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngt.d" {
    architecture = "mips";
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 00000 111111";
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "c.ngt.d/cc" {
    architecture = "mips";
    mnemonic = "c.ngt.d";
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 cc:3 00 111111";
    features = ["mips4", "mips32", "mips64"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "dsbh" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64"];
    encoding = "011111 00000 rt:5 rd:5 00010 100100";
    features = ["mips64r2"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "dshd" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64"];
    encoding = "011111 00000 rt:5 rd:5 00101 100100";
    features = ["mips64r2"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "drotr" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "sa:uimm6"];
    encoding = "000000 00001 rt:5 rd:5 sa[4:0] 111 sa[5] 10";
    features = ["mips64r2"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "drotr32" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "sa:uimm5"];
    encoding = "000000 00001 rt:5 rd:5 sa:5 111110";
    features = ["mips64r2"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "drotrv" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64", "rs:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00001 010110";
    features = ["mips64r2"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "dext" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "pos:0..31", "size:1..32"];
    encoding = "011111 rs:5 rt:5 size-1:5 pos:5 000011";
    features = ["mips64r2"];
    reads = ["rs"];
    writes = ["rt"];
}

instruction "dext/middle" {
    architecture = "mips";
    mnemonic = "dext";
    alias = "dextm";
}

instruction "dext/upper" {
    architecture = "mips";
    mnemonic = "dext";
    alias = "dextu";
}

instruction "dextm" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "pos:0..31", "size:33..64"];
    encoding = "011111 rs:5 rt:5 size-33:5 pos:5 000001";
    features = ["mips64r2"];
    reads = ["rs"];
    writes = ["rt"];
    constraints = ["pos+size <= 64"];
}

instruction "dextu" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "pos:32..63", "size:1..32"];
    encoding = "011111 rs:5 rt:5 size-1:5 pos-32:5 000010";
    features = ["mips64r2"];
    reads = ["rs"];
    writes = ["rt"];
    constraints = ["pos+size <= 64"];
}

instruction "dins" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "pos:0..31", "size:1..32"];
    encoding = "011111 rs:5 rt:5 pos+size-1:5 pos:5 000111";
    features = ["mips64r2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
    constraints = ["pos+size <= 32"];
}

instruction "dins/middle" {
    architecture = "mips";
    mnemonic = "dins";
    alias = "dinsm";
}

instruction "dins/upper" {
    architecture = "mips";
    mnemonic = "dins";
    alias = "dinsu";
}

instruction "dinsm" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "pos:0..31", "size:2..64"];
    encoding = "011111 rs:5 rt:5 pos+size-33:5 pos:5 000101";
    features = ["mips64r2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
    constraints = ["pos+size > 32", "pos+size <= 64"];
}

instruction "dinsu" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "pos:32..63", "size:1..32"];
    encoding = "011111 rs:5 rt:5 pos+size-33:5 pos-32:5 000110";
    features = ["mips64r2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
    constraints = ["pos+size <= 64"];
}

# Release 6 (MIPS32R6 and MIPS64R6). The forms R6 removes exclude it; these
# are the forms it adds or re-encodes. A compact branch has no delay slot,
# and a conditional one has a forbidden slot: the next instruction must not
# transfer control. PC-relative operands count from the instruction itself,
# branch21 and branch26 from the next one.
instruction "mul/r6" {
    architecture = "mips";
    mnemonic = "mul";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00010 011000";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "muh" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00011 011000";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 7;
}

instruction "mulu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00010 011001";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 7;
}

instruction "muhu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00011 011001";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 7;
}

instruction "div/r6" {
    architecture = "mips";
    mnemonic = "div";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00010 011010";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "mod" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00011 011010";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 35;
}

instruction "divu/r6" {
    architecture = "mips";
    mnemonic = "divu";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00010 011011";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "modu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00011 011011";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 35;
}

instruction "dmul" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00010 011100";
    features = ["mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 7;
}

instruction "dmuh" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00011 011100";
    features = ["mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 7;
}

instruction "dmulu" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00010 011101";
    features = ["mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 7;
}

instruction "dmuhu" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00011 011101";
    features = ["mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 7;
}

instruction "ddiv/r6" {
    architecture = "mips";
    mnemonic = "ddiv";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00010 011110";
    features = ["mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "dmod" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00011 011110";
    features = ["mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 35;
}

instruction "ddivu/r6" {
    architecture = "mips";
    mnemonic = "ddivu";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00010 011111";
    features = ["mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "dmodu" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00011 011111";
    features = ["mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    latency = 35;
}

instruction "seleqz" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 110101";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "selnez" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 110111";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "sel.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 010000";
    features = ["mips32r6", "mips64r6"];
    reads = ["fd", "fs", "ft"];
    writes = ["fd"];
}

instruction "sel.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 010000";
    features = ["mips32r6", "mips64r6"];
    reads = ["fd", "fs", "ft"];
    writes = ["fd"];
}

instruction "seleqz.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 010100";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "selnez.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 010111";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "seleqz.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 010100";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "selnez.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 010111";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.af.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 00000";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.un.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 00001";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.eq.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 00010";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.ueq.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 00011";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.lt.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 00100";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.ult.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 00101";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.le.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 00110";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.ule.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 00111";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.saf.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 01000";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sun.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 01001";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.seq.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 01010";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sueq.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 01011";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.slt.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 01100";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sult.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 01101";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sle.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 01110";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sule.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 01111";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.or.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 10001";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.une.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 10010";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.ne.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 10011";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sor.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 11001";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sune.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 11010";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sne.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10100 ft:5 fs:5 fd:5 0 11011";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.af.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 00000";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.un.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 00001";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.eq.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 00010";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.ueq.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 00011";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.lt.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 00100";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.ult.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 00101";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.le.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 00110";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.ule.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 00111";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.saf.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 01000";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sun.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 01001";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.seq.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 01010";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sueq.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 01011";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.slt.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 01100";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sult.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 01101";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sle.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 01110";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sule.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 01111";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.or.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 10001";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.une.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 10010";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.ne.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 10011";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sor.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 11001";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sune.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 11010";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "cmp.sne.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10101 ft:5 fs:5 fd:5 0 11011";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "bc1eqz" {
    architecture = "mips";
    operands = ["ft:fpr64", "target:branch"];
    encoding = "010001 01001 ft:5 target:16";
    features = ["mips32r6", "mips64r6"];
    reads = ["ft"];
    control = "branch";
    condition = "fpr-bit-zero";
    delay_slot = true;
}

instruction "bc1eqz/single" {
    mnemonic = "bc1eqz";
    architecture = "mips";
    operands = ["ft:fpr32", "target:branch"];
    encoding = "010001 01001 ft:5 target:16";
    features = ["mips32r6", "mips64r6"];
    reads = ["ft"];
    control = "branch";
    condition = "fpr-bit-zero";
    delay_slot = true;
}

instruction "bc1nez" {
    architecture = "mips";
    operands = ["ft:fpr64", "target:branch"];
    encoding = "010001 01101 ft:5 target:16";
    features = ["mips32r6", "mips64r6"];
    reads = ["ft"];
    control = "branch";
    condition = "fpr-bit-nonzero";
    delay_slot = true;
}

instruction "bc1nez/single" {
    mnemonic = "bc1nez";
    architecture = "mips";
    operands = ["ft:fpr32", "target:branch"];
    encoding = "010001 01101 ft:5 target:16";
    features = ["mips32r6", "mips64r6"];
    reads = ["ft"];
    control = "branch";
    condition = "fpr-bit-nonzero";
    delay_slot = true;
}

instruction "maddf.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 011000";
    features = ["mips32r6", "mips64r6"];
    reads = ["fd", "fs", "ft"];
    writes = ["fd"];
}

instruction "msubf.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 011001";
    features = ["mips32r6", "mips64r6"];
    reads = ["fd", "fs", "ft"];
    writes = ["fd"];
}

instruction "rint.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 011010";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs"];
    writes = ["fd"];
}

instruction "class.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 011011";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs"];
    writes = ["fd"];
}

instruction "min.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 011100";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "mina.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 011101";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "max.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 011110";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "maxa.s" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 011111";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "maddf.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 011000";
    features = ["mips32r6", "mips64r6"];
    reads = ["fd", "fs", "ft"];
    writes = ["fd"];
}

instruction "msubf.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 011001";
    features = ["mips32r6", "mips64r6"];
    reads = ["fd", "fs", "ft"];
    writes = ["fd"];
}

instruction "rint.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 011010";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs"];
    writes = ["fd"];
}

instruction "class.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010001 10001 00000 fs:5 fd:5 011011";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs"];
    writes = ["fd"];
}

instruction "min.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 011100";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "mina.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 011101";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "max.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 011110";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "maxa.d" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010001 10001 ft:5 fs:5 fd:5 011111";
    features = ["mips32r6", "mips64r6"];
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "bc" {
    architecture = "mips";
    operands = ["target:branch26"];
    encoding = "110010 target:26";
    features = ["mips32r6", "mips64r6"];
    control = "jump";
    hazards = ["no-delay-slot"];
}

instruction "balc" {
    architecture = "mips";
    operands = ["target:branch26"];
    encoding = "111010 target:26";
    features = ["mips32r6", "mips64r6"];
    writes = ["ra"];
    control = "jump";
    hazards = ["no-delay-slot"];
}

instruction "beqzc" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch21"];
    encoding = "110110 rs:5 target:21";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rs != 0"];
    reads = ["rs"];
    control = "branch";
    condition = "equal";
    hazards = ["no-delay-slot"];
}

instruction "bnezc" {
    architecture = "mips";
    operands = ["rs:gpr", "target:branch21"];
    encoding = "111110 rs:5 target:21";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rs != 0"];
    reads = ["rs"];
    control = "branch";
    condition = "not-equal";
    hazards = ["no-delay-slot"];
}

instruction "jic" {
    architecture = "mips";
    operands = ["rt:gpr", "offset:simm16"];
    encoding = "110110 00000 rt:5 offset:16";
    features = ["mips32r6", "mips64r6"];
    reads = ["rt"];
    control = "exit";
    hazards = ["no-delay-slot"];
}

instruction "jialc" {
    architecture = "mips";
    operands = ["rt:gpr", "offset:simm16"];
    encoding = "111110 00000 rt:5 offset:16";
    features = ["mips32r6", "mips64r6"];
    reads = ["rt"];
    writes = ["ra"];
    control = "jump";
    hazards = ["no-delay-slot"];
}

instruction "jrc" {
    architecture = "mips";
    operands = ["rt:gpr"];
    encoding = "110110 00000 rt:5 0000000000000000";
    features = ["mips32r6", "mips64r6"];
    reads = ["rt"];
    control = "exit";
    hazards = ["no-delay-slot"];
}

instruction "beqc" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "001000 rs:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rs != 0", "rt-rs > 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "equal";
    hazards = ["no-delay-slot"];
}

instruction "beqc/swapped" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "001000 rt:5 rs:5 target:16";
    features = ["mips32r6", "mips64r6"];
    mnemonic = "beqc";
    constraints = ["rt != 0", "rs-rt > 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "equal";
    hazards = ["no-delay-slot"];
}

instruction "bnec" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "011000 rs:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rs != 0", "rt-rs > 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "not-equal";
    hazards = ["no-delay-slot"];
}

instruction "bnec/swapped" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "011000 rt:5 rs:5 target:16";
    features = ["mips32r6", "mips64r6"];
    mnemonic = "bnec";
    constraints = ["rt != 0", "rs-rt > 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "not-equal";
    hazards = ["no-delay-slot"];
}

instruction "bovc" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "001000 rs:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rs-rt >= 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "overflow";
    hazards = ["no-delay-slot"];
}

instruction "bovc/swapped" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "001000 rt:5 rs:5 target:16";
    features = ["mips32r6", "mips64r6"];
    mnemonic = "bovc";
    constraints = ["rt-rs > 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "overflow";
    hazards = ["no-delay-slot"];
}

instruction "bnvc" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "011000 rs:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rs-rt >= 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "no-overflow";
    hazards = ["no-delay-slot"];
}

instruction "bnvc/swapped" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "011000 rt:5 rs:5 target:16";
    features = ["mips32r6", "mips64r6"];
    mnemonic = "bnvc";
    constraints = ["rt-rs > 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "no-overflow";
    hazards = ["no-delay-slot"];
}

instruction "bltc" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "010111 rs:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rs != 0", "rt != 0", "rs-rt != 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "less-than";
    hazards = ["no-delay-slot"];
}

instruction "bgec" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "010110 rs:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rs != 0", "rt != 0", "rs-rt != 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "greater-equal";
    hazards = ["no-delay-slot"];
}

instruction "bltuc" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "000111 rs:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rs != 0", "rt != 0", "rs-rt != 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "less-than-unsigned";
    hazards = ["no-delay-slot"];
}

instruction "bgeuc" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr", "target:branch"];
    encoding = "000110 rs:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rs != 0", "rt != 0", "rs-rt != 0"];
    reads = ["rs", "rt"];
    control = "branch";
    condition = "greater-equal-unsigned";
    hazards = ["no-delay-slot"];
}

instruction "bltzc" {
    architecture = "mips";
    operands = ["rt:gpr", "target:branch"];
    encoding = "010111 rt:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rt != 0"];
    reads = ["rt"];
    control = "branch";
    condition = "less-than-zero";
    hazards = ["no-delay-slot"];
}

instruction "bgezc" {
    architecture = "mips";
    operands = ["rt:gpr", "target:branch"];
    encoding = "010110 rt:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rt != 0"];
    reads = ["rt"];
    control = "branch";
    condition = "greater-equal-zero";
    hazards = ["no-delay-slot"];
}

instruction "blezc" {
    architecture = "mips";
    operands = ["rt:gpr", "target:branch"];
    encoding = "010110 00000 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rt != 0"];
    reads = ["rt"];
    control = "branch";
    condition = "less-equal-zero";
    hazards = ["no-delay-slot"];
}

instruction "bgtzc" {
    architecture = "mips";
    operands = ["rt:gpr", "target:branch"];
    encoding = "010111 00000 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rt != 0"];
    reads = ["rt"];
    control = "branch";
    condition = "greater-than-zero";
    hazards = ["no-delay-slot"];
}

instruction "beqzalc" {
    architecture = "mips";
    operands = ["rt:gpr", "target:branch"];
    encoding = "001000 00000 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rt != 0"];
    reads = ["rt"];
    writes = ["ra"];
    control = "branch";
    hazards = ["no-delay-slot"];
}

instruction "bnezalc" {
    architecture = "mips";
    operands = ["rt:gpr", "target:branch"];
    encoding = "011000 00000 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rt != 0"];
    reads = ["rt"];
    writes = ["ra"];
    control = "branch";
    hazards = ["no-delay-slot"];
}

instruction "blezalc" {
    architecture = "mips";
    operands = ["rt:gpr", "target:branch"];
    encoding = "000110 00000 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rt != 0"];
    reads = ["rt"];
    writes = ["ra"];
    control = "branch";
    hazards = ["no-delay-slot"];
}

instruction "bgezalc" {
    architecture = "mips";
    operands = ["rt:gpr", "target:branch"];
    encoding = "000110 rt:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rt != 0"];
    reads = ["rt"];
    writes = ["ra"];
    control = "branch";
    hazards = ["no-delay-slot"];
}

instruction "bgtzalc" {
    architecture = "mips";
    operands = ["rt:gpr", "target:branch"];
    encoding = "000111 00000 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rt != 0"];
    reads = ["rt"];
    writes = ["ra"];
    control = "branch";
    hazards = ["no-delay-slot"];
}

instruction "bltzalc" {
    architecture = "mips";
    operands = ["rt:gpr", "target:branch"];
    encoding = "000111 rt:5 rt:5 target:16";
    features = ["mips32r6", "mips64r6"];
    constraints = ["rt != 0"];
    reads = ["rt"];
    writes = ["ra"];
    control = "branch";
    hazards = ["no-delay-slot"];
}

instruction "addiupc" {
    architecture = "mips";
    operands = ["rs:gpr", "offset:pcrel19s2"];
    encoding = "111011 rs:5 00 offset:19";
    features = ["mips32r6", "mips64r6"];
    writes = ["rs"];
}

instruction "lapc" {
    architecture = "mips";
    alias = "addiupc";
}

instruction "lwpc" {
    architecture = "mips";
    operands = ["rs:gpr32", "offset:pcrel19s2"];
    encoding = "111011 rs:5 01 offset:19";
    features = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    writes = ["rs"];
    hazards = ["load"];
}

instruction "lwupc" {
    architecture = "mips";
    operands = ["rs:gpr64", "offset:pcrel19s2"];
    encoding = "111011 rs:5 10 offset:19";
    features = ["mips64r6"];
    reads = ["memory"];
    writes = ["rs"];
    hazards = ["load"];
}

instruction "ldpc" {
    architecture = "mips";
    operands = ["rs:gpr64", "offset:pcrel18s3"];
    encoding = "111011 rs:5 110 offset:18";
    features = ["mips64r6"];
    reads = ["memory"];
    writes = ["rs"];
    hazards = ["load"];
}

instruction "auipc" {
    architecture = "mips";
    operands = ["rs:gpr", "imm:uimm16"];
    encoding = "111011 rs:5 11110 imm:16";
    features = ["mips32r6", "mips64r6"];
    writes = ["rs"];
    volatile = true;
}

instruction "aluipc" {
    architecture = "mips";
    operands = ["rs:gpr", "imm:uimm16"];
    encoding = "111011 rs:5 11111 imm:16";
    features = ["mips32r6", "mips64r6"];
    writes = ["rs"];
    volatile = true;
}

instruction "lsa" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32", "sa:1..4"];
    encoding = "000000 rs:5 rt:5 rd:5 000 sa-1:2 000101";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "dlsa" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64", "sa:1..4"];
    encoding = "000000 rs:5 rt:5 rd:5 000 sa-1:2 010101";
    features = ["mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "aui" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "imm:uimm16"];
    encoding = "001111 rs:5 rt:5 imm:16";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["rt"];
}

instruction "daui" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "imm:uimm16"];
    encoding = "011101 rs:5 rt:5 imm:16";
    features = ["mips64r6"];
    constraints = ["rs != 0"];
    reads = ["rs"];
    writes = ["rt"];
}

# DAHI and DATI add to a register in place; GNU as spells it twice.
instruction "dahi" {
    architecture = "mips";
    operands = ["rs:gpr64", "rt:gpr64", "imm:uimm16"];
    encoding = "000001 rs+rt-rt:5 00110 imm:16";
    features = ["mips64r6"];
    constraints = ["rs-rt == 0"];
    reads = ["rs"];
    writes = ["rs"];
}

instruction "dati" {
    architecture = "mips";
    operands = ["rs:gpr64", "rt:gpr64", "imm:uimm16"];
    encoding = "000001 rs+rt-rt:5 11110 imm:16";
    features = ["mips64r6"];
    constraints = ["rs-rt == 0"];
    reads = ["rs"];
    writes = ["rs"];
}

instruction "align" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32", "bp:0..3"];
    encoding = "011111 rs:5 rt:5 rd:5 010 bp:2 100000";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "dalign" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64", "bp:0..7"];
    encoding = "011111 rs:5 rt:5 rd:5 01 bp:3 100100";
    features = ["mips64r6"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "bitswap" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 00000 100000";
    features = ["mips32r6", "mips64r6"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "dbitswap" {
    architecture = "mips";
    operands = ["rd:gpr64", "rt:gpr64"];
    encoding = "011111 00000 rt:5 rd:5 00000 100100";
    features = ["mips64r6"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "sigrie" {
    architecture = "mips";
    operands = ["code:uimm16"];
    encoding = "000001 00000 10111 code:16";
    features = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    writes = ["memory"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "clz/r6" {
    architecture = "mips";
    mnemonic = "clz";
    operands = ["rd:gpr32", "rs:gpr32"];
    encoding = "000000 rs:5 00000 rd:5 00001 010000";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "clo/r6" {
    architecture = "mips";
    mnemonic = "clo";
    operands = ["rd:gpr32", "rs:gpr32"];
    encoding = "000000 rs:5 00000 rd:5 00001 010001";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "dclz/r6" {
    architecture = "mips";
    mnemonic = "dclz";
    operands = ["rd:gpr64", "rs:gpr64"];
    encoding = "000000 rs:5 00000 rd:5 00001 010010";
    features = ["mips64r6"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "dclo/r6" {
    architecture = "mips";
    mnemonic = "dclo";
    operands = ["rd:gpr64", "rs:gpr64"];
    encoding = "000000 rs:5 00000 rd:5 00001 010011";
    features = ["mips64r6"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "ll/r6" {
    architecture = "mips";
    mnemonic = "ll";
    operands = ["rt:gpr32", "address:mem32_simm9"];
    encoding = "011111 address.base:5 rt:5 address.offset:9 0 110110";
    features = ["mips32r6", "mips64r6"];
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
}

instruction "lld/r6" {
    architecture = "mips";
    mnemonic = "lld";
    operands = ["rt:gpr64", "address:mem64_simm9"];
    encoding = "011111 address.base:5 rt:5 address.offset:9 0 110111";
    features = ["mips64r6"];
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["load"];
}

instruction "sc/r6" {
    architecture = "mips";
    mnemonic = "sc";
    operands = ["rt:gpr32", "address:mem32_simm9"];
    encoding = "011111 address.base:5 rt:5 address.offset:9 0 100110";
    features = ["mips32r6", "mips64r6"];
    reads = ["rt", "memory"];
    writes = ["rt", "memory"];
}

instruction "scd/r6" {
    architecture = "mips";
    mnemonic = "scd";
    operands = ["rt:gpr64", "address:mem64_simm9"];
    encoding = "011111 address.base:5 rt:5 address.offset:9 0 100111";
    features = ["mips64r6"];
    reads = ["rt", "memory"];
    writes = ["rt", "memory"];
}

instruction "cache/r6" {
    architecture = "mips";
    mnemonic = "cache";
    operands = ["op:uimm5", "address:mem_simm9"];
    encoding = "011111 address.base:5 op:5 address.offset:9 0 100101";
    features = ["mips32r6", "mips64r6"];
    reads = ["memory", "cp0", "tlb"];
    writes = ["memory", "cp0"];
    privileged = true;
    volatile = true;
    hazard_uses = ["tlb@4", "dcache.line@3"];
    hazard_writes = ["cp0.28@8 if op=4|5|6|7", "cp0.29@8 if op=4|5|6|7"];
    builtin = "cache";
}

instruction "pref/r6" {
    architecture = "mips";
    mnemonic = "pref";
    operands = ["op:uimm5", "address:mem_simm9"];
    encoding = "011111 address.base:5 op:5 address.offset:9 0 110101";
    features = ["mips32r6", "mips64r6"];
}

instruction "jr/r6" {
    architecture = "mips";
    mnemonic = "jr";
    operands = ["rs:gpr"];
    encoding = "000000 rs:5 00000 00000 00000 001001";
    features = ["mips32r6", "mips64r6"];
    reads = ["rs"];
    control = "exit";
    delay_slot = true;
    builtin = "jr";
}

instruction "add/immediate-r6" {
    architecture = "mips";
    mnemonic = "add";
    operands = ["rd:gpr32", "rs:gpr32", "value:imm"];
    otherwise = ["add rd, rs, $at"];
    features = ["mips32r6", "mips64r6"];
}

instruction "sub/immediate-r6" {
    architecture = "mips";
    mnemonic = "sub";
    operands = ["rd:gpr32", "rs:gpr32", "value:imm"];
    otherwise = ["sub rd, rs, $at"];
    features = ["mips32r6", "mips64r6"];
}

instruction "dadd/immediate-r6" {
    architecture = "mips";
    mnemonic = "dadd";
    operands = ["rd:gpr64", "rs:gpr64", "value:imm"];
    otherwise = ["dadd rd, rs, $at"];
    features = ["mips64r6"];
}

instruction "dsub/immediate-r6" {
    architecture = "mips";
    mnemonic = "dsub";
    operands = ["rd:gpr64", "rs:gpr64", "value:imm"];
    otherwise = ["dsub rd, rs, $at"];
    features = ["mips64r6"];
}

instruction "teq/immediate-r6" {
    architecture = "mips";
    mnemonic = "teq";
    operands = ["rs:gpr", "value:imm"];
    otherwise = ["teq rs, $at"];
    features = ["mips32r6", "mips64r6"];
}

instruction "tne/immediate-r6" {
    architecture = "mips";
    mnemonic = "tne";
    operands = ["rs:gpr", "value:imm"];
    otherwise = ["tne rs, $at"];
    features = ["mips32r6", "mips64r6"];
}

instruction "tge/immediate-r6" {
    architecture = "mips";
    mnemonic = "tge";
    operands = ["rs:gpr", "value:imm"];
    otherwise = ["tge rs, $at"];
    features = ["mips32r6", "mips64r6"];
}

instruction "tgeu/immediate-r6" {
    architecture = "mips";
    mnemonic = "tgeu";
    operands = ["rs:gpr", "value:imm"];
    otherwise = ["tgeu rs, $at"];
    features = ["mips32r6", "mips64r6"];
}

instruction "tlt/immediate-r6" {
    architecture = "mips";
    mnemonic = "tlt";
    operands = ["rs:gpr", "value:imm"];
    otherwise = ["tlt rs, $at"];
    features = ["mips32r6", "mips64r6"];
}

instruction "tltu/immediate-r6" {
    architecture = "mips";
    mnemonic = "tltu";
    operands = ["rs:gpr", "value:imm"];
    otherwise = ["tltu rs, $at"];
    features = ["mips32r6", "mips64r6"];
}

# MIPS16e, MD00076 rev. 2.63 chapter 4, and NEC VR4111 chapter 4.

instruction "mips16/nop" {
    architecture = "mips";
    mnemonic = "nop";
    isa_mode = "mips16";
    encoding = "0110010100000000";
}

instruction "mips16/addiu" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "mips16";
    operands = ["rd:compact", "imm:s8"];
    encoding = "01001 rd:3 imm:8";
}

instruction "mips16/addiu/compact-s16" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "imm:s16"];
    encoding = "11110 imm[10:5] imm[15:11] 01001 rd:3 000 imm[4:0]";
}

instruction "mips16/addiu/sp-s8x8" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "mips16";
    operands = ["rd:sp", "imm:s8x8"];
    encoding = "01100011 imm:8";
}

instruction "mips16/addiu/sp-s16" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:sp", "imm:s16"];
    encoding = "11110 imm[10:5] imm[15:11] 01100011000 imm[4:0]";
}

instruction "mips16/addiu/compact-sp-u8x4" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:sp", "imm:u8x4"];
    encoding = "00000 rd:3 imm:8";
}

instruction "mips16/addiu/compact-sp-s16" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "rs:sp", "imm:s16"];
    encoding = "11110 imm[10:5] imm[15:11] 00000 rd:3 000 imm[4:0]";
}

instruction "mips16/addiu/compact-pc-pcaddr8x4" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:pc", "imm:pcaddr8x4"];
    encoding = "00001 rd:3 imm:8";
}

instruction "mips16/addiu/compact-pc-pcaddr16x4" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "rs:pc", "imm:pcaddr16x4"];
    encoding = "11110 imm[10:5] imm[15:11] 00001 rd:3 000 imm[4:0]";
}

instruction "mips16/la" {
    architecture = "mips";
    mnemonic = "la";
    isa_mode = "mips16";
    operands = ["rd:compact", "imm:pcaddr8x4"];
    encoding = "00001 rd:3 imm:8";
}

instruction "mips16/la/compact-pcaddr16x4" {
    architecture = "mips";
    mnemonic = "la";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "imm:pcaddr16x4"];
    encoding = "11110 imm[10:5] imm[15:11] 00001 rd:3 000 imm[4:0]";
}

instruction "mips16/addiu/compact-compact-s4" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact", "imm:s4"];
    encoding = "01000 rs:3 rd:3 0 imm:4";
}

instruction "mips16/addiu/compact-compact-s15" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "rs:compact", "imm:s15"];
    encoding = "11110 imm[10:4] imm[14:11] 01000 rs:3 rd:3 0 imm[3:0]";
}

instruction "mips16/addu" {
    architecture = "mips";
    mnemonic = "addu";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact", "rt:compact"];
    encoding = "11100 rs:3 rt:3 rd:3 01";
}

instruction "mips16/and" {
    architecture = "mips";
    mnemonic = "and";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 01100";
}

instruction "mips16/b" {
    architecture = "mips";
    mnemonic = "b";
    isa_mode = "mips16";
    operands = ["target:branch11x2"];
    control = "jump";
    encoding = "00010 target:11";
}

instruction "mips16/b/branch16x2" {
    architecture = "mips";
    mnemonic = "b";
    isa_mode = "mips16";
    extend = true;
    operands = ["target:branch16x2"];
    control = "jump";
    encoding = "11110 target[10:5] target[15:11] 00010000000 target[4:0]";
}

instruction "mips16/beqz" {
    architecture = "mips";
    mnemonic = "beqz";
    isa_mode = "mips16";
    operands = ["rd:compact", "target:branch8x2"];
    control = "branch";
    encoding = "00100 rd:3 target:8";
}

instruction "mips16/beqz/compact-branch16x2" {
    architecture = "mips";
    mnemonic = "beqz";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "target:branch16x2"];
    control = "branch";
    encoding = "11110 target[10:5] target[15:11] 00100 rd:3 000 target[4:0]";
}

instruction "mips16/bnez" {
    architecture = "mips";
    mnemonic = "bnez";
    isa_mode = "mips16";
    operands = ["rd:compact", "target:branch8x2"];
    control = "branch";
    encoding = "00101 rd:3 target:8";
}

instruction "mips16/bnez/compact-branch16x2" {
    architecture = "mips";
    mnemonic = "bnez";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "target:branch16x2"];
    control = "branch";
    encoding = "11110 target[10:5] target[15:11] 00101 rd:3 000 target[4:0]";
}

instruction "mips16/bteqz" {
    architecture = "mips";
    mnemonic = "bteqz";
    isa_mode = "mips16";
    operands = ["target:branch8x2"];
    control = "branch";
    encoding = "01100000 target:8";
}

instruction "mips16/bteqz/branch16x2" {
    architecture = "mips";
    mnemonic = "bteqz";
    isa_mode = "mips16";
    extend = true;
    operands = ["target:branch16x2"];
    control = "branch";
    encoding = "11110 target[10:5] target[15:11] 01100000000 target[4:0]";
}

instruction "mips16/btnez" {
    architecture = "mips";
    mnemonic = "btnez";
    isa_mode = "mips16";
    operands = ["target:branch8x2"];
    control = "branch";
    encoding = "01100001 target:8";
}

instruction "mips16/btnez/branch16x2" {
    architecture = "mips";
    mnemonic = "btnez";
    isa_mode = "mips16";
    extend = true;
    operands = ["target:branch16x2"];
    control = "branch";
    encoding = "11110 target[10:5] target[15:11] 01100001000 target[4:0]";
}

instruction "mips16/break" {
    architecture = "mips";
    mnemonic = "break";
    isa_mode = "mips16";
    encoding = "1110100000000101";
}

instruction "mips16/break/u6" {
    architecture = "mips";
    mnemonic = "break";
    isa_mode = "mips16";
    operands = ["imm:u6"];
    encoding = "11101 imm:6 00101";
}

instruction "mips16/cmp" {
    architecture = "mips";
    mnemonic = "cmp";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 01010";
}

instruction "mips16/cmpi" {
    architecture = "mips";
    mnemonic = "cmpi";
    isa_mode = "mips16";
    operands = ["rd:compact", "imm:u8"];
    encoding = "01110 rd:3 imm:8";
}

instruction "mips16/cmpi/compact-s16" {
    architecture = "mips";
    mnemonic = "cmpi";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "imm:s16"];
    encoding = "11110 imm[10:5] imm[15:11] 01110 rd:3 000 imm[4:0]";
}

instruction "mips16/div" {
    architecture = "mips";
    mnemonic = "div";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 11010";
}

instruction "mips16/divu" {
    architecture = "mips";
    mnemonic = "divu";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 11011";
}

instruction "mips16/jal" {
    architecture = "mips";
    mnemonic = "jal";
    isa_mode = "mips16";
    operands = ["target:jump26x4"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "000110 target[20:16] target[25:21] target[15:0]";
}

instruction "mips16/jalx" {
    architecture = "mips";
    mnemonic = "jalx";
    isa_mode = "mips16";
    operands = ["target:exchange26x4"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "000111 target[20:16] target[25:21] target[15:0]";
}

instruction "mips16/jalr" {
    architecture = "mips";
    mnemonic = "jalr";
    isa_mode = "mips16";
    operands = ["rd:compact"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "11101 rd:3 01000000";
}

instruction "mips16/jalr/ra-compact" {
    architecture = "mips";
    mnemonic = "jalr";
    isa_mode = "mips16";
    operands = ["rd:ra", "rs:compact"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "11101 rs:3 01000000";
}

instruction "mips16/jalrc" {
    architecture = "mips";
    mnemonic = "jalrc";
    isa_mode = "mips16";
    operands = ["rd:compact"];
    control = "jump";
    writes = ["ra"];
    encoding = "11101 rd:3 11000000";
}

instruction "mips16/jalrc/ra-compact" {
    architecture = "mips";
    mnemonic = "jalrc";
    isa_mode = "mips16";
    operands = ["rd:ra", "rs:compact"];
    control = "jump";
    writes = ["ra"];
    encoding = "11101 rs:3 11000000";
}

instruction "mips16/jr" {
    architecture = "mips";
    mnemonic = "jr";
    isa_mode = "mips16";
    operands = ["rd:ra"];
    control = "jump";
    delay_slot_size = "short";
    encoding = "1110100000100000";
}

instruction "mips16/jr/compact" {
    architecture = "mips";
    mnemonic = "jr";
    isa_mode = "mips16";
    operands = ["rd:compact"];
    control = "jump";
    delay_slot_size = "short";
    encoding = "11101 rd:3 00000000";
}

instruction "mips16/jrc" {
    architecture = "mips";
    mnemonic = "jrc";
    isa_mode = "mips16";
    operands = ["rd:ra"];
    control = "jump";
    encoding = "1110100010100000";
}

instruction "mips16/jrc/compact" {
    architecture = "mips";
    mnemonic = "jrc";
    isa_mode = "mips16";
    operands = ["rd:compact"];
    control = "jump";
    encoding = "11101 rd:3 10000000";
}

instruction "mips16/lb" {
    architecture = "mips";
    mnemonic = "lb";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(compact,u5)"];
    encoding = "10000 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/lb/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "lb";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 10000 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/lbu" {
    architecture = "mips";
    mnemonic = "lbu";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(compact,u5)"];
    encoding = "10100 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/lbu/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "lbu";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 10100 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/lh" {
    architecture = "mips";
    mnemonic = "lh";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(compact,u5x2)"];
    encoding = "10001 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/lh/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "lh";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 10001 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/lhu" {
    architecture = "mips";
    mnemonic = "lhu";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(compact,u5x2)"];
    encoding = "10101 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/lhu/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "lhu";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 10101 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/li" {
    architecture = "mips";
    mnemonic = "li";
    isa_mode = "mips16";
    operands = ["rd:compact", "imm:u8"];
    encoding = "01101 rd:3 imm:8";
}

instruction "mips16/li/compact-u16" {
    architecture = "mips";
    mnemonic = "li";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "imm:u16"];
    encoding = "11110 imm[10:5] imm[15:11] 01101 rd:3 000 imm[4:0]";
}

instruction "mips16/lw" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(compact,u5x4)"];
    encoding = "10011 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/lw/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 10011 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/lw/compact-pc-pcaddr8x4" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(pc,pcaddr8x4)"];
    encoding = "10110 rd:3 address.offset:8";
}

instruction "mips16/lw/compact-pc-pcaddr16x4" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(pc,pcaddr16x4)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 10110 rd:3 000 address.offset[4:0]";
}

instruction "mips16/lw/compact-pcaddr8x4" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "mips16";
    operands = ["rd:compact", "imm:pcaddr8x4"];
    encoding = "10110 rd:3 imm:8";
}

instruction "mips16/lw/compact-pcaddr16x4" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "imm:pcaddr16x4"];
    encoding = "11110 imm[10:5] imm[15:11] 10110 rd:3 000 imm[4:0]";
}

instruction "mips16/lw/compact-sp-u8x4" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(sp,u8x4)"];
    encoding = "10010 rd:3 address.offset:8";
}

instruction "mips16/lw/compact-sp-s16" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(sp,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 10010 rd:3 000 address.offset[4:0]";
}

instruction "mips16/mfhi" {
    architecture = "mips";
    mnemonic = "mfhi";
    isa_mode = "mips16";
    operands = ["rd:compact"];
    encoding = "11101 rd:3 00010000";
}

instruction "mips16/mflo" {
    architecture = "mips";
    mnemonic = "mflo";
    isa_mode = "mips16";
    operands = ["rd:compact"];
    encoding = "11101 rd:3 00010010";
}

instruction "mips16/move" {
    architecture = "mips";
    mnemonic = "move";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:gpr"];
    encoding = "01100111 rd:3 rs:5";
}

instruction "mips16/move/split_gpr-compact" {
    architecture = "mips";
    mnemonic = "move";
    isa_mode = "mips16";
    operands = ["rd:split_gpr", "rs:compact"];
    encoding = "01100101 rd[2:0] rd[4:3] rs:3";
}

instruction "mips16/mult" {
    architecture = "mips";
    mnemonic = "mult";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 11000";
}

instruction "mips16/multu" {
    architecture = "mips";
    mnemonic = "multu";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 11001";
}

instruction "mips16/neg" {
    architecture = "mips";
    mnemonic = "neg";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 01011";
}

instruction "mips16/not" {
    architecture = "mips";
    mnemonic = "not";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 01111";
}

instruction "mips16/or" {
    architecture = "mips";
    mnemonic = "or";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 01101";
}

instruction "mips16/sb" {
    architecture = "mips";
    mnemonic = "sb";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(compact,u5)"];
    encoding = "11000 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/sb/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "sb";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 11000 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/sdbbp" {
    architecture = "mips";
    mnemonic = "sdbbp";
    isa_mode = "mips16";
    encoding = "1110100000000001";
}

instruction "mips16/sdbbp/u6" {
    architecture = "mips";
    mnemonic = "sdbbp";
    isa_mode = "mips16";
    operands = ["imm:u6"];
    encoding = "11101 imm:6 00001";
}

instruction "mips16/seb" {
    architecture = "mips";
    mnemonic = "seb";
    isa_mode = "mips16";
    operands = ["rd:compact"];
    encoding = "11101 rd:3 10010001";
}

instruction "mips16/seh" {
    architecture = "mips";
    mnemonic = "seh";
    isa_mode = "mips16";
    operands = ["rd:compact"];
    encoding = "11101 rd:3 10110001";
}

instruction "mips16/sh" {
    architecture = "mips";
    mnemonic = "sh";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(compact,u5x2)"];
    encoding = "11001 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/sh/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "sh";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 11001 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/sll" {
    architecture = "mips";
    mnemonic = "sll";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact", "imm:shift3"];
    encoding = "00110 rd:3 rs:3 imm:3 00";
}

instruction "mips16/sll/compact-compact-u5" {
    architecture = "mips";
    mnemonic = "sll";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "rs:compact", "imm:u5"];
    encoding = "11110 imm:5 00000000110 rd:3 rs:3 00000";
}

instruction "mips16/sllv" {
    architecture = "mips";
    mnemonic = "sllv";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rs:3 rd:3 00100";
}

instruction "mips16/slt" {
    architecture = "mips";
    mnemonic = "slt";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 00010";
}

instruction "mips16/slti" {
    architecture = "mips";
    mnemonic = "slti";
    isa_mode = "mips16";
    operands = ["rd:compact", "imm:u8"];
    encoding = "01010 rd:3 imm:8";
}

instruction "mips16/slti/compact-s16" {
    architecture = "mips";
    mnemonic = "slti";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "imm:s16"];
    encoding = "11110 imm[10:5] imm[15:11] 01010 rd:3 000 imm[4:0]";
}

instruction "mips16/sltiu" {
    architecture = "mips";
    mnemonic = "sltiu";
    isa_mode = "mips16";
    operands = ["rd:compact", "imm:u8"];
    encoding = "01011 rd:3 imm:8";
}

instruction "mips16/sltiu/compact-s16" {
    architecture = "mips";
    mnemonic = "sltiu";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "imm:s16"];
    encoding = "11110 imm[10:5] imm[15:11] 01011 rd:3 000 imm[4:0]";
}

instruction "mips16/sltu" {
    architecture = "mips";
    mnemonic = "sltu";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 00011";
}

instruction "mips16/sra" {
    architecture = "mips";
    mnemonic = "sra";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact", "imm:shift3"];
    encoding = "00110 rd:3 rs:3 imm:3 11";
}

instruction "mips16/sra/compact-compact-u5" {
    architecture = "mips";
    mnemonic = "sra";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "rs:compact", "imm:u5"];
    encoding = "11110 imm:5 00000000110 rd:3 rs:3 00011";
}

instruction "mips16/srav" {
    architecture = "mips";
    mnemonic = "srav";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rs:3 rd:3 00111";
}

instruction "mips16/srl" {
    architecture = "mips";
    mnemonic = "srl";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact", "imm:shift3"];
    encoding = "00110 rd:3 rs:3 imm:3 10";
}

instruction "mips16/srl/compact-compact-u5" {
    architecture = "mips";
    mnemonic = "srl";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "rs:compact", "imm:u5"];
    encoding = "11110 imm:5 00000000110 rd:3 rs:3 00010";
}

instruction "mips16/srlv" {
    architecture = "mips";
    mnemonic = "srlv";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rs:3 rd:3 00110";
}

instruction "mips16/subu" {
    architecture = "mips";
    mnemonic = "subu";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact", "rt:compact"];
    encoding = "11100 rs:3 rt:3 rd:3 11";
}

instruction "mips16/sw" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(compact,u5x4)"];
    encoding = "11011 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/sw/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 11011 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/sw/compact-sp-u8x4" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "mips16";
    operands = ["rd:compact", "address:mem(sp,u8x4)"];
    encoding = "11010 rd:3 address.offset:8";
}

instruction "mips16/sw/compact-sp-s16" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:compact", "address:mem(sp,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 11010 rd:3 000 address.offset[4:0]";
}

instruction "mips16/sw/ra-sp-u8x4" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "mips16";
    operands = ["rd:ra", "address:mem(sp,u8x4)"];
    encoding = "01100010 address.offset:8";
}

instruction "mips16/sw/ra-sp-s16" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "mips16";
    extend = true;
    operands = ["rd:ra", "address:mem(sp,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 01100010000 address.offset[4:0]";
}

instruction "mips16/xor" {
    architecture = "mips";
    mnemonic = "xor";
    isa_mode = "mips16";
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 01110";
}

instruction "mips16/zeb" {
    architecture = "mips";
    mnemonic = "zeb";
    isa_mode = "mips16";
    operands = ["rd:compact"];
    encoding = "11101 rd:3 00010001";
}

instruction "mips16/zeh" {
    architecture = "mips";
    mnemonic = "zeh";
    isa_mode = "mips16";
    operands = ["rd:compact"];
    encoding = "11101 rd:3 00110001";
}

instruction "mips16/daddu" {
    architecture = "mips";
    mnemonic = "daddu";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact", "rt:compact"];
    encoding = "11100 rs:3 rt:3 rd:3 00";
}

instruction "mips16/dsubu" {
    architecture = "mips";
    mnemonic = "dsubu";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact", "rt:compact"];
    encoding = "11100 rs:3 rt:3 rd:3 10";
}

instruction "mips16/daddiu" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact", "imm:s4"];
    encoding = "01000 rs:3 rd:3 1 imm:4";
}

instruction "mips16/daddiu/compact-compact-s15" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "rs:compact", "imm:s15"];
    encoding = "11110 imm[10:4] imm[14:11] 01000 rs:3 rd:3 1 imm[3:0]";
}

instruction "mips16/daddiu/compact-s5" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "imm:s5"];
    encoding = "11111101 rd:3 imm:5";
}

instruction "mips16/daddiu/compact-s16" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "imm:s16"];
    encoding = "11110 imm[10:5] imm[15:11] 11111101 rd:3 imm[4:0]";
}

instruction "mips16/daddiu/sp-s8x8" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:sp", "imm:s8x8"];
    encoding = "11111011 imm:8";
}

instruction "mips16/daddiu/sp-s16" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:sp", "imm:s16"];
    encoding = "11110 imm[10:5] imm[15:11] 11111011000 imm[4:0]";
}

instruction "mips16/daddiu/compact-sp-u5x4" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:sp", "imm:u5x4"];
    encoding = "11111111 rd:3 imm:5";
}

instruction "mips16/daddiu/compact-sp-s16" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "rs:sp", "imm:s16"];
    encoding = "11110 imm[10:5] imm[15:11] 11111111 rd:3 imm[4:0]";
}

instruction "mips16/daddiu/compact-pc-pcaddr5x4" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:pc", "imm:pcaddr5x4"];
    encoding = "11111110 rd:3 imm:5";
}

instruction "mips16/daddiu/compact-pc-pcaddr16x4" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "rs:pc", "imm:pcaddr16x4"];
    encoding = "11110 imm[10:5] imm[15:11] 11111110 rd:3 imm[4:0]";
}

instruction "mips16/ld" {
    architecture = "mips";
    mnemonic = "ld";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "address:mem(compact,u5x8)"];
    encoding = "00111 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/ld/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "ld";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 00111 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/ld/compact-sp-u5x8" {
    architecture = "mips";
    mnemonic = "ld";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "address:mem(sp,u5x8)"];
    encoding = "11111000 rd:3 address.offset:5";
}

instruction "mips16/ld/compact-sp-s16" {
    architecture = "mips";
    mnemonic = "ld";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "address:mem(sp,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 11111000 rd:3 address.offset[4:0]";
}

instruction "mips16/ld/compact-pc-pcaddr5x8" {
    architecture = "mips";
    mnemonic = "ld";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "address:mem(pc,pcaddr5x8)"];
    encoding = "11111100 rd:3 address.offset:5";
}

instruction "mips16/ld/compact-pc-pcaddr16x8" {
    architecture = "mips";
    mnemonic = "ld";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "address:mem(pc,pcaddr16x8)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 11111100 rd:3 address.offset[4:0]";
}

instruction "mips16/ld/compact-pcaddr5x8" {
    architecture = "mips";
    mnemonic = "ld";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "imm:pcaddr5x8"];
    encoding = "11111100 rd:3 imm:5";
}

instruction "mips16/ld/compact-pcaddr16x8" {
    architecture = "mips";
    mnemonic = "ld";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "imm:pcaddr16x8"];
    encoding = "11110 imm[10:5] imm[15:11] 11111100 rd:3 imm[4:0]";
}

instruction "mips16/sd" {
    architecture = "mips";
    mnemonic = "sd";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "address:mem(compact,u5x8)"];
    encoding = "01111 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/sd/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "sd";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 01111 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/sd/compact-sp-u5x8" {
    architecture = "mips";
    mnemonic = "sd";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "address:mem(sp,u5x8)"];
    encoding = "11111001 rd:3 address.offset:5";
}

instruction "mips16/sd/compact-sp-s16" {
    architecture = "mips";
    mnemonic = "sd";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "address:mem(sp,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 11111001 rd:3 address.offset[4:0]";
}

instruction "mips16/sd/ra-sp-u8x8" {
    architecture = "mips";
    mnemonic = "sd";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:ra", "address:mem(sp,u8x8)"];
    encoding = "11111010 address.offset:8";
}

instruction "mips16/sd/ra-sp-s16" {
    architecture = "mips";
    mnemonic = "sd";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:ra", "address:mem(sp,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 11111010000 address.offset[4:0]";
}

instruction "mips16/lwu" {
    architecture = "mips";
    mnemonic = "lwu";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "address:mem(compact,u5x4)"];
    encoding = "10111 address.base:3 rd:3 address.offset:5";
}

instruction "mips16/lwu/compact-compact-s16" {
    architecture = "mips";
    mnemonic = "lwu";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "address:mem(compact,s16)"];
    encoding = "11110 address.offset[10:5] address.offset[15:11] 10111 address.base:3 rd:3 address.offset[4:0]";
}

instruction "mips16/dsll" {
    architecture = "mips";
    mnemonic = "dsll";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact", "imm:shift3"];
    encoding = "00110 rd:3 rs:3 imm:3 01";
}

instruction "mips16/dsll/compact-compact-u6" {
    architecture = "mips";
    mnemonic = "dsll";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "rs:compact", "imm:u6"];
    encoding = "11110 imm[4:0] imm[5] 0000000110 rd:3 rs:3 00001";
}

instruction "mips16/dsrl" {
    architecture = "mips";
    mnemonic = "dsrl";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "imm:shift3"];
    encoding = "11101 imm:3 rd:3 01000";
}

instruction "mips16/dsrl/compact-u6" {
    architecture = "mips";
    mnemonic = "dsrl";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "imm:u6"];
    encoding = "11110 imm[4:0] imm[5] 0000011101000 rd:3 01000";
}

instruction "mips16/dsra" {
    architecture = "mips";
    mnemonic = "dsra";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "imm:shift3"];
    encoding = "11101 imm:3 rd:3 10011";
}

instruction "mips16/dsra/compact-u6" {
    architecture = "mips";
    mnemonic = "dsra";
    isa_mode = "mips16";
    gp64 = true;
    extend = true;
    operands = ["rd:compact", "imm:u6"];
    encoding = "11110 imm[4:0] imm[5] 0000011101000 rd:3 10011";
}

instruction "mips16/dsllv" {
    architecture = "mips";
    mnemonic = "dsllv";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rs:3 rd:3 10100";
}

instruction "mips16/dsrlv" {
    architecture = "mips";
    mnemonic = "dsrlv";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rs:3 rd:3 10110";
}

instruction "mips16/dsrav" {
    architecture = "mips";
    mnemonic = "dsrav";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rs:3 rd:3 10111";
}

instruction "mips16/dmult" {
    architecture = "mips";
    mnemonic = "dmult";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 11100";
}

instruction "mips16/dmultu" {
    architecture = "mips";
    mnemonic = "dmultu";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 11101";
}

instruction "mips16/ddiv" {
    architecture = "mips";
    mnemonic = "ddiv";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 11110";
}

instruction "mips16/ddivu" {
    architecture = "mips";
    mnemonic = "ddivu";
    isa_mode = "mips16";
    gp64 = true;
    operands = ["rd:compact", "rs:compact"];
    encoding = "11101 rd:3 rs:3 11111";
}

instruction "mips16/save" {
    architecture = "mips";
    mnemonic = "save";
    isa_mode = "mips16";
    operands = ["frame:save7"];
    encoding = "011001001 frame:7";
}

instruction "mips16/save/save18" {
    architecture = "mips";
    mnemonic = "save";
    isa_mode = "mips16";
    extend = true;
    operands = ["frame:save18"];
    encoding = "11110 frame[17:7] 011001001 frame[6:0]";
}

instruction "mips16/restore" {
    architecture = "mips";
    mnemonic = "restore";
    isa_mode = "mips16";
    operands = ["frame:restore7"];
    encoding = "011001000 frame:7";
}

instruction "mips16/restore/restore18" {
    architecture = "mips";
    mnemonic = "restore";
    isa_mode = "mips16";
    extend = true;
    operands = ["frame:restore18"];
    encoding = "11110 frame[17:7] 011001000 frame[6:0]";
}

# microMIPS, MD00582 rev. 5.03 and MD00594 rev. 5.04.

instruction "micromips/nop" {
    architecture = "mips";
    mnemonic = "nop";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    encoding = "0000110000000000";
}

instruction "micromips/move" {
    architecture = "mips";
    mnemonic = "move";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000011 rd:5 rs:5";
}

instruction "micromips/movep" {
    architecture = "mips";
    mnemonic = "movep";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:pair_first", "rs:pair_second", "rt:move_source", "ru:move_source"];
    encoding = "100001 rd:3 ru:3 rt:3 0";
}

instruction "micromips/addu" {
    architecture = "mips";
    mnemonic = "addu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "rs:compact", "rt:compact"];
    encoding = "000001 rd:3 rt:3 rs:3 0";
}

instruction "micromips/subu" {
    architecture = "mips";
    mnemonic = "subu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "rs:compact", "rt:compact"];
    encoding = "000001 rd:3 rt:3 rs:3 1";
}

instruction "micromips/and" {
    architecture = "mips";
    mnemonic = "and";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "rs:compact"];
    encoding = "0100010010 rd:3 rs:3";
}

instruction "micromips/or" {
    architecture = "mips";
    mnemonic = "or";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "rs:compact"];
    encoding = "0100010011 rd:3 rs:3";
}

instruction "micromips/xor" {
    architecture = "mips";
    mnemonic = "xor";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "rs:compact"];
    encoding = "0100010001 rd:3 rs:3";
}

instruction "micromips/not" {
    architecture = "mips";
    mnemonic = "not";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "rs:compact"];
    encoding = "0100010000 rd:3 rs:3";
}

instruction "micromips/li" {
    architecture = "mips";
    mnemonic = "li";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "imm:microli7"];
    encoding = "111011 rd:3 imm:7";
}

instruction "micromips/andi" {
    architecture = "mips";
    mnemonic = "andi";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "rs:compact", "imm:microand4"];
    encoding = "001011 rd:3 rs:3 imm:4";
}

instruction "micromips/addius5" {
    architecture = "mips";
    mnemonic = "addius5";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:s4"];
    encoding = "010011 rd:5 imm:4 0";
}

instruction "micromips/addiusp" {
    architecture = "mips";
    mnemonic = "addiusp";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["imm:microstack9x4"];
    encoding = "010011 imm:9 1";
}

instruction "micromips/addiur1sp" {
    architecture = "mips";
    mnemonic = "addiur1sp";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "imm:u6x4"];
    encoding = "011011 rd:3 imm:6 1";
}

instruction "micromips/addiur2" {
    architecture = "mips";
    mnemonic = "addiur2";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "rs:compact", "imm:microadd3"];
    encoding = "011011 rd:3 rs:3 imm:3 0";
}

instruction "micromips/sll" {
    architecture = "mips";
    mnemonic = "sll";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "rs:compact", "imm:microshift3"];
    encoding = "001001 rd:3 rs:3 imm:3 0";
}

instruction "micromips/srl" {
    architecture = "mips";
    mnemonic = "srl";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "rs:compact", "imm:microshift3"];
    encoding = "001001 rd:3 rs:3 imm:3 1";
}

instruction "micromips/lbu" {
    architecture = "mips";
    mnemonic = "lbu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "address:mem(compact,microbyte4)"];
    encoding = "000010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/lhu" {
    architecture = "mips";
    mnemonic = "lhu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "address:mem(compact,u4x2)"];
    encoding = "001010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/lw" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "address:mem(compact,u4x4)"];
    encoding = "011010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/sb" {
    architecture = "mips";
    mnemonic = "sb";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:store", "address:mem(compact,u4)"];
    encoding = "100010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/sh" {
    architecture = "mips";
    mnemonic = "sh";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:store", "address:mem(compact,u4x2)"];
    encoding = "101010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/sw" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:store", "address:mem(compact,u4x4)"];
    encoding = "111010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/lw/compact-gp-s7x4" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "address:mem(gp,s7x4)"];
    encoding = "011001 rd:3 address.offset:7";
}

instruction "micromips/lw/gpr-sp-u5x4" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "address:mem(sp,u5x4)"];
    encoding = "010010 rd:5 address.offset:5";
}

instruction "micromips/sw/gpr-sp-u5x4" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "address:mem(sp,u5x4)"];
    encoding = "110010 rd:5 address.offset:5";
}

instruction "micromips/mfhi" {
    architecture = "mips";
    mnemonic = "mfhi";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    encoding = "01000110000 rd:5";
}

instruction "micromips/mflo" {
    architecture = "mips";
    mnemonic = "mflo";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    encoding = "01000110010 rd:5";
}

instruction "micromips/break" {
    architecture = "mips";
    mnemonic = "break";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    encoding = "0100011010000000";
}

instruction "micromips/break/u4" {
    architecture = "mips";
    mnemonic = "break";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["imm:u4"];
    encoding = "010001101000 imm:4";
}

instruction "micromips/sdbbp" {
    architecture = "mips";
    mnemonic = "sdbbp";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    encoding = "0100011011000000";
}

instruction "micromips/sdbbp/u4" {
    architecture = "mips";
    mnemonic = "sdbbp";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["imm:u4"];
    encoding = "010001101100 imm:4";
}

instruction "micromips/b" {
    architecture = "mips";
    mnemonic = "b";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:branch10x2"];
    control = "jump";
    delay_slot_size = "either";
    encoding = "110011 target:10";
}

instruction "micromips/beqz" {
    architecture = "mips";
    mnemonic = "beqz";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "target:branch7x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "100011 rd:3 target:7";
}

instruction "micromips/bnez" {
    architecture = "mips";
    mnemonic = "bnez";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "target:branch7x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "101011 rd:3 target:7";
}

instruction "micromips/jr" {
    architecture = "mips";
    mnemonic = "jr";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    delay_slot_size = "either";
    encoding = "01000101100 rd:5";
}

instruction "micromips/jrc" {
    architecture = "mips";
    mnemonic = "jrc";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    encoding = "01000101101 rd:5";
}

instruction "micromips/jraddiusp" {
    architecture = "mips";
    mnemonic = "jraddiusp";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["imm:u5x4"];
    control = "jump";
    encoding = "01000111000 imm:5";
}

instruction "micromips/jalr" {
    architecture = "mips";
    mnemonic = "jalr";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "long";
    encoding = "01000101110 rd:5";
}

instruction "micromips/jalrs" {
    architecture = "mips";
    mnemonic = "jalrs";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "01000101111 rd:5";
}

instruction "micromips/nop/no-operands" {
    architecture = "mips";
    mnemonic = "nop";
    isa_mode = "micromips";
    encoding = "00000000000000000000000000000000";
}

instruction "micromips/move/gpr-gpr" {
    architecture = "mips";
    mnemonic = "move";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "00000000000 rs:5 rd:5 01010010000";
}

instruction "micromips/li/gpr-s16" {
    architecture = "mips";
    mnemonic = "li";
    isa_mode = "micromips";
    operands = ["rd:gpr", "imm:s16"];
    encoding = "001100 rd:5 00000 imm:16";
}

instruction "micromips/li/gpr-u16" {
    architecture = "mips";
    mnemonic = "li";
    isa_mode = "micromips";
    operands = ["rd:gpr", "imm:u16"];
    encoding = "010100 rd:5 00000 imm:16";
}

instruction "micromips/addiupc" {
    architecture = "mips";
    mnemonic = "addiupc";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "imm:s23x4"];
    encoding = "011110 rd:3 imm:23";
}

instruction "micromips/lui" {
    architecture = "mips";
    mnemonic = "lui";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:u16"];
    encoding = "01000001101 rd:5 imm:16";
}

instruction "micromips/addi" {
    architecture = "mips";
    mnemonic = "addi";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "imm:s16"];
    encoding = "000100 rd:5 rs:5 imm:16";
}

instruction "micromips/addiu" {
    architecture = "mips";
    mnemonic = "addiu";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "imm:s16"];
    encoding = "001100 rd:5 rs:5 imm:16";
}

instruction "micromips/andi/gpr-gpr-u16" {
    architecture = "mips";
    mnemonic = "andi";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "imm:u16"];
    encoding = "110100 rd:5 rs:5 imm:16";
}

instruction "micromips/ori" {
    architecture = "mips";
    mnemonic = "ori";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "imm:u16"];
    encoding = "010100 rd:5 rs:5 imm:16";
}

instruction "micromips/xori" {
    architecture = "mips";
    mnemonic = "xori";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "imm:u16"];
    encoding = "011100 rd:5 rs:5 imm:16";
}

instruction "micromips/slti" {
    architecture = "mips";
    mnemonic = "slti";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "imm:s16"];
    encoding = "100100 rd:5 rs:5 imm:16";
}

instruction "micromips/sltiu" {
    architecture = "mips";
    mnemonic = "sltiu";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "imm:s16"];
    encoding = "101100 rd:5 rs:5 imm:16";
}

instruction "micromips/add" {
    architecture = "mips";
    mnemonic = "add";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00100010000";
}

instruction "micromips/addu/gpr-gpr-gpr" {
    architecture = "mips";
    mnemonic = "addu";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00101010000";
}

instruction "micromips/and/gpr-gpr-gpr" {
    architecture = "mips";
    mnemonic = "and";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01001010000";
}

instruction "micromips/mul" {
    architecture = "mips";
    mnemonic = "mul";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01000010000";
}

instruction "micromips/nor" {
    architecture = "mips";
    mnemonic = "nor";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01011010000";
}

instruction "micromips/or/gpr-gpr-gpr" {
    architecture = "mips";
    mnemonic = "or";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01010010000";
}

instruction "micromips/slt" {
    architecture = "mips";
    mnemonic = "slt";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01101010000";
}

instruction "micromips/sltu" {
    architecture = "mips";
    mnemonic = "sltu";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01110010000";
}

instruction "micromips/sub" {
    architecture = "mips";
    mnemonic = "sub";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00110010000";
}

instruction "micromips/subu/gpr-gpr-gpr" {
    architecture = "mips";
    mnemonic = "subu";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00111010000";
}

instruction "micromips/xor/gpr-gpr-gpr" {
    architecture = "mips";
    mnemonic = "xor";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01100010000";
}

instruction "micromips/not/gpr-gpr" {
    architecture = "mips";
    mnemonic = "not";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "00000000000 rs:5 rd:5 01011010000";
}

instruction "micromips/negu" {
    architecture = "mips";
    mnemonic = "negu";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rs:5 00000 rd:5 00111010000";
}

instruction "micromips/sll/gpr-gpr-u5" {
    architecture = "mips";
    mnemonic = "sll";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "imm:u5"];
    encoding = "000000 rd:5 rs:5 imm:5 00000000000";
}

instruction "micromips/srl/gpr-gpr-u5" {
    architecture = "mips";
    mnemonic = "srl";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "imm:u5"];
    encoding = "000000 rd:5 rs:5 imm:5 00001000000";
}

instruction "micromips/sra" {
    architecture = "mips";
    mnemonic = "sra";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "imm:u5"];
    encoding = "000000 rd:5 rs:5 imm:5 00010000000";
}

instruction "micromips/rotr" {
    architecture = "mips";
    mnemonic = "rotr";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "imm:u5"];
    encoding = "000000 rd:5 rs:5 imm:5 00011000000";
}

instruction "micromips/sllv" {
    architecture = "mips";
    mnemonic = "sllv";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00000010000";
}

instruction "micromips/srlv" {
    architecture = "mips";
    mnemonic = "srlv";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00001010000";
}

instruction "micromips/srav" {
    architecture = "mips";
    mnemonic = "srav";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00010010000";
}

instruction "micromips/rotrv" {
    architecture = "mips";
    mnemonic = "rotrv";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rs:5 rt:5 rd:5 00011010000";
}

instruction "micromips/seb" {
    architecture = "mips";
    mnemonic = "seb";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rd:5 rs:5 0010101100111100";
}

instruction "micromips/seh" {
    architecture = "mips";
    mnemonic = "seh";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rd:5 rs:5 0011101100111100";
}

instruction "micromips/mfhi/gpr" {
    architecture = "mips";
    mnemonic = "mfhi";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    encoding = "00000000000 rd:5 0000110101111100";
}

instruction "micromips/mflo/gpr" {
    architecture = "mips";
    mnemonic = "mflo";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    encoding = "00000000000 rd:5 0001110101111100";
}

instruction "micromips/mthi" {
    architecture = "mips";
    mnemonic = "mthi";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    encoding = "00000000000 rd:5 0010110101111100";
}

instruction "micromips/mtlo" {
    architecture = "mips";
    mnemonic = "mtlo";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    encoding = "00000000000 rd:5 0011110101111100";
}

instruction "micromips/mult" {
    architecture = "mips";
    mnemonic = "mult";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rs:5 rd:5 1000101100111100";
}

instruction "micromips/multu" {
    architecture = "mips";
    mnemonic = "multu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rs:5 rd:5 1001101100111100";
}

instruction "micromips/div" {
    architecture = "mips";
    mnemonic = "div";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:zero", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 1010101100111100";
}

instruction "micromips/divu" {
    architecture = "mips";
    mnemonic = "divu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:zero", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 1011101100111100";
}

instruction "micromips/lb" {
    architecture = "mips";
    mnemonic = "lb";
    isa_mode = "micromips";
    operands = ["rd:gpr", "address:mem(gpr,s16)"];
    encoding = "000111 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/lbu/gpr-gpr-s16" {
    architecture = "mips";
    mnemonic = "lbu";
    isa_mode = "micromips";
    operands = ["rd:gpr", "address:mem(gpr,s16)"];
    encoding = "000101 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/lh" {
    architecture = "mips";
    mnemonic = "lh";
    isa_mode = "micromips";
    operands = ["rd:gpr", "address:mem(gpr,s16)"];
    encoding = "001111 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/lhu/gpr-gpr-s16" {
    architecture = "mips";
    mnemonic = "lhu";
    isa_mode = "micromips";
    operands = ["rd:gpr", "address:mem(gpr,s16)"];
    encoding = "001101 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/lw/gpr-gpr-s16" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "micromips";
    operands = ["rd:gpr", "address:mem(gpr,s16)"];
    encoding = "111111 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/sb/gpr-gpr-s16" {
    architecture = "mips";
    mnemonic = "sb";
    isa_mode = "micromips";
    operands = ["rd:gpr", "address:mem(gpr,s16)"];
    encoding = "000110 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/sh/gpr-gpr-s16" {
    architecture = "mips";
    mnemonic = "sh";
    isa_mode = "micromips";
    operands = ["rd:gpr", "address:mem(gpr,s16)"];
    encoding = "001110 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/sw/gpr-gpr-s16" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "micromips";
    operands = ["rd:gpr", "address:mem(gpr,s16)"];
    encoding = "111110 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/lwp" {
    architecture = "mips";
    mnemonic = "lwp";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "address:mem(gpr,s12)"];
    encoding = "001000 rd:5 address.base:5 0001 address.offset:12";
}

instruction "micromips/swp" {
    architecture = "mips";
    mnemonic = "swp";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "address:mem(gpr,s12)"];
    encoding = "001000 rd:5 address.base:5 1001 address.offset:12";
}

instruction "micromips/clo" {
    architecture = "mips";
    mnemonic = "clo";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rd:5 rs:5 0100101100111100";
}

instruction "micromips/clz" {
    architecture = "mips";
    mnemonic = "clz";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rd:5 rs:5 0101101100111100";
}

instruction "micromips/wsbh" {
    architecture = "mips";
    mnemonic = "wsbh";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rd:5 rs:5 0111101100111100";
}

instruction "micromips/rdhwr" {
    architecture = "mips";
    mnemonic = "rdhwr";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rd:5 rs:5 0110101100111100";
}

instruction "micromips/ll" {
    architecture = "mips";
    mnemonic = "ll";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "address:mem(gpr,s12)"];
    encoding = "011000 rd:5 address.base:5 0011 address.offset:12";
}

instruction "micromips/sc" {
    architecture = "mips";
    mnemonic = "sc";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "address:mem(gpr,s12)"];
    encoding = "011000 rd:5 address.base:5 1011 address.offset:12";
}

instruction "micromips/pref" {
    architecture = "mips";
    mnemonic = "pref";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["imm:u5", "address:mem(gpr,s12)"];
    encoding = "011000 imm:5 address.base:5 0010 address.offset:12";
}

instruction "micromips/cache" {
    architecture = "mips";
    mnemonic = "cache";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["imm:u5", "address:mem(gpr,s12)"];
    encoding = "001000 imm:5 address.base:5 0110 address.offset:12";
}

instruction "micromips/synci" {
    architecture = "mips";
    mnemonic = "synci";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["address:mem(gpr,s16)"];
    encoding = "01000010000 address.base:5 address.offset:16";
}

instruction "micromips/sdbbp/no-operands" {
    architecture = "mips";
    mnemonic = "sdbbp";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    encoding = "00000000000000001101101101111100";
}

instruction "micromips/sdbbp/u10" {
    architecture = "mips";
    mnemonic = "sdbbp";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["imm:u10"];
    encoding = "000000 imm:10 1101101101111100";
}

instruction "micromips/break/no-operands" {
    architecture = "mips";
    mnemonic = "break";
    isa_mode = "micromips";
    encoding = "00000000000000000000000000000111";
}

instruction "micromips/break/u10" {
    architecture = "mips";
    mnemonic = "break";
    isa_mode = "micromips";
    operands = ["imm:u10"];
    encoding = "000000 imm:10 0000000000000111";
}

instruction "micromips/break/u10-u10" {
    architecture = "mips";
    mnemonic = "break";
    isa_mode = "micromips";
    operands = ["imm:u10", "imm2:u10"];
    encoding = "000000 imm:10 imm2:10 000111";
}

instruction "micromips/syscall" {
    architecture = "mips";
    mnemonic = "syscall";
    isa_mode = "micromips";
    encoding = "00000000000000001000101101111100";
}

instruction "micromips/syscall/u10" {
    architecture = "mips";
    mnemonic = "syscall";
    isa_mode = "micromips";
    operands = ["imm:u10"];
    encoding = "000000 imm:10 1000101101111100";
}

instruction "micromips/sync" {
    architecture = "mips";
    mnemonic = "sync";
    isa_mode = "micromips";
    encoding = "00000000000000000110101101111100";
}

instruction "micromips/sync/u5" {
    architecture = "mips";
    mnemonic = "sync";
    isa_mode = "micromips";
    operands = ["imm:u5"];
    encoding = "00000000000 imm:5 0110101101111100";
}

instruction "micromips/b/branch16x2" {
    architecture = "mips";
    mnemonic = "b";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:branch16x2"];
    control = "jump";
    delay_slot_size = "either";
    encoding = "1001010000000000 target:16";
}

instruction "micromips/beq" {
    architecture = "mips";
    mnemonic = "beq";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "100101 rs:5 rd:5 target:16";
}

instruction "micromips/bne" {
    architecture = "mips";
    mnemonic = "bne";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "101101 rs:5 rd:5 target:16";
}

instruction "micromips/beqz/gpr-branch16x2" {
    architecture = "mips";
    mnemonic = "beqz";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "10010100000 rd:5 target:16";
}

instruction "micromips/bnez/gpr-branch16x2" {
    architecture = "mips";
    mnemonic = "bnez";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "10110100000 rd:5 target:16";
}

instruction "micromips/bltz" {
    architecture = "mips";
    mnemonic = "bltz";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "01000000000 rd:5 target:16";
}

instruction "micromips/bltzal" {
    architecture = "mips";
    mnemonic = "bltzal";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    writes = ["ra"];
    delay_slot_size = "long";
    encoding = "01000000001 rd:5 target:16";
}

instruction "micromips/bgez" {
    architecture = "mips";
    mnemonic = "bgez";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "01000000010 rd:5 target:16";
}

instruction "micromips/bgezal" {
    architecture = "mips";
    mnemonic = "bgezal";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    writes = ["ra"];
    delay_slot_size = "long";
    encoding = "01000000011 rd:5 target:16";
}

instruction "micromips/blez" {
    architecture = "mips";
    mnemonic = "blez";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "01000000100 rd:5 target:16";
}

instruction "micromips/bnezc" {
    architecture = "mips";
    mnemonic = "bnezc";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    encoding = "01000000101 rd:5 target:16";
}

instruction "micromips/bgtz" {
    architecture = "mips";
    mnemonic = "bgtz";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "01000000110 rd:5 target:16";
}

instruction "micromips/beqzc" {
    architecture = "mips";
    mnemonic = "beqzc";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    encoding = "01000000111 rd:5 target:16";
}

instruction "micromips/bltzals" {
    architecture = "mips";
    mnemonic = "bltzals";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "short";
    encoding = "01000010001 rd:5 target:16";
}

instruction "micromips/bgezals" {
    architecture = "mips";
    mnemonic = "bgezals";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "short";
    encoding = "01000010011 rd:5 target:16";
}

instruction "micromips/bal" {
    architecture = "mips";
    mnemonic = "bal";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:branch16x2"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "long";
    encoding = "0100000001100000 target:16";
}

instruction "micromips/bals" {
    architecture = "mips";
    mnemonic = "bals";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:branch16x2"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "0100001001100000 target:16";
}

instruction "micromips/j" {
    architecture = "mips";
    mnemonic = "j";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:jump26x2"];
    control = "jump";
    delay_slot_size = "either";
    encoding = "110101 target:26";
}

instruction "micromips/jal" {
    architecture = "mips";
    mnemonic = "jal";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:jump26x2"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "long";
    encoding = "111101 target:26";
}

instruction "micromips/jals" {
    architecture = "mips";
    mnemonic = "jals";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:jump26x2"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "011101 target:26";
}

instruction "micromips/jalx" {
    architecture = "mips";
    mnemonic = "jalx";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:exchange26x4"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "long";
    encoding = "111100 target:26";
}

instruction "micromips/jr/gpr" {
    architecture = "mips";
    mnemonic = "jr";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    delay_slot_size = "either";
    encoding = "00000000000 rd:5 0000111100111100";
}

instruction "micromips/jalr/gpr" {
    architecture = "mips";
    mnemonic = "jalr";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "long";
    encoding = "00000011111 rd:5 0000111100111100";
}

instruction "micromips/jalr/gpr-gpr" {
    architecture = "mips";
    mnemonic = "jalr";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "long";
    encoding = "000000 rd:5 rs:5 0000111100111100";
}

instruction "micromips/jalrs/gpr" {
    architecture = "mips";
    mnemonic = "jalrs";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "00000011111 rd:5 0100111100111100";
}

instruction "micromips/jalrs/gpr-gpr" {
    architecture = "mips";
    mnemonic = "jalrs";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "000000 rd:5 rs:5 0100111100111100";
}

instruction "micromips/jalr.hb" {
    architecture = "mips";
    mnemonic = "jalr.hb";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "long";
    encoding = "00000011111 rd:5 0001111100111100";
}

instruction "micromips/jalr.hb/gpr-gpr" {
    architecture = "mips";
    mnemonic = "jalr.hb";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "long";
    encoding = "000000 rd:5 rs:5 0001111100111100";
}

instruction "micromips/jalrs.hb" {
    architecture = "mips";
    mnemonic = "jalrs.hb";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "00000011111 rd:5 0101111100111100";
}

instruction "micromips/jalrs.hb/gpr-gpr" {
    architecture = "mips";
    mnemonic = "jalrs.hb";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    control = "jump";
    writes = ["ra"];
    delay_slot_size = "short";
    encoding = "000000 rd:5 rs:5 0101111100111100";
}

instruction "micromips/lwc1" {
    architecture = "mips";
    mnemonic = "lwc1";
    isa_mode = "micromips";
    operands = ["rd:fpr", "address:mem(gpr,s16)"];
    encoding = "100111 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/swc1" {
    architecture = "mips";
    mnemonic = "swc1";
    isa_mode = "micromips";
    operands = ["rd:fpr", "address:mem(gpr,s16)"];
    encoding = "100110 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/ldc1" {
    architecture = "mips";
    mnemonic = "ldc1";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "address:mem(gpr,s16)"];
    encoding = "101111 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/sdc1" {
    architecture = "mips";
    mnemonic = "sdc1";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "address:mem(gpr,s16)"];
    encoding = "101110 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/add.s" {
    architecture = "mips";
    mnemonic = "add.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr", "rt:fpr"];
    encoding = "010101 rt:5 rs:5 rd:5 00000110000";
}

instruction "micromips/add.d" {
    architecture = "mips";
    mnemonic = "add.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64", "rt:fpr64"];
    encoding = "010101 rt:5 rs:5 rd:5 00100110000";
}

instruction "micromips/sub.s" {
    architecture = "mips";
    mnemonic = "sub.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr", "rt:fpr"];
    encoding = "010101 rt:5 rs:5 rd:5 00001110000";
}

instruction "micromips/sub.d" {
    architecture = "mips";
    mnemonic = "sub.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64", "rt:fpr64"];
    encoding = "010101 rt:5 rs:5 rd:5 00101110000";
}

instruction "micromips/mul.s" {
    architecture = "mips";
    mnemonic = "mul.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr", "rt:fpr"];
    encoding = "010101 rt:5 rs:5 rd:5 00010110000";
}

instruction "micromips/mul.d" {
    architecture = "mips";
    mnemonic = "mul.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64", "rt:fpr64"];
    encoding = "010101 rt:5 rs:5 rd:5 00110110000";
}

instruction "micromips/div.s" {
    architecture = "mips";
    mnemonic = "div.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr", "rt:fpr"];
    encoding = "010101 rt:5 rs:5 rd:5 00011110000";
}

instruction "micromips/div.d" {
    architecture = "mips";
    mnemonic = "div.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64", "rt:fpr64"];
    encoding = "010101 rt:5 rs:5 rd:5 00111110000";
}

instruction "micromips/abs.s" {
    architecture = "mips";
    mnemonic = "abs.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000001101111011";
}

instruction "micromips/abs.d" {
    architecture = "mips";
    mnemonic = "abs.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0010001101111011";
}

instruction "micromips/mov.s" {
    architecture = "mips";
    mnemonic = "mov.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000000001111011";
}

instruction "micromips/mov.d" {
    architecture = "mips";
    mnemonic = "mov.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0010000001111011";
}

instruction "micromips/neg.s" {
    architecture = "mips";
    mnemonic = "neg.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000101101111011";
}

instruction "micromips/neg.d" {
    architecture = "mips";
    mnemonic = "neg.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0010101101111011";
}

instruction "micromips/sqrt.s" {
    architecture = "mips";
    mnemonic = "sqrt.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000101000111011";
}

instruction "micromips/sqrt.d" {
    architecture = "mips";
    mnemonic = "sqrt.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0100101000111011";
}

instruction "micromips/cvt.w.s" {
    architecture = "mips";
    mnemonic = "cvt.w.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000100100111011";
}

instruction "micromips/cvt.w.d" {
    architecture = "mips";
    mnemonic = "cvt.w.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0100100100111011";
}

instruction "micromips/cvt.l.s" {
    architecture = "mips";
    mnemonic = "cvt.l.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000000100111011";
}

instruction "micromips/cvt.l.d" {
    architecture = "mips";
    mnemonic = "cvt.l.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0100000100111011";
}

instruction "micromips/trunc.w.s" {
    architecture = "mips";
    mnemonic = "trunc.w.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0010101100111011";
}

instruction "micromips/trunc.w.d" {
    architecture = "mips";
    mnemonic = "trunc.w.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0110101100111011";
}

instruction "micromips/trunc.l.s" {
    architecture = "mips";
    mnemonic = "trunc.l.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0010001100111011";
}

instruction "micromips/trunc.l.d" {
    architecture = "mips";
    mnemonic = "trunc.l.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0110001100111011";
}

instruction "micromips/mfc1" {
    architecture = "mips";
    mnemonic = "mfc1";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0010000000111011";
}

instruction "micromips/mtc1" {
    architecture = "mips";
    mnemonic = "mtc1";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0010100000111011";
}

instruction "micromips/mfhc1" {
    architecture = "mips";
    mnemonic = "mfhc1";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0011000000111011";
}

instruction "micromips/mthc1" {
    architecture = "mips";
    mnemonic = "mthc1";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0011100000111011";
}

instruction "micromips/dadd" {
    architecture = "mips";
    mnemonic = "dadd";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00100010000";
}

instruction "micromips/daddu" {
    architecture = "mips";
    mnemonic = "daddu";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00101010000";
}

instruction "micromips/dsub" {
    architecture = "mips";
    mnemonic = "dsub";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00110010000";
}

instruction "micromips/dsubu" {
    architecture = "mips";
    mnemonic = "dsubu";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00111010000";
}

instruction "micromips/daddiu" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "imm:s16"];
    encoding = "010111 rd:5 rs:5 imm:16";
}

instruction "micromips/ld" {
    architecture = "mips";
    mnemonic = "ld";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "address:mem(gpr,s16)"];
    encoding = "110111 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/sd" {
    architecture = "mips";
    mnemonic = "sd";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "address:mem(gpr,s16)"];
    encoding = "110110 rd:5 address.base:5 address.offset:16";
}

instruction "micromips/lwu" {
    architecture = "mips";
    mnemonic = "lwu";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "address:mem(gpr,s12)"];
    encoding = "011000 rd:5 address.base:5 1110 address.offset:12";
}

instruction "micromips/dclo" {
    architecture = "mips";
    mnemonic = "dclo";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "010110 rd:5 rs:5 0100101100111100";
}

instruction "micromips/dclz" {
    architecture = "mips";
    mnemonic = "dclz";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "010110 rd:5 rs:5 0101101100111100";
}

instruction "micromips/dsll" {
    architecture = "mips";
    mnemonic = "dsll";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "imm:u5"];
    encoding = "010110 rd:5 rs:5 imm:5 00000000000";
}

instruction "micromips/dsrl" {
    architecture = "mips";
    mnemonic = "dsrl";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "imm:u5"];
    encoding = "010110 rd:5 rs:5 imm:5 00001000000";
}

instruction "micromips/dsra" {
    architecture = "mips";
    mnemonic = "dsra";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "imm:u5"];
    encoding = "010110 rd:5 rs:5 imm:5 00010000000";
}

instruction "micromips/drotr" {
    architecture = "mips";
    mnemonic = "drotr";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "imm:u5"];
    encoding = "010110 rd:5 rs:5 imm:5 00011000000";
}

instruction "micromips/lwm" {
    architecture = "mips";
    mnemonic = "lwm";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["regs:reglist2", "address:mem(sp,u4x4)"];
    encoding = "010001 0100 regs:2 address.offset:4";
}

instruction "micromips/lwm/reglist5-gpr-s12" {
    architecture = "mips";
    mnemonic = "lwm";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["regs:reglist5", "address:mem(gpr,s12)"];
    encoding = "001000 regs:5 address.base:5 0101 address.offset:12";
}

instruction "micromips/swm" {
    architecture = "mips";
    mnemonic = "swm";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["regs:reglist2", "address:mem(sp,u4x4)"];
    encoding = "010001 0101 regs:2 address.offset:4";
}

instruction "micromips/swm/reglist5-gpr-s12" {
    architecture = "mips";
    mnemonic = "swm";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["regs:reglist5", "address:mem(gpr,s12)"];
    encoding = "001000 regs:5 address.base:5 1101 address.offset:12";
}

# microMIPS Release 6, MD00582 rev. 6.04 and MD00594 rev. 6.05.

instruction "micromips-r6/nop" {
    architecture = "mips";
    mnemonic = "nop";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    encoding = "00000000000000000000000000000000";
}

instruction "micromips-r6/lui" {
    architecture = "mips";
    mnemonic = "lui";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:u16"];
    encoding = "000100 rd:5 00000 imm:16";
}

instruction "micromips-r6/aui" {
    architecture = "mips";
    mnemonic = "aui";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "imm:u16"];
    encoding = "000100 rd:5 rs:5 imm:16";
}

instruction "micromips-r6/addiupc" {
    architecture = "mips";
    mnemonic = "addiupc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:s19x4"];
    encoding = "011110 rd:5 00 imm:19";
}

instruction "micromips-r6/lapc" {
    architecture = "mips";
    mnemonic = "lapc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:s19x4"];
    encoding = "011110 rd:5 00 imm:19";
}

instruction "micromips-r6/lwpc" {
    architecture = "mips";
    mnemonic = "lwpc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:s19x4"];
    encoding = "011110 rd:5 01 imm:19";
}

instruction "micromips-r6/auipc" {
    architecture = "mips";
    mnemonic = "auipc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:s16"];
    encoding = "011110 rd:5 11110 imm:16";
}

instruction "micromips-r6/aluipc" {
    architecture = "mips";
    mnemonic = "aluipc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:s16"];
    encoding = "011110 rd:5 11111 imm:16";
}

instruction "micromips-r6/bc" {
    architecture = "mips";
    mnemonic = "bc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["target:branch10x2"];
    control = "jump";
    encoding = "110011 target:10";
}

instruction "micromips-r6/beqzc" {
    architecture = "mips";
    mnemonic = "beqzc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "target:branch7x2"];
    control = "branch";
    encoding = "100011 rd:3 target:7";
}

instruction "micromips-r6/bnezc" {
    architecture = "mips";
    mnemonic = "bnezc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "target:branch7x2"];
    control = "branch";
    encoding = "101011 rd:3 target:7";
}

instruction "micromips-r6/bc/branch26x2" {
    architecture = "mips";
    mnemonic = "bc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["target:branch26x2"];
    control = "jump";
    encoding = "100101 target:26";
}

instruction "micromips-r6/balc" {
    architecture = "mips";
    mnemonic = "balc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["target:branch26x2"];
    control = "jump";
    writes = ["ra"];
    encoding = "101101 target:26";
}

instruction "micromips-r6/beqzc/nonzero-branch21x2" {
    architecture = "mips";
    mnemonic = "beqzc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:nonzero", "target:branch21x2"];
    control = "branch";
    encoding = "100000 rd:5 target:21";
}

instruction "micromips-r6/bnezc/nonzero-branch21x2" {
    architecture = "mips";
    mnemonic = "bnezc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:nonzero", "target:branch21x2"];
    control = "branch";
    encoding = "101000 rd:5 target:21";
}

instruction "micromips-r6/jic" {
    architecture = "mips";
    mnemonic = "jic";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:s16"];
    control = "jump";
    encoding = "10000000000 rd:5 imm:16";
}

instruction "micromips-r6/jialc" {
    architecture = "mips";
    mnemonic = "jialc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:s16"];
    control = "jump";
    encoding = "10100000000 rd:5 imm:16";
}

instruction "micromips-r6/jrc" {
    architecture = "mips";
    mnemonic = "jrc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    encoding = "010001 rd:5 00011";
}

instruction "micromips-r6/jalrc" {
    architecture = "mips";
    mnemonic = "jalrc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    writes = ["ra"];
    encoding = "010001 rd:5 01011";
}

instruction "micromips-r6/jrcaddiusp" {
    architecture = "mips";
    mnemonic = "jrcaddiusp";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["imm:u5x4"];
    control = "jump";
    encoding = "010001 imm:5 10011";
}

instruction "micromips-r6/jrc/gpr" {
    architecture = "mips";
    mnemonic = "jrc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    encoding = "10000000000 rd:5 0000000000000000";
}

instruction "micromips-r6/jalrc/gpr" {
    architecture = "mips";
    mnemonic = "jalrc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    writes = ["ra"];
    encoding = "00000011111 rd:5 0000111100111100";
}

instruction "micromips-r6/jalrc/gpr-gpr" {
    architecture = "mips";
    mnemonic = "jalrc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    control = "jump";
    writes = ["ra"];
    encoding = "000000 rd:5 rs:5 0000111100111100";
}

instruction "micromips-r6/jalrc.hb" {
    architecture = "mips";
    mnemonic = "jalrc.hb";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    writes = ["ra"];
    encoding = "00000011111 rd:5 0001111100111100";
}

instruction "micromips-r6/jalrc.hb/gpr-gpr" {
    architecture = "mips";
    mnemonic = "jalrc.hb";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    control = "jump";
    writes = ["ra"];
    encoding = "000000 rd:5 rs:5 0001111100111100";
}
