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
    excludes = ["rsp", "mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["hi", "lo"];
    latency = 7;
}

instruction "multu" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 00000 00000 011001";
    excludes = ["rsp", "mips32r6", "mips64r6"];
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
    excludes = ["rsp", "mips32r6", "mips64r6"];
    reads = ["rs", "rt"];
    writes = ["hi", "lo"];
    latency = 35;
}

instruction "divu" {
    architecture = "mips";
    operands = ["$zero", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 00000 00000 011011";
    excludes = ["rsp", "mips32r6", "mips64r6"];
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
    excludes = ["rsp", "mips32r6", "mips64r6"];
    reads = ["hi"];
    writes = ["rd"];
}

instruction "mflo" {
    architecture = "mips";
    operands = ["rd:gpr"];
    encoding = "000000 00000 00000 rd:5 00000 010010";
    excludes = ["rsp", "mips32r6", "mips64r6"];
    reads = ["lo"];
    writes = ["rd"];
}

instruction "mthi" {
    architecture = "mips";
    operands = ["rs:gpr"];
    encoding = "000000 rs:5 00000 00000 00000 010001";
    excludes = ["rsp", "mips32r6", "mips64r6"];
    reads = ["rs"];
    writes = ["hi"];
}

instruction "mtlo" {
    architecture = "mips";
    operands = ["rs:gpr"];
    encoding = "000000 rs:5 00000 00000 00000 010011";
    excludes = ["rsp", "mips32r6", "mips64r6"];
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
    excludes = ["rsp", "mips32r6", "mips64r6"];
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
    excludes = ["rsp", "mips32r6", "mips64r6"];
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
    excludes = ["rsp"];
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
    excludes = ["rsp", "mips32r6", "mips64r6"];
    reads = ["rt"];
    writes = ["memory"];
}

instruction "swr" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem32"];
    encoding = "101110 address.base:5 rt:5 address.offset:16";
    excludes = ["rsp", "mips32r6", "mips64r6"];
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
    excludes = ["rsp"];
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
    excludes = ["rsp", "mips32r6", "mips64r6"];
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
    excludes = ["rsp", "mips32r6", "mips64r6"];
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
    excludes = ["rsp", "mips3", "mips32"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["rsp"];
    operands = ["rt:gpr32", "fs:cpr"];
    encoding = "010001 00000 rt:5 fs:5 00000 000000";
    reads = ["fs"];
    writes = ["rt"];
    hazards = ["from-coprocessor"];
}

instruction "mtc1" {
    architecture = "mips";
    excludes = ["rsp"];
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
    excludes = ["rsp"];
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
    excludes = ["rsp"];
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
    excludes = ["rsp"];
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
    excludes = ["rsp"];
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
    hazard_uses = ["cp0.14@eret:4", "cp0.30@eret:4", "tlb@eret:4", "cp0.12@eret-status:3"];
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
    undefines = ["memory if op=13"];
    hazard_uses = ["tlb@translate:4", "dcache.line@cache-line:3",
                   "cp0.26@store-tag:255 if op=8|9", "cp0.28@store-tag:255 if op=8|9",
                   "cp0.29@store-tag:255 if op=8|9"];
    hazard_writes = ["cp0.28@load-tag:8 if op=4|5|6|7", "cp0.29@load-tag:8 if op=4|5|6|7",
                     "cp0.26@load-ecc:0 if op=4|5", "cache-hit@hit:0 if op=16|17|20|21|25"];
    builtin = "cache";
}

instruction "mfc2" {
    architecture = "mips";
    excludes = ["rsp", "vu0"];
    operands = ["rt:gpr32", "rd:cp2"];
    encoding = "010010 00000 rt:5 rd:5 00000000 000";
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
    reads = ["cp2"];
    volatile = true;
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
    excludes = ["rsp", "vu0"];
    operands = ["rt:gpr32", "rd:cp2"];
    encoding = "010010 00100 rt:5 rd:5 00000000 000";
    reads = ["rt"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
    hazard_writes = ["cp2-input@cp2-write:1"];
    writes = ["cp2"];
    volatile = true;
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
    excludes = ["rsp", "vu0"];
    operands = ["rt:gpr32", "rd:cp2c"];
    encoding = "010010 00010 rt:5 rd:5 00000000 000";
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
    reads = ["cp2"];
    volatile = true;
}

instruction "ctc2" {
    architecture = "mips";
    excludes = ["rsp", "vu0"];
    operands = ["rt:gpr32", "rd:cp2c"];
    encoding = "010010 00110 rt:5 rd:5 00000000 000";
    reads = ["rt"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
    hazard_writes = ["cp2-input@cp2-write:1"];
    writes = ["cp2"];
    volatile = true;
}

instruction "dmfc2" {
    architecture = "mips";
    excludes = ["vu0"];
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
    excludes = ["vu0"];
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
    excludes = ["rsp", "vu0", "mips32r6", "mips64r6", "octeon"];
    reads = ["memory"];
    hazards = ["load", "coprocessor-load", "coprocessor"];
    hazard_writes = ["cp2-input@cp2-write:1"];
    writes = ["cp2"];
    volatile = true;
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
    excludes = ["rsp", "vu0", "mips32r6", "mips64r6", "octeon"];
    writes = ["memory"];
    hazards = ["coprocessor"];
    reads = ["cp2"];
    volatile = true;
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
    excludes = ["vu0", "mips32r6", "mips64r6", "octeon"];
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
    excludes = ["vu0", "mips32r6", "mips64r6", "octeon"];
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
    excludes = ["rsp", "vu0", "mips32r6", "mips64r6"];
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
    excludes = ["vu0", "mips32r6", "mips64r6"];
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
    excludes = ["rsp", "vu0", "mips32r6", "mips64r6"];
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
    excludes = ["vu0", "mips32r6", "mips64r6"];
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

# Geometry commands. Keep the conventional ignored command bits.
instruction "rtps" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=0"];
    encoding = "0100101 00001 sf:1 000000 00 lm:1 0000 000001";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 15;
}

instruction "rtpt" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=0"];
    encoding = "0100101 00010 sf:1 000000 00 lm:1 0000 110000";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 23;
}

instruction "mvmva" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=0", "mx:uimm2=0", "v:uimm2=0", "cv:uimm2=0", "lm:uimm1=0"];
    encoding = "0100101 00100 sf:1 mx:2 v:2 cv:2 00 lm:1 0000 010010";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 8;
}

instruction "nclip" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=0", "lm:uimm1=0"];
    encoding = "0100101 10100 sf:1 000000 00 lm:1 0000 000110";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 8;
}

instruction "avsz3" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=0"];
    encoding = "0100101 10101 sf:1 000000 00 lm:1 0000 101101";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 5;
}

instruction "avsz4" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=0"];
    encoding = "0100101 10110 sf:1 000000 00 lm:1 0000 101110";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 6;
}

instruction "sqr" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=0", "lm:uimm1=1"];
    encoding = "0100101 01010 sf:1 000000 00 lm:1 0000 101000";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 5;
}

instruction "op" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=0", "lm:uimm1=0"];
    encoding = "0100101 10111 sf:1 000000 00 lm:1 0000 001100";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 6;
}

instruction "gpf" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=0", "lm:uimm1=0"];
    encoding = "0100101 11001 sf:1 000000 00 lm:1 0000 111101";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 5;
}

instruction "gpl" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=0", "lm:uimm1=0"];
    encoding = "0100101 11010 sf:1 000000 00 lm:1 0000 111110";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 5;
}

instruction "dcpl" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=0"];
    encoding = "0100101 00110 sf:1 000000 00 lm:1 0000 101001";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 8;
}

instruction "dpcs" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=0"];
    encoding = "0100101 00111 sf:1 000000 00 lm:1 0000 010000";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 8;
}

instruction "dpct" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=0"];
    encoding = "0100101 01111 sf:1 000000 00 lm:1 0000 101010";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 17;
}

instruction "intpl" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=0"];
    encoding = "0100101 01001 sf:1 000000 00 lm:1 0000 010001";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 8;
}

instruction "ncs" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=1"];
    encoding = "0100101 01100 sf:1 000000 00 lm:1 0000 011110";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 14;
}

instruction "nct" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=1"];
    encoding = "0100101 01101 sf:1 000000 00 lm:1 0000 100000";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 30;
}

instruction "ncds" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=1"];
    encoding = "0100101 01110 sf:1 000000 00 lm:1 0000 010011";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 19;
}

instruction "ncdt" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=1"];
    encoding = "0100101 01111 sf:1 000000 00 lm:1 0000 010110";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 44;
}

instruction "nccs" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=1"];
    encoding = "0100101 10000 sf:1 000000 00 lm:1 0000 011011";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 17;
}

instruction "ncct" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=1"];
    encoding = "0100101 10001 sf:1 000000 00 lm:1 0000 111111";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 39;
}

instruction "cdp" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=1"];
    encoding = "0100101 10010 sf:1 000000 00 lm:1 0000 010100";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 13;
}

instruction "cc" {
    architecture = "mips";
    features = ["gte"];
    operands = ["sf:uimm1=1", "lm:uimm1=1"];
    encoding = "0100101 10011 sf:1 000000 00 lm:1 0000 011100";
    reads = ["cp2"];
    writes = ["cp2"];
    volatile = true;
    hazards = ["coprocessor", "coprocessor-command", "no-delay-slot"];
    hazard_uses = ["cp2-input@1"];
    latency = 11;
}

instruction "cop2" {
    architecture = "mips";
    excludes = ["rsp"];
    operands = ["operation:uimm25"];
    encoding = "010010 1 operation:25";
    hazards = ["coprocessor", "condition-write"];
    volatile = true;
    hazard_uses = ["cp2-input@1"];
    reads = ["cp2"];
    writes = ["cp2"];
}

instruction "mfc0" {
    architecture = "mips";
    excludes = ["rsp"];
    operands = ["rt:gpr32", "rd:cp0"];
    encoding = "010000 00000 rt:5 rd:5 00000 000000";
    reads = ["cp0"];
    writes = ["rt"];
    hazards = ["from-coprocessor", "coprocessor"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0[rd]@mfc0:4", "cp-transfer@4", "cache-hit@4 if rd=12"];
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
    hazard_uses = ["cp0[rd]@mfc0:4", "cp-transfer@4", "cache-hit@4 if rd=12"];
    builtin = "mfc0";
}

instruction "mtc0" {
    architecture = "mips";
    excludes = ["rsp"];
    operands = ["rt:gpr32", "rd:cp0"];
    encoding = "010000 00100 rt:5 rd:5 00000 000000";
    reads = ["rt"];
    writes = ["cp0"];
    hazards = ["to-coprocessor", "coprocessor", "condition-write"];
    privileged = true;
    volatile = true;
    hazard_writes = ["cp0[rd]@mtc0:7", "cp-transfer@transfer:0"];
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
    hazard_writes = ["cp0[rd]@mtc0:7", "cp-transfer@transfer:0"];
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
    hazard_uses = ["cp0[rd]@mfc0:4", "cp-transfer@4", "cache-hit@4 if rd=12"];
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
    hazard_uses = ["cp0[rd]@mfc0:4", "cp-transfer@4", "cache-hit@4 if rd=12"];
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
    hazard_writes = ["cp0[rd]@mtc0:7", "cp-transfer@transfer:0"];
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
    hazard_writes = ["cp0[rd]@mtc0:7", "cp-transfer@transfer:0"];
    builtin = "dmtc0";
}

instruction "tlbp" {
    architecture = "mips";
    excludes = ["rsp"];
    encoding = "010000 10000 00000 00000 00000 001000";
    reads = ["cp0", "tlb"];
    writes = ["cp0"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0.5@probe-mask:3", "cp0.10@probe-hi:3", "tlb@probe-tlb:4"];
    hazard_writes = ["cp0.0@probe-index:7"];
    builtin = "tlbp";
}

instruction "tlbr" {
    architecture = "mips";
    excludes = ["rsp"];
    encoding = "010000 10000 00000 00000 00000 000001";
    reads = ["cp0", "tlb"];
    writes = ["cp0"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0.0@tlb-input:5", "tlb@tlb-input:5"];
    hazard_writes = ["cp0.5@tlb-output:8", "cp0.10@tlb-output:8", "cp0.2@tlb-output:8", "cp0.3@tlb-output:8"];
    builtin = "tlbr";
}

instruction "tlbwi" {
    architecture = "mips";
    excludes = ["rsp"];
    encoding = "010000 10000 00000 00000 00000 000010";
    reads = ["cp0"];
    writes = ["tlb"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0.0@tlb-input:5", "cp0.5@tlb-input:5", "cp0.10@tlb-input:5", "cp0.2@tlb-input:5", "cp0.3@tlb-input:5"];
    hazard_writes = ["tlb@tlb-output:8"];
    builtin = "tlbwi";
}

instruction "tlbwr" {
    architecture = "mips";
    excludes = ["rsp"];
    encoding = "010000 10000 00000 00000 00000 000110";
    reads = ["cp0"];
    writes = ["tlb"];
    privileged = true;
    volatile = true;
    hazard_uses = ["cp0.1@tlb-input:5", "cp0.5@tlb-input:5", "cp0.10@tlb-input:5", "cp0.2@tlb-input:5", "cp0.3@tlb-input:5"];
    hazard_writes = ["tlb@tlb-output:8"];
    builtin = "tlbwr";
}

instruction "rfe" {
    architecture = "mips";
    encoding = "010000 10000 00000 00000 00000 010000";
    excludes = ["rsp", "mips3", "mips32"];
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
    excludes = ["rsp"];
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
    excludes = ["rsp", "mips32r6", "mips64r6"];
}

instruction "mul/macro" {
    architecture = "mips";
    mnemonic = "mul";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    expands = ["multu rs, rt", "mflo rd"];
    excludes = ["rsp", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    excludes = ["ee-fpu", "mips32r6", "mips64r6"];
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
    undefines = ["memory if op=13"];
    hazard_uses = ["tlb@translate:4", "dcache.line@cache-line:3",
                   "cp0.26@store-tag:255 if op=8|9", "cp0.28@store-tag:255 if op=8|9",
                   "cp0.29@store-tag:255 if op=8|9"];
    hazard_writes = ["cp0.28@load-tag:8 if op=4|5|6|7", "cp0.29@load-tag:8 if op=4|5|6|7",
                     "cp0.26@load-ecc:0 if op=4|5", "cache-hit@hit:0 if op=16|17|20|21|25"];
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
    operands = ["rd:compact", "rs:compact", "rt:compact"];
    encoding = "000001 rd:3 rt:3 rs:3 0";
}

instruction "micromips/subu" {
    architecture = "mips";
    mnemonic = "subu";
    isa_mode = "micromips";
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
    operands = ["rd:compact", "imm:microli7"];
    encoding = "111011 rd:3 imm:7";
}

instruction "micromips/andi" {
    architecture = "mips";
    mnemonic = "andi";
    isa_mode = "micromips";
    operands = ["rd:compact", "rs:compact", "imm:microand4"];
    encoding = "001011 rd:3 rs:3 imm:4";
}

instruction "micromips/addius5" {
    architecture = "mips";
    mnemonic = "addius5";
    isa_mode = "micromips";
    operands = ["rd:gpr", "imm:s4"];
    encoding = "010011 rd:5 imm:4 0";
}

instruction "micromips/addiusp" {
    architecture = "mips";
    mnemonic = "addiusp";
    isa_mode = "micromips";
    operands = ["imm:microstack9x4"];
    encoding = "010011 imm:9 1";
}

instruction "micromips/addiur1sp" {
    architecture = "mips";
    mnemonic = "addiur1sp";
    isa_mode = "micromips";
    operands = ["rd:compact", "imm:u6x4"];
    encoding = "011011 rd:3 imm:6 1";
}

instruction "micromips/addiur2" {
    architecture = "mips";
    mnemonic = "addiur2";
    isa_mode = "micromips";
    operands = ["rd:compact", "rs:compact", "imm:microadd3"];
    encoding = "011011 rd:3 rs:3 imm:3 0";
}

instruction "micromips/sll" {
    architecture = "mips";
    mnemonic = "sll";
    isa_mode = "micromips";
    operands = ["rd:compact", "rs:compact", "imm:microshift3"];
    encoding = "001001 rd:3 rs:3 imm:3 0";
}

instruction "micromips/srl" {
    architecture = "mips";
    mnemonic = "srl";
    isa_mode = "micromips";
    operands = ["rd:compact", "rs:compact", "imm:microshift3"];
    encoding = "001001 rd:3 rs:3 imm:3 1";
}

instruction "micromips/lbu" {
    architecture = "mips";
    mnemonic = "lbu";
    isa_mode = "micromips";
    operands = ["rd:compact", "address:mem(compact,microbyte4)"];
    encoding = "000010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/lhu" {
    architecture = "mips";
    mnemonic = "lhu";
    isa_mode = "micromips";
    operands = ["rd:compact", "address:mem(compact,u4x2)"];
    encoding = "001010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/lw" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "micromips";
    operands = ["rd:compact", "address:mem(compact,u4x4)"];
    encoding = "011010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/sb" {
    architecture = "mips";
    mnemonic = "sb";
    isa_mode = "micromips";
    operands = ["rd:store", "address:mem(compact,u4)"];
    encoding = "100010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/sh" {
    architecture = "mips";
    mnemonic = "sh";
    isa_mode = "micromips";
    operands = ["rd:store", "address:mem(compact,u4x2)"];
    encoding = "101010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/sw" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "micromips";
    operands = ["rd:store", "address:mem(compact,u4x4)"];
    encoding = "111010 rd:3 address.base:3 address.offset:4";
}

instruction "micromips/lw/compact-gp-s7x4" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "micromips";
    operands = ["rd:compact", "address:mem(gp,s7x4)"];
    encoding = "011001 rd:3 address.offset:7";
}

instruction "micromips/lw/gpr-sp-u5x4" {
    architecture = "mips";
    mnemonic = "lw";
    isa_mode = "micromips";
    operands = ["rd:gpr", "address:mem(sp,u5x4)"];
    encoding = "010010 rd:5 address.offset:5";
}

instruction "micromips/sw/gpr-sp-u5x4" {
    architecture = "mips";
    mnemonic = "sw";
    isa_mode = "micromips";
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
    operands = ["rd:compact", "imm:pcrel23x4"];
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
    operands = ["rd:fpr", "rs:fpr", "rt:fpr"];
    encoding = "010101 rt:5 rs:5 rd:5 00000110000";
}

instruction "micromips/add.d" {
    architecture = "mips";
    mnemonic = "add.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64", "rt:fpr64"];
    encoding = "010101 rt:5 rs:5 rd:5 00100110000";
}

instruction "micromips/sub.s" {
    architecture = "mips";
    mnemonic = "sub.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr", "rt:fpr"];
    encoding = "010101 rt:5 rs:5 rd:5 00001110000";
}

instruction "micromips/sub.d" {
    architecture = "mips";
    mnemonic = "sub.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64", "rt:fpr64"];
    encoding = "010101 rt:5 rs:5 rd:5 00101110000";
}

instruction "micromips/mul.s" {
    architecture = "mips";
    mnemonic = "mul.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr", "rt:fpr"];
    encoding = "010101 rt:5 rs:5 rd:5 00010110000";
}

instruction "micromips/mul.d" {
    architecture = "mips";
    mnemonic = "mul.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64", "rt:fpr64"];
    encoding = "010101 rt:5 rs:5 rd:5 00110110000";
}

instruction "micromips/div.s" {
    architecture = "mips";
    mnemonic = "div.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr", "rt:fpr"];
    encoding = "010101 rt:5 rs:5 rd:5 00011110000";
}

instruction "micromips/div.d" {
    architecture = "mips";
    mnemonic = "div.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64", "rt:fpr64"];
    encoding = "010101 rt:5 rs:5 rd:5 00111110000";
}

instruction "micromips/abs.s" {
    architecture = "mips";
    mnemonic = "abs.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000001101111011";
}

instruction "micromips/abs.d" {
    architecture = "mips";
    mnemonic = "abs.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0010001101111011";
}

instruction "micromips/mov.s" {
    architecture = "mips";
    mnemonic = "mov.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000000001111011";
}

instruction "micromips/mov.d" {
    architecture = "mips";
    mnemonic = "mov.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0010000001111011";
}

instruction "micromips/neg.s" {
    architecture = "mips";
    mnemonic = "neg.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000101101111011";
}

instruction "micromips/neg.d" {
    architecture = "mips";
    mnemonic = "neg.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0010101101111011";
}

instruction "micromips/sqrt.s" {
    architecture = "mips";
    mnemonic = "sqrt.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000101000111011";
}

instruction "micromips/sqrt.d" {
    architecture = "mips";
    mnemonic = "sqrt.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0100101000111011";
}

instruction "micromips/cvt.w.s" {
    architecture = "mips";
    mnemonic = "cvt.w.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000100100111011";
}

instruction "micromips/cvt.w.d" {
    architecture = "mips";
    mnemonic = "cvt.w.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0100100100111011";
}

instruction "micromips/cvt.l.s" {
    architecture = "mips";
    mnemonic = "cvt.l.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0000000100111011";
}

instruction "micromips/cvt.l.d" {
    architecture = "mips";
    mnemonic = "cvt.l.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0100000100111011";
}

instruction "micromips/trunc.w.s" {
    architecture = "mips";
    mnemonic = "trunc.w.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0010101100111011";
}

instruction "micromips/trunc.w.d" {
    architecture = "mips";
    mnemonic = "trunc.w.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0110101100111011";
}

instruction "micromips/trunc.l.s" {
    architecture = "mips";
    mnemonic = "trunc.l.s";
    isa_mode = "micromips";
    operands = ["rd:fpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0010001100111011";
}

instruction "micromips/trunc.l.d" {
    architecture = "mips";
    mnemonic = "trunc.l.d";
    isa_mode = "micromips";
    operands = ["rd:fpr64", "rs:fpr64"];
    encoding = "010101 rd:5 rs:5 0110001100111011";
}

instruction "micromips/mfc1" {
    architecture = "mips";
    mnemonic = "mfc1";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0010000000111011";
}

instruction "micromips/mtc1" {
    architecture = "mips";
    mnemonic = "mtc1";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0010100000111011";
}

instruction "micromips/mfhc1" {
    architecture = "mips";
    mnemonic = "mfhc1";
    isa_mode = "micromips";
    operands = ["rd:gpr", "rs:fpr"];
    encoding = "010101 rd:5 rs:5 0011000000111011";
}

instruction "micromips/mthc1" {
    architecture = "mips";
    mnemonic = "mthc1";
    isa_mode = "micromips";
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
    operands = ["regs:reglist5", "address:mem(gpr,s12)"];
    encoding = "001000 regs:5 address.base:5 1101 address.offset:12";
}

instruction "micromips/lwsp" {
    architecture = "mips";
    mnemonic = "lwsp";
    alias = "micromips/lw/gpr-sp-u5x4";
}

instruction "micromips/swsp" {
    architecture = "mips";
    mnemonic = "swsp";
    alias = "micromips/sw/gpr-sp-u5x4";
}

instruction "micromips/lwgp" {
    architecture = "mips";
    mnemonic = "lwgp";
    alias = "micromips/lw/compact-gp-s7x4";
}

instruction "micromips/lapc" {
    architecture = "mips";
    mnemonic = "lapc";
    alias = "micromips/addiupc";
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
    operands = ["rd:gpr", "imm:pcrel19x4"];
    encoding = "011110 rd:5 00 imm:19";
}

instruction "micromips-r6/lapc" {
    architecture = "mips";
    mnemonic = "lapc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:pcrel19x4"];
    encoding = "011110 rd:5 00 imm:19";
}

instruction "micromips-r6/lwpc" {
    architecture = "mips";
    mnemonic = "lwpc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "imm:pcrel19x4"];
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

instruction "micromips-r6/bc16" {
    architecture = "mips";
    mnemonic = "bc16";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["target:branch10x2"];
    control = "jump";
    encoding = "110011 target:10";
}

instruction "micromips-r6/beqzc16" {
    architecture = "mips";
    mnemonic = "beqzc16";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:compact", "target:branch7x2"];
    control = "branch";
    encoding = "100011 rd:3 target:7";
}

instruction "micromips-r6/bnezc16" {
    architecture = "mips";
    mnemonic = "bnezc16";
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

instruction "micromips-r6/jrc16" {
    architecture = "mips";
    mnemonic = "jrc16";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr"];
    control = "jump";
    encoding = "010001 rd:5 00011";
}

instruction "micromips-r6/jalrc16" {
    architecture = "mips";
    mnemonic = "jalrc16";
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
# MD00582 6.04 pp. 129–143 and MD00594 6.05 pp. 143–157.

instruction "micromips-r6/blezalc" {
    architecture = "mips";
    mnemonic = "blezalc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "target:branch16x2"];
    control = "branch";
    writes = ["ra"];
    encoding = "110000 rt:5 00000 target:16";
}

instruction "micromips-r6/bgezalc" {
    architecture = "mips";
    mnemonic = "bgezalc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "target:branch16x2"];
    control = "branch";
    writes = ["ra"];
    encoding = "110000 rt:5 rt:5 target:16";
}

instruction "micromips-r6/bgtzalc" {
    architecture = "mips";
    mnemonic = "bgtzalc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "target:branch16x2"];
    control = "branch";
    writes = ["ra"];
    encoding = "111000 rt:5 00000 target:16";
}

instruction "micromips-r6/bltzalc" {
    architecture = "mips";
    mnemonic = "bltzalc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "target:branch16x2"];
    control = "branch";
    writes = ["ra"];
    encoding = "111000 rt:5 rt:5 target:16";
}

instruction "micromips-r6/beqzalc" {
    architecture = "mips";
    mnemonic = "beqzalc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "target:branch16x2"];
    control = "branch";
    writes = ["ra"];
    encoding = "011101 rt:5 00000 target:16";
}

instruction "micromips-r6/bnezalc" {
    architecture = "mips";
    mnemonic = "bnezalc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "target:branch16x2"];
    control = "branch";
    writes = ["ra"];
    encoding = "011111 rt:5 00000 target:16";
}

instruction "micromips-r6/blezc" {
    architecture = "mips";
    mnemonic = "blezc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "target:branch16x2"];
    control = "branch";
    encoding = "111101 rt:5 00000 target:16";
}

instruction "micromips-r6/bgezc" {
    architecture = "mips";
    mnemonic = "bgezc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "target:branch16x2"];
    control = "branch";
    encoding = "111101 rt:5 rt:5 target:16";
}

instruction "micromips-r6/bgtzc" {
    architecture = "mips";
    mnemonic = "bgtzc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "target:branch16x2"];
    control = "branch";
    encoding = "110101 rt:5 00000 target:16";
}

instruction "micromips-r6/bltzc" {
    architecture = "mips";
    mnemonic = "bltzc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "target:branch16x2"];
    control = "branch";
    encoding = "110101 rt:5 rt:5 target:16";
}

instruction "micromips-r6/bgec" {
    architecture = "mips";
    mnemonic = "bgec";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rs:nonzero", "rt:nonzero", "target:branch16x2"];
    constraints = ["rs-rt != 0"];
    control = "branch";
    encoding = "111101 rt:5 rs:5 target:16";
}

instruction "micromips-r6/bltc" {
    architecture = "mips";
    mnemonic = "bltc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rs:nonzero", "rt:nonzero", "target:branch16x2"];
    constraints = ["rs-rt != 0"];
    control = "branch";
    encoding = "110101 rt:5 rs:5 target:16";
}

instruction "micromips-r6/bgeuc" {
    architecture = "mips";
    mnemonic = "bgeuc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rs:nonzero", "rt:nonzero", "target:branch16x2"];
    constraints = ["rs-rt != 0"];
    control = "branch";
    encoding = "110000 rt:5 rs:5 target:16";
}

instruction "micromips-r6/bltuc" {
    architecture = "mips";
    mnemonic = "bltuc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rs:nonzero", "rt:nonzero", "target:branch16x2"];
    constraints = ["rs-rt != 0"];
    control = "branch";
    encoding = "111000 rt:5 rs:5 target:16";
}

instruction "micromips-r6/blec" {
    architecture = "mips";
    mnemonic = "blec";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "rs:nonzero", "target:branch16x2"];
    constraints = ["rs-rt != 0"];
    control = "branch";
    encoding = "111101 rt:5 rs:5 target:16";
}

instruction "micromips-r6/bgtc" {
    architecture = "mips";
    mnemonic = "bgtc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "rs:nonzero", "target:branch16x2"];
    constraints = ["rs-rt != 0"];
    control = "branch";
    encoding = "110101 rt:5 rs:5 target:16";
}

instruction "micromips-r6/bleuc" {
    architecture = "mips";
    mnemonic = "bleuc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "rs:nonzero", "target:branch16x2"];
    constraints = ["rs-rt != 0"];
    control = "branch";
    encoding = "110000 rt:5 rs:5 target:16";
}

instruction "micromips-r6/bgtuc" {
    architecture = "mips";
    mnemonic = "bgtuc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:nonzero", "rs:nonzero", "target:branch16x2"];
    constraints = ["rs-rt != 0"];
    control = "branch";
    encoding = "111000 rt:5 rs:5 target:16";
}

instruction "micromips-r6/beqc" {
    architecture = "mips";
    mnemonic = "beqc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rs:nonzero", "rt:nonzero", "target:branch16x2"];
    constraints = ["rs-rt < 0"];
    control = "branch";
    encoding = "011101 rt:5 rs:5 target:16";
}

instruction "micromips-r6/beqc/swapped" {
    architecture = "mips";
    mnemonic = "beqc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rs:nonzero", "rt:nonzero", "target:branch16x2"];
    constraints = ["rt-rs < 0"];
    control = "branch";
    encoding = "011101 rs:5 rt:5 target:16";
}

instruction "micromips-r6/bnec" {
    architecture = "mips";
    mnemonic = "bnec";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rs:nonzero", "rt:nonzero", "target:branch16x2"];
    constraints = ["rs-rt < 0"];
    control = "branch";
    encoding = "011111 rt:5 rs:5 target:16";
}

instruction "micromips-r6/bnec/swapped" {
    architecture = "mips";
    mnemonic = "bnec";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rs:nonzero", "rt:nonzero", "target:branch16x2"];
    constraints = ["rt-rs < 0"];
    control = "branch";
    encoding = "011111 rs:5 rt:5 target:16";
}

instruction "micromips-r6/bovc" {
    architecture = "mips";
    mnemonic = "bovc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "target:branch16x2"];
    constraints = ["rs-rt >= 0"];
    control = "branch";
    encoding = "011101 rt:5 rs:5 target:16";
}

instruction "micromips-r6/bovc/swapped" {
    architecture = "mips";
    mnemonic = "bovc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "target:branch16x2"];
    constraints = ["rt-rs >= 0"];
    control = "branch";
    encoding = "011101 rs:5 rt:5 target:16";
}

instruction "micromips-r6/bnvc" {
    architecture = "mips";
    mnemonic = "bnvc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "target:branch16x2"];
    constraints = ["rs-rt >= 0"];
    control = "branch";
    encoding = "011111 rt:5 rs:5 target:16";
}

instruction "micromips-r6/bnvc/swapped" {
    architecture = "mips";
    mnemonic = "bnvc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "target:branch16x2"];
    constraints = ["rt-rs >= 0"];
    control = "branch";
    encoding = "011111 rs:5 rt:5 target:16";
}

instruction "micromips-r6/bc1eqzc" {
    architecture = "mips";
    mnemonic = "bc1eqzc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr", "target:branch16x2"];
    control = "branch";
    encoding = "010000 01000 ft:5 target:16";
}

instruction "micromips-r6/bc1nezc" {
    architecture = "mips";
    mnemonic = "bc1nezc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr", "target:branch16x2"];
    control = "branch";
    encoding = "010000 01001 ft:5 target:16";
}

instruction "micromips-r6/bc2eqzc" {
    architecture = "mips";
    mnemonic = "bc2eqzc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["ft:cp2", "target:branch16x2"];
    control = "branch";
    encoding = "010000 01010 ft:5 target:16";
}

instruction "micromips-r6/bc2nezc" {
    architecture = "mips";
    mnemonic = "bc2nezc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["ft:cp2", "target:branch16x2"];
    control = "branch";
    encoding = "010000 01011 ft:5 target:16";
}

# MD00594 6.05 pp. 283 and 303.

instruction "micromips-r6/ldpc" {
    architecture = "mips";
    mnemonic = "ldpc";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "target:pcrel18x8"];
    encoding = "011110 rt:5 110 target:18";
}

instruction "micromips-r6/lwupc" {
    architecture = "mips";
    mnemonic = "lwupc";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "target:pcrel19x4"];
    encoding = "011110 rt:5 10 target:19";
}

# Recoded microMIPS, MD00582 5.03 chapters 5 and 6 and MD00594 5.04 chapters 5 and 7.

instruction "micromips/ssnop" {
    architecture = "mips";
    mnemonic = "ssnop";
    isa_mode = "micromips";
    encoding = "00000000000000000000100000000000";
}

instruction "micromips/ehb" {
    architecture = "mips";
    mnemonic = "ehb";
    isa_mode = "micromips";
    encoding = "00000000000000000001100000000000";
}

instruction "micromips/pause" {
    architecture = "mips";
    mnemonic = "pause";
    isa_mode = "micromips";
    encoding = "00000000000000000010100000000000";
}

instruction "micromips/movn" {
    architecture = "mips";
    mnemonic = "movn";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00000011000";
}

instruction "micromips/movz" {
    architecture = "mips";
    mnemonic = "movz";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00001011000";
}

instruction "micromips/madd" {
    architecture = "mips";
    mnemonic = "madd";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 1100101100 111100";
}

instruction "micromips/maddu" {
    architecture = "mips";
    mnemonic = "maddu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 1101101100 111100";
}

instruction "micromips/msub" {
    architecture = "mips";
    mnemonic = "msub";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 1110101100 111100";
}

instruction "micromips/msubu" {
    architecture = "mips";
    mnemonic = "msubu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 1111101100 111100";
}

instruction "micromips/teq" {
    architecture = "mips";
    mnemonic = "teq";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 0000 000000 111100";
}

instruction "micromips/teq/code" {
    architecture = "mips";
    mnemonic = "teq";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr", "code:u4"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 code:4 000000 111100";
}

instruction "micromips/tge" {
    architecture = "mips";
    mnemonic = "tge";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 0000 001000 111100";
}

instruction "micromips/tge/code" {
    architecture = "mips";
    mnemonic = "tge";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr", "code:u4"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 code:4 001000 111100";
}

instruction "micromips/tgeu" {
    architecture = "mips";
    mnemonic = "tgeu";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 0000 010000 111100";
}

instruction "micromips/tgeu/code" {
    architecture = "mips";
    mnemonic = "tgeu";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr", "code:u4"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 code:4 010000 111100";
}

instruction "micromips/tlt" {
    architecture = "mips";
    mnemonic = "tlt";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 0000 100000 111100";
}

instruction "micromips/tlt/code" {
    architecture = "mips";
    mnemonic = "tlt";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr", "code:u4"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 code:4 100000 111100";
}

instruction "micromips/tltu" {
    architecture = "mips";
    mnemonic = "tltu";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 0000 101000 111100";
}

instruction "micromips/tltu/code" {
    architecture = "mips";
    mnemonic = "tltu";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr", "code:u4"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 code:4 101000 111100";
}

instruction "micromips/tne" {
    architecture = "mips";
    mnemonic = "tne";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 0000 110000 111100";
}

instruction "micromips/tne/code" {
    architecture = "mips";
    mnemonic = "tne";
    isa_mode = "micromips";
    operands = ["rs:gpr", "rt:gpr", "code:u4"];
    control = "trap";
    encoding = "000000 rt:5 rs:5 code:4 110000 111100";
}

instruction "micromips/tlti" {
    architecture = "mips";
    mnemonic = "tlti";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "imm:s16"];
    control = "trap";
    encoding = "010000 01000 rs:5 imm:16";
}

instruction "micromips/tgei" {
    architecture = "mips";
    mnemonic = "tgei";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "imm:s16"];
    control = "trap";
    encoding = "010000 01001 rs:5 imm:16";
}

instruction "micromips/tltiu" {
    architecture = "mips";
    mnemonic = "tltiu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "imm:s16"];
    control = "trap";
    encoding = "010000 01010 rs:5 imm:16";
}

instruction "micromips/tgeiu" {
    architecture = "mips";
    mnemonic = "tgeiu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "imm:s16"];
    control = "trap";
    encoding = "010000 01011 rs:5 imm:16";
}

instruction "micromips/tnei" {
    architecture = "mips";
    mnemonic = "tnei";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "imm:s16"];
    control = "trap";
    encoding = "010000 01100 rs:5 imm:16";
}

instruction "micromips/teqi" {
    architecture = "mips";
    mnemonic = "teqi";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "imm:s16"];
    control = "trap";
    encoding = "010000 01110 rs:5 imm:16";
}

instruction "micromips/lwl" {
    architecture = "mips";
    mnemonic = "lwl";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 0000 a.offset:12";
}

instruction "micromips/lwr" {
    architecture = "mips";
    mnemonic = "lwr";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 0001 a.offset:12";
}

instruction "micromips/swl" {
    architecture = "mips";
    mnemonic = "swl";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 1000 a.offset:12";
}

instruction "micromips/swr" {
    architecture = "mips";
    mnemonic = "swr";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 1001 a.offset:12";
}

instruction "micromips/ldl" {
    architecture = "mips";
    mnemonic = "ldl";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 0100 a.offset:12";
}

instruction "micromips/ldr" {
    architecture = "mips";
    mnemonic = "ldr";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 0101 a.offset:12";
}

instruction "micromips/sdl" {
    architecture = "mips";
    mnemonic = "sdl";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 1100 a.offset:12";
}

instruction "micromips/sdr" {
    architecture = "mips";
    mnemonic = "sdr";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 1101 a.offset:12";
}

instruction "micromips/lld" {
    architecture = "mips";
    mnemonic = "lld";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 0111 a.offset:12";
}

instruction "micromips/scd" {
    architecture = "mips";
    mnemonic = "scd";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 1111 a.offset:12";
}

instruction "micromips/ldp" {
    architecture = "mips";
    mnemonic = "ldp";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "001000 rt:5 a.base:5 0100 a.offset:12";
}

instruction "micromips/sdp" {
    architecture = "mips";
    mnemonic = "sdp";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "001000 rt:5 a.base:5 1100 a.offset:12";
}

instruction "micromips/ldm" {
    architecture = "mips";
    mnemonic = "ldm";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:reglist5", "a:mem(gpr,s12)"];
    encoding = "001000 rt:5 a.base:5 0111 a.offset:12";
}

instruction "micromips/sdm" {
    architecture = "mips";
    mnemonic = "sdm";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:reglist5", "a:mem(gpr,s12)"];
    encoding = "001000 rt:5 a.base:5 1111 a.offset:12";
}

instruction "micromips/dsll32" {
    architecture = "mips";
    mnemonic = "dsll32";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "010110 rt:5 rs:5 sa:5 00 000 001000";
}

instruction "micromips/dsllv" {
    architecture = "mips";
    mnemonic = "dsllv";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00 000 010000";
}

instruction "micromips/dsrl32" {
    architecture = "mips";
    mnemonic = "dsrl32";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "010110 rt:5 rs:5 sa:5 00 001 001000";
}

instruction "micromips/dsrlv" {
    architecture = "mips";
    mnemonic = "dsrlv";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00 001 010000";
}

instruction "micromips/dsra32" {
    architecture = "mips";
    mnemonic = "dsra32";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "010110 rt:5 rs:5 sa:5 00 010 001000";
}

instruction "micromips/dsrav" {
    architecture = "mips";
    mnemonic = "dsrav";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00 010 010000";
}

instruction "micromips/drotr32" {
    architecture = "mips";
    mnemonic = "drotr32";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "010110 rt:5 rs:5 sa:5 00 011 001000";
}

instruction "micromips/drotrv" {
    architecture = "mips";
    mnemonic = "drotrv";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00 011 010000";
}

instruction "micromips/dsbh" {
    architecture = "mips";
    mnemonic = "dsbh";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "010110 rt:5 rs:5 0111101100 111100";
}

instruction "micromips/dshd" {
    architecture = "mips";
    mnemonic = "dshd";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "010110 rt:5 rs:5 1111101100 111100";
}

instruction "micromips/dmult" {
    architecture = "mips";
    mnemonic = "dmult";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 1000101100 111100";
}

instruction "micromips/dmultu" {
    architecture = "mips";
    mnemonic = "dmultu";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 1001101100 111100";
}

instruction "micromips/ddiv" {
    architecture = "mips";
    mnemonic = "ddiv";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["z:zero", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 1010101100 111100";
}

instruction "micromips/ddivu" {
    architecture = "mips";
    mnemonic = "ddivu";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["z:zero", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 1011101100 111100";
}

instruction "micromips/daddi" {
    architecture = "mips";
    mnemonic = "daddi";
    isa_mode = "micromips";
    gp64 = true;
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "imm:s10"];
    encoding = "010110 rt:5 rs:5 imm:10 011100";
}

instruction "micromips/ext" {
    architecture = "mips";
    mnemonic = "ext";
    isa_mode = "micromips";
    operands = ["rt:gpr", "rs:gpr", "pos:u5", "size:length5"];
    constraints = ["pos >= 0", "pos <= 31", "pos+size <= 32"];
    encoding = "000000 rt:5 rs:5 size-1:5 pos:5 101100";
}

instruction "micromips/ins" {
    architecture = "mips";
    mnemonic = "ins";
    isa_mode = "micromips";
    operands = ["rt:gpr", "rs:gpr", "pos:u5", "size:length5"];
    constraints = ["pos >= 0", "pos <= 31", "pos+size <= 32"];
    encoding = "000000 rt:5 rs:5 pos+size-1:5 pos:5 001100";
}

instruction "micromips/dext" {
    architecture = "mips";
    mnemonic = "dext";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr", "pos:u5", "size:length5"];
    constraints = ["pos >= 0", "pos <= 31", "pos+size <= 64", "size <= 32"];
    encoding = "010110 rt:5 rs:5 size-1:5 pos:5 101100";
}

instruction "micromips/dextm" {
    architecture = "mips";
    mnemonic = "dextm";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr", "pos:u5", "size:length6"];
    constraints = ["pos >= 0", "pos <= 31", "pos+size <= 64", "size >= 33"];
    encoding = "010110 rt:5 rs:5 size-33:5 pos:5 100100";
}

instruction "micromips/dextu" {
    architecture = "mips";
    mnemonic = "dextu";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr", "pos:u6", "size:length5"];
    constraints = ["pos >= 32", "pos <= 63", "pos+size <= 64"];
    encoding = "010110 rt:5 rs:5 size-1:5 pos-32:5 010100";
}

instruction "micromips/dins" {
    architecture = "mips";
    mnemonic = "dins";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr", "pos:u5", "size:length6"];
    constraints = ["pos >= 0", "pos <= 31", "pos+size <= 32"];
    encoding = "010110 rt:5 rs:5 pos+size-1:5 pos:5 001100";
}

instruction "micromips/dinsm" {
    architecture = "mips";
    mnemonic = "dinsm";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr", "pos:u5", "size:length6"];
    constraints = ["pos >= 0", "pos <= 31", "pos+size <= 64", "pos+size >= 33"];
    encoding = "010110 rt:5 rs:5 pos+size-33:5 pos:5 000100";
}

instruction "micromips/dinsu" {
    architecture = "mips";
    mnemonic = "dinsu";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:gpr", "pos:u6", "size:length5"];
    constraints = ["pos >= 32", "pos <= 63", "pos+size <= 64"];
    encoding = "010110 rt:5 rs:5 pos+size-33:5 pos-32:5 110100";
}

instruction "micromips/lwxs" {
    architecture = "mips";
    mnemonic = "lwxs";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "a:mem(gpr,index5)"];
    encoding = "000000 a.offset:5 a.base:5 rd:5 00100011000";
}

instruction "micromips/mfhc0" {
    architecture = "mips";
    mnemonic = "mfhc0";
    isa_mode = "micromips";
    features = ["mips-release5", "mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:cp0"];
    privileged = true;
    encoding = "000000 rt:5 rs:5 00000 00011 110100";
}

instruction "micromips/mfhc0/sel" {
    architecture = "mips";
    mnemonic = "mfhc0";
    isa_mode = "micromips";
    features = ["mips-release5", "mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:cp0", "sel:u3"];
    privileged = true;
    encoding = "000000 rt:5 rs:5 00 sel:3 00011 110100";
}

instruction "micromips/mthc0" {
    architecture = "mips";
    mnemonic = "mthc0";
    isa_mode = "micromips";
    features = ["mips-release5", "mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:cp0"];
    privileged = true;
    encoding = "000000 rt:5 rs:5 00000 01011 110100";
}

instruction "micromips/mthc0/sel" {
    architecture = "mips";
    mnemonic = "mthc0";
    isa_mode = "micromips";
    features = ["mips-release5", "mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:cp0", "sel:u3"];
    privileged = true;
    encoding = "000000 rt:5 rs:5 00 sel:3 01011 110100";
}

instruction "micromips/mfc0" {
    architecture = "mips";
    mnemonic = "mfc0";
    isa_mode = "micromips";
    operands = ["rt:gpr", "rs:cp0"];
    privileged = true;
    encoding = "000000 rt:5 rs:5 00000 00011 111100";
}

instruction "micromips/mfc0/sel" {
    architecture = "mips";
    mnemonic = "mfc0";
    isa_mode = "micromips";
    operands = ["rt:gpr", "rs:cp0", "sel:u3"];
    privileged = true;
    encoding = "000000 rt:5 rs:5 00 sel:3 00011 111100";
}

instruction "micromips/mtc0" {
    architecture = "mips";
    mnemonic = "mtc0";
    isa_mode = "micromips";
    operands = ["rt:gpr", "rs:cp0"];
    privileged = true;
    encoding = "000000 rt:5 rs:5 00000 01011 111100";
}

instruction "micromips/mtc0/sel" {
    architecture = "mips";
    mnemonic = "mtc0";
    isa_mode = "micromips";
    operands = ["rt:gpr", "rs:cp0", "sel:u3"];
    privileged = true;
    encoding = "000000 rt:5 rs:5 00 sel:3 01011 111100";
}

instruction "micromips/dmfc0" {
    architecture = "mips";
    mnemonic = "dmfc0";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:cp0"];
    privileged = true;
    encoding = "010110 rt:5 rs:5 00000 00011 111100";
}

instruction "micromips/dmfc0/sel" {
    architecture = "mips";
    mnemonic = "dmfc0";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:cp0", "sel:u3"];
    privileged = true;
    encoding = "010110 rt:5 rs:5 00 sel:3 00011 111100";
}

instruction "micromips/dmtc0" {
    architecture = "mips";
    mnemonic = "dmtc0";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:cp0"];
    privileged = true;
    encoding = "010110 rt:5 rs:5 00000 01011 111100";
}

instruction "micromips/dmtc0/sel" {
    architecture = "mips";
    mnemonic = "dmtc0";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "rs:cp0", "sel:u3"];
    privileged = true;
    encoding = "010110 rt:5 rs:5 00 sel:3 01011 111100";
}

instruction "micromips/di" {
    architecture = "mips";
    mnemonic = "di";
    isa_mode = "micromips";
    privileged = true;
    encoding = "000000 0000000000 0100011101 111100";
}

instruction "micromips/di/gpr" {
    architecture = "mips";
    mnemonic = "di";
    isa_mode = "micromips";
    operands = ["rs:gpr"];
    privileged = true;
    encoding = "000000 00000 rs:5 0100011101 111100";
}

instruction "micromips/ei" {
    architecture = "mips";
    mnemonic = "ei";
    isa_mode = "micromips";
    privileged = true;
    encoding = "000000 0000000000 0101011101 111100";
}

instruction "micromips/ei/gpr" {
    architecture = "mips";
    mnemonic = "ei";
    isa_mode = "micromips";
    operands = ["rs:gpr"];
    privileged = true;
    encoding = "000000 00000 rs:5 0101011101 111100";
}

instruction "micromips/rdpgpr" {
    architecture = "mips";
    mnemonic = "rdpgpr";
    isa_mode = "micromips";
    operands = ["rt:gpr", "rs:gpr"];
    privileged = true;
    encoding = "000000 rt:5 rs:5 1110000101 111100";
}

instruction "micromips/wrpgpr" {
    architecture = "mips";
    mnemonic = "wrpgpr";
    isa_mode = "micromips";
    operands = ["rt:gpr", "rs:gpr"];
    privileged = true;
    encoding = "000000 rt:5 rs:5 1111000101 111100";
}

instruction "micromips/tlbp" {
    architecture = "mips";
    mnemonic = "tlbp";
    isa_mode = "micromips";
    privileged = true;
    encoding = "000000 0000000000 0000001101 111100";
}

instruction "micromips/tlbr" {
    architecture = "mips";
    mnemonic = "tlbr";
    isa_mode = "micromips";
    privileged = true;
    encoding = "000000 0000000000 0001001101 111100";
}

instruction "micromips/tlbwi" {
    architecture = "mips";
    mnemonic = "tlbwi";
    isa_mode = "micromips";
    privileged = true;
    encoding = "000000 0000000000 0010001101 111100";
}

instruction "micromips/tlbwr" {
    architecture = "mips";
    mnemonic = "tlbwr";
    isa_mode = "micromips";
    privileged = true;
    encoding = "000000 0000000000 0011001101 111100";
}

instruction "micromips/eret" {
    architecture = "mips";
    mnemonic = "eret";
    isa_mode = "micromips";
    privileged = true;
    encoding = "000000 0000000000 1111001101 111100";
}

instruction "micromips/deret" {
    architecture = "mips";
    mnemonic = "deret";
    isa_mode = "micromips";
    privileged = true;
    encoding = "000000 0000000000 1110001101 111100";
}

instruction "micromips/wait" {
    architecture = "mips";
    mnemonic = "wait";
    isa_mode = "micromips";
    privileged = true;
    encoding = "000000 0000000000 1001001101 111100";
}

instruction "micromips/wait/code" {
    architecture = "mips";
    mnemonic = "wait";
    isa_mode = "micromips";
    operands = ["code:u10"];
    privileged = true;
    encoding = "000000 code:10 1001001101 111100";
}

instruction "micromips/eretnc" {
    architecture = "mips";
    mnemonic = "eretnc";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    privileged = true;
    encoding = "000000 0000000001 1111001101 111100";
}

instruction "micromips/lbe" {
    architecture = "mips";
    mnemonic = "lbe";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 100 a.offset:9";
}

instruction "micromips/lbue" {
    architecture = "mips";
    mnemonic = "lbue";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 000 a.offset:9";
}

instruction "micromips/lhe" {
    architecture = "mips";
    mnemonic = "lhe";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 101 a.offset:9";
}

instruction "micromips/lhue" {
    architecture = "mips";
    mnemonic = "lhue";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 001 a.offset:9";
}

instruction "micromips/lwe" {
    architecture = "mips";
    mnemonic = "lwe";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 111 a.offset:9";
}

instruction "micromips/lle" {
    architecture = "mips";
    mnemonic = "lle";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 110 a.offset:9";
}

instruction "micromips/lwle" {
    architecture = "mips";
    mnemonic = "lwle";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 010 a.offset:9";
}

instruction "micromips/lwre" {
    architecture = "mips";
    mnemonic = "lwre";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 011 a.offset:9";
}

instruction "micromips/sbe" {
    architecture = "mips";
    mnemonic = "sbe";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 100 a.offset:9";
}

instruction "micromips/she" {
    architecture = "mips";
    mnemonic = "she";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 101 a.offset:9";
}

instruction "micromips/swe" {
    architecture = "mips";
    mnemonic = "swe";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 111 a.offset:9";
}

instruction "micromips/sce" {
    architecture = "mips";
    mnemonic = "sce";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 110 a.offset:9";
}

instruction "micromips/swle" {
    architecture = "mips";
    mnemonic = "swle";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 000 a.offset:9";
}

instruction "micromips/swre" {
    architecture = "mips";
    mnemonic = "swre";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 001 a.offset:9";
}

instruction "micromips/prefe" {
    architecture = "mips";
    mnemonic = "prefe";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:u5", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 010 a.offset:9";
}

instruction "micromips/cachee" {
    architecture = "mips";
    mnemonic = "cachee";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    features = ["mips-release5"];
    operands = ["rt:u5", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 011 a.offset:9";
}

instruction "micromips/lwc2" {
    architecture = "mips";
    mnemonic = "lwc2";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:cp2", "a:mem(gpr,s12)"];
    encoding = "001000 rt:5 a.base:5 0000 a.offset:12";
}

instruction "micromips/swc2" {
    architecture = "mips";
    mnemonic = "swc2";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:cp2", "a:mem(gpr,s12)"];
    encoding = "001000 rt:5 a.base:5 1000 a.offset:12";
}

instruction "micromips/ldc2" {
    architecture = "mips";
    mnemonic = "ldc2";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:cp2", "a:mem(gpr,s12)"];
    encoding = "001000 rt:5 a.base:5 0010 a.offset:12";
}

instruction "micromips/sdc2" {
    architecture = "mips";
    mnemonic = "sdc2";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:cp2", "a:mem(gpr,s12)"];
    encoding = "001000 rt:5 a.base:5 1010 a.offset:12";
}

instruction "micromips/mfc2" {
    architecture = "mips";
    mnemonic = "mfc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:u5"];
    encoding = "000000 rt:5 impl:5 0100110100 111100";
}

instruction "micromips/mfc2/cp2" {
    architecture = "mips";
    mnemonic = "mfc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:cp2"];
    encoding = "000000 rt:5 impl:5 0100110100 111100";
}

instruction "micromips/mtc2" {
    architecture = "mips";
    mnemonic = "mtc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:u5"];
    encoding = "000000 rt:5 impl:5 0101110100 111100";
}

instruction "micromips/mtc2/cp2" {
    architecture = "mips";
    mnemonic = "mtc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:cp2"];
    encoding = "000000 rt:5 impl:5 0101110100 111100";
}

instruction "micromips/mfhc2" {
    architecture = "mips";
    mnemonic = "mfhc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:u5"];
    encoding = "000000 rt:5 impl:5 1000110100 111100";
}

instruction "micromips/mfhc2/cp2" {
    architecture = "mips";
    mnemonic = "mfhc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:cp2"];
    encoding = "000000 rt:5 impl:5 1000110100 111100";
}

instruction "micromips/mthc2" {
    architecture = "mips";
    mnemonic = "mthc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:u5"];
    encoding = "000000 rt:5 impl:5 1001110100 111100";
}

instruction "micromips/mthc2/cp2" {
    architecture = "mips";
    mnemonic = "mthc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:cp2"];
    encoding = "000000 rt:5 impl:5 1001110100 111100";
}

instruction "micromips/cfc2" {
    architecture = "mips";
    mnemonic = "cfc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:u5"];
    encoding = "000000 rt:5 impl:5 1100110100 111100";
}

instruction "micromips/cfc2/cp2" {
    architecture = "mips";
    mnemonic = "cfc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:cp2"];
    encoding = "000000 rt:5 impl:5 1100110100 111100";
}

instruction "micromips/ctc2" {
    architecture = "mips";
    mnemonic = "ctc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:u5"];
    encoding = "000000 rt:5 impl:5 1101110100 111100";
}

instruction "micromips/ctc2/cp2" {
    architecture = "mips";
    mnemonic = "ctc2";
    isa_mode = "micromips";
    operands = ["rt:gpr", "impl:cp2"];
    encoding = "000000 rt:5 impl:5 1101110100 111100";
}

instruction "micromips/dmfc2" {
    architecture = "mips";
    mnemonic = "dmfc2";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "impl:u5"];
    encoding = "000000 rt:5 impl:5 0110110100 111100";
}

instruction "micromips/dmfc2/cp2" {
    architecture = "mips";
    mnemonic = "dmfc2";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "impl:cp2"];
    encoding = "000000 rt:5 impl:5 0110110100 111100";
}

instruction "micromips/dmtc2" {
    architecture = "mips";
    mnemonic = "dmtc2";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "impl:u5"];
    encoding = "000000 rt:5 impl:5 0111110100 111100";
}

instruction "micromips/dmtc2/cp2" {
    architecture = "mips";
    mnemonic = "dmtc2";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "impl:cp2"];
    encoding = "000000 rt:5 impl:5 0111110100 111100";
}

instruction "micromips/cop2" {
    architecture = "mips";
    mnemonic = "cop2";
    isa_mode = "micromips";
    operands = ["func:u23"];
    encoding = "000000 func:23 010";
}

instruction "micromips/bc1f" {
    architecture = "mips";
    mnemonic = "bc1f";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "010000 11100 00000 target:16";
}

instruction "micromips/bc1f/cc" {
    architecture = "mips";
    mnemonic = "bc1f";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "010000 11100 cc:3 00 target:16";
}

instruction "micromips/bc1t" {
    architecture = "mips";
    mnemonic = "bc1t";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "010000 11101 00000 target:16";
}

instruction "micromips/bc1t/cc" {
    architecture = "mips";
    mnemonic = "bc1t";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "010000 11101 cc:3 00 target:16";
}

instruction "micromips/bc2f" {
    architecture = "mips";
    mnemonic = "bc2f";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "010000 10100 00000 target:16";
}

instruction "micromips/bc2f/cc" {
    architecture = "mips";
    mnemonic = "bc2f";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "010000 10100 cc:3 00 target:16";
}

instruction "micromips/bc2t" {
    architecture = "mips";
    mnemonic = "bc2t";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "010000 10101 00000 target:16";
}

instruction "micromips/bc2t/cc" {
    architecture = "mips";
    mnemonic = "bc2t";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "target:branch16x2"];
    control = "branch";
    delay_slot_size = "either";
    encoding = "010000 10101 cc:3 00 target:16";
}

instruction "micromips/jr.hb" {
    architecture = "mips";
    mnemonic = "jr.hb";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr"];
    control = "jump";
    delay_slot_size = "either";
    encoding = "000000 00000 rs:5 0001111100 111100";
}

# Floating point operations, MD00594 5.04 §§5.5 and 7.3.

instruction "micromips/cfc1" {
    architecture = "mips";
    mnemonic = "cfc1";
    isa_mode = "micromips";
    operands = ["rt:gpr", "fs:cp1"];
    encoding = "010101 rt:5 fs:5 00 01000000 111011";
}

instruction "micromips/ctc1" {
    architecture = "mips";
    mnemonic = "ctc1";
    isa_mode = "micromips";
    operands = ["rt:gpr", "fs:cp1"];
    encoding = "010101 rt:5 fs:5 00 01100000 111011";
}

instruction "micromips/dmfc1" {
    architecture = "mips";
    mnemonic = "dmfc1";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "fs:fpr64"];
    encoding = "010101 rt:5 fs:5 00 10010000 111011";
}

instruction "micromips/dmtc1" {
    architecture = "mips";
    mnemonic = "dmtc1";
    isa_mode = "micromips";
    gp64 = true;
    operands = ["rt:gpr", "fs:fpr64"];
    encoding = "010101 rt:5 fs:5 00 10110000 111011";
}

instruction "micromips/floor.l.s" {
    architecture = "mips";
    mnemonic = "floor.l.s";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 00 00001100 111011";
}

instruction "micromips/floor.l.d" {
    architecture = "mips";
    mnemonic = "floor.l.d";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 01 00001100 111011";
}

instruction "micromips/floor.w.s" {
    architecture = "mips";
    mnemonic = "floor.w.s";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 00 00101100 111011";
}

instruction "micromips/floor.w.d" {
    architecture = "mips";
    mnemonic = "floor.w.d";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 01 00101100 111011";
}

instruction "micromips/ceil.l.s" {
    architecture = "mips";
    mnemonic = "ceil.l.s";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 00 01001100 111011";
}

instruction "micromips/ceil.l.d" {
    architecture = "mips";
    mnemonic = "ceil.l.d";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 01 01001100 111011";
}

instruction "micromips/ceil.w.s" {
    architecture = "mips";
    mnemonic = "ceil.w.s";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 00 01101100 111011";
}

instruction "micromips/ceil.w.d" {
    architecture = "mips";
    mnemonic = "ceil.w.d";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 01 01101100 111011";
}

instruction "micromips/round.l.s" {
    architecture = "mips";
    mnemonic = "round.l.s";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 00 11001100 111011";
}

instruction "micromips/round.l.d" {
    architecture = "mips";
    mnemonic = "round.l.d";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 01 11001100 111011";
}

instruction "micromips/round.w.s" {
    architecture = "mips";
    mnemonic = "round.w.s";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 00 11101100 111011";
}

instruction "micromips/round.w.d" {
    architecture = "mips";
    mnemonic = "round.w.d";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 01 11101100 111011";
}

instruction "micromips/recip.s" {
    architecture = "mips";
    mnemonic = "recip.s";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 00 01001000 111011";
}

instruction "micromips/recip.d" {
    architecture = "mips";
    mnemonic = "recip.d";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 01 01001000 111011";
}

instruction "micromips/rsqrt.s" {
    architecture = "mips";
    mnemonic = "rsqrt.s";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 00 00001000 111011";
}

instruction "micromips/rsqrt.d" {
    architecture = "mips";
    mnemonic = "rsqrt.d";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 01 00001000 111011";
}

instruction "micromips/cvt.d.s" {
    architecture = "mips";
    mnemonic = "cvt.d.s";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 0 00 1001101 111011";
}

instruction "micromips/cvt.d.w" {
    architecture = "mips";
    mnemonic = "cvt.d.w";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 0 01 1001101 111011";
}

instruction "micromips/cvt.d.l" {
    architecture = "mips";
    mnemonic = "cvt.d.l";
    isa_mode = "micromips";
    operands = ["ft:fpr64", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 0 10 1001101 111011";
}

instruction "micromips/cvt.s.d" {
    architecture = "mips";
    mnemonic = "cvt.s.d";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 0 00 1101101 111011";
}

instruction "micromips/cvt.s.w" {
    architecture = "mips";
    mnemonic = "cvt.s.w";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr"];
    encoding = "010101 ft:5 fs:5 0 01 1101101 111011";
}

instruction "micromips/cvt.s.l" {
    architecture = "mips";
    mnemonic = "cvt.s.l";
    isa_mode = "micromips";
    operands = ["ft:fpr", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 0 10 1101101 111011";
}

instruction "micromips/lwxc1" {
    architecture = "mips";
    mnemonic = "lwxc1";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr", "a:mem(gpr,index5)"];
    encoding = "010101 a.offset:5 a.base:5 ft:5 00 001001000";
}

instruction "micromips/swxc1" {
    architecture = "mips";
    mnemonic = "swxc1";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr", "a:mem(gpr,index5)"];
    encoding = "010101 a.offset:5 a.base:5 ft:5 00 010001000";
}

instruction "micromips/ldxc1" {
    architecture = "mips";
    mnemonic = "ldxc1";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "a:mem(gpr,index5)"];
    encoding = "010101 a.offset:5 a.base:5 ft:5 00 011001000";
}

instruction "micromips/sdxc1" {
    architecture = "mips";
    mnemonic = "sdxc1";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "a:mem(gpr,index5)"];
    encoding = "010101 a.offset:5 a.base:5 ft:5 00 100001000";
}

instruction "micromips/luxc1" {
    architecture = "mips";
    mnemonic = "luxc1";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "a:mem(gpr,index5)"];
    encoding = "010101 a.offset:5 a.base:5 ft:5 00 101001000";
}

instruction "micromips/suxc1" {
    architecture = "mips";
    mnemonic = "suxc1";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "a:mem(gpr,index5)"];
    encoding = "010101 a.offset:5 a.base:5 ft:5 00 110001000";
}

instruction "micromips/prefx" {
    architecture = "mips";
    mnemonic = "prefx";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:u5", "a:mem(gpr,index5)"];
    encoding = "010101 a.offset:5 a.base:5 ft:5 00 110100000";
}

instruction "micromips/madd.s" {
    architecture = "mips";
    mnemonic = "madd.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fr:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 000001";
}

instruction "micromips/madd.d" {
    architecture = "mips";
    mnemonic = "madd.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fr:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 001001";
}

instruction "micromips/madd.ps" {
    architecture = "mips";
    mnemonic = "madd.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fr:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 010001";
}

instruction "micromips/msub.s" {
    architecture = "mips";
    mnemonic = "msub.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fr:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 100001";
}

instruction "micromips/msub.d" {
    architecture = "mips";
    mnemonic = "msub.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fr:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 101001";
}

instruction "micromips/msub.ps" {
    architecture = "mips";
    mnemonic = "msub.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fr:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 110001";
}

instruction "micromips/nmadd.s" {
    architecture = "mips";
    mnemonic = "nmadd.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fr:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 000010";
}

instruction "micromips/nmadd.d" {
    architecture = "mips";
    mnemonic = "nmadd.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fr:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 001010";
}

instruction "micromips/nmadd.ps" {
    architecture = "mips";
    mnemonic = "nmadd.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fr:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 010010";
}

instruction "micromips/nmsub.s" {
    architecture = "mips";
    mnemonic = "nmsub.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fr:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 100010";
}

instruction "micromips/nmsub.d" {
    architecture = "mips";
    mnemonic = "nmsub.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fr:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 101010";
}

instruction "micromips/nmsub.ps" {
    architecture = "mips";
    mnemonic = "nmsub.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fr:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 fr:5 110010";
}

instruction "micromips/movf" {
    architecture = "mips";
    mnemonic = "movf";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "cc:fcc"];
    encoding = "010101 rt:5 rs:5 cc:3 0000101 111011";
}

instruction "micromips/movt" {
    architecture = "mips";
    mnemonic = "movt";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "cc:fcc"];
    encoding = "010101 rt:5 rs:5 cc:3 0100101 111011";
}

instruction "micromips/movf.s" {
    architecture = "mips";
    mnemonic = "movf.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr", "fs:fpr", "cc:fcc"];
    encoding = "010101 ft:5 fs:5 cc:3 00 00 000100000";
}

instruction "micromips/movt.s" {
    architecture = "mips";
    mnemonic = "movt.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr", "fs:fpr", "cc:fcc"];
    encoding = "010101 ft:5 fs:5 cc:3 00 00 001100000";
}

instruction "micromips/movn.s" {
    architecture = "mips";
    mnemonic = "movn.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "rt:gpr"];
    encoding = "010101 rt:5 fs:5 fd:5 0 00 00111000";
}

instruction "micromips/movz.s" {
    architecture = "mips";
    mnemonic = "movz.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "rt:gpr"];
    encoding = "010101 rt:5 fs:5 fd:5 0 00 01111000";
}

instruction "micromips/c.f.s" {
    architecture = "mips";
    mnemonic = "c.f.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 0000 111100";
}

instruction "micromips/c.f.s/cc" {
    architecture = "mips";
    mnemonic = "c.f.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 0000 111100";
}

instruction "micromips/c.un.s" {
    architecture = "mips";
    mnemonic = "c.un.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 0001 111100";
}

instruction "micromips/c.un.s/cc" {
    architecture = "mips";
    mnemonic = "c.un.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 0001 111100";
}

instruction "micromips/c.eq.s" {
    architecture = "mips";
    mnemonic = "c.eq.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 0010 111100";
}

instruction "micromips/c.eq.s/cc" {
    architecture = "mips";
    mnemonic = "c.eq.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 0010 111100";
}

instruction "micromips/c.ueq.s" {
    architecture = "mips";
    mnemonic = "c.ueq.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 0011 111100";
}

instruction "micromips/c.ueq.s/cc" {
    architecture = "mips";
    mnemonic = "c.ueq.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 0011 111100";
}

instruction "micromips/c.olt.s" {
    architecture = "mips";
    mnemonic = "c.olt.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 0100 111100";
}

instruction "micromips/c.olt.s/cc" {
    architecture = "mips";
    mnemonic = "c.olt.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 0100 111100";
}

instruction "micromips/c.ult.s" {
    architecture = "mips";
    mnemonic = "c.ult.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 0101 111100";
}

instruction "micromips/c.ult.s/cc" {
    architecture = "mips";
    mnemonic = "c.ult.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 0101 111100";
}

instruction "micromips/c.ole.s" {
    architecture = "mips";
    mnemonic = "c.ole.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 0110 111100";
}

instruction "micromips/c.ole.s/cc" {
    architecture = "mips";
    mnemonic = "c.ole.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 0110 111100";
}

instruction "micromips/c.ule.s" {
    architecture = "mips";
    mnemonic = "c.ule.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 0111 111100";
}

instruction "micromips/c.ule.s/cc" {
    architecture = "mips";
    mnemonic = "c.ule.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 0111 111100";
}

instruction "micromips/c.sf.s" {
    architecture = "mips";
    mnemonic = "c.sf.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 1000 111100";
}

instruction "micromips/c.sf.s/cc" {
    architecture = "mips";
    mnemonic = "c.sf.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 1000 111100";
}

instruction "micromips/c.ngle.s" {
    architecture = "mips";
    mnemonic = "c.ngle.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 1001 111100";
}

instruction "micromips/c.ngle.s/cc" {
    architecture = "mips";
    mnemonic = "c.ngle.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 1001 111100";
}

instruction "micromips/c.seq.s" {
    architecture = "mips";
    mnemonic = "c.seq.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 1010 111100";
}

instruction "micromips/c.seq.s/cc" {
    architecture = "mips";
    mnemonic = "c.seq.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 1010 111100";
}

instruction "micromips/c.ngl.s" {
    architecture = "mips";
    mnemonic = "c.ngl.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 1011 111100";
}

instruction "micromips/c.ngl.s/cc" {
    architecture = "mips";
    mnemonic = "c.ngl.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 1011 111100";
}

instruction "micromips/c.lt.s" {
    architecture = "mips";
    mnemonic = "c.lt.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 1100 111100";
}

instruction "micromips/c.lt.s/cc" {
    architecture = "mips";
    mnemonic = "c.lt.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 1100 111100";
}

instruction "micromips/c.nge.s" {
    architecture = "mips";
    mnemonic = "c.nge.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 1101 111100";
}

instruction "micromips/c.nge.s/cc" {
    architecture = "mips";
    mnemonic = "c.nge.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 1101 111100";
}

instruction "micromips/c.le.s" {
    architecture = "mips";
    mnemonic = "c.le.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 1110 111100";
}

instruction "micromips/c.le.s/cc" {
    architecture = "mips";
    mnemonic = "c.le.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 1110 111100";
}

instruction "micromips/c.ngt.s" {
    architecture = "mips";
    mnemonic = "c.ngt.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 000 0 00 1111 111100";
}

instruction "micromips/c.ngt.s/cc" {
    architecture = "mips";
    mnemonic = "c.ngt.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 cc:3 0 00 1111 111100";
}

instruction "micromips/movf.d" {
    architecture = "mips";
    mnemonic = "movf.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "fs:fpr64", "cc:fcc"];
    encoding = "010101 ft:5 fs:5 cc:3 00 01 000100000";
}

instruction "micromips/movt.d" {
    architecture = "mips";
    mnemonic = "movt.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "fs:fpr64", "cc:fcc"];
    encoding = "010101 ft:5 fs:5 cc:3 00 01 001100000";
}

instruction "micromips/movn.d" {
    architecture = "mips";
    mnemonic = "movn.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "rt:gpr"];
    encoding = "010101 rt:5 fs:5 fd:5 0 01 00111000";
}

instruction "micromips/movz.d" {
    architecture = "mips";
    mnemonic = "movz.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "rt:gpr"];
    encoding = "010101 rt:5 fs:5 fd:5 0 01 01111000";
}

instruction "micromips/c.f.d" {
    architecture = "mips";
    mnemonic = "c.f.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 0000 111100";
}

instruction "micromips/c.f.d/cc" {
    architecture = "mips";
    mnemonic = "c.f.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 0000 111100";
}

instruction "micromips/c.un.d" {
    architecture = "mips";
    mnemonic = "c.un.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 0001 111100";
}

instruction "micromips/c.un.d/cc" {
    architecture = "mips";
    mnemonic = "c.un.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 0001 111100";
}

instruction "micromips/c.eq.d" {
    architecture = "mips";
    mnemonic = "c.eq.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 0010 111100";
}

instruction "micromips/c.eq.d/cc" {
    architecture = "mips";
    mnemonic = "c.eq.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 0010 111100";
}

instruction "micromips/c.ueq.d" {
    architecture = "mips";
    mnemonic = "c.ueq.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 0011 111100";
}

instruction "micromips/c.ueq.d/cc" {
    architecture = "mips";
    mnemonic = "c.ueq.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 0011 111100";
}

instruction "micromips/c.olt.d" {
    architecture = "mips";
    mnemonic = "c.olt.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 0100 111100";
}

instruction "micromips/c.olt.d/cc" {
    architecture = "mips";
    mnemonic = "c.olt.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 0100 111100";
}

instruction "micromips/c.ult.d" {
    architecture = "mips";
    mnemonic = "c.ult.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 0101 111100";
}

instruction "micromips/c.ult.d/cc" {
    architecture = "mips";
    mnemonic = "c.ult.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 0101 111100";
}

instruction "micromips/c.ole.d" {
    architecture = "mips";
    mnemonic = "c.ole.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 0110 111100";
}

instruction "micromips/c.ole.d/cc" {
    architecture = "mips";
    mnemonic = "c.ole.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 0110 111100";
}

instruction "micromips/c.ule.d" {
    architecture = "mips";
    mnemonic = "c.ule.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 0111 111100";
}

instruction "micromips/c.ule.d/cc" {
    architecture = "mips";
    mnemonic = "c.ule.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 0111 111100";
}

instruction "micromips/c.sf.d" {
    architecture = "mips";
    mnemonic = "c.sf.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 1000 111100";
}

instruction "micromips/c.sf.d/cc" {
    architecture = "mips";
    mnemonic = "c.sf.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 1000 111100";
}

instruction "micromips/c.ngle.d" {
    architecture = "mips";
    mnemonic = "c.ngle.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 1001 111100";
}

instruction "micromips/c.ngle.d/cc" {
    architecture = "mips";
    mnemonic = "c.ngle.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 1001 111100";
}

instruction "micromips/c.seq.d" {
    architecture = "mips";
    mnemonic = "c.seq.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 1010 111100";
}

instruction "micromips/c.seq.d/cc" {
    architecture = "mips";
    mnemonic = "c.seq.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 1010 111100";
}

instruction "micromips/c.ngl.d" {
    architecture = "mips";
    mnemonic = "c.ngl.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 1011 111100";
}

instruction "micromips/c.ngl.d/cc" {
    architecture = "mips";
    mnemonic = "c.ngl.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 1011 111100";
}

instruction "micromips/c.lt.d" {
    architecture = "mips";
    mnemonic = "c.lt.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 1100 111100";
}

instruction "micromips/c.lt.d/cc" {
    architecture = "mips";
    mnemonic = "c.lt.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 1100 111100";
}

instruction "micromips/c.nge.d" {
    architecture = "mips";
    mnemonic = "c.nge.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 1101 111100";
}

instruction "micromips/c.nge.d/cc" {
    architecture = "mips";
    mnemonic = "c.nge.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 1101 111100";
}

instruction "micromips/c.le.d" {
    architecture = "mips";
    mnemonic = "c.le.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 1110 111100";
}

instruction "micromips/c.le.d/cc" {
    architecture = "mips";
    mnemonic = "c.le.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 1110 111100";
}

instruction "micromips/c.ngt.d" {
    architecture = "mips";
    mnemonic = "c.ngt.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 01 1111 111100";
}

instruction "micromips/c.ngt.d/cc" {
    architecture = "mips";
    mnemonic = "c.ngt.d";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 01 1111 111100";
}

instruction "micromips/movf.ps" {
    architecture = "mips";
    mnemonic = "movf.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "fs:fpr64", "cc:fcc"];
    encoding = "010101 ft:5 fs:5 cc:3 00 10 000100000";
}

instruction "micromips/movt.ps" {
    architecture = "mips";
    mnemonic = "movt.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "fs:fpr64", "cc:fcc"];
    encoding = "010101 ft:5 fs:5 cc:3 00 10 001100000";
}

instruction "micromips/movn.ps" {
    architecture = "mips";
    mnemonic = "movn.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "rt:gpr"];
    encoding = "010101 rt:5 fs:5 fd:5 0 10 00111000";
}

instruction "micromips/movz.ps" {
    architecture = "mips";
    mnemonic = "movz.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "rt:gpr"];
    encoding = "010101 rt:5 fs:5 fd:5 0 10 01111000";
}

instruction "micromips/c.f.ps" {
    architecture = "mips";
    mnemonic = "c.f.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 0000 111100";
}

instruction "micromips/c.f.ps/cc" {
    architecture = "mips";
    mnemonic = "c.f.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 0000 111100";
}

instruction "micromips/c.un.ps" {
    architecture = "mips";
    mnemonic = "c.un.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 0001 111100";
}

instruction "micromips/c.un.ps/cc" {
    architecture = "mips";
    mnemonic = "c.un.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 0001 111100";
}

instruction "micromips/c.eq.ps" {
    architecture = "mips";
    mnemonic = "c.eq.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 0010 111100";
}

instruction "micromips/c.eq.ps/cc" {
    architecture = "mips";
    mnemonic = "c.eq.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 0010 111100";
}

instruction "micromips/c.ueq.ps" {
    architecture = "mips";
    mnemonic = "c.ueq.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 0011 111100";
}

instruction "micromips/c.ueq.ps/cc" {
    architecture = "mips";
    mnemonic = "c.ueq.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 0011 111100";
}

instruction "micromips/c.olt.ps" {
    architecture = "mips";
    mnemonic = "c.olt.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 0100 111100";
}

instruction "micromips/c.olt.ps/cc" {
    architecture = "mips";
    mnemonic = "c.olt.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 0100 111100";
}

instruction "micromips/c.ult.ps" {
    architecture = "mips";
    mnemonic = "c.ult.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 0101 111100";
}

instruction "micromips/c.ult.ps/cc" {
    architecture = "mips";
    mnemonic = "c.ult.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 0101 111100";
}

instruction "micromips/c.ole.ps" {
    architecture = "mips";
    mnemonic = "c.ole.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 0110 111100";
}

instruction "micromips/c.ole.ps/cc" {
    architecture = "mips";
    mnemonic = "c.ole.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 0110 111100";
}

instruction "micromips/c.ule.ps" {
    architecture = "mips";
    mnemonic = "c.ule.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 0111 111100";
}

instruction "micromips/c.ule.ps/cc" {
    architecture = "mips";
    mnemonic = "c.ule.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 0111 111100";
}

instruction "micromips/c.sf.ps" {
    architecture = "mips";
    mnemonic = "c.sf.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 1000 111100";
}

instruction "micromips/c.sf.ps/cc" {
    architecture = "mips";
    mnemonic = "c.sf.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 1000 111100";
}

instruction "micromips/c.ngle.ps" {
    architecture = "mips";
    mnemonic = "c.ngle.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 1001 111100";
}

instruction "micromips/c.ngle.ps/cc" {
    architecture = "mips";
    mnemonic = "c.ngle.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 1001 111100";
}

instruction "micromips/c.seq.ps" {
    architecture = "mips";
    mnemonic = "c.seq.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 1010 111100";
}

instruction "micromips/c.seq.ps/cc" {
    architecture = "mips";
    mnemonic = "c.seq.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 1010 111100";
}

instruction "micromips/c.ngl.ps" {
    architecture = "mips";
    mnemonic = "c.ngl.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 1011 111100";
}

instruction "micromips/c.ngl.ps/cc" {
    architecture = "mips";
    mnemonic = "c.ngl.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 1011 111100";
}

instruction "micromips/c.lt.ps" {
    architecture = "mips";
    mnemonic = "c.lt.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 1100 111100";
}

instruction "micromips/c.lt.ps/cc" {
    architecture = "mips";
    mnemonic = "c.lt.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 1100 111100";
}

instruction "micromips/c.nge.ps" {
    architecture = "mips";
    mnemonic = "c.nge.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 1101 111100";
}

instruction "micromips/c.nge.ps/cc" {
    architecture = "mips";
    mnemonic = "c.nge.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 1101 111100";
}

instruction "micromips/c.le.ps" {
    architecture = "mips";
    mnemonic = "c.le.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 1110 111100";
}

instruction "micromips/c.le.ps/cc" {
    architecture = "mips";
    mnemonic = "c.le.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 1110 111100";
}

instruction "micromips/c.ngt.ps" {
    architecture = "mips";
    mnemonic = "c.ngt.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 000 0 10 1111 111100";
}

instruction "micromips/c.ngt.ps/cc" {
    architecture = "mips";
    mnemonic = "c.ngt.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["cc:fcc", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 cc:3 0 10 1111 111100";
}

instruction "micromips/add.ps" {
    architecture = "mips";
    mnemonic = "add.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01000110000";
}

instruction "micromips/sub.ps" {
    architecture = "mips";
    mnemonic = "sub.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01001110000";
}

instruction "micromips/mul.ps" {
    architecture = "mips";
    mnemonic = "mul.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01010110000";
}

instruction "micromips/pll.ps" {
    architecture = "mips";
    mnemonic = "pll.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00010000000";
}

instruction "micromips/plu.ps" {
    architecture = "mips";
    mnemonic = "plu.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00011000000";
}

instruction "micromips/pul.ps" {
    architecture = "mips";
    mnemonic = "pul.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00100000000";
}

instruction "micromips/puu.ps" {
    architecture = "mips";
    mnemonic = "puu.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00101000000";
}

instruction "micromips/abs.ps" {
    architecture = "mips";
    mnemonic = "abs.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 0 10 0001101 111011";
}

instruction "micromips/mov.ps" {
    architecture = "mips";
    mnemonic = "mov.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 0 10 0000001 111011";
}

instruction "micromips/neg.ps" {
    architecture = "mips";
    mnemonic = "neg.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr64", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 0 10 0101101 111011";
}

instruction "micromips/cvt.s.pl" {
    architecture = "mips";
    mnemonic = "cvt.s.pl";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 00 10000100 111011";
}

instruction "micromips/cvt.s.pu" {
    architecture = "mips";
    mnemonic = "cvt.s.pu";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["ft:fpr", "fs:fpr64"];
    encoding = "010101 ft:5 fs:5 00 10100100 111011";
}

instruction "micromips/cvt.ps.s" {
    architecture = "mips";
    mnemonic = "cvt.ps.s";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00110000000";
}

instruction "micromips/alnv.ps" {
    architecture = "mips";
    mnemonic = "alnv.ps";
    isa_mode = "micromips";
    excludes = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64", "rs:gpr"];
    encoding = "010101 ft:5 fs:5 fd:5 rs:5 011001";
}

# MD00582 6.04 chapter 5 and MD00594 6.05 chapter 5.

instruction "micromips-r6/mul" {
    architecture = "mips";
    mnemonic = "mul";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00000011000";
}

instruction "micromips-r6/muh" {
    architecture = "mips";
    mnemonic = "muh";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00001011000";
}

instruction "micromips-r6/mulu" {
    architecture = "mips";
    mnemonic = "mulu";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00010011000";
}

instruction "micromips-r6/muhu" {
    architecture = "mips";
    mnemonic = "muhu";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00011011000";
}

instruction "micromips-r6/div" {
    architecture = "mips";
    mnemonic = "div";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00100011000";
}

instruction "micromips-r6/mod" {
    architecture = "mips";
    mnemonic = "mod";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00101011000";
}

instruction "micromips-r6/divu" {
    architecture = "mips";
    mnemonic = "divu";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00110011000";
}

instruction "micromips-r6/modu" {
    architecture = "mips";
    mnemonic = "modu";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00111011000";
}

instruction "micromips-r6/dmul" {
    architecture = "mips";
    mnemonic = "dmul";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00000011000";
}

instruction "micromips-r6/dmuh" {
    architecture = "mips";
    mnemonic = "dmuh";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00001011000";
}

instruction "micromips-r6/dmulu" {
    architecture = "mips";
    mnemonic = "dmulu";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00010011000";
}

instruction "micromips-r6/dmuhu" {
    architecture = "mips";
    mnemonic = "dmuhu";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00011011000";
}

instruction "micromips-r6/ddiv" {
    architecture = "mips";
    mnemonic = "ddiv";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00100011000";
}

instruction "micromips-r6/dmod" {
    architecture = "mips";
    mnemonic = "dmod";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00101011000";
}

instruction "micromips-r6/ddivu" {
    architecture = "mips";
    mnemonic = "ddivu";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00110011000";
}

instruction "micromips-r6/dmodu" {
    architecture = "mips";
    mnemonic = "dmodu";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00111011000";
}

instruction "micromips-r6/align" {
    architecture = "mips";
    mnemonic = "align";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr", "sa:u2"];
    encoding = "000000 rt:5 rs:5 rd:5 sa:2 000011111";
}

instruction "micromips-r6/dalign" {
    architecture = "mips";
    mnemonic = "dalign";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr", "sa:u3"];
    encoding = "010110 rt:5 rs:5 rd:5 sa:3 00011100";
}

instruction "micromips-r6/lsa" {
    architecture = "mips";
    mnemonic = "lsa";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr", "sa:onebased2"];
    encoding = "000000 rt:5 rs:5 rd:5 sa:2 000001111";
}

instruction "micromips-r6/dlsa" {
    architecture = "mips";
    mnemonic = "dlsa";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr", "sa:onebased2"];
    encoding = "010110 rt:5 rs:5 rd:5 sa:2 100000100";
}

instruction "micromips-r6/bitswap" {
    architecture = "mips";
    mnemonic = "bitswap";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rs:5 rd:5 0000101100 111100";
}

instruction "micromips-r6/dbitswap" {
    architecture = "mips";
    mnemonic = "dbitswap";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "010110 rs:5 rd:5 0000101100 111100";
}

instruction "micromips-r6/clo" {
    architecture = "mips";
    mnemonic = "clo";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rd:5 rs:5 0100101100 111100";
}

instruction "micromips-r6/clz" {
    architecture = "mips";
    mnemonic = "clz";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rd:5 rs:5 0101101100 111100";
}

instruction "micromips-r6/dclo" {
    architecture = "mips";
    mnemonic = "dclo";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "010110 rd:5 rs:5 0100101100 111100";
}

instruction "micromips-r6/dclz" {
    architecture = "mips";
    mnemonic = "dclz";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "010110 rd:5 rs:5 0101101100 111100";
}

instruction "micromips-r6/wsbh" {
    architecture = "mips";
    mnemonic = "wsbh";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr"];
    encoding = "000000 rd:5 rs:5 0111101100 111100";
}

instruction "micromips-r6/dahi" {
    architecture = "mips";
    mnemonic = "dahi";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rs:gpr", "imm:s16"];
    encoding = "010000 10001 rs:5 imm:16";
}

instruction "micromips-r6/dahi/explicit" {
    architecture = "mips";
    mnemonic = "dahi";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rs:gpr", "dup:tied_gpr", "imm:s16"];
    constraints = ["rs-dup == 0"];
    encoding = "010000 10001 rs:5 imm:16";
}

instruction "micromips-r6/dati" {
    architecture = "mips";
    mnemonic = "dati";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rs:gpr", "imm:s16"];
    encoding = "010000 10000 rs:5 imm:16";
}

instruction "micromips-r6/dati/explicit" {
    architecture = "mips";
    mnemonic = "dati";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rs:gpr", "dup:tied_gpr", "imm:s16"];
    constraints = ["rs-dup == 0"];
    encoding = "010000 10000 rs:5 imm:16";
}

instruction "micromips-r6/daui" {
    architecture = "mips";
    mnemonic = "daui";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "imm:s16"];
    encoding = "111100 rt:5 rs:5 imm:16";
}

instruction "micromips-r6/daddiu" {
    architecture = "mips";
    mnemonic = "daddiu";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "imm:s16"];
    encoding = "010111 rt:5 rs:5 imm:16";
}

instruction "micromips-r6/ld" {
    architecture = "mips";
    mnemonic = "ld";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s16)"];
    encoding = "110111 rt:5 a.base:5 a.offset:16";
}

instruction "micromips-r6/sd" {
    architecture = "mips";
    mnemonic = "sd";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s16)"];
    encoding = "110110 rt:5 a.base:5 a.offset:16";
}

instruction "micromips-r6/lwp" {
    architecture = "mips";
    mnemonic = "lwp";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "001000 rt:5 a.base:5 0001 a.offset:12";
}

instruction "micromips-r6/swp" {
    architecture = "mips";
    mnemonic = "swp";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "001000 rt:5 a.base:5 1001 a.offset:12";
}

instruction "micromips-r6/ll" {
    architecture = "mips";
    mnemonic = "ll";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    encoding = "011000 rt:5 a.base:5 0011 000 a.offset:9";
}

instruction "micromips-r6/sc" {
    architecture = "mips";
    mnemonic = "sc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    encoding = "011000 rt:5 a.base:5 1011 000 a.offset:9";
}

instruction "micromips-r6/lwu" {
    architecture = "mips";
    mnemonic = "lwu";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 1110 a.offset:12";
}

instruction "micromips-r6/lld" {
    architecture = "mips";
    mnemonic = "lld";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s12)"];
    encoding = "011000 rt:5 a.base:5 0111 a.offset:12";
}

instruction "micromips-r6/scd" {
    architecture = "mips";
    mnemonic = "scd";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    encoding = "011000 rt:5 a.base:5 1111 000 a.offset:9";
}

instruction "micromips-r6/lldp" {
    architecture = "mips";
    mnemonic = "lldp";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "rd:gpr", "a:mem(gpr,u0)"];
    encoding = "011000 rt:5 a.base:5 0101 000 rd:5 0000";
}

instruction "micromips-r6/scdp" {
    architecture = "mips";
    mnemonic = "scdp";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "rd:gpr", "a:mem(gpr,u0)"];
    encoding = "011000 rt:5 a.base:5 1101 000 rd:5 0000";
}

instruction "micromips-r6/dadd" {
    architecture = "mips";
    mnemonic = "dadd";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00 100 010000";
}

instruction "micromips-r6/daddu" {
    architecture = "mips";
    mnemonic = "daddu";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00 101 010000";
}

instruction "micromips-r6/dsub" {
    architecture = "mips";
    mnemonic = "dsub";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00 110 010000";
}

instruction "micromips-r6/dsubu" {
    architecture = "mips";
    mnemonic = "dsubu";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "010110 rt:5 rs:5 rd:5 00 111 010000";
}

instruction "micromips-r6/dsll" {
    architecture = "mips";
    mnemonic = "dsll";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "010110 rt:5 rs:5 sa:5 00 000 000000";
}

instruction "micromips-r6/dsrl" {
    architecture = "mips";
    mnemonic = "dsrl";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "010110 rt:5 rs:5 sa:5 00 001 000000";
}

instruction "micromips-r6/dsra" {
    architecture = "mips";
    mnemonic = "dsra";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "010110 rt:5 rs:5 sa:5 00 010 000000";
}

instruction "micromips-r6/drotr" {
    architecture = "mips";
    mnemonic = "drotr";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "010110 rt:5 rs:5 sa:5 00 011 000000";
}

instruction "micromips-r6/pref" {
    architecture = "mips";
    mnemonic = "pref";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["hint:u5", "a:mem(gpr,s12)"];
    encoding = "011000 hint:5 a.base:5 0010 a.offset:12";
}

instruction "micromips-r6/cache" {
    architecture = "mips";
    mnemonic = "cache";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["hint:u5", "a:mem(gpr,s12)"];
    encoding = "001000 hint:5 a.base:5 0110 a.offset:12";
}

instruction "micromips-r6/rdhwr" {
    architecture = "mips";
    mnemonic = "rdhwr";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:cp0", "sel:u3"];
    encoding = "000000 rt:5 rs:5 00 sel:3 0 0111000000";
}

instruction "micromips-r6/rdhwr/no-sel" {
    architecture = "mips";
    mnemonic = "rdhwr";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:cp0"];
    encoding = "000000 rt:5 rs:5 000000 0111000000";
}

instruction "micromips-r6/dvp" {
    architecture = "mips";
    mnemonic = "dvp";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr"];
    privileged = true;
    encoding = "000000 rt:5 00000 0001100101 111100";
}

instruction "micromips-r6/evp" {
    architecture = "mips";
    mnemonic = "evp";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr"];
    privileged = true;
    encoding = "000000 rt:5 00000 0011100101 111100";
}

# Release 6 POOL16C rearrangements, MD00594 6.05 §5.4.

instruction "micromips-r6/not/short" {
    architecture = "mips";
    mnemonic = "not";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:compact", "rs:compact"];
    encoding = "010001 rt:3 rs:3 0000";
}

instruction "micromips-r6/xor/short" {
    architecture = "mips";
    mnemonic = "xor";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:compact", "rs:compact"];
    encoding = "010001 rt:3 rs:3 1000";
}

instruction "micromips-r6/and/short" {
    architecture = "mips";
    mnemonic = "and";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:compact", "rs:compact"];
    encoding = "010001 rt:3 rs:3 0001";
}

instruction "micromips-r6/or/short" {
    architecture = "mips";
    mnemonic = "or";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:compact", "rs:compact"];
    encoding = "010001 rt:3 rs:3 1001";
}

instruction "micromips-r6/lwm/short" {
    architecture = "mips";
    mnemonic = "lwm";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:reglist2", "a:mem(sp,u4x4)"];
    encoding = "010001 rt:2 a.offset:4 0010";
}

instruction "micromips-r6/swm/short" {
    architecture = "mips";
    mnemonic = "swm";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:reglist2", "a:mem(sp,u4x4)"];
    encoding = "010001 rt:2 a.offset:4 1010";
}

instruction "micromips-r6/movep" {
    architecture = "mips";
    mnemonic = "movep";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:pair_first", "re:pair_second", "rs:move_source", "rt:move_source"];
    encoding = "010001 rd:3 rt:3 rs[2] 1 rs[1:0]";
}

instruction "micromips-r6/break16" {
    architecture = "mips";
    mnemonic = "break16";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["code:u4"];
    encoding = "010001 code:4 011011";
}

instruction "micromips-r6/break16/zero" {
    architecture = "mips";
    mnemonic = "break16";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    encoding = "010001 0000 011011";
}

instruction "micromips-r6/sdbbp16" {
    architecture = "mips";
    mnemonic = "sdbbp16";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["code:u4"];
    encoding = "010001 code:4 111011";
}

instruction "micromips-r6/sdbbp16/zero" {
    architecture = "mips";
    mnemonic = "sdbbp16";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    encoding = "010001 0000 111011";
}

instruction "micromips-r6/seleqz" {
    architecture = "mips";
    mnemonic = "seleqz";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00101000000";
}

instruction "micromips-r6/selnez" {
    architecture = "mips";
    mnemonic = "selnez";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00110000000";
}

instruction "micromips-r6/crc32b" {
    architecture = "mips";
    mnemonic = "crc32b";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "input:tied_gpr"];
    constraints = ["rt-input == 0"];
    encoding = "000000 rt:5 rs:5 00 0000 0000110000";
}

instruction "micromips-r6/crc32h" {
    architecture = "mips";
    mnemonic = "crc32h";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "input:tied_gpr"];
    constraints = ["rt-input == 0"];
    encoding = "000000 rt:5 rs:5 01 0000 0000110000";
}

instruction "micromips-r6/crc32w" {
    architecture = "mips";
    mnemonic = "crc32w";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "input:tied_gpr"];
    constraints = ["rt-input == 0"];
    encoding = "000000 rt:5 rs:5 10 0000 0000110000";
}

instruction "micromips-r6/crc32d" {
    architecture = "mips";
    mnemonic = "crc32d";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "input:tied_gpr"];
    constraints = ["rt-input == 0"];
    encoding = "000000 rt:5 rs:5 11 0000 0000110000";
}

instruction "micromips-r6/crc32cb" {
    architecture = "mips";
    mnemonic = "crc32cb";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "input:tied_gpr"];
    constraints = ["rt-input == 0"];
    encoding = "000000 rt:5 rs:5 00 0000 0000111000";
}

instruction "micromips-r6/crc32ch" {
    architecture = "mips";
    mnemonic = "crc32ch";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "input:tied_gpr"];
    constraints = ["rt-input == 0"];
    encoding = "000000 rt:5 rs:5 01 0000 0000111000";
}

instruction "micromips-r6/crc32cw" {
    architecture = "mips";
    mnemonic = "crc32cw";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "input:tied_gpr"];
    constraints = ["rt-input == 0"];
    encoding = "000000 rt:5 rs:5 10 0000 0000111000";
}

instruction "micromips-r6/crc32cd" {
    architecture = "mips";
    mnemonic = "crc32cd";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:gpr", "rs:gpr", "input:tied_gpr"];
    constraints = ["rt-input == 0"];
    encoding = "000000 rt:5 rs:5 11 0000 0000111000";
}

instruction "micromips-r6/sigrie" {
    architecture = "mips";
    mnemonic = "sigrie";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["code:u16"];
    control = "trap";
    encoding = "000000 0000 code:16 111111";
}

instruction "micromips-r6/llwp" {
    architecture = "mips";
    mnemonic = "llwp";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rd:gpr", "a:mem(gpr,u0)"];
    encoding = "011000 rt:5 a.base:5 0001 000 rd:5 0000";
}

instruction "micromips-r6/scwp" {
    architecture = "mips";
    mnemonic = "scwp";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rd:gpr", "a:mem(gpr,u0)"];
    encoding = "011000 rt:5 a.base:5 1001 000 rd:5 0000";
}

instruction "micromips-r6/llwpe" {
    architecture = "mips";
    mnemonic = "llwpe";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rd:gpr", "a:mem(gpr,u0)"];
    encoding = "011000 rt:5 a.base:5 0110 010 rd:5 0000";
}

instruction "micromips-r6/scwpe" {
    architecture = "mips";
    mnemonic = "scwpe";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "rd:gpr", "a:mem(gpr,u0)"];
    encoding = "011000 rt:5 a.base:5 1010 000 rd:5 0000";
}

instruction "micromips-r6/tlbinv/word" {
    architecture = "mips";
    mnemonic = "tlbinv";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    privileged = true;
    encoding = "000000 0000000000 0100001101 111100";
}

instruction "micromips-r6/tlbinvf/word" {
    architecture = "mips";
    mnemonic = "tlbinvf";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    privileged = true;
    encoding = "000000 0000000000 0101001101 111100";
}

instruction "micromips-r6/eretnc/word" {
    architecture = "mips";
    mnemonic = "eretnc";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    privileged = true;
    encoding = "000000 0000000001 1111001101 111100";
}

instruction "micromips-r6/sdbbp/word" {
    architecture = "mips";
    mnemonic = "sdbbp";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    encoding = "000000 0000000000 1101101101 111100";
}

instruction "micromips-r6/sdbbp/code" {
    architecture = "mips";
    mnemonic = "sdbbp";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["code:u10"];
    encoding = "000000 code:10 1101101101 111100";
}

instruction "micromips-r6/ginvi" {
    architecture = "mips";
    mnemonic = "ginvi";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr"];
    privileged = true;
    encoding = "000000 00000 rs:5 011 00 00101 111100";
}

instruction "micromips-r6/ginvt" {
    architecture = "mips";
    mnemonic = "ginvt";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rs:gpr", "type:u2"];
    privileged = true;
    encoding = "000000 00000 rs:5 011 10 type:2 101 111100";
}

instruction "micromips-r6/synci" {
    architecture = "mips";
    mnemonic = "synci";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["a:mem(gpr,s16)"];
    encoding = "010000 01100 a.base:5 a.offset:16";
}

instruction "micromips-r6/lbe" {
    architecture = "mips";
    mnemonic = "lbe";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 100 a.offset:9";
}

instruction "micromips-r6/lbue" {
    architecture = "mips";
    mnemonic = "lbue";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 000 a.offset:9";
}

instruction "micromips-r6/lhe" {
    architecture = "mips";
    mnemonic = "lhe";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 101 a.offset:9";
}

instruction "micromips-r6/lhue" {
    architecture = "mips";
    mnemonic = "lhue";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 001 a.offset:9";
}

instruction "micromips-r6/lwe" {
    architecture = "mips";
    mnemonic = "lwe";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 111 a.offset:9";
}

instruction "micromips-r6/lle" {
    architecture = "mips";
    mnemonic = "lle";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 0110 110 a.offset:9";
}

instruction "micromips-r6/sbe" {
    architecture = "mips";
    mnemonic = "sbe";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 100 a.offset:9";
}

instruction "micromips-r6/she" {
    architecture = "mips";
    mnemonic = "she";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 101 a.offset:9";
}

instruction "micromips-r6/swe" {
    architecture = "mips";
    mnemonic = "swe";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 111 a.offset:9";
}

instruction "micromips-r6/sce" {
    architecture = "mips";
    mnemonic = "sce";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:gpr", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 110 a.offset:9";
}

instruction "micromips-r6/prefe" {
    architecture = "mips";
    mnemonic = "prefe";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:u5", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 010 a.offset:9";
}

instruction "micromips-r6/cachee" {
    architecture = "mips";
    mnemonic = "cachee";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:u5", "a:mem(gpr,s9)"];
    privileged = true;
    encoding = "011000 rt:5 a.base:5 1010 011 a.offset:9";
}

instruction "micromips-r6/lwc2" {
    architecture = "mips";
    mnemonic = "lwc2";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:cp2", "a:mem(gpr,s11)"];
    encoding = "001000 rt:5 a.base:5 0000 0 a.offset:11";
}

instruction "micromips-r6/swc2" {
    architecture = "mips";
    mnemonic = "swc2";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["rt:cp2", "a:mem(gpr,s11)"];
    encoding = "001000 rt:5 a.base:5 1000 0 a.offset:11";
}

instruction "micromips-r6/ldc2" {
    architecture = "mips";
    mnemonic = "ldc2";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:cp2", "a:mem(gpr,s11)"];
    encoding = "001000 rt:5 a.base:5 0010 0 a.offset:11";
}

instruction "micromips-r6/sdc2" {
    architecture = "mips";
    mnemonic = "sdc2";
    isa_mode = "micromips";
    gp64 = true;
    features = ["mips64r6"];
    operands = ["rt:cp2", "a:mem(gpr,s11)"];
    encoding = "001000 rt:5 a.base:5 1010 0 a.offset:11";
}

instruction "micromips-r6/class.s" {
    architecture = "mips";
    mnemonic = "class.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr"];
    encoding = "010101 fs:5 fd:5 00000 00 001100000";
}

instruction "micromips-r6/rint.s" {
    architecture = "mips";
    mnemonic = "rint.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr"];
    encoding = "010101 fs:5 fd:5 00000 00 000100000";
}

instruction "micromips-r6/sel.s" {
    architecture = "mips";
    mnemonic = "sel.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00 010111000";
}

instruction "micromips-r6/seleqz.s" {
    architecture = "mips";
    mnemonic = "seleqz.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00 000111000";
}

instruction "micromips-r6/selnez.s" {
    architecture = "mips";
    mnemonic = "selnez.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00 001111000";
}

instruction "micromips-r6/maddf.s" {
    architecture = "mips";
    mnemonic = "maddf.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00 110111000";
}

instruction "micromips-r6/msubf.s" {
    architecture = "mips";
    mnemonic = "msubf.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00 111111000";
}

instruction "micromips-r6/max.s" {
    architecture = "mips";
    mnemonic = "max.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00 000001011";
}

instruction "micromips-r6/maxa.s" {
    architecture = "mips";
    mnemonic = "maxa.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00 000101011";
}

instruction "micromips-r6/min.s" {
    architecture = "mips";
    mnemonic = "min.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00 000000011";
}

instruction "micromips-r6/mina.s" {
    architecture = "mips";
    mnemonic = "mina.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00 000100011";
}

instruction "micromips-r6/cmp.af.s" {
    architecture = "mips";
    mnemonic = "cmp.af.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00000 000101";
}

instruction "micromips-r6/cmp.un.s" {
    architecture = "mips";
    mnemonic = "cmp.un.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00001 000101";
}

instruction "micromips-r6/cmp.eq.s" {
    architecture = "mips";
    mnemonic = "cmp.eq.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00010 000101";
}

instruction "micromips-r6/cmp.ueq.s" {
    architecture = "mips";
    mnemonic = "cmp.ueq.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00011 000101";
}

instruction "micromips-r6/cmp.lt.s" {
    architecture = "mips";
    mnemonic = "cmp.lt.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00100 000101";
}

instruction "micromips-r6/cmp.ult.s" {
    architecture = "mips";
    mnemonic = "cmp.ult.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00101 000101";
}

instruction "micromips-r6/cmp.le.s" {
    architecture = "mips";
    mnemonic = "cmp.le.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00110 000101";
}

instruction "micromips-r6/cmp.ule.s" {
    architecture = "mips";
    mnemonic = "cmp.ule.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 00111 000101";
}

instruction "micromips-r6/cmp.saf.s" {
    architecture = "mips";
    mnemonic = "cmp.saf.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 01000 000101";
}

instruction "micromips-r6/cmp.sun.s" {
    architecture = "mips";
    mnemonic = "cmp.sun.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 01001 000101";
}

instruction "micromips-r6/cmp.seq.s" {
    architecture = "mips";
    mnemonic = "cmp.seq.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 01010 000101";
}

instruction "micromips-r6/cmp.sueq.s" {
    architecture = "mips";
    mnemonic = "cmp.sueq.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 01011 000101";
}

instruction "micromips-r6/cmp.slt.s" {
    architecture = "mips";
    mnemonic = "cmp.slt.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 01100 000101";
}

instruction "micromips-r6/cmp.sult.s" {
    architecture = "mips";
    mnemonic = "cmp.sult.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 01101 000101";
}

instruction "micromips-r6/cmp.sle.s" {
    architecture = "mips";
    mnemonic = "cmp.sle.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 01110 000101";
}

instruction "micromips-r6/cmp.sule.s" {
    architecture = "mips";
    mnemonic = "cmp.sule.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 01111 000101";
}

instruction "micromips-r6/cmp.or.s" {
    architecture = "mips";
    mnemonic = "cmp.or.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 10001 000101";
}

instruction "micromips-r6/cmp.une.s" {
    architecture = "mips";
    mnemonic = "cmp.une.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 10010 000101";
}

instruction "micromips-r6/cmp.ne.s" {
    architecture = "mips";
    mnemonic = "cmp.ne.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 10011 000101";
}

instruction "micromips-r6/cmp.sor.s" {
    architecture = "mips";
    mnemonic = "cmp.sor.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 11001 000101";
}

instruction "micromips-r6/cmp.sune.s" {
    architecture = "mips";
    mnemonic = "cmp.sune.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 11010 000101";
}

instruction "micromips-r6/cmp.sne.s" {
    architecture = "mips";
    mnemonic = "cmp.sne.s";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr", "fs:fpr", "ft:fpr"];
    encoding = "010101 ft:5 fs:5 fd:5 11011 000101";
}

instruction "micromips-r6/class.d" {
    architecture = "mips";
    mnemonic = "class.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010101 fs:5 fd:5 00000 01 001100000";
}

instruction "micromips-r6/rint.d" {
    architecture = "mips";
    mnemonic = "rint.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64"];
    encoding = "010101 fs:5 fd:5 00000 01 000100000";
}

instruction "micromips-r6/sel.d" {
    architecture = "mips";
    mnemonic = "sel.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01 010111000";
}

instruction "micromips-r6/seleqz.d" {
    architecture = "mips";
    mnemonic = "seleqz.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01 000111000";
}

instruction "micromips-r6/selnez.d" {
    architecture = "mips";
    mnemonic = "selnez.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01 001111000";
}

instruction "micromips-r6/maddf.d" {
    architecture = "mips";
    mnemonic = "maddf.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01 110111000";
}

instruction "micromips-r6/msubf.d" {
    architecture = "mips";
    mnemonic = "msubf.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01 111111000";
}

instruction "micromips-r6/max.d" {
    architecture = "mips";
    mnemonic = "max.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01 000001011";
}

instruction "micromips-r6/maxa.d" {
    architecture = "mips";
    mnemonic = "maxa.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01 000101011";
}

instruction "micromips-r6/min.d" {
    architecture = "mips";
    mnemonic = "min.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01 000000011";
}

instruction "micromips-r6/mina.d" {
    architecture = "mips";
    mnemonic = "mina.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01 000100011";
}

instruction "micromips-r6/cmp.af.d" {
    architecture = "mips";
    mnemonic = "cmp.af.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00000 010101";
}

instruction "micromips-r6/cmp.un.d" {
    architecture = "mips";
    mnemonic = "cmp.un.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00001 010101";
}

instruction "micromips-r6/cmp.eq.d" {
    architecture = "mips";
    mnemonic = "cmp.eq.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00010 010101";
}

instruction "micromips-r6/cmp.ueq.d" {
    architecture = "mips";
    mnemonic = "cmp.ueq.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00011 010101";
}

instruction "micromips-r6/cmp.lt.d" {
    architecture = "mips";
    mnemonic = "cmp.lt.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00100 010101";
}

instruction "micromips-r6/cmp.ult.d" {
    architecture = "mips";
    mnemonic = "cmp.ult.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00101 010101";
}

instruction "micromips-r6/cmp.le.d" {
    architecture = "mips";
    mnemonic = "cmp.le.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00110 010101";
}

instruction "micromips-r6/cmp.ule.d" {
    architecture = "mips";
    mnemonic = "cmp.ule.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 00111 010101";
}

instruction "micromips-r6/cmp.saf.d" {
    architecture = "mips";
    mnemonic = "cmp.saf.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01000 010101";
}

instruction "micromips-r6/cmp.sun.d" {
    architecture = "mips";
    mnemonic = "cmp.sun.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01001 010101";
}

instruction "micromips-r6/cmp.seq.d" {
    architecture = "mips";
    mnemonic = "cmp.seq.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01010 010101";
}

instruction "micromips-r6/cmp.sueq.d" {
    architecture = "mips";
    mnemonic = "cmp.sueq.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01011 010101";
}

instruction "micromips-r6/cmp.slt.d" {
    architecture = "mips";
    mnemonic = "cmp.slt.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01100 010101";
}

instruction "micromips-r6/cmp.sult.d" {
    architecture = "mips";
    mnemonic = "cmp.sult.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01101 010101";
}

instruction "micromips-r6/cmp.sle.d" {
    architecture = "mips";
    mnemonic = "cmp.sle.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01110 010101";
}

instruction "micromips-r6/cmp.sule.d" {
    architecture = "mips";
    mnemonic = "cmp.sule.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 01111 010101";
}

instruction "micromips-r6/cmp.or.d" {
    architecture = "mips";
    mnemonic = "cmp.or.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 10001 010101";
}

instruction "micromips-r6/cmp.une.d" {
    architecture = "mips";
    mnemonic = "cmp.une.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 10010 010101";
}

instruction "micromips-r6/cmp.ne.d" {
    architecture = "mips";
    mnemonic = "cmp.ne.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 10011 010101";
}

instruction "micromips-r6/cmp.sor.d" {
    architecture = "mips";
    mnemonic = "cmp.sor.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 11001 010101";
}

instruction "micromips-r6/cmp.sune.d" {
    architecture = "mips";
    mnemonic = "cmp.sune.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 11010 010101";
}

instruction "micromips-r6/cmp.sne.d" {
    architecture = "mips";
    mnemonic = "cmp.sne.d";
    isa_mode = "micromips";
    features = ["mips32r6", "mips64r6"];
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "010101 ft:5 fs:5 fd:5 11011 010101";
}
# Cavium OCTEON Plus CN50XX Hardware Reference Manual, Appendix A.

instruction "baddu" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 101000";
    features = ["octeon"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "dmul/octeon" {
    mnemonic = "dmul";
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 000011";
    features = ["octeon"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo", "octeon-multiplier"];
}

instruction "seq" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 101010";
    features = ["octeon"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "sne" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 101011";
    features = ["octeon"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "seqi" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "value:simm10"];
    encoding = "011100 rs:5 rt:5 value:10 101110";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["rt"];
}

instruction "snei" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "value:simm10"];
    encoding = "011100 rs:5 rt:5 value:10 101111";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["rt"];
}

instruction "pop" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32"];
    encoding = "011100 rs:5 00000 rd:5 00000 101100";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "dpop" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr64"];
    encoding = "011100 rs:5 00000 rd:5 00000 101101";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "bbit0" {
    architecture = "mips";
    operands = ["rs:gpr64", "bit:uimm5", "target:branch"];
    encoding = "110010 rs:5 bit:5 target:16";
    features = ["octeon"];
    reads = ["rs"];
    control = "branch";
    delay_slot = true;
    condition = "gpr-bit-zero";
}

instruction "bbit032" {
    architecture = "mips";
    operands = ["rs:gpr64", "bit:uimm5", "target:branch"];
    encoding = "110110 rs:5 bit:5 target:16";
    features = ["octeon"];
    reads = ["rs"];
    control = "branch";
    delay_slot = true;
    condition = "gpr-bit-zero";
}

instruction "bbit1" {
    architecture = "mips";
    operands = ["rs:gpr64", "bit:uimm5", "target:branch"];
    encoding = "111010 rs:5 bit:5 target:16";
    features = ["octeon"];
    reads = ["rs"];
    control = "branch";
    delay_slot = true;
    condition = "gpr-bit-nonzero";
}

instruction "bbit132" {
    architecture = "mips";
    operands = ["rs:gpr64", "bit:uimm5", "target:branch"];
    encoding = "111110 rs:5 bit:5 target:16";
    features = ["octeon"];
    reads = ["rs"];
    control = "branch";
    delay_slot = true;
    condition = "gpr-bit-nonzero";
}

instruction "cins" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "pos:uimm5", "lenm1:uimm5"];
    encoding = "011100 rs:5 rt:5 lenm1:5 pos:5 110010";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["rt"];
}

instruction "cins32" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "pos:uimm5", "lenm1:uimm5"];
    encoding = "011100 rs:5 rt:5 lenm1:5 pos:5 110011";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["rt"];
    constraints = ["pos+lenm1 <= 31"];
}

instruction "exts" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "pos:uimm5", "lenm1:uimm5"];
    encoding = "011100 rs:5 rt:5 lenm1:5 pos:5 111010";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["rt"];
}

instruction "exts32" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "pos:uimm5", "lenm1:uimm5"];
    encoding = "011100 rs:5 rt:5 lenm1:5 pos:5 111011";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["rt"];
    constraints = ["pos+lenm1 <= 31"];
}

instruction "saa" {
    architecture = "mips";
    operands = ["rt:gpr32", "address:mem32_base"];
    encoding = "011100 address.base:5 rt:5 0000000000 011000";
    features = ["octeon-plus"];
    reads = ["rt", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "saad" {
    architecture = "mips";
    operands = ["rt:gpr64", "address:mem64_base"];
    encoding = "011100 address.base:5 rt:5 0000000000 011001";
    features = ["octeon-plus"];
    reads = ["rt", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "mtm0" {
    architecture = "mips";
    operands = ["rs:gpr64"];
    encoding = "011100 rs:5 000000000000000 001000";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["octeon-multiplier"];
    volatile = true;
}

instruction "mtm1" {
    architecture = "mips";
    operands = ["rs:gpr64"];
    encoding = "011100 rs:5 000000000000000 001100";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["octeon-multiplier"];
    volatile = true;
}

instruction "mtm2" {
    architecture = "mips";
    operands = ["rs:gpr64"];
    encoding = "011100 rs:5 000000000000000 001101";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["octeon-multiplier"];
    volatile = true;
}

instruction "mtp0" {
    architecture = "mips";
    operands = ["rs:gpr64"];
    encoding = "011100 rs:5 000000000000000 001001";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["octeon-multiplier"];
    volatile = true;
}

instruction "mtp1" {
    architecture = "mips";
    operands = ["rs:gpr64"];
    encoding = "011100 rs:5 000000000000000 001010";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["octeon-multiplier"];
    volatile = true;
}

instruction "mtp2" {
    architecture = "mips";
    operands = ["rs:gpr64"];
    encoding = "011100 rs:5 000000000000000 001011";
    features = ["octeon"];
    reads = ["rs"];
    writes = ["octeon-multiplier"];
    volatile = true;
}

instruction "vmulu" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 001111";
    features = ["octeon"];
    reads = ["rs", "rt", "octeon-multiplier"];
    writes = ["rd", "octeon-multiplier", "hi", "lo"];
    volatile = true;
}

instruction "vmm0" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 010000";
    features = ["octeon"];
    reads = ["rs", "rt", "octeon-multiplier"];
    writes = ["rd", "octeon-multiplier", "hi", "lo"];
    volatile = true;
}

instruction "v3mulu" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 010001";
    features = ["octeon"];
    reads = ["rs", "rt", "octeon-multiplier"];
    writes = ["rd", "octeon-multiplier", "hi", "lo"];
    volatile = true;
}

instruction "synciobdma" {
    architecture = "mips";
    encoding = "000000 000000000000000 00010 001111";
    features = ["octeon"];
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "syncs" {
    architecture = "mips";
    encoding = "000000 000000000000000 00110 001111";
    features = ["octeon"];
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "syncw" {
    architecture = "mips";
    encoding = "000000 000000000000000 00100 001111";
    features = ["octeon"];
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "syncws" {
    architecture = "mips";
    encoding = "000000 000000000000000 00101 001111";
    features = ["octeon"];
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

# MIPS32 MT Module, Revision 1.12, chapter 5.

instruction "dmt" {
    architecture = "mips";
    operands = ["rt:gpr32"];
    encoding = "010000 01011 rt:5 00001 01111 000001";
    features = ["mt"];
    reads = ["cp0"];
    writes = ["rt", "cp0"];
    privileged = true;
    volatile = true;
}

instruction "dmt/discard" {
    architecture = "mips";
    encoding = "010000 01011 00000 00001 01111 000001";
    features = ["mt"];
    reads = ["cp0"];
    writes = ["cp0"];
    mnemonic = "dmt";
    privileged = true;
    volatile = true;
}

instruction "dvpe" {
    architecture = "mips";
    operands = ["rt:gpr32"];
    encoding = "010000 01011 rt:5 00000 00000 000001";
    features = ["mt"];
    reads = ["cp0"];
    writes = ["rt", "cp0"];
    privileged = true;
    volatile = true;
}

instruction "dvpe/discard" {
    architecture = "mips";
    encoding = "010000 01011 00000 00000 00000 000001";
    features = ["mt"];
    reads = ["cp0"];
    writes = ["cp0"];
    mnemonic = "dvpe";
    privileged = true;
    volatile = true;
}

instruction "emt" {
    architecture = "mips";
    operands = ["rt:gpr32"];
    encoding = "010000 01011 rt:5 00001 01111 100001";
    features = ["mt"];
    reads = ["cp0"];
    writes = ["rt", "cp0"];
    privileged = true;
    volatile = true;
}

instruction "emt/discard" {
    architecture = "mips";
    encoding = "010000 01011 00000 00001 01111 100001";
    features = ["mt"];
    reads = ["cp0"];
    writes = ["cp0"];
    mnemonic = "emt";
    privileged = true;
    volatile = true;
}

instruction "evpe" {
    architecture = "mips";
    operands = ["rt:gpr32"];
    encoding = "010000 01011 rt:5 00000 00000 100001";
    features = ["mt"];
    reads = ["cp0"];
    writes = ["rt", "cp0"];
    privileged = true;
    volatile = true;
}

instruction "evpe/discard" {
    architecture = "mips";
    encoding = "010000 01011 00000 00000 00000 100001";
    features = ["mt"];
    reads = ["cp0"];
    writes = ["cp0"];
    mnemonic = "evpe";
    privileged = true;
    volatile = true;
}

instruction "fork" {
    architecture = "mips";
    operands = ["rd:cp0", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00000 001000";
    features = ["mt"];
    reads = ["rs", "rt"];
    writes = ["cp0", "memory"];
    volatile = true;
}

instruction "yield" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 00000 rd:5 00000 001001";
    features = ["mt"];
    reads = ["rs", "cp0"];
    writes = ["rd", "cp0"];
    volatile = true;
}

instruction "yield/discard" {
    architecture = "mips";
    operands = ["rs:gpr32"];
    encoding = "011111 rs:5 00000 00000 00000 001001";
    features = ["mt"];
    reads = ["rs", "cp0"];
    writes = ["cp0"];
    mnemonic = "yield";
    volatile = true;
}

instruction "mftr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:cp0", "u:uimm1", "sel:uimm3", "h:uimm1=0"];
    encoding = "010000 01000 rt:5 rd:5 00000 u:1 h:1 0 sel:3";
    features = ["mt"];
    reads = ["cp0"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mttr" {
    architecture = "mips";
    operands = ["rt:gpr32", "rd:cp0", "u:uimm1", "sel:uimm3", "h:uimm1=0"];
    encoding = "010000 01100 rt:5 rd:5 00000 u:1 h:1 0 sel:3";
    features = ["mt"];
    reads = ["rt", "cp0"];
    writes = ["cp0"];
    privileged = true;
    volatile = true;
}

# MIPS32 MCU Application Specific Extension, Revision 1.03, chapter 4.

instruction "iret" {
    architecture = "mips";
    encoding = "010000 10000 00000 00000 00000 111000";
    features = ["mcu"];
    reads = ["cp0", "sp", "memory"];
    writes = ["cp0", "sp"];
    control = "exit";
    hazards = ["no-delay-slot"];
    privileged = true;
    volatile = true;
}

instruction "aclr" {
    architecture = "mips";
    operands = ["bit:uimm3", "address:mem8_simm12"];
    encoding = "000001 address.base:5 00111 0 bit:3 address.offset:12";
    features = ["mcu"];
    reads = ["cp0", "memory"];
    writes = ["memory", "cp0"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

instruction "aset" {
    architecture = "mips";
    operands = ["bit:uimm3", "address:mem8_simm12"];
    encoding = "000001 address.base:5 00111 1 bit:3 address.offset:12";
    features = ["mcu"];
    reads = ["cp0", "memory"];
    writes = ["memory", "cp0"];
    hazards = ["no-delay-slot"];
    volatile = true;
}

# Toshiba TX39 Family Architecture, Appendix A, and Sony EE Core
# Instruction Set Manual, MULT/MULTU and MADD/MADDU.

instruction "mult/gpr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 011000";
    features = ["gpr-mult"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
    mnemonic = "mult";
}

instruction "multu/gpr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 011001";
    features = ["gpr-mult"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
    mnemonic = "multu";
}

instruction "madd/gpr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 000000";
    features = ["gpr-mult"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
    mnemonic = "madd";
}

instruction "madd/accumulate" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 00000 00000 000000";
    features = ["gpr-mult"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "madd";
}

instruction "maddu/gpr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 000001";
    features = ["gpr-mult"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
    mnemonic = "maddu";
}

instruction "maddu/accumulate" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 00000 00000 000001";
    features = ["gpr-mult"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "maddu";
}

instruction "mult1" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 011000";
    features = ["r5900-mult"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi1", "lo1"];
    volatile = true;
}

instruction "mult1/accumulator" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 00000 00000 011000";
    features = ["r5900-mult"];
    reads = ["rs", "rt"];
    writes = ["hi1", "lo1"];
    mnemonic = "mult1";
    volatile = true;
}

instruction "multu1" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 011001";
    features = ["r5900-mult"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi1", "lo1"];
    volatile = true;
}

instruction "multu1/accumulator" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 00000 00000 011001";
    features = ["r5900-mult"];
    reads = ["rs", "rt"];
    writes = ["hi1", "lo1"];
    mnemonic = "multu1";
    volatile = true;
}

instruction "madd1" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 100000";
    features = ["r5900-mult"];
    reads = ["rs", "rt", "hi1", "lo1"];
    writes = ["rd", "hi1", "lo1"];
    volatile = true;
}

instruction "madd1/accumulator" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 00000 00000 100000";
    features = ["r5900-mult"];
    reads = ["rs", "rt", "hi1", "lo1"];
    writes = ["hi1", "lo1"];
    mnemonic = "madd1";
    volatile = true;
}

instruction "maddu1" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 100001";
    features = ["r5900-mult"];
    reads = ["rs", "rt", "hi1", "lo1"];
    writes = ["rd", "hi1", "lo1"];
    volatile = true;
}

instruction "maddu1/accumulator" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 00000 00000 100001";
    features = ["r5900-mult"];
    reads = ["rs", "rt", "hi1", "lo1"];
    writes = ["hi1", "lo1"];
    mnemonic = "maddu1";
    volatile = true;
}

instruction "mfhi1" {
    architecture = "mips";
    operands = ["rd:gpr"];
    encoding = "011100 00000 00000 rd:5 00000 010000";
    features = ["r5900-mult"];
    reads = ["hi1"];
    writes = ["rd"];
    volatile = true;
}

instruction "mthi1" {
    architecture = "mips";
    operands = ["rs:gpr"];
    encoding = "011100 rs:5 00000 00000 00000 010001";
    features = ["r5900-mult"];
    reads = ["rs"];
    writes = ["hi1"];
    volatile = true;
}

instruction "mflo1" {
    architecture = "mips";
    operands = ["rd:gpr"];
    encoding = "011100 00000 00000 rd:5 00000 010010";
    features = ["r5900-mult"];
    reads = ["lo1"];
    writes = ["rd"];
    volatile = true;
}

instruction "mtlo1" {
    architecture = "mips";
    operands = ["rs:gpr"];
    encoding = "011100 rs:5 00000 00000 00000 010011";
    features = ["r5900-mult"];
    reads = ["rs"];
    writes = ["lo1"];
    volatile = true;
}

# NEC VR4100 Series Architecture User’s Manual U15509EJ2V0UM, chapter 9.

instruction "macc" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 101000";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
    latency = 7;
}

instruction "maccu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00001 101000";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "macchi" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 01000 101000";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "macchiu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 01001 101000";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "maccs" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 10000 101000";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "maccus" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 10001 101000";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "macchis" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 11000 101000";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "macchius" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 11001 101000";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "dmacc" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 101001";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
    latency = 7;
}

instruction "dmaccu" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 00001 101001";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "dmacchi" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 01000 101001";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "dmacchiu" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 01001 101001";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "dmaccs" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 10000 101001";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "dmaccus" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 10001 101001";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "dmacchis" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 11000 101001";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "dmacchius" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 rd:5 11001 101001";
    features = ["vr41-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "madd16" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 0000000000 101000";
    features = ["vr4181-madd"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
}

instruction "dmadd16" {
    architecture = "mips";
    operands = ["rs:gpr64", "rt:gpr64"];
    encoding = "000000 rs:5 rt:5 0000000000 101001";
    features = ["vr4181-madd"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
}

# MIPS64 Instruction Set Reference Manual, Revision 6.06.

instruction "crc32b" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "input:gpr32"];
    encoding = "011111 rs:5 rt+input-input:5 00000 000 00 001111";
    features = ["crc"];
    reads = ["input", "rs"];
    writes = ["rt"];
    constraints = ["rt-input == 0"];
}

instruction "crc32h" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "input:gpr32"];
    encoding = "011111 rs:5 rt+input-input:5 00000 000 01 001111";
    features = ["crc"];
    reads = ["input", "rs"];
    writes = ["rt"];
    constraints = ["rt-input == 0"];
}

instruction "crc32w" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "input:gpr32"];
    encoding = "011111 rs:5 rt+input-input:5 00000 000 10 001111";
    features = ["crc"];
    reads = ["input", "rs"];
    writes = ["rt"];
    constraints = ["rt-input == 0"];
}

instruction "crc32d" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "input:gpr64"];
    encoding = "011111 rs:5 rt+input-input:5 00000 000 11 001111";
    features = ["crc"];
    reads = ["input", "rs"];
    writes = ["rt"];
    constraints = ["rt-input == 0"];
}

instruction "crc32cb" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "input:gpr32"];
    encoding = "011111 rs:5 rt+input-input:5 00000 001 00 001111";
    features = ["crc"];
    reads = ["input", "rs"];
    writes = ["rt"];
    constraints = ["rt-input == 0"];
}

instruction "crc32ch" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "input:gpr32"];
    encoding = "011111 rs:5 rt+input-input:5 00000 001 01 001111";
    features = ["crc"];
    reads = ["input", "rs"];
    writes = ["rt"];
    constraints = ["rt-input == 0"];
}

instruction "crc32cw" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "input:gpr32"];
    encoding = "011111 rs:5 rt+input-input:5 00000 001 10 001111";
    features = ["crc"];
    reads = ["input", "rs"];
    writes = ["rt"];
    constraints = ["rt-input == 0"];
}

instruction "crc32cd" {
    architecture = "mips";
    operands = ["rt:gpr64", "rs:gpr64", "input:gpr64"];
    encoding = "011111 rs:5 rt+input-input:5 00000 001 11 001111";
    features = ["crc"];
    reads = ["input", "rs"];
    writes = ["rt"];
    constraints = ["rt-input == 0"];
}

instruction "ginvi" {
    architecture = "mips";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 00000000000 00 00 111101";
    features = ["ginv"];
    reads = ["rs", "cp0", "memory"];
    writes = ["cp0", "memory"];
    privileged = true;
    volatile = true;
}

instruction "ginvt" {
    architecture = "mips";
    operands = ["rs:gpr", "type:uimm2"];
    encoding = "011111 rs:5 00000000000 type:2 10 111101";
    features = ["ginv"];
    reads = ["rs", "cp0", "memory"];
    writes = ["cp0", "memory"];
    privileged = true;
    volatile = true;
}

# MIPS DSP Module for MIPS32 Architecture, Revision 3.01, chapter 5.

instruction "absq_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 01001 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "absq_s.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 00001 010010";
    features = ["dspr2"];
    reads = ["rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "absq_s.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 10001 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "addq.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01010 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "addq_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01110 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "addq_s.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10110 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "addqh.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01000 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "addqh_r.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01010 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "addqh.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10000 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "addqh_r.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10010 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "addsc" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10000 010000";
    features = ["dsp"];
    reads = ["rs", "rt", "dspcontrol"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "addu.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01000 010000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "addu_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01100 010000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "addu.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00000 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "addu_s.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00100 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "addwc" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10001 010000";
    features = ["dsp"];
    reads = ["rs", "rt", "dspcontrol"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "adduh.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00000 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "adduh_r.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00010 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "append" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "sa:uimm5"];
    encoding = "011111 rs:5 rt:5 sa:5 00000 110001";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
}

instruction "balign" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "bp:uimm2"];
    encoding = "011111 rs:5 rt:5 000 bp:2 10000 110001";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
}

instruction "bitrev/dsp" {
    mnemonic = "bitrev";
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 11011 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "bposge32" {
    architecture = "mips";
    operands = ["offset:branch"];
    encoding = "000001 00000 11100 offset:16";
    features = ["dsp"];
    reads = ["dspcontrol"];
    control = "branch";
    delay_slot = true;
}

instruction "cmp.eq.ph" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 00000 01000 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    volatile = true;
}

instruction "cmp.lt.ph" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 00000 01001 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    volatile = true;
}

instruction "cmp.le.ph" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 00000 01010 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    volatile = true;
}

instruction "cmpgdu.eq.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 11000 010001";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "cmpgdu.lt.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 11001 010001";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "cmpgdu.le.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 11010 010001";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "cmpgu.eq.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00100 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "cmpgu.lt.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00101 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "cmpgu.le.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00110 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "cmpu.eq.qb" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 00000 00000 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    volatile = true;
}

instruction "cmpu.lt.qb" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 00000 00001 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    volatile = true;
}

instruction "cmpu.le.qb" {
    architecture = "mips";
    operands = ["rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 00000 00010 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    volatile = true;
}

instruction "dpa.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00000 110000";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "dpaq_s.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00100 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "dpaq_sa.l.w" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01100 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "dpaqx_s.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 11000 110000";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "dpaqx_sa.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 11010 110000";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "dpau.h.qbl" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00011 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "dpau.h.qbr" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00111 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "dpax.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01000 110000";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "dps.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00001 110000";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "dpsq_s.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00101 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "dpsq_sa.l.w" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01101 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "dpsqx_s.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 11001 110000";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "dpsqx_sa.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 11011 110000";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "dpsu.h.qbl" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01011 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "dpsu.h.qbr" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01111 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "dpsx.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01001 110000";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "extp" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "size:uimm5"];
    encoding = "011111 size:5 rt:5 000 ac:2 00010 111000";
    features = ["dsp"];
    reads = ["hi", "lo", "dspcontrol"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extpdp" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "size:uimm5"];
    encoding = "011111 size:5 rt:5 000 ac:2 01010 111000";
    features = ["dsp"];
    reads = ["hi", "lo", "dspcontrol"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extpdpv" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01011 111000";
    features = ["dsp"];
    reads = ["rs", "hi", "lo", "dspcontrol"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extpv" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00011 111000";
    features = ["dsp"];
    reads = ["rs", "hi", "lo", "dspcontrol"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extr.w" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "shift:uimm5"];
    encoding = "011111 shift:5 rt:5 000 ac:2 00000 111000";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extr_r.w" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "shift:uimm5"];
    encoding = "011111 shift:5 rt:5 000 ac:2 00100 111000";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extr_rs.w" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "shift:uimm5"];
    encoding = "011111 shift:5 rt:5 000 ac:2 00110 111000";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extr_s.h" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "shift:uimm5"];
    encoding = "011111 shift:5 rt:5 000 ac:2 01110 111000";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extrv.w" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00001 111000";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extrv_r.w" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00101 111000";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extrv_rs.w" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00111 111000";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "extrv_s.h" {
    architecture = "mips";
    operands = ["rt:gpr32", "ac:dspacc", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01111 111000";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "madd/dsp" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 000 ac:2 00000 000000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "madd";
    excludes = ["mips32r6", "mips64r6"];
    volatile = true;
}

instruction "maddu/dsp" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 000 ac:2 00000 000001";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "maddu";
    excludes = ["mips32r6", "mips64r6"];
    volatile = true;
}

instruction "maq_s.w.phl" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 10100 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "maq_sa.w.phl" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 10000 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "maq_s.w.phr" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 10110 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "maq_sa.w.phr" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 10010 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "mflo/dsp" {
    architecture = "mips";
    operands = ["rd:gpr32", "ac:dspacc"];
    encoding = "000000 000 ac:2 00000 rd:5 00000 010010";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rd"];
    mnemonic = "mflo";
    excludes = ["mips32r6", "mips64r6"];
    volatile = true;
}

instruction "modsub" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10010 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "msub/dsp" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 000 ac:2 00000 000100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "msub";
    excludes = ["mips32r6", "mips64r6"];
    volatile = true;
}

instruction "msubu/dsp" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 000 ac:2 00000 000101";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "msubu";
    excludes = ["mips32r6", "mips64r6"];
    volatile = true;
}

instruction "mthi/dsp" {
    architecture = "mips";
    operands = ["rs:gpr32", "ac:dspacc"];
    encoding = "000000 rs:5 00000000 ac:2 00000 010001";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "mthi";
    excludes = ["mips32r6", "mips64r6"];
    volatile = true;
}

instruction "mthlip" {
    architecture = "mips";
    operands = ["rs:gpr32", "ac:dspacc"];
    encoding = "011111 rs:5 00000000 ac:2 11111 111000";
    features = ["dsp"];
    reads = ["rs", "hi", "lo", "dspcontrol"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "mtlo/dsp" {
    architecture = "mips";
    operands = ["rs:gpr32", "ac:dspacc"];
    encoding = "000000 rs:5 00000000 ac:2 00000 010011";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "mtlo";
    excludes = ["mips32r6", "mips64r6"];
    volatile = true;
}

instruction "mul.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01100 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "mul_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01110 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "muleq_s.w.phl" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 11100 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "muleq_s.w.phr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 11101 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "muleu_s.ph.qbl" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00110 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "muleu_s.ph.qbr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00111 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "mulq_rs.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 11111 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "mulq_rs.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10111 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "mulq_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 11110 010000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "mulq_s.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10110 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "mulsa.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00010 110000";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "mulsaq_s.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00110 110000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "mult/dsp" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 000 ac:2 00000 011000";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "mult";
    excludes = ["mips32r6", "mips64r6"];
    volatile = true;
}

instruction "multu/dsp" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 000 ac:2 00000 011001";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "multu";
    excludes = ["mips32r6", "mips64r6"];
    volatile = true;
}

instruction "packrl.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01110 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "pick.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01011 010001";
    features = ["dsp"];
    reads = ["rs", "rt", "dspcontrol"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "pick.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00011 010001";
    features = ["dsp"];
    reads = ["rs", "rt", "dspcontrol"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "preceq.w.phl" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 01100 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "preceq.w.phr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 01101 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "precequ.ph.qbl" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 00100 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "precequ.ph.qbla" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 00110 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "precequ.ph.qbr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 00101 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "precequ.ph.qbra" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 00111 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "preceu.ph.qbl" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 11100 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "preceu.ph.qbla" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 11110 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "preceu.ph.qbr" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 11101 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "preceu.ph.qbra" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 11111 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "precr.qb.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01101 010001";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "precr_sra.ph.w" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "sa:uimm5"];
    encoding = "011111 rs:5 rt:5 sa:5 11110 010001";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
}

instruction "precr_sra_r.ph.w" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "sa:uimm5"];
    encoding = "011111 rs:5 rt:5 sa:5 11111 010001";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
}

instruction "precrq.ph.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10100 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "precrq.qb.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01100 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "precrqu_s.qb.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01111 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "precrq_rs.ph.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10101 010001";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "prepend" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32", "sa:uimm5"];
    encoding = "011111 rs:5 rt:5 sa:5 00001 110001";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
}

instruction "raddu.w.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 00000 rd:5 10100 010000";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rd"];
}

instruction "rddsp" {
    architecture = "mips";
    operands = ["rd:gpr32", "mask:uimm10=63"];
    encoding = "011111 mask:10 rd:5 10010 111000";
    features = ["dsp"];
    reads = ["dspcontrol"];
    writes = ["rd"];
    volatile = true;
}

instruction "repl.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "immediate:simm10"];
    encoding = "011111 immediate:10 rd:5 01010 010010";
    features = ["dsp"];
    writes = ["rd"];
}

instruction "repl.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "immediate:uimm8"];
    encoding = "011111 00 immediate:8 rd:5 00010 010010";
    features = ["dsp"];
    writes = ["rd"];
}

instruction "replv.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 01011 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "replv.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32"];
    encoding = "011111 00000 rt:5 rd:5 00011 010010";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "shilo" {
    architecture = "mips";
    operands = ["ac:dspacc", "shift:simm6"];
    encoding = "011111 shift:6 0000 000 ac:2 11010 111000";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "shilov" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr32"];
    encoding = "011111 rs:5 00000 000 ac:2 11011 111000";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "shll.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm3"];
    encoding = "011111 00 sa:3 rt:5 rd:5 00000 010011";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "shllv.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01010 010011";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "shllv_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01110 010011";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "shllv.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00010 010011";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "shllv_s.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10110 010011";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "shll_s.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm5"];
    encoding = "011111 sa:5 rt:5 rd:5 10100 010011";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "shra.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm3"];
    encoding = "011111 00 sa:3 rt:5 rd:5 00100 010011";
    features = ["dspr2"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "shra_r.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm3"];
    encoding = "011111 00 sa:3 rt:5 rd:5 00101 010011";
    features = ["dspr2"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "shrav.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01011 010011";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "shrav_r.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01111 010011";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "shrav.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00110 010011";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "shrav_r.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00111 010011";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "shrav_r.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10111 010011";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "shra_r.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm5"];
    encoding = "011111 sa:5 rt:5 rd:5 10101 010011";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "shrl.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm3"];
    encoding = "011111 00 sa:3 rt:5 rd:5 00001 010011";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "shrlv.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 11011 010011";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "shrlv.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00011 010011";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
}

instruction "subq.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01011 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "subq_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01111 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "subq_s.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10111 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "subqh.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01001 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "subqh_r.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01011 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "subqh.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10001 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "subqh_r.w" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 10011 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "subu.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01001 010000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "subu_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 01101 010000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "subu.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00001 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "subu_s.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00101 010000";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "subuh.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00001 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "subuh_r.qb" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011111 rs:5 rt:5 rd:5 00011 011000";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "wrdsp" {
    architecture = "mips";
    operands = ["rs:gpr32", "mask:uimm10=63"];
    encoding = "011111 rs:5 mask:10 10011 111000";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["dspcontrol"];
    volatile = true;
}

instruction "shll.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm4"];
    encoding = "011111 0 sa:4 rt:5 rd:5 01000 010011";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "shll_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm4"];
    encoding = "011111 0 sa:4 rt:5 rd:5 01100 010011";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd", "dspcontrol"];
    volatile = true;
}

instruction "shra.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm4"];
    encoding = "011111 0 sa:4 rt:5 rd:5 01001 010011";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "shra_r.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm4"];
    encoding = "011111 0 sa:4 rt:5 rd:5 01101 010011";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "shrl.ph" {
    architecture = "mips";
    operands = ["rd:gpr32", "rt:gpr32", "sa:uimm4"];
    encoding = "011111 0 sa:4 rt:5 rd:5 11001 010011";
    features = ["dspr2"];
    reads = ["rt"];
    writes = ["rd"];
}

instruction "mfhi/dsp" {
    architecture = "mips";
    operands = ["rd:gpr32", "ac:dspacc"];
    encoding = "000000 000 ac:2 00000 rd:5 00000 010000";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rd"];
    mnemonic = "mfhi";
    excludes = ["mips32r6", "mips64r6"];
    volatile = true;
}


instruction "insv" {
    architecture = "mips";
    operands = ["rt:gpr32", "rs:gpr32"];
    encoding = "011111 rs:5 rt:5 00000 00000 001100";
    features = ["dsp"];
    reads = ["rs", "rt", "dspcontrol"];
    writes = ["rt"];
    volatile = true;
}

instruction "lbux" {
    architecture = "mips";
    operands = ["rd:gpr32", "address:mem8_index"];
    encoding = "011111 address.base:5 address.offset:5 rd:5 00110 001010";
    features = ["dsp"];
    reads = ["memory"];
    writes = ["rd"];
    hazards = ["load"];
}

instruction "lhx" {
    architecture = "mips";
    operands = ["rd:gpr32", "address:mem16_index"];
    encoding = "011111 address.base:5 address.offset:5 rd:5 00100 001010";
    features = ["dsp"];
    reads = ["memory"];
    writes = ["rd"];
    hazards = ["load"];
}

instruction "lwx" {
    architecture = "mips";
    operands = ["rd:gpr32", "address:mem32_index"];
    encoding = "011111 address.base:5 address.offset:5 rd:5 00000 001010";
    features = ["dsp"];
    reads = ["memory"];
    writes = ["rd"];
    hazards = ["load"];
}

# NEC VR5432 Microprocessor User’s Manual, chapter 17.

instruction "macc/vr54" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00101 011000";
    features = ["vr54-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
    mnemonic = "macc";
}

instruction "macchi/vr54" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 01101 011000";
    features = ["vr54-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
    mnemonic = "macchi";
}

instruction "macchiu/vr54" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 01101 011001";
    features = ["vr54-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
    mnemonic = "macchiu";
}

instruction "maccu/vr54" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00101 011001";
    features = ["vr54-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
    mnemonic = "maccu";
}

instruction "msac" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00111 011000";
    features = ["vr54-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "msachi" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 01111 011000";
    features = ["vr54-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "msachiu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 01111 011001";
    features = ["vr54-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "msacu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00111 011001";
    features = ["vr54-macc"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["rd", "hi", "lo"];
}

instruction "mul/vr54" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00001 011000";
    features = ["vr54-macc"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
    mnemonic = "mul";
}

instruction "mulhi" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 01001 011000";
    features = ["vr54-macc"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
}

instruction "mulhiu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 01001 011001";
    features = ["vr54-macc"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
}

instruction "muls" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00011 011000";
    features = ["vr54-macc"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
}

instruction "mulshi" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 01011 011000";
    features = ["vr54-macc"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
}

instruction "mulshiu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 01011 011001";
    features = ["vr54-macc"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
}

instruction "mulsu" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00011 011001";
    features = ["vr54-macc"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
}

instruction "mulu/vr54" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00001 011001";
    features = ["vr54-macc"];
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo"];
    mnemonic = "mulu";
}

# Loongson GS464 Processor User Manual and STLS2F01 User Manual UM0447,
# Appendix A. UM0447 has the unsigned divide and doubleword multiply encodings.

instruction "mult.g" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 010000";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "multu.g" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 010010";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "dmult.g" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 010001";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "dmultu.g" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 010011";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}


instruction "div.g" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 010100";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "divu.g" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 010110";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}


instruction "ddiv.g" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 010101";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "ddivu.g" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 010111";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "mod.g" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 011100";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "modu.g" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 011110";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "dmod.g" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 011101";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

instruction "dmodu.g" {
    architecture = "mips";
    operands = ["rd:gpr64", "rs:gpr64", "rt:gpr64"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 011111";
    features = ["loongson-int"];
    reads = ["rs", "rt"];
    writes = ["rd"];
}

# MT Module for microMIPS32, Revision 1.12, chapter 5.

instruction "micromips/dmt" {
    architecture = "mips";
    mnemonic = "dmt";
    isa_mode = "micromips";
    features = ["mt"];
    operands = ["rt:gpr"];
    encoding = "000000 rt:5 00000 0000010101 111100";
    privileged = true;
}

instruction "micromips/dmt/discard" {
    architecture = "mips";
    mnemonic = "dmt";
    isa_mode = "micromips";
    features = ["mt"];
    encoding = "000000 00000 00000 0000010101 111100";
    privileged = true;
}

instruction "micromips/dvpe" {
    architecture = "mips";
    mnemonic = "dvpe";
    isa_mode = "micromips";
    features = ["mt"];
    operands = ["rt:gpr"];
    encoding = "000000 rt:5 00000 0001010101 111100";
    privileged = true;
}

instruction "micromips/dvpe/discard" {
    architecture = "mips";
    mnemonic = "dvpe";
    isa_mode = "micromips";
    features = ["mt"];
    encoding = "000000 00000 00000 0001010101 111100";
    privileged = true;
}

instruction "micromips/emt" {
    architecture = "mips";
    mnemonic = "emt";
    isa_mode = "micromips";
    features = ["mt"];
    operands = ["rt:gpr"];
    encoding = "000000 rt:5 00000 0010010101 111100";
    privileged = true;
}

instruction "micromips/emt/discard" {
    architecture = "mips";
    mnemonic = "emt";
    isa_mode = "micromips";
    features = ["mt"];
    encoding = "000000 00000 00000 0010010101 111100";
    privileged = true;
}

instruction "micromips/evpe" {
    architecture = "mips";
    mnemonic = "evpe";
    isa_mode = "micromips";
    features = ["mt"];
    operands = ["rt:gpr"];
    encoding = "000000 rt:5 00000 0011010101 111100";
    privileged = true;
}

instruction "micromips/evpe/discard" {
    architecture = "mips";
    mnemonic = "evpe";
    isa_mode = "micromips";
    features = ["mt"];
    encoding = "000000 00000 00000 0011010101 111100";
    privileged = true;
}

instruction "micromips/fork" {
    architecture = "mips";
    mnemonic = "fork";
    isa_mode = "micromips";
    features = ["mt"];
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00000 100111";
}

instruction "micromips/yield" {
    architecture = "mips";
    mnemonic = "yield";
    isa_mode = "micromips";
    features = ["mt"];
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 00 00100110 111100";
}

instruction "micromips/yield/discard" {
    architecture = "mips";
    mnemonic = "yield";
    isa_mode = "micromips";
    features = ["mt"];
    operands = ["rt:gpr"];
    encoding = "000000 rt:5 00000 00 00100110 111100";
}

instruction "micromips/mftr" {
    architecture = "mips";
    mnemonic = "mftr";
    isa_mode = "micromips";
    features = ["mt"];
    operands = ["rs:gpr", "rt:cp0", "u:u1", "sel:u3", "h:u1"];
    encoding = "000000 rt:5 rs:5 00000 u:1 h:1 00 sel:3 1110";
    privileged = true;
}

instruction "micromips/mttr" {
    architecture = "mips";
    mnemonic = "mttr";
    isa_mode = "micromips";
    features = ["mt"];
    operands = ["rt:gpr", "rs:cp0", "u:u1", "sel:u3", "h:u1"];
    encoding = "000000 rt:5 rs:5 00000 u:1 h:1 00 sel:3 0110";
    privileged = true;
}

# MCU ASE for microMIPS32, Revision 1.03, chapter 4.

instruction "micromips/iret" {
    architecture = "mips";
    mnemonic = "iret";
    isa_mode = "micromips";
    features = ["mcu"];
    encoding = "000000 00000000001101001101 111100";
    control = "exit";
    privileged = true;
}

instruction "micromips/aclr" {
    architecture = "mips";
    mnemonic = "aclr";
    isa_mode = "micromips";
    features = ["mcu"];
    operands = ["bit:u3", "address:mem(gpr,s12)"];
    encoding = "001000 00 bit:3 address.base:5 1011 address.offset:12";
}

instruction "micromips/aset" {
    architecture = "mips";
    mnemonic = "aset";
    isa_mode = "micromips";
    features = ["mcu"];
    operands = ["bit:u3", "address:mem(gpr,s12)"];
    encoding = "001000 00 bit:3 address.base:5 0011 address.offset:12";
}

# MIPS DSP Module for microMIPS32 Architecture, Revision 3.01, chapter 6.

instruction "micromips/dsp/absq_s.ph" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0001000100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt", "dspcontrol"];
    mnemonic = "absq_s.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/absq_s.qb" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0000000100 111100";
    features = ["dspr2"];
    reads = ["rs"];
    writes = ["rt", "dspcontrol"];
    mnemonic = "absq_s.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/absq_s.w" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0010000100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt", "dspcontrol"];
    mnemonic = "absq_s.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/addq.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00000001101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "addq.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/addq_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 10000001101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "addq_s.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/addq_s.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1100000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "addq_s.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/addqh.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00001001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "addqh.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/addqh_r.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 10001001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "addqh_r.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/addqh.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00010001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "addqh.w";
    isa_mode = "micromips";
}

instruction "micromips/dsp/addqh_r.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 10010001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "addqh_r.w";
    isa_mode = "micromips";
}

instruction "micromips/dsp/addsc" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1110000101";
    features = ["dsp"];
    reads = ["rs", "rt", "dspcontrol"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "addsc";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/addu.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00100001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "addu.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/addu_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 10100001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "addu_s.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/addu.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00011001101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "addu.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/addu_s.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 10011001101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "addu_s.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/addwc" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1111000101";
    features = ["dsp"];
    reads = ["rs", "rt", "dspcontrol"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "addwc";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/adduh.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00101001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "adduh.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/adduh_r.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 10101001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "adduh_r.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/append" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "000000 rt:5 rs:5 sa:5 0 1000010101";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
    mnemonic = "append";
    isa_mode = "micromips";
}

instruction "micromips/dsp/balign" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "bp:u2"];
    encoding = "000000 rt:5 rs:5 bp:2 00100010 111100";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
    mnemonic = "balign";
    isa_mode = "micromips";
}

instruction "micromips/dsp/bitrev" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0011000100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "bitrev";
    isa_mode = "micromips";
}

instruction "micromips/dsp/bposge32" {
    architecture = "mips";
    operands = ["offset:branch16x2"];
    encoding = "010000 11011 00000 offset:16";
    features = ["dsp"];
    reads = ["dspcontrol"];
    mnemonic = "bposge32";
    isa_mode = "micromips";
    control = "branch";
    delay_slot_size = "either";
}

instruction "micromips/dsp/cmp.eq.ph" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 000000 0000000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    mnemonic = "cmp.eq.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/cmp.lt.ph" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 000000 0001000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    mnemonic = "cmp.lt.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/cmp.le.ph" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 000000 0010000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    mnemonic = "cmp.le.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/cmpgdu.eq.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0110000101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "cmpgdu.eq.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/cmpgdu.lt.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0111000101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "cmpgdu.lt.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/cmpgdu.le.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1000000101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "cmpgdu.le.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/cmpgu.eq.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0011000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "cmpgu.eq.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/cmpgu.lt.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0100000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "cmpgu.lt.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/cmpgu.le.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0101000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "cmpgu.le.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/cmpu.eq.qb" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 00000 0 1001000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    mnemonic = "cmpu.eq.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/cmpu.lt.qb" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 00000 0 1010000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    mnemonic = "cmpu.lt.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/cmpu.le.qb" {
    architecture = "mips";
    operands = ["rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 00000 0 1011000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["dspcontrol"];
    mnemonic = "cmpu.le.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpa.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 00000010 111100";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "dpa.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpaq_s.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 00001010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "dpaq_s.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpaq_sa.l.w" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 01001010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "dpaq_sa.l.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpaqx_s.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 10001010 111100";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "dpaqx_s.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpaqx_sa.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 11001010 111100";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "dpaqx_sa.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpau.h.qbl" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 10000010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "dpau.h.qbl";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpau.h.qbr" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 11000010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "dpau.h.qbr";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpax.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 01000010 111100";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "dpax.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dps.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 00010010 111100";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "dps.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpsq_s.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 00011010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "dpsq_s.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpsq_sa.l.w" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 01011010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "dpsq_sa.l.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpsqx_s.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 10011010 111100";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "dpsqx_s.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpsqx_sa.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 11011010 111100";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "dpsqx_sa.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpsu.h.qbl" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 10010010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "dpsu.h.qbl";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpsu.h.qbr" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 11010010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "dpsu.h.qbr";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/dpsx.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 01010010 111100";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "dpsx.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extp" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "size:u5"];
    encoding = "000000 rt:5 size:5 ac:2 10011001 111100";
    features = ["dsp"];
    reads = ["hi", "lo", "dspcontrol"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extp";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extpdp" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "size:u5"];
    encoding = "000000 rt:5 size:5 ac:2 11011001 111100";
    features = ["dsp"];
    reads = ["hi", "lo", "dspcontrol"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extpdp";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extpdpv" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 11100010 111100";
    features = ["dsp"];
    reads = ["rs", "hi", "lo", "dspcontrol"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extpdpv";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extpv" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 10100010 111100";
    features = ["dsp"];
    reads = ["rs", "hi", "lo", "dspcontrol"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extpv";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extr.w" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "shift:u5"];
    encoding = "000000 rt:5 shift:5 ac:2 00111001 111100";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extr.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extr_r.w" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "shift:u5"];
    encoding = "000000 rt:5 shift:5 ac:2 01111001 111100";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extr_r.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extr_rs.w" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "shift:u5"];
    encoding = "000000 rt:5 shift:5 ac:2 10111001 111100";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extr_rs.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extr_s.h" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "shift:u5"];
    encoding = "000000 rt:5 shift:5 ac:2 11111001 111100";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extr_s.h";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extrv.w" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 00111010 111100";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extrv.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extrv_r.w" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 01111010 111100";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extrv_r.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extrv_rs.w" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 10111010 111100";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extrv_rs.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/extrv_s.h" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 11111010 111100";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["rt", "hi", "lo", "dspcontrol"];
    mnemonic = "extrv_s.h";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/lbux" {
    architecture = "mips";
    operands = ["rd:gpr", "address:mem(gpr,index5)"];
    encoding = "000000 address.offset:5 address.base:5 rd:5 0 1000100101";
    features = ["dsp"];
    reads = ["memory"];
    writes = ["rd"];
    mnemonic = "lbux";
    isa_mode = "micromips";
    hazards = ["load"];
}

instruction "micromips/dsp/lhx" {
    architecture = "mips";
    operands = ["rd:gpr", "address:mem(gpr,index5)"];
    encoding = "000000 address.offset:5 address.base:5 rd:5 0 0101100101";
    features = ["dsp"];
    reads = ["memory"];
    writes = ["rd"];
    mnemonic = "lhx";
    isa_mode = "micromips";
    hazards = ["load"];
}

instruction "micromips/dsp/lwx" {
    architecture = "mips";
    operands = ["rd:gpr", "address:mem(gpr,index5)"];
    encoding = "000000 address.offset:5 address.base:5 rd:5 0 0110100101";
    features = ["dsp"];
    reads = ["memory"];
    writes = ["rd"];
    mnemonic = "lwx";
    isa_mode = "micromips";
    hazards = ["load"];
}

instruction "micromips/dsp/madd" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 00101010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "madd";
    isa_mode = "micromips";
    volatile = true;
    excludes = ["mips32r6", "mips64r6"];
}

instruction "micromips/dsp/maddu" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 01101010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "maddu";
    isa_mode = "micromips";
    volatile = true;
    excludes = ["mips32r6", "mips64r6"];
}

instruction "micromips/dsp/mfhi" {
    architecture = "mips";
    operands = ["rs:gpr", "ac:dspacc"];
    encoding = "000000 00000 rs:5 ac:2 00000001 111100";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rs"];
    mnemonic = "mfhi";
    isa_mode = "micromips";
    volatile = true;
    excludes = ["mips32r6", "mips64r6"];
}

instruction "micromips/dsp/mflo" {
    architecture = "mips";
    operands = ["rt:gpr", "ac:dspacc"];
    encoding = "000000 00000 rt:5 ac:2 01000001 111100";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["rt"];
    mnemonic = "mflo";
    isa_mode = "micromips";
    volatile = true;
    excludes = ["mips32r6", "mips64r6"];
}

instruction "micromips/dsp/modsub" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1010010101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "modsub";
    isa_mode = "micromips";
}

instruction "micromips/dsp/msub" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 10101010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "msub";
    isa_mode = "micromips";
    volatile = true;
    excludes = ["mips32r6", "mips64r6"];
}

instruction "micromips/dsp/msubu" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 11101010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "msubu";
    isa_mode = "micromips";
    volatile = true;
    excludes = ["mips32r6", "mips64r6"];
}

instruction "micromips/dsp/mthi" {
    architecture = "mips";
    operands = ["rs:gpr", "ac:dspacc"];
    encoding = "000000 00000 rs:5 ac:2 10000001 111100";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "mthi";
    isa_mode = "micromips";
    volatile = true;
    excludes = ["mips32r6", "mips64r6"];
}

instruction "micromips/dsp/mthlip" {
    architecture = "mips";
    operands = ["rs:gpr", "ac:dspacc"];
    encoding = "000000 00000 rs:5 ac:2 00001001 111100";
    features = ["dsp"];
    reads = ["rs", "hi", "lo", "dspcontrol"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "mthlip";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/mtlo" {
    architecture = "mips";
    operands = ["rs:gpr", "ac:dspacc"];
    encoding = "000000 00000 rs:5 ac:2 11000001 111100";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "mtlo";
    isa_mode = "micromips";
    volatile = true;
    excludes = ["mips32r6", "mips64r6"];
}

instruction "micromips/dsp/mul.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00000101101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "mul.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/mul_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 10000101101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "mul_s.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/muleq_s.w.phl" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0000100101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "muleq_s.w.phl";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/muleq_s.w.phr" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0001100101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "muleq_s.w.phr";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/muleu_s.ph.qbl" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0010010101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "muleu_s.ph.qbl";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/muleu_s.ph.qbr" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0011010101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "muleu_s.ph.qbr";
    isa_mode = "micromips";
}

instruction "micromips/dsp/mulq_rs.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0100010101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "mulq_rs.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/mulq_rs.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0110010101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "mulq_rs.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/mulq_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0101010101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "mulq_s.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/mulq_s.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0111010101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "mulq_s.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/mulsa.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 10110010 111100";
    features = ["dspr2"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "mulsa.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/mulsaq_s.w.ph" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 11110010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "mulsaq_s.w.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/mult" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 00110010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "mult";
    isa_mode = "micromips";
    volatile = true;
    excludes = ["mips32r6", "mips64r6"];
}

instruction "micromips/dsp/multu" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 01110010 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "multu";
    isa_mode = "micromips";
    volatile = true;
    excludes = ["mips32r6", "mips64r6"];
}

instruction "micromips/dsp/packrl.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0110101101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "packrl.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/pick.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1000101101";
    features = ["dsp"];
    reads = ["rs", "rt", "dspcontrol"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "pick.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/pick.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0111101101";
    features = ["dsp"];
    reads = ["rs", "rt", "dspcontrol"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "pick.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/preceq.w.phl" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0101000100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "preceq.w.phl";
    isa_mode = "micromips";
}

instruction "micromips/dsp/preceq.w.phr" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0110000100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "preceq.w.phr";
    isa_mode = "micromips";
}

instruction "micromips/dsp/precequ.ph.qbl" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0111000100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "precequ.ph.qbl";
    isa_mode = "micromips";
}

instruction "micromips/dsp/precequ.ph.qbla" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0111001100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "precequ.ph.qbla";
    isa_mode = "micromips";
}

instruction "micromips/dsp/precequ.ph.qbr" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 1001000100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "precequ.ph.qbr";
    isa_mode = "micromips";
}

instruction "micromips/dsp/precequ.ph.qbra" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 1001001100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "precequ.ph.qbra";
    isa_mode = "micromips";
}

instruction "micromips/dsp/preceu.ph.qbl" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 1011000100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "preceu.ph.qbl";
    isa_mode = "micromips";
}

instruction "micromips/dsp/preceu.ph.qbla" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 1011001100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "preceu.ph.qbla";
    isa_mode = "micromips";
}

instruction "micromips/dsp/preceu.ph.qbr" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 1101000100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "preceu.ph.qbr";
    isa_mode = "micromips";
}

instruction "micromips/dsp/preceu.ph.qbra" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 1101001100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "preceu.ph.qbra";
    isa_mode = "micromips";
}

instruction "micromips/dsp/precr.qb.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0001101101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "precr.qb.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/precr_sra.ph.w" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "000000 rt:5 rs:5 sa:5 01111001101";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
    mnemonic = "precr_sra.ph.w";
    isa_mode = "micromips";
}

instruction "micromips/dsp/precr_sra_r.ph.w" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "000000 rt:5 rs:5 sa:5 11111001101";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
    mnemonic = "precr_sra_r.ph.w";
    isa_mode = "micromips";
}

instruction "micromips/dsp/precrq.ph.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0011101101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "precrq.ph.w";
    isa_mode = "micromips";
}

instruction "micromips/dsp/precrq.qb.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0010101101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "precrq.qb.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/precrqu_s.qb.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0101101101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "precrqu_s.qb.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/precrq_rs.ph.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 0100101101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "precrq_rs.ph.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/prepend" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "000000 rt:5 rs:5 sa:5 0 1001010101";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rt"];
    mnemonic = "prepend";
    isa_mode = "micromips";
}

instruction "micromips/dsp/rddsp" {
    architecture = "mips";
    operands = ["rt:gpr", "mask:u7"];
    encoding = "000000 rt:5 mask:7 00011001 111100";
    features = ["dsp"];
    reads = ["dspcontrol"];
    writes = ["rt"];
    mnemonic = "rddsp";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/rddsp/all" {
    architecture = "mips";
    operands = ["rt:gpr"];
    encoding = "000000 rt:5 0111111 00011001 111100";
    features = ["dsp"];
    reads = ["dspcontrol"];
    writes = ["rt"];
    mnemonic = "rddsp";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/repl.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "immediate:s10"];
    encoding = "000000 immediate:10 rd:5 0 0000111101";
    features = ["dsp"];
    writes = ["rd"];
    mnemonic = "repl.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/repl.qb" {
    architecture = "mips";
    operands = ["rt:gpr", "immediate:u8"];
    encoding = "000000 rt:5 immediate:8 0 010111 111100";
    features = ["dsp"];
    writes = ["rt"];
    mnemonic = "repl.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/replv.ph" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0000001100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "replv.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/replv.qb" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0001001100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "replv.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shilov" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr"];
    encoding = "000000 00000 rs:5 ac:2 01001001 111100";
    features = ["dsp"];
    reads = ["rs", "hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "shilov";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/shll.ph" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u4"];
    encoding = "000000 rt:5 rs:5 sa:4 001110110101";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt", "dspcontrol"];
    mnemonic = "shll.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/shll_s.ph" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u4"];
    encoding = "000000 rt:5 rs:5 sa:4 101110110101";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt", "dspcontrol"];
    mnemonic = "shll_s.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/shllv.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01110001101";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shllv.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shllv_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 11110001101";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shllv_s.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shllv.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1110010101";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shllv.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shllv_s.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1111010101";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shllv_s.w";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shll_s.w" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "000000 rt:5 rs:5 sa:5 0 1111110101";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt", "dspcontrol"];
    mnemonic = "shll_s.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/shra.qb" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u3"];
    encoding = "000000 rt:5 rs:5 sa:3 0000111 111100";
    features = ["dspr2"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "shra.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shra_r.qb" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u3"];
    encoding = "000000 rt:5 rs:5 sa:3 1000111 111100";
    features = ["dspr2"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "shra_r.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shrav.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00110001101";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shrav.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shrav_r.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 10110001101";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shrav_r.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shrav.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 00111001101";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shrav.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shrav_r.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 10111001101";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shrav_r.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shrav_r.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1011010101";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shrav_r.w";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shra_r.w" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u5"];
    encoding = "000000 rt:5 rs:5 sa:5 0 1011110101";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "shra_r.w";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shrl.ph" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u4"];
    encoding = "000000 rt:5 rs:5 sa:4 001111 111100";
    features = ["dspr2"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "shrl.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shrlv.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1100010101";
    features = ["dspr2"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shrlv.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shrlv.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1101010101";
    features = ["dsp"];
    reads = ["rt", "rs"];
    writes = ["rd"];
    mnemonic = "shrlv.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/subq.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01000001101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "subq.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/subq_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 11000001101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "subq_s.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/subq_s.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 0 1101000101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "subq_s.w";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/subqh.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01001001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "subqh.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/subqh_r.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 11001001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "subqh_r.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/subqh.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01010001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "subqh.w";
    isa_mode = "micromips";
}

instruction "micromips/dsp/subqh_r.w" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 11010001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "subqh_r.w";
    isa_mode = "micromips";
}

instruction "micromips/dsp/subu.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01100001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "subu.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/subu_s.ph" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 11100001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "subu_s.ph";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/subu.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01011001101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "subu.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/subu_s.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 11011001101";
    features = ["dsp"];
    reads = ["rs", "rt"];
    writes = ["rd", "dspcontrol"];
    mnemonic = "subu_s.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/subuh.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 01101001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "subuh.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/subuh_r.qb" {
    architecture = "mips";
    operands = ["rd:gpr", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 rd:5 11101001101";
    features = ["dspr2"];
    reads = ["rs", "rt"];
    writes = ["rd"];
    mnemonic = "subuh_r.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/wrdsp" {
    architecture = "mips";
    operands = ["rt:gpr", "mask:u7"];
    encoding = "000000 rt:5 mask:7 01011001 111100";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["dspcontrol"];
    mnemonic = "wrdsp";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/wrdsp/all" {
    architecture = "mips";
    operands = ["rt:gpr"];
    encoding = "000000 rt:5 0111111 01011001 111100";
    features = ["dsp"];
    reads = ["rt"];
    writes = ["dspcontrol"];
    mnemonic = "wrdsp";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/maq_s.w.phl" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 01101001 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "maq_s.w.phl";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/maq_sa.w.phl" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 11101001 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "maq_sa.w.phl";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/maq_s.w.phr" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 00101001 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "maq_s.w.phr";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/maq_sa.w.phr" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr", "rt:gpr"];
    encoding = "000000 rt:5 rs:5 ac:2 10101001 111100";
    features = ["dsp"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    mnemonic = "maq_sa.w.phr";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/raddu.w.qb" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 1111000100 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "raddu.w.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shilo" {
    architecture = "mips";
    operands = ["ac:dspacc", "shift:s6"];
    encoding = "000000 0000 shift:6 ac:2 0000 0000011101";
    features = ["dsp"];
    reads = ["hi", "lo"];
    writes = ["hi", "lo"];
    mnemonic = "shilo";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/shll.qb" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u3"];
    encoding = "000000 rt:5 rs:5 sa:3 0100001 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt", "dspcontrol"];
    mnemonic = "shll.qb";
    isa_mode = "micromips";
    volatile = true;
}

instruction "micromips/dsp/shrl.qb" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u3"];
    encoding = "000000 rt:5 rs:5 sa:3 1100001 111100";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "shrl.qb";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shra.ph" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u4"];
    encoding = "000000 rt:5 rs:5 sa:4 001100110101";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "shra.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/shra_r.ph" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr", "sa:u4"];
    encoding = "000000 rt:5 rs:5 sa:4 011100110101";
    features = ["dsp"];
    reads = ["rs"];
    writes = ["rt"];
    mnemonic = "shra_r.ph";
    isa_mode = "micromips";
}

instruction "micromips/dsp/insv" {
    architecture = "mips";
    operands = ["rt:gpr", "rs:gpr"];
    encoding = "000000 rt:5 rs:5 0100000100 111100";
    features = ["dsp"];
    reads = ["rt", "rs", "dspcontrol"];
    writes = ["rt"];
    mnemonic = "insv";
    isa_mode = "micromips";
    volatile = true;
}

# MIPS64 DSP Module, Revision 3.02, table 5.15. These forms are
# listed in section 2.3 of the Loongson 3A2000/3B2000 manual.

instruction "dpau.h.obl" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr64", "rt:gpr64"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00011 110100";
    features = ["dsp64"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "dpau.h.obr" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr64", "rt:gpr64"];
    encoding = "011111 rs:5 rt:5 000 ac:2 00111 110100";
    features = ["dsp64"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo"];
    volatile = true;
}

instruction "dpaq_sa.l.pw" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr64", "rt:gpr64"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01100 110100";
    features = ["dsp64"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "dpsq_sa.l.pw" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr64", "rt:gpr64"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01101 110100";
    features = ["dsp64"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

instruction "mulsaq_s.l.pw" {
    architecture = "mips";
    operands = ["ac:dspacc", "rs:gpr64", "rt:gpr64"];
    encoding = "011111 rs:5 rt:5 000 ac:2 01110 110100";
    features = ["dsp64"];
    reads = ["rs", "rt", "hi", "lo"];
    writes = ["hi", "lo", "dspcontrol"];
    volatile = true;
}

# STLS2F01 User Manual UM0447, Appendix B.

instruction "madd.s/loongson" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "011100 10000 ft:5 fs:5 fd:5 011000";
    features = ["loongson-fma"];
    reads = ["fd", "fs", "ft", "fcsr"];
    writes = ["fd", "fcsr"];
    mnemonic = "madd.s";
}

instruction "msub.s/loongson" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "011100 10000 ft:5 fs:5 fd:5 011001";
    features = ["loongson-fma"];
    reads = ["fd", "fs", "ft", "fcsr"];
    writes = ["fd", "fcsr"];
    mnemonic = "msub.s";
}

instruction "nmadd.s/loongson" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "011100 10000 ft:5 fs:5 fd:5 011010";
    features = ["loongson-fma"];
    reads = ["fd", "fs", "ft", "fcsr"];
    writes = ["fd", "fcsr"];
    mnemonic = "nmadd.s";
}

instruction "nmsub.s/loongson" {
    architecture = "mips";
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "011100 10000 ft:5 fs:5 fd:5 011011";
    features = ["loongson-fma"];
    reads = ["fd", "fs", "ft", "fcsr"];
    writes = ["fd", "fcsr"];
    mnemonic = "nmsub.s";
}

instruction "madd.d/loongson" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "011100 10001 ft:5 fs:5 fd:5 011000";
    features = ["loongson-fma"];
    reads = ["fd", "fs", "ft", "fcsr"];
    writes = ["fd", "fcsr"];
    mnemonic = "madd.d";
}

instruction "msub.d/loongson" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "011100 10001 ft:5 fs:5 fd:5 011001";
    features = ["loongson-fma"];
    reads = ["fd", "fs", "ft", "fcsr"];
    writes = ["fd", "fcsr"];
    mnemonic = "msub.d";
}

instruction "nmadd.d/loongson" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "011100 10001 ft:5 fs:5 fd:5 011010";
    features = ["loongson-fma"];
    reads = ["fd", "fs", "ft", "fcsr"];
    writes = ["fd", "fcsr"];
    mnemonic = "nmadd.d";
}

instruction "nmsub.d/loongson" {
    architecture = "mips";
    operands = ["fd:fpr64", "fs:fpr64", "ft:fpr64"];
    encoding = "011100 10001 ft:5 fs:5 fd:5 011011";
    features = ["loongson-fma"];
    reads = ["fd", "fs", "ft", "fcsr"];
    writes = ["fd", "fcsr"];
    mnemonic = "nmsub.d";
}

# Emotion Engine single-precision operations.

instruction "ee/sqrt.s" {
    architecture = "mips";
    mnemonic = "sqrt.s";
    features = ["ee-fpu"];
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 fs:5 00000 fd:5 000100";
    reads = ["fs"];
    writes = ["fd"];
    builtin = "sqrt";
}

instruction "ee/rsqrt.s" {
    architecture = "mips";
    mnemonic = "rsqrt.s";
    features = ["ee-fpu"];
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 010110";
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "ee/trunc.w.s" {
    architecture = "mips";
    mnemonic = "trunc.w.s";
    features = ["ee-fpu"];
    operands = ["fd:fpr32", "fs:fpr32"];
    encoding = "010001 10000 00000 fs:5 fd:5 100100";
    reads = ["fs"];
    writes = ["fd"];
}

instruction "ee/c.lt.s" {
    architecture = "mips";
    mnemonic = "c.lt.s";
    features = ["ee-fpu"];
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 110100";
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "ee/c.le.s" {
    architecture = "mips";
    mnemonic = "c.le.s";
    features = ["ee-fpu"];
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 110110";
    reads = ["fs", "ft"];
    writes = ["fcsr"];
    hazards = ["condition-write"];
}

instruction "ee/adda.s" {
    architecture = "mips";
    mnemonic = "adda.s";
    features = ["ee-fpu"];
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 011000";
    reads = ["fs", "ft"];
    writes = ["facc"];
    volatile = true;
}

instruction "ee/suba.s" {
    architecture = "mips";
    mnemonic = "suba.s";
    features = ["ee-fpu"];
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 011001";
    reads = ["fs", "ft"];
    writes = ["facc"];
    volatile = true;
}

instruction "ee/mula.s" {
    architecture = "mips";
    mnemonic = "mula.s";
    features = ["ee-fpu"];
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 011010";
    reads = ["fs", "ft"];
    writes = ["facc"];
    volatile = true;
}

instruction "ee/madd.s" {
    architecture = "mips";
    mnemonic = "madd.s";
    features = ["ee-fpu"];
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 011100";
    reads = ["fs", "ft", "facc"];
    writes = ["fd"];
    volatile = true;
}

instruction "ee/msub.s" {
    architecture = "mips";
    mnemonic = "msub.s";
    features = ["ee-fpu"];
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 011101";
    reads = ["fs", "ft", "facc"];
    writes = ["fd"];
    volatile = true;
}

instruction "ee/madda.s" {
    architecture = "mips";
    mnemonic = "madda.s";
    features = ["ee-fpu"];
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 011110";
    reads = ["fs", "ft", "facc"];
    writes = ["facc"];
    volatile = true;
}

instruction "ee/msuba.s" {
    architecture = "mips";
    mnemonic = "msuba.s";
    features = ["ee-fpu"];
    operands = ["fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 00000 011111";
    reads = ["fs", "ft", "facc"];
    writes = ["facc"];
    volatile = true;
}

instruction "ee/max.s" {
    architecture = "mips";
    mnemonic = "max.s";
    features = ["ee-fpu"];
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 101000";
    reads = ["fs", "ft"];
    writes = ["fd"];
}

instruction "ee/min.s" {
    architecture = "mips";
    mnemonic = "min.s";
    features = ["ee-fpu"];
    operands = ["fd:fpr32", "fs:fpr32", "ft:fpr32"];
    encoding = "010001 10000 ft:5 fs:5 fd:5 101001";
    reads = ["fs", "ft"];
    writes = ["fd"];
}
