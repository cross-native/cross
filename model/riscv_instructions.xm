# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# RISC-V ISA, volumes I and II. Branch fields count halfwords.
# The encoded displacement of a compact access counts access units.

# Base integer instructions, including the RV64 word operations.
instruction "lui" {
    architecture = "riscv";
    operands = ["d:gpr", "imm:u20"];
    encoding = "imm:20 d:5 0110111";
    writes = ["d"];
    builtin = false;
}

instruction "auipc" {
    architecture = "riscv";
    operands = ["d:gpr", "imm:u20"];
    encoding = "imm:20 d:5 0010111";
    writes = ["d"];
    builtin = false;
}

instruction "jal" {
    architecture = "riscv";
    operands = ["d:gpr", "dst:b20"];
    encoding = "dst[19] dst[9:0] dst[10] dst[18:11] d:5 1101111";
    writes = ["d"];
    control = "jump";
    builtin = false;
}

instruction "jalr" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:s12"];
    encoding = "imm:12 a:5 000 d:5 1100111";
    reads = ["a"];
    writes = ["d"];
    control = "exit";
    builtin = false;
}

instruction "beq" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr", "dst:b12"];
    encoding = "dst[11] dst[9:4] s:5 a:5 000 dst[3:0] dst[10] 1100011";
    reads = ["a", "s"];
    control = "branch";
    builtin = false;
}

instruction "bne" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr", "dst:b12"];
    encoding = "dst[11] dst[9:4] s:5 a:5 001 dst[3:0] dst[10] 1100011";
    reads = ["a", "s"];
    control = "branch";
    builtin = false;
}

instruction "blt" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr", "dst:b12"];
    encoding = "dst[11] dst[9:4] s:5 a:5 100 dst[3:0] dst[10] 1100011";
    reads = ["a", "s"];
    control = "branch";
    builtin = false;
}

instruction "bge" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr", "dst:b12"];
    encoding = "dst[11] dst[9:4] s:5 a:5 101 dst[3:0] dst[10] 1100011";
    reads = ["a", "s"];
    control = "branch";
    builtin = false;
}

instruction "bltu" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr", "dst:b12"];
    encoding = "dst[11] dst[9:4] s:5 a:5 110 dst[3:0] dst[10] 1100011";
    reads = ["a", "s"];
    control = "branch";
    builtin = false;
}

instruction "bgeu" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr", "dst:b12"];
    encoding = "dst[11] dst[9:4] s:5 a:5 111 dst[3:0] dst[10] 1100011";
    reads = ["a", "s"];
    control = "branch";
    builtin = false;
}

instruction "lb" {
    architecture = "riscv";
    operands = ["d:gpr", "m:mem"];
    encoding = "m.offset:12 m.base:5 000 d:5 0000011";
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "lh" {
    architecture = "riscv";
    operands = ["d:gpr", "m:mem"];
    encoding = "m.offset:12 m.base:5 001 d:5 0000011";
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "lw" {
    architecture = "riscv";
    operands = ["d:gpr", "m:mem"];
    encoding = "m.offset:12 m.base:5 010 d:5 0000011";
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "ld" {
    architecture = "riscv";
    operands = ["d:gpr", "m:mem"];
    encoding = "m.offset:12 m.base:5 011 d:5 0000011";
    excludes = ["rv32"];
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "lbu" {
    architecture = "riscv";
    operands = ["d:gpr", "m:mem"];
    encoding = "m.offset:12 m.base:5 100 d:5 0000011";
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "lhu" {
    architecture = "riscv";
    operands = ["d:gpr", "m:mem"];
    encoding = "m.offset:12 m.base:5 101 d:5 0000011";
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "lwu" {
    architecture = "riscv";
    operands = ["d:gpr", "m:mem"];
    encoding = "m.offset:12 m.base:5 110 d:5 0000011";
    excludes = ["rv32"];
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "sb" {
    architecture = "riscv";
    operands = ["s:gpr", "m:mem"];
    encoding = "m.offset[11:5] s:5 m.base:5 000 m.offset[4:0] 0100011";
    reads = ["s"];
    writes = ["memory"];
    builtin = false;
}

instruction "sh" {
    architecture = "riscv";
    operands = ["s:gpr", "m:mem"];
    encoding = "m.offset[11:5] s:5 m.base:5 001 m.offset[4:0] 0100011";
    reads = ["s"];
    writes = ["memory"];
    builtin = false;
}

instruction "sw" {
    architecture = "riscv";
    operands = ["s:gpr", "m:mem"];
    encoding = "m.offset[11:5] s:5 m.base:5 010 m.offset[4:0] 0100011";
    reads = ["s"];
    writes = ["memory"];
    builtin = false;
}

instruction "sd" {
    architecture = "riscv";
    operands = ["s:gpr", "m:mem"];
    encoding = "m.offset[11:5] s:5 m.base:5 011 m.offset[4:0] 0100011";
    excludes = ["rv32"];
    reads = ["s"];
    writes = ["memory"];
    builtin = false;
}

instruction "add" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 000 d:5 0110011";
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "addi" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:s12"];
    encoding = "imm:12 a:5 000 d:5 0010011";
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "addw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 000 d:5 0111011";
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "addiw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:s12"];
    encoding = "imm:12 a:5 000 d:5 0011011";
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "sll" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 001 d:5 0110011";
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "slli" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u6"];
    encoding = "000000 imm:6 a:5 001 d:5 0010011";
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "sllw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 001 d:5 0111011";
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "slliw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u5"];
    encoding = "0000000 imm:5 a:5 001 d:5 0011011";
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "slt" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 010 d:5 0110011";
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "slti" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:s12"];
    encoding = "imm:12 a:5 010 d:5 0010011";
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "sltu" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 011 d:5 0110011";
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "sltiu" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:s12"];
    encoding = "imm:12 a:5 011 d:5 0010011";
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "xor" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 100 d:5 0110011";
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "xori" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:s12"];
    encoding = "imm:12 a:5 100 d:5 0010011";
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "srl" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 101 d:5 0110011";
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "srli" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u6"];
    encoding = "000000 imm:6 a:5 101 d:5 0010011";
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "srlw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 101 d:5 0111011";
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "srliw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u5"];
    encoding = "0000000 imm:5 a:5 101 d:5 0011011";
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "or" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 110 d:5 0110011";
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "ori" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:s12"];
    encoding = "imm:12 a:5 110 d:5 0010011";
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "and" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000000 s:5 a:5 111 d:5 0110011";
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "andi" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:s12"];
    encoding = "imm:12 a:5 111 d:5 0010011";
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "sub" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0100000 s:5 a:5 000 d:5 0110011";
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "subw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0100000 s:5 a:5 000 d:5 0111011";
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "sra" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0100000 s:5 a:5 101 d:5 0110011";
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "sraw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0100000 s:5 a:5 101 d:5 0111011";
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "srai" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u6"];
    encoding = "010000 imm:6 a:5 101 d:5 0010011";
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "sraiw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u5"];
    encoding = "0100000 imm:5 a:5 101 d:5 0011011";
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "fence" {
    architecture = "riscv";
    operands = ["pred:fence", "succ:fence"];
    encoding = "0000 pred:4 succ:4 00000 000 00000 0001111";
    reads = ["memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "fence.tso" {
    architecture = "riscv";
    encoding = "10000011001100000000000000001111";
    reads = ["memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "fence.i" {
    architecture = "riscv";
    encoding = "00000000000000000001000000001111";
    features = ["zifencei"];
    reads = ["memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "ecall" {
    architecture = "riscv";
    encoding = "00000000000000000000000001110011";
    builtin = false;
}

instruction "ebreak" {
    architecture = "riscv";
    encoding = "00000000000100000000000001110011";
    control = "trap";
    builtin = false;
}

instruction "csrrw" {
    architecture = "riscv";
    operands = ["d:gpr", "csr:csr", "a:gpr"];
    encoding = "csr:12 a:5 001 d:5 1110011";
    features = ["zicsr"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "csrrwi" {
    architecture = "riscv";
    operands = ["d:gpr", "csr:csr", "imm:u5"];
    encoding = "csr:12 imm:5 101 d:5 1110011";
    features = ["zicsr"];
    writes = ["d"];
    builtin = false;
}

instruction "csrrs" {
    architecture = "riscv";
    operands = ["d:gpr", "csr:csr", "a:gpr"];
    encoding = "csr:12 a:5 010 d:5 1110011";
    features = ["zicsr"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "csrrsi" {
    architecture = "riscv";
    operands = ["d:gpr", "csr:csr", "imm:u5"];
    encoding = "csr:12 imm:5 110 d:5 1110011";
    features = ["zicsr"];
    writes = ["d"];
    builtin = false;
}

instruction "csrrc" {
    architecture = "riscv";
    operands = ["d:gpr", "csr:csr", "a:gpr"];
    encoding = "csr:12 a:5 011 d:5 1110011";
    features = ["zicsr"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "csrrci" {
    architecture = "riscv";
    operands = ["d:gpr", "csr:csr", "imm:u5"];
    encoding = "csr:12 imm:5 111 d:5 1110011";
    features = ["zicsr"];
    writes = ["d"];
    builtin = false;
}

# M, Zmmul, Zaamo, Zalrsc, Zacas, Zabha and Zawrs.
instruction "mul" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 000 d:5 0110011";
    features = ["zmmul"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mulw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 000 d:5 0111011";
    features = ["zmmul"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mulh" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 001 d:5 0110011";
    features = ["zmmul"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mulhsu" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 010 d:5 0110011";
    features = ["zmmul"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mulhu" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 011 d:5 0110011";
    features = ["zmmul"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "div" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 100 d:5 0110011";
    features = ["m"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "divw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 100 d:5 0111011";
    features = ["m"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "divu" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 101 d:5 0110011";
    features = ["m"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "divuw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 101 d:5 0111011";
    features = ["m"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "rem" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 110 d:5 0110011";
    features = ["m"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "remw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 110 d:5 0111011";
    features = ["m"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "remu" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 111 d:5 0110011";
    features = ["m"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "remuw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000001 s:5 a:5 111 d:5 0111011";
    features = ["m"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "lr.w" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base", "order:u2"];
    encoding = "00010 order:2 00000 z.base:5 010 d:5 0101111";
    features = ["zalrsc"];
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "lr.d" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base", "order:u2"];
    encoding = "00010 order:2 00000 z.base:5 011 d:5 0101111";
    features = ["zalrsc"];
    excludes = ["rv32"];
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "sc.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00011 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zalrsc"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "sc.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00011 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zalrsc"];
    excludes = ["rv32"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoswap.b" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00001 order:2 s:5 z.base:5 000 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoswap.h" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00001 order:2 s:5 z.base:5 001 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoswap.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00001 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zaamo"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoswap.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00001 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zaamo"];
    excludes = ["rv32"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoadd.b" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00000 order:2 s:5 z.base:5 000 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoadd.h" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00000 order:2 s:5 z.base:5 001 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoadd.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00000 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zaamo"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoadd.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00000 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zaamo"];
    excludes = ["rv32"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoxor.b" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00100 order:2 s:5 z.base:5 000 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoxor.h" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00100 order:2 s:5 z.base:5 001 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoxor.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00100 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zaamo"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoxor.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00100 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zaamo"];
    excludes = ["rv32"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoand.b" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "01100 order:2 s:5 z.base:5 000 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoand.h" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "01100 order:2 s:5 z.base:5 001 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoand.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "01100 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zaamo"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoand.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "01100 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zaamo"];
    excludes = ["rv32"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoor.b" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "01000 order:2 s:5 z.base:5 000 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoor.h" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "01000 order:2 s:5 z.base:5 001 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoor.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "01000 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zaamo"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amoor.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "01000 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zaamo"];
    excludes = ["rv32"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomin.b" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "10000 order:2 s:5 z.base:5 000 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomin.h" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "10000 order:2 s:5 z.base:5 001 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomin.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "10000 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zaamo"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomin.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "10000 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zaamo"];
    excludes = ["rv32"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomax.b" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "10100 order:2 s:5 z.base:5 000 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomax.h" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "10100 order:2 s:5 z.base:5 001 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomax.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "10100 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zaamo"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomax.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "10100 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zaamo"];
    excludes = ["rv32"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amominu.b" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "11000 order:2 s:5 z.base:5 000 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amominu.h" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "11000 order:2 s:5 z.base:5 001 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amominu.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "11000 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zaamo"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amominu.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "11000 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zaamo"];
    excludes = ["rv32"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomaxu.b" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "11100 order:2 s:5 z.base:5 000 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomaxu.h" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "11100 order:2 s:5 z.base:5 001 d:5 0101111";
    features = ["zabha"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomaxu.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "11100 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zaamo"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amomaxu.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "11100 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zaamo"];
    excludes = ["rv32"];
    reads = ["s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amocas.b" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00101 order:2 s:5 z.base:5 000 d:5 0101111";
    features = ["zacas"];
    reads = ["d", "s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amocas.h" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00101 order:2 s:5 z.base:5 001 d:5 0101111";
    features = ["zacas"];
    reads = ["d", "s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amocas.w" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00101 order:2 s:5 z.base:5 010 d:5 0101111";
    features = ["zacas"];
    reads = ["d", "s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amocas.d" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00101 order:2 s:5 z.base:5 011 d:5 0101111";
    features = ["zacas"];
    reads = ["d", "s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "amocas.q" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr", "z:base", "order:u2"];
    encoding = "00101 order:2 s:5 z.base:5 100 d:5 0101111";
    features = ["zacas"];
    excludes = ["rv32"];
    reads = ["d", "s", "memory"];
    writes = ["d", "memory"];
    builtin = false;
}

instruction "wrs.nto" {
    architecture = "riscv";
    encoding = "00000000110100000000000001110011";
    features = ["zawrs"];
    builtin = false;
}

instruction "wrs.sto" {
    architecture = "riscv";
    encoding = "00000001110100000000000001110011";
    features = ["zawrs"];
    builtin = false;
}

# F, D, Zfhmin, Zfh and Zfa.
instruction "flw" {
    architecture = "riscv";
    operands = ["fd:fpr", "m:mem"];
    encoding = "m.offset:12 m.base:5 010 fd:5 0000111";
    features = ["f"];
    reads = ["memory"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsw" {
    architecture = "riscv";
    operands = ["fs:fpr", "m:mem"];
    encoding = "m.offset[11:5] fs:5 m.base:5 010 m.offset[4:0] 0100111";
    features = ["f"];
    reads = ["fs"];
    writes = ["memory"];
    builtin = false;
}

instruction "fmadd.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 00 fs:5 fa:5 rm:3 fd:5 1000011";
    features = ["f"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmsub.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 00 fs:5 fa:5 rm:3 fd:5 1000111";
    features = ["f"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fnmsub.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 00 fs:5 fa:5 rm:3 fd:5 1001011";
    features = ["f"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fnmadd.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 00 fs:5 fa:5 rm:3 fd:5 1001111";
    features = ["f"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fadd.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0000000 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsub.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0000100 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmul.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0001000 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fdiv.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0001100 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsqrt.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0101100 00000 fa:5 rm:3 fd:5 1010011";
    features = ["f"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsgnj.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010000 fs:5 fa:5 000 fd:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsgnjn.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010000 fs:5 fa:5 001 fd:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsgnjx.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010000 fs:5 fa:5 010 fd:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmin.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010100 fs:5 fa:5 000 fd:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmax.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010100 fs:5 fa:5 001 fd:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fminm.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010100 fs:5 fa:5 010 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmaxm.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010100 fs:5 fa:5 011 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fle.s" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010000 fs:5 fa:5 000 d:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "flt.s" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010000 fs:5 fa:5 001 d:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "feq.s" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010000 fs:5 fa:5 010 d:5 1010011";
    features = ["f"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "fleq.s" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010000 fs:5 fa:5 100 d:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "fltq.s" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010000 fs:5 fa:5 101 d:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.w.s" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100000 00000 fa:5 rm:3 d:5 1010011";
    features = ["f"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.s.w" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101000 00000 a:5 rm:3 fd:5 1010011";
    features = ["f"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.wu.s" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100000 00001 fa:5 rm:3 d:5 1010011";
    features = ["f"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.s.wu" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101000 00001 a:5 rm:3 fd:5 1010011";
    features = ["f"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.l.s" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100000 00010 fa:5 rm:3 d:5 1010011";
    features = ["f"];
    excludes = ["rv32"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.s.l" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101000 00010 a:5 rm:3 fd:5 1010011";
    features = ["f"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.lu.s" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100000 00011 fa:5 rm:3 d:5 1010011";
    features = ["f"];
    excludes = ["rv32"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.s.lu" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101000 00011 a:5 rm:3 fd:5 1010011";
    features = ["f"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.s.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100000 00001 fa:5 rm:3 fd:5 1010011";
    features = ["d"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.s.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100000 00010 fa:5 rm:3 fd:5 1010011";
    features = ["zfhmin"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fclass.s" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr"];
    encoding = "1110000 00000 fa:5 001 d:5 1010011";
    features = ["f"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fmv.x.w" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr"];
    encoding = "1110000 00000 fa:5 000 d:5 1010011";
    features = ["f"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fmv.w.x" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr"];
    encoding = "1111000 00000 a:5 000 fd:5 1010011";
    features = ["f"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fli.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "imm:fli"];
    encoding = "1111000 00001 imm:5 000 fd:5 1010011";
    features = ["zfa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fround.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100000 00100 fa:5 rm:3 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "froundnx.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100000 00101 fa:5 rm:3 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fld" {
    architecture = "riscv";
    operands = ["fd:fpr", "m:mem"];
    encoding = "m.offset:12 m.base:5 011 fd:5 0000111";
    features = ["d"];
    reads = ["memory"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsd" {
    architecture = "riscv";
    operands = ["fs:fpr", "m:mem"];
    encoding = "m.offset[11:5] fs:5 m.base:5 011 m.offset[4:0] 0100111";
    features = ["d"];
    reads = ["fs"];
    writes = ["memory"];
    builtin = false;
}

instruction "fmadd.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 01 fs:5 fa:5 rm:3 fd:5 1000011";
    features = ["d"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmsub.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 01 fs:5 fa:5 rm:3 fd:5 1000111";
    features = ["d"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fnmsub.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 01 fs:5 fa:5 rm:3 fd:5 1001011";
    features = ["d"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fnmadd.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 01 fs:5 fa:5 rm:3 fd:5 1001111";
    features = ["d"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fadd.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0000001 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsub.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0000101 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmul.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0001001 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fdiv.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0001101 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsqrt.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0101101 00000 fa:5 rm:3 fd:5 1010011";
    features = ["d"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsgnj.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010001 fs:5 fa:5 000 fd:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsgnjn.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010001 fs:5 fa:5 001 fd:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsgnjx.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010001 fs:5 fa:5 010 fd:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmin.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010101 fs:5 fa:5 000 fd:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmax.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010101 fs:5 fa:5 001 fd:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fminm.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010101 fs:5 fa:5 010 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmaxm.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010101 fs:5 fa:5 011 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fle.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010001 fs:5 fa:5 000 d:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "flt.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010001 fs:5 fa:5 001 d:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "feq.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010001 fs:5 fa:5 010 d:5 1010011";
    features = ["d"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "fleq.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010001 fs:5 fa:5 100 d:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "fltq.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010001 fs:5 fa:5 101 d:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.w.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100001 00000 fa:5 rm:3 d:5 1010011";
    features = ["d"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.d.w" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101001 00000 a:5 rm:3 fd:5 1010011";
    features = ["d"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.wu.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100001 00001 fa:5 rm:3 d:5 1010011";
    features = ["d"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.d.wu" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101001 00001 a:5 rm:3 fd:5 1010011";
    features = ["d"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.l.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100001 00010 fa:5 rm:3 d:5 1010011";
    features = ["d"];
    excludes = ["rv32"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.d.l" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101001 00010 a:5 rm:3 fd:5 1010011";
    features = ["d"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.lu.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100001 00011 fa:5 rm:3 d:5 1010011";
    features = ["d"];
    excludes = ["rv32"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.d.lu" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101001 00011 a:5 rm:3 fd:5 1010011";
    features = ["d"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.d.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100001 00000 fa:5 rm:3 fd:5 1010011";
    features = ["d"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.d.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100001 00010 fa:5 rm:3 fd:5 1010011";
    features = ["zfhmin"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fclass.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr"];
    encoding = "1110001 00000 fa:5 001 d:5 1010011";
    features = ["d"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fmv.x.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr"];
    encoding = "1110001 00000 fa:5 000 d:5 1010011";
    features = ["d"];
    excludes = ["rv32"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fmv.d.x" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr"];
    encoding = "1111001 00000 a:5 000 fd:5 1010011";
    features = ["d"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fli.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "imm:fli"];
    encoding = "1111001 00001 imm:5 000 fd:5 1010011";
    features = ["zfa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fround.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100001 00100 fa:5 rm:3 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "froundnx.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100001 00101 fa:5 rm:3 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvtmod.w.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr"];
    encoding = "1100001 01000 fa:5 001 d:5 1010011";
    features = ["zfa"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fmvh.x.d" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr"];
    encoding = "1110001 00001 fa:5 000 d:5 1010011";
    features = ["zfa"];
    excludes = ["rv64"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fmvp.d.x" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "s:gpr"];
    encoding = "1011001 s:5 a:5 000 fd:5 1010011";
    features = ["zfa"];
    excludes = ["rv64"];
    reads = ["a", "s"];
    writes = ["fd"];
    builtin = false;
}

instruction "flh" {
    architecture = "riscv";
    operands = ["fd:fpr", "m:mem"];
    encoding = "m.offset:12 m.base:5 001 fd:5 0000111";
    features = ["zfhmin"];
    reads = ["memory"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsh" {
    architecture = "riscv";
    operands = ["fs:fpr", "m:mem"];
    encoding = "m.offset[11:5] fs:5 m.base:5 001 m.offset[4:0] 0100111";
    features = ["zfhmin"];
    reads = ["fs"];
    writes = ["memory"];
    builtin = false;
}

instruction "fmadd.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 10 fs:5 fa:5 rm:3 fd:5 1000011";
    features = ["zfh"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmsub.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 10 fs:5 fa:5 rm:3 fd:5 1000111";
    features = ["zfh"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fnmsub.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 10 fs:5 fa:5 rm:3 fd:5 1001011";
    features = ["zfh"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fnmadd.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "ft:fpr", "rm:rm"];
    encoding = "ft:5 10 fs:5 fa:5 rm:3 fd:5 1001111";
    features = ["zfh"];
    reads = ["fa", "fs", "ft"];
    writes = ["fd"];
    builtin = false;
}

instruction "fadd.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0000010 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsub.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0000110 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmul.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0001010 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fdiv.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr", "rm:rm"];
    encoding = "0001110 fs:5 fa:5 rm:3 fd:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsqrt.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0101110 00000 fa:5 rm:3 fd:5 1010011";
    features = ["zfh"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsgnj.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010010 fs:5 fa:5 000 fd:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsgnjn.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010010 fs:5 fa:5 001 fd:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fsgnjx.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010010 fs:5 fa:5 010 fd:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmin.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010110 fs:5 fa:5 000 fd:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmax.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010110 fs:5 fa:5 001 fd:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fminm.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010110 fs:5 fa:5 010 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fmaxm.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "fs:fpr"];
    encoding = "0010110 fs:5 fa:5 011 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["fd"];
    builtin = false;
}

instruction "fle.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010010 fs:5 fa:5 000 d:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "flt.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010010 fs:5 fa:5 001 d:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "feq.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010010 fs:5 fa:5 010 d:5 1010011";
    features = ["zfh"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "fleq.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010010 fs:5 fa:5 100 d:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "fltq.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "fs:fpr"];
    encoding = "1010010 fs:5 fa:5 101 d:5 1010011";
    features = ["zfa"];
    reads = ["fa", "fs"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.w.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100010 00000 fa:5 rm:3 d:5 1010011";
    features = ["zfh"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.h.w" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101010 00000 a:5 rm:3 fd:5 1010011";
    features = ["zfh"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.wu.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100010 00001 fa:5 rm:3 d:5 1010011";
    features = ["zfh"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.h.wu" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101010 00001 a:5 rm:3 fd:5 1010011";
    features = ["zfh"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.l.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100010 00010 fa:5 rm:3 d:5 1010011";
    features = ["zfh"];
    excludes = ["rv32"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.h.l" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101010 00010 a:5 rm:3 fd:5 1010011";
    features = ["zfh"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.lu.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr", "rm:rm"];
    encoding = "1100010 00011 fa:5 rm:3 d:5 1010011";
    features = ["zfh"];
    excludes = ["rv32"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fcvt.h.lu" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr", "rm:rm"];
    encoding = "1101010 00011 a:5 rm:3 fd:5 1010011";
    features = ["zfh"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.h.s" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100010 00000 fa:5 rm:3 fd:5 1010011";
    features = ["zfhmin"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fcvt.h.d" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100010 00001 fa:5 rm:3 fd:5 1010011";
    features = ["zfhmin"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fclass.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr"];
    encoding = "1110010 00000 fa:5 001 d:5 1010011";
    features = ["zfh"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fmv.x.h" {
    architecture = "riscv";
    operands = ["d:gpr", "fa:fpr"];
    encoding = "1110010 00000 fa:5 000 d:5 1010011";
    features = ["zfhmin"];
    reads = ["fa"];
    writes = ["d"];
    builtin = false;
}

instruction "fmv.h.x" {
    architecture = "riscv";
    operands = ["fd:fpr", "a:gpr"];
    encoding = "1111010 00000 a:5 000 fd:5 1010011";
    features = ["zfhmin"];
    reads = ["a"];
    writes = ["fd"];
    builtin = false;
}

instruction "fli.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "imm:fli"];
    encoding = "1111010 00001 imm:5 000 fd:5 1010011";
    features = ["zfa"];
    writes = ["fd"];
    builtin = false;
}

instruction "fround.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100010 00100 fa:5 rm:3 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

instruction "froundnx.h" {
    architecture = "riscv";
    operands = ["fd:fpr", "fa:fpr", "rm:rm"];
    encoding = "0100010 00101 fa:5 rm:3 fd:5 1010011";
    features = ["zfa"];
    reads = ["fa"];
    writes = ["fd"];
    builtin = false;
}

# Address generation, bit operations and conditional zero.
instruction "sh1add" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0010000 s:5 a:5 010 d:5 0110011";
    features = ["zba"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "sh1add.uw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0010000 s:5 a:5 010 d:5 0111011";
    features = ["zba"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "sh2add" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0010000 s:5 a:5 100 d:5 0110011";
    features = ["zba"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "sh2add.uw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0010000 s:5 a:5 100 d:5 0111011";
    features = ["zba"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "sh3add" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0010000 s:5 a:5 110 d:5 0110011";
    features = ["zba"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "sh3add.uw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0010000 s:5 a:5 110 d:5 0111011";
    features = ["zba"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "add.uw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000100 s:5 a:5 000 d:5 0111011";
    features = ["zba"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "slli.uw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u6"];
    encoding = "000010 imm:6 a:5 001 d:5 0011011";
    features = ["zba"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "andn" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0100000 s:5 a:5 111 d:5 0110011";
    features = ["zbb", "zbkb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "orn" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0100000 s:5 a:5 110 d:5 0110011";
    features = ["zbb", "zbkb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "xnor" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0100000 s:5 a:5 100 d:5 0110011";
    features = ["zbb", "zbkb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "clz" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011000000000 a:5 001 d:5 0010011";
    features = ["zbb"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "clzw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011000000000 a:5 001 d:5 0011011";
    features = ["zbb"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "ctz" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011000000001 a:5 001 d:5 0010011";
    features = ["zbb"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "ctzw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011000000001 a:5 001 d:5 0011011";
    features = ["zbb"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "cpop" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011000000010 a:5 001 d:5 0010011";
    features = ["zbb"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "cpopw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011000000010 a:5 001 d:5 0011011";
    features = ["zbb"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "min" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000101 s:5 a:5 100 d:5 0110011";
    features = ["zbb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "minu" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000101 s:5 a:5 101 d:5 0110011";
    features = ["zbb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "max" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000101 s:5 a:5 110 d:5 0110011";
    features = ["zbb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "maxu" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000101 s:5 a:5 111 d:5 0110011";
    features = ["zbb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "sext.b" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011000000100 a:5 001 d:5 0010011";
    features = ["zbb"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "sext.h" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011000000101 a:5 001 d:5 0010011";
    features = ["zbb"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "zext.h32" {
    architecture = "riscv";
    mnemonic = "zext.h";
    operands = ["d:gpr", "a:gpr"];
    encoding = "0000100 00000 a:5 100 d:5 0110011";
    features = ["zbb"];
    excludes = ["rv64"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "rev832" {
    architecture = "riscv";
    mnemonic = "rev8";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011010011000 a:5 101 d:5 0010011";
    features = ["zbb", "zbkb"];
    excludes = ["rv64"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "zext.h64" {
    architecture = "riscv";
    mnemonic = "zext.h";
    operands = ["d:gpr", "a:gpr"];
    encoding = "0000100 00000 a:5 100 d:5 0111011";
    features = ["zbb"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "rev864" {
    architecture = "riscv";
    mnemonic = "rev8";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011010111000 a:5 101 d:5 0010011";
    features = ["zbb", "zbkb"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "rol" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0110000 s:5 a:5 001 d:5 0110011";
    features = ["zbb", "zbkb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "rolw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0110000 s:5 a:5 001 d:5 0111011";
    features = ["zbb", "zbkb"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "ror" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0110000 s:5 a:5 101 d:5 0110011";
    features = ["zbb", "zbkb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "rorw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0110000 s:5 a:5 101 d:5 0111011";
    features = ["zbb", "zbkb"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "rori" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u6"];
    encoding = "011000 imm:6 a:5 101 d:5 0010011";
    features = ["zbb", "zbkb"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "roriw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u5"];
    encoding = "0110000 imm:5 a:5 101 d:5 0011011";
    features = ["zbb", "zbkb"];
    excludes = ["rv32"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "orc.b" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "001010000111 a:5 101 d:5 0010011";
    features = ["zbb"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "bclr" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0100100 s:5 a:5 001 d:5 0110011";
    features = ["zbs"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "bclri" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u6"];
    encoding = "010010 imm:6 a:5 001 d:5 0010011";
    features = ["zbs"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "bext" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0100100 s:5 a:5 101 d:5 0110011";
    features = ["zbs"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "bexti" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u6"];
    encoding = "010010 imm:6 a:5 101 d:5 0010011";
    features = ["zbs"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "binv" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0110100 s:5 a:5 001 d:5 0110011";
    features = ["zbs"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "binvi" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u6"];
    encoding = "011010 imm:6 a:5 001 d:5 0010011";
    features = ["zbs"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "bset" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0010100 s:5 a:5 001 d:5 0110011";
    features = ["zbs"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "bseti" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "imm:u6"];
    encoding = "001010 imm:6 a:5 001 d:5 0010011";
    features = ["zbs"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "pack" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000100 s:5 a:5 100 d:5 0110011";
    features = ["zbkb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "packh" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000100 s:5 a:5 111 d:5 0110011";
    features = ["zbkb"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "packw" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000100 s:5 a:5 100 d:5 0111011";
    features = ["zbkb"];
    excludes = ["rv32"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "brev8" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "011010000111 a:5 101 d:5 0010011";
    features = ["zbkb"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "zip" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "000010001111 a:5 001 d:5 0010011";
    features = ["zbkb"];
    excludes = ["rv64"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "unzip" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "000010001111 a:5 101 d:5 0010011";
    features = ["zbkb"];
    excludes = ["rv64"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "clmul" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000101 s:5 a:5 001 d:5 0110011";
    features = ["zbkc", "zbc"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "clmulr" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000101 s:5 a:5 010 d:5 0110011";
    features = ["zbc"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "clmulh" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000101 s:5 a:5 011 d:5 0110011";
    features = ["zbkc", "zbc"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "czero.eqz" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000111 s:5 a:5 101 d:5 0110011";
    features = ["zicond"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "czero.nez" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "0000111 s:5 a:5 111 d:5 0110011";
    features = ["zicond"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

# Hints, cache blocks and may-be-operations.
instruction "pause" {
    architecture = "riscv";
    encoding = "00000001000000000000000000001111";
    features = ["zihintpause"];
    builtin = false;
}

instruction "ntl.p1" {
    architecture = "riscv";
    encoding = "00000000001000000000000000110011";
    features = ["zihintntl"];
    builtin = false;
}

instruction "c.ntl.p1" {
    architecture = "riscv";
    encoding = "1001000000001010";
    features = ["zihintntl"];
    builtin = false;
}

instruction "ntl.pall" {
    architecture = "riscv";
    encoding = "00000000001100000000000000110011";
    features = ["zihintntl"];
    builtin = false;
}

instruction "c.ntl.pall" {
    architecture = "riscv";
    encoding = "1001000000001110";
    features = ["zihintntl"];
    builtin = false;
}

instruction "ntl.s1" {
    architecture = "riscv";
    encoding = "00000000010000000000000000110011";
    features = ["zihintntl"];
    builtin = false;
}

instruction "c.ntl.s1" {
    architecture = "riscv";
    encoding = "1001000000010010";
    features = ["zihintntl"];
    builtin = false;
}

instruction "ntl.all" {
    architecture = "riscv";
    encoding = "00000000010100000000000000110011";
    features = ["zihintntl"];
    builtin = false;
}

instruction "c.ntl.all" {
    architecture = "riscv";
    encoding = "1001000000010110";
    features = ["zihintntl"];
    builtin = false;
}

instruction "cbo.inval" {
    architecture = "riscv";
    operands = ["z:base"];
    encoding = "000000000000 z.base:5 010 00000 0001111";
    features = ["zicbom"];
    reads = ["memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "cbo.clean" {
    architecture = "riscv";
    operands = ["z:base"];
    encoding = "000000000001 z.base:5 010 00000 0001111";
    features = ["zicbom"];
    reads = ["memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "cbo.flush" {
    architecture = "riscv";
    operands = ["z:base"];
    encoding = "000000000010 z.base:5 010 00000 0001111";
    features = ["zicbom"];
    reads = ["memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "cbo.zero" {
    architecture = "riscv";
    operands = ["z:base"];
    encoding = "000000000100 z.base:5 010 00000 0001111";
    features = ["zicboz"];
    reads = ["memory"];
    writes = ["memory"];
    builtin = false;
}

instruction "prefetch.i" {
    architecture = "riscv";
    operands = ["m:prefetch"];
    encoding = "m.offset:7 00000 m.base:5 110 00000 0010011";
    features = ["zicbop"];
    builtin = false;
}

instruction "prefetch.r" {
    architecture = "riscv";
    operands = ["m:prefetch"];
    encoding = "m.offset:7 00001 m.base:5 110 00000 0010011";
    features = ["zicbop"];
    builtin = false;
}

instruction "prefetch.w" {
    architecture = "riscv";
    operands = ["m:prefetch"];
    encoding = "m.offset:7 00011 m.base:5 110 00000 0010011";
    features = ["zicbop"];
    builtin = false;
}

instruction "mop.r.0" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100000011100 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.1" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100000011101 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.2" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100000011110 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.3" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100000011111 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.4" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100001011100 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.5" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100001011101 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.6" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100001011110 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.7" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100001011111 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.8" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100010011100 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.9" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100010011101 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.10" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100010011110 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.11" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100010011111 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.12" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100011011100 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.13" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100011011101 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.14" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100011011110 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.15" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "100011011111 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.16" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110000011100 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.17" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110000011101 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.18" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110000011110 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.19" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110000011111 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.20" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110001011100 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.21" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110001011101 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.22" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110001011110 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.23" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110001011111 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.24" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110010011100 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.25" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110010011101 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.26" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110010011110 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.27" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110010011111 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.28" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110011011100 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.29" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110011011101 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.30" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110011011110 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.r.31" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr"];
    encoding = "110011011111 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.rr.0" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "1000001 s:5 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.rr.1" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "1000011 s:5 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.rr.2" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "1000101 s:5 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.rr.3" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "1000111 s:5 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.rr.4" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "1100001 s:5 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.rr.5" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "1100011 s:5 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.rr.6" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "1100101 s:5 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "mop.rr.7" {
    architecture = "riscv";
    operands = ["d:gpr", "a:gpr", "s:gpr"];
    encoding = "1100111 s:5 a:5 100 d:5 1110011";
    features = ["zimop"];
    reads = ["a", "s"];
    writes = ["d"];
    builtin = false;
}

# Privileged architecture, including the H and Svinval instructions.
instruction "mret" {
    architecture = "riscv";
    encoding = "00110000001000000000000001110011";
    control = "exit";
    privileged = true;
    builtin = false;
}

instruction "sret" {
    architecture = "riscv";
    encoding = "00010000001000000000000001110011";
    control = "exit";
    privileged = true;
    builtin = false;
}

instruction "dret" {
    architecture = "riscv";
    encoding = "01111011001000000000000001110011";
    control = "exit";
    privileged = true;
    builtin = false;
}

instruction "wfi" {
    architecture = "riscv";
    encoding = "00010000010100000000000001110011";
    privileged = true;
    builtin = false;
}

instruction "mnret" {
    architecture = "riscv";
    encoding = "01110000001000000000000001110011";
    control = "exit";
    privileged = true;
    builtin = false;
}

instruction "sfence.w.inval" {
    architecture = "riscv";
    encoding = "00011000000000000000000001110011";
    features = ["svinval"];
    privileged = true;
    builtin = false;
}

instruction "sfence.inval.ir" {
    architecture = "riscv";
    encoding = "00011000000100000000000001110011";
    features = ["svinval"];
    privileged = true;
    builtin = false;
}

instruction "sctrclr" {
    architecture = "riscv";
    features = ["smctr", "ssctr"];
    encoding = "00010000010000000000000001110011";
    privileged = true;
    builtin = false;
}

instruction "sfence.vma" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr"];
    encoding = "0001001 s:5 a:5 000 00000 1110011";
    reads = ["a", "s"];
    privileged = true;
    builtin = false;
}

instruction "hfence.vvma" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr"];
    encoding = "0010001 s:5 a:5 000 00000 1110011";
    features = ["h"];
    reads = ["a", "s"];
    privileged = true;
    builtin = false;
}

instruction "hfence.gvma" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr"];
    encoding = "0110001 s:5 a:5 000 00000 1110011";
    features = ["h"];
    reads = ["a", "s"];
    privileged = true;
    builtin = false;
}

instruction "sinval.vma" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr"];
    encoding = "0001011 s:5 a:5 000 00000 1110011";
    features = ["svinval"];
    reads = ["a", "s"];
    privileged = true;
    builtin = false;
}

instruction "hinval.vvma" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr"];
    encoding = "0010011 s:5 a:5 000 00000 1110011";
    features = ["svinval"];
    reads = ["a", "s"];
    privileged = true;
    builtin = false;
}

instruction "hinval.gvma" {
    architecture = "riscv";
    operands = ["a:gpr", "s:gpr"];
    encoding = "0110011 s:5 a:5 000 00000 1110011";
    features = ["svinval"];
    reads = ["a", "s"];
    privileged = true;
    builtin = false;
}

instruction "hlv.b" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base"];
    encoding = "0110000 00000 z.base:5 100 d:5 1110011";
    features = ["h"];
    reads = ["memory"];
    writes = ["d"];
    privileged = true;
    builtin = false;
}

instruction "hlv.bu" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base"];
    encoding = "0110000 00001 z.base:5 100 d:5 1110011";
    features = ["h"];
    reads = ["memory"];
    writes = ["d"];
    privileged = true;
    builtin = false;
}

instruction "hsv.b" {
    architecture = "riscv";
    operands = ["s:gpr", "z:base"];
    encoding = "0110001 s:5 z.base:5 100 00000 1110011";
    features = ["h"];
    reads = ["s"];
    writes = ["memory"];
    privileged = true;
    builtin = false;
}

instruction "hlv.h" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base"];
    encoding = "0110010 00000 z.base:5 100 d:5 1110011";
    features = ["h"];
    reads = ["memory"];
    writes = ["d"];
    privileged = true;
    builtin = false;
}

instruction "hlv.hu" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base"];
    encoding = "0110010 00001 z.base:5 100 d:5 1110011";
    features = ["h"];
    reads = ["memory"];
    writes = ["d"];
    privileged = true;
    builtin = false;
}

instruction "hlvx.hu" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base"];
    encoding = "0110010 00011 z.base:5 100 d:5 1110011";
    features = ["h"];
    reads = ["memory"];
    writes = ["d"];
    privileged = true;
    builtin = false;
}

instruction "hsv.h" {
    architecture = "riscv";
    operands = ["s:gpr", "z:base"];
    encoding = "0110011 s:5 z.base:5 100 00000 1110011";
    features = ["h"];
    reads = ["s"];
    writes = ["memory"];
    privileged = true;
    builtin = false;
}

instruction "hlv.w" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base"];
    encoding = "0110100 00000 z.base:5 100 d:5 1110011";
    features = ["h"];
    reads = ["memory"];
    writes = ["d"];
    privileged = true;
    builtin = false;
}

instruction "hlv.wu" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base"];
    encoding = "0110100 00001 z.base:5 100 d:5 1110011";
    features = ["h"];
    excludes = ["rv32"];
    reads = ["memory"];
    writes = ["d"];
    privileged = true;
    builtin = false;
}

instruction "hlvx.wu" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base"];
    encoding = "0110100 00011 z.base:5 100 d:5 1110011";
    features = ["h"];
    reads = ["memory"];
    writes = ["d"];
    privileged = true;
    builtin = false;
}

instruction "hsv.w" {
    architecture = "riscv";
    operands = ["s:gpr", "z:base"];
    encoding = "0110101 s:5 z.base:5 100 00000 1110011";
    features = ["h"];
    reads = ["s"];
    writes = ["memory"];
    privileged = true;
    builtin = false;
}

instruction "hlv.d" {
    architecture = "riscv";
    operands = ["d:gpr", "z:base"];
    encoding = "0110110 00000 z.base:5 100 d:5 1110011";
    features = ["h"];
    excludes = ["rv32"];
    reads = ["memory"];
    writes = ["d"];
    privileged = true;
    builtin = false;
}

instruction "hsv.d" {
    architecture = "riscv";
    operands = ["s:gpr", "z:base"];
    encoding = "0110111 s:5 z.base:5 100 00000 1110011";
    features = ["h"];
    excludes = ["rv32"];
    reads = ["s"];
    writes = ["memory"];
    privileged = true;
    builtin = false;
}

# Zca, Zcf and Zcd.
instruction "c.addi4spn" {
    architecture = "riscv";
    operands = ["cd:cgpr", "imm:u8"];
    encoding = "000 imm[3:2] imm[7:4] imm[0] imm[1] cd:3 00";
    features = ["zca"];
    reads = ["x2"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.fld" {
    architecture = "riscv";
    operands = ["cf:cfpr", "m:cm8"];
    encoding = "001 m.offset[2:0] m.base:3 m.offset[4:3] cf:3 00";
    features = ["zcd"];
    reads = ["memory"];
    writes = ["cf"];
    builtin = false;
}

instruction "c.fldsp" {
    architecture = "riscv";
    operands = ["fd:fpr", "m:sp8"];
    encoding = "001 m.offset[2] fd:5 m.offset[1:0] m.offset[5:3] 10";
    features = ["zcd"];
    reads = ["memory"];
    writes = ["fd"];
    builtin = false;
}

instruction "c.fsd" {
    architecture = "riscv";
    operands = ["cx:cfpr", "m:cm8"];
    encoding = "101 m.offset[2:0] m.base:3 m.offset[4:3] cx:3 00";
    features = ["zcd"];
    reads = ["cx"];
    writes = ["memory"];
    builtin = false;
}

instruction "c.fsdsp" {
    architecture = "riscv";
    operands = ["fs:fpr", "m:sp8"];
    encoding = "101 m.offset[2:0] m.offset[5:3] fs:5 10";
    features = ["zcd"];
    reads = ["fs"];
    writes = ["memory"];
    builtin = false;
}

instruction "c.lw" {
    architecture = "riscv";
    operands = ["cd:cgpr", "m:cm4"];
    encoding = "010 m.offset[3:1] m.base:3 m.offset[0] m.offset[4] cd:3 00";
    features = ["zca"];
    reads = ["memory"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.lwsp" {
    architecture = "riscv";
    operands = ["d:gpr", "m:sp4"];
    encoding = "010 m.offset[3] d:5 m.offset[2:0] m.offset[5:4] 10";
    features = ["zca"];
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "c.sw" {
    architecture = "riscv";
    operands = ["cs:cgpr", "m:cm4"];
    encoding = "110 m.offset[3:1] m.base:3 m.offset[0] m.offset[4] cs:3 00";
    features = ["zca"];
    reads = ["cs"];
    writes = ["memory"];
    builtin = false;
}

instruction "c.swsp" {
    architecture = "riscv";
    operands = ["s:gpr", "m:sp4"];
    encoding = "110 m.offset[3:0] m.offset[5:4] s:5 10";
    features = ["zca"];
    reads = ["s"];
    writes = ["memory"];
    builtin = false;
}

instruction "c.flw" {
    architecture = "riscv";
    operands = ["cf:cfpr", "m:cm4"];
    encoding = "011 m.offset[3:1] m.base:3 m.offset[0] m.offset[4] cf:3 00";
    features = ["zcf"];
    excludes = ["rv64"];
    reads = ["memory"];
    writes = ["cf"];
    builtin = false;
}

instruction "c.flwsp" {
    architecture = "riscv";
    operands = ["fd:fpr", "m:sp4"];
    encoding = "011 m.offset[3] fd:5 m.offset[2:0] m.offset[5:4] 10";
    features = ["zcf"];
    excludes = ["rv64"];
    reads = ["memory"];
    writes = ["fd"];
    builtin = false;
}

instruction "c.fsw" {
    architecture = "riscv";
    operands = ["cx:cfpr", "m:cm4"];
    encoding = "111 m.offset[3:1] m.base:3 m.offset[0] m.offset[4] cx:3 00";
    features = ["zcf"];
    excludes = ["rv64"];
    reads = ["cx"];
    writes = ["memory"];
    builtin = false;
}

instruction "c.fswsp" {
    architecture = "riscv";
    operands = ["fs:fpr", "m:sp4"];
    encoding = "111 m.offset[3:0] m.offset[5:4] fs:5 10";
    features = ["zcf"];
    excludes = ["rv64"];
    reads = ["fs"];
    writes = ["memory"];
    builtin = false;
}

instruction "c.ld" {
    architecture = "riscv";
    operands = ["cd:cgpr", "m:cm8"];
    encoding = "011 m.offset[2:0] m.base:3 m.offset[4:3] cd:3 00";
    features = ["zca"];
    excludes = ["rv32"];
    reads = ["memory"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.ldsp" {
    architecture = "riscv";
    operands = ["d:gpr", "m:sp8"];
    encoding = "011 m.offset[2] d:5 m.offset[1:0] m.offset[5:3] 10";
    features = ["zca"];
    excludes = ["rv32"];
    reads = ["memory"];
    writes = ["d"];
    builtin = false;
}

instruction "c.sd" {
    architecture = "riscv";
    operands = ["cs:cgpr", "m:cm8"];
    encoding = "111 m.offset[2:0] m.base:3 m.offset[4:3] cs:3 00";
    features = ["zca"];
    excludes = ["rv32"];
    reads = ["cs"];
    writes = ["memory"];
    builtin = false;
}

instruction "c.sdsp" {
    architecture = "riscv";
    operands = ["s:gpr", "m:sp8"];
    encoding = "111 m.offset[2:0] m.offset[5:3] s:5 10";
    features = ["zca"];
    excludes = ["rv32"];
    reads = ["s"];
    writes = ["memory"];
    builtin = false;
}

instruction "c.nop" {
    architecture = "riscv";
    encoding = "0000000000000001";
    features = ["zca"];
    builtin = false;
}

instruction "c.addi" {
    architecture = "riscv";
    operands = ["d:gpr", "imm:s6"];
    encoding = "000 imm[5] d:5 imm[4:0] 01";
    features = ["zca"];
    reads = ["d"];
    writes = ["d"];
    builtin = false;
}

instruction "c.addiw" {
    architecture = "riscv";
    operands = ["d:gpr", "imm:s6"];
    encoding = "001 imm[5] d:5 imm[4:0] 01";
    features = ["zca"];
    excludes = ["rv32"];
    reads = ["d"];
    writes = ["d"];
    builtin = false;
}

instruction "c.li" {
    architecture = "riscv";
    operands = ["d:gpr", "imm:s6"];
    encoding = "010 imm[5] d:5 imm[4:0] 01";
    features = ["zca"];
    writes = ["d"];
    builtin = false;
}

instruction "c.lui" {
    architecture = "riscv";
    operands = ["d:gpr", "imm:s6"];
    encoding = "011 imm[5] d:5 imm[4:0] 01";
    features = ["zca"];
    writes = ["d"];
    builtin = false;
}

instruction "c.addi16sp" {
    architecture = "riscv";
    operands = ["imm:s6"];
    encoding = "011 imm[5] 00010 imm[0] imm[2] imm[4:3] imm[1] 01";
    features = ["zca"];
    reads = ["x2"];
    writes = ["x2"];
    builtin = false;
}

instruction "c.srli" {
    architecture = "riscv";
    operands = ["cd:cgpr", "imm:u6"];
    encoding = "100 imm[5] 00 cd:3 imm[4:0] 01";
    features = ["zca"];
    reads = ["cd"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.srai" {
    architecture = "riscv";
    operands = ["cd:cgpr", "imm:u6"];
    encoding = "100 imm[5] 01 cd:3 imm[4:0] 01";
    features = ["zca"];
    reads = ["cd"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.andi" {
    architecture = "riscv";
    operands = ["cd:cgpr", "imm:s6"];
    encoding = "100 imm[5] 10 cd:3 imm[4:0] 01";
    features = ["zca"];
    reads = ["cd"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.sub" {
    architecture = "riscv";
    operands = ["cd:cgpr", "cs:cgpr"];
    encoding = "100 0 11 cd:3 00 cs:3 01";
    features = ["zca"];
    reads = ["cd", "cs"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.xor" {
    architecture = "riscv";
    operands = ["cd:cgpr", "cs:cgpr"];
    encoding = "100 0 11 cd:3 01 cs:3 01";
    features = ["zca"];
    reads = ["cd", "cs"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.or" {
    architecture = "riscv";
    operands = ["cd:cgpr", "cs:cgpr"];
    encoding = "100 0 11 cd:3 10 cs:3 01";
    features = ["zca"];
    reads = ["cd", "cs"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.and" {
    architecture = "riscv";
    operands = ["cd:cgpr", "cs:cgpr"];
    encoding = "100 0 11 cd:3 11 cs:3 01";
    features = ["zca"];
    reads = ["cd", "cs"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.subw" {
    architecture = "riscv";
    operands = ["cd:cgpr", "cs:cgpr"];
    encoding = "100 1 11 cd:3 00 cs:3 01";
    features = ["zca"];
    excludes = ["rv32"];
    reads = ["cd", "cs"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.addw" {
    architecture = "riscv";
    operands = ["cd:cgpr", "cs:cgpr"];
    encoding = "100 1 11 cd:3 01 cs:3 01";
    features = ["zca"];
    excludes = ["rv32"];
    reads = ["cd", "cs"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.mul" {
    architecture = "riscv";
    operands = ["cd:cgpr", "cs:cgpr"];
    encoding = "100 1 11 cd:3 10 cs:3 01";
    features = ["zcb"];
    reads = ["cd", "cs"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.zext.b" {
    architecture = "riscv";
    operands = ["cd:cgpr"];
    encoding = "100111 cd:3 11 000 01";
    features = ["zcb"];
    reads = ["cd"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.sext.b" {
    architecture = "riscv";
    operands = ["cd:cgpr"];
    encoding = "100111 cd:3 11 001 01";
    features = ["zcb"];
    reads = ["cd"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.zext.h" {
    architecture = "riscv";
    operands = ["cd:cgpr"];
    encoding = "100111 cd:3 11 010 01";
    features = ["zcb"];
    reads = ["cd"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.sext.h" {
    architecture = "riscv";
    operands = ["cd:cgpr"];
    encoding = "100111 cd:3 11 011 01";
    features = ["zcb"];
    reads = ["cd"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.zext.w" {
    architecture = "riscv";
    operands = ["cd:cgpr"];
    encoding = "100111 cd:3 11 100 01";
    features = ["zcb"];
    excludes = ["rv32"];
    reads = ["cd"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.not" {
    architecture = "riscv";
    operands = ["cd:cgpr"];
    encoding = "100111 cd:3 11 101 01";
    features = ["zcb"];
    reads = ["cd"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.jal" {
    architecture = "riscv";
    operands = ["dst:b11"];
    encoding = "001 dst[10] dst[3] dst[8:7] dst[9] dst[5] dst[6] dst[2:0] dst[4] 01";
    features = ["zca"];
    excludes = ["rv64"];
    writes = ["x1"];
    control = "jump";
    builtin = false;
}

instruction "c.j" {
    architecture = "riscv";
    operands = ["dst:b11"];
    encoding = "101 dst[10] dst[3] dst[8:7] dst[9] dst[5] dst[6] dst[2:0] dst[4] 01";
    features = ["zca"];
    control = "jump";
    builtin = false;
}

instruction "c.beqz" {
    architecture = "riscv";
    operands = ["cs:cgpr", "dst:b8"];
    encoding = "110 dst[7] dst[3:2] cs:3 dst[6:5] dst[1:0] dst[4] 01";
    features = ["zca"];
    reads = ["cs"];
    control = "branch";
    builtin = false;
}

instruction "c.bnez" {
    architecture = "riscv";
    operands = ["cs:cgpr", "dst:b8"];
    encoding = "111 dst[7] dst[3:2] cs:3 dst[6:5] dst[1:0] dst[4] 01";
    features = ["zca"];
    reads = ["cs"];
    control = "branch";
    builtin = false;
}

instruction "c.slli" {
    architecture = "riscv";
    operands = ["d:gpr", "imm:u6"];
    encoding = "000 imm[5] d:5 imm[4:0] 10";
    features = ["zca"];
    reads = ["d"];
    writes = ["d"];
    builtin = false;
}

instruction "c.jr" {
    architecture = "riscv";
    operands = ["a:gpr"];
    encoding = "1000 a:5 00000 10";
    features = ["zca"];
    reads = ["a"];
    control = "exit";
    builtin = false;
}

instruction "c.jalr" {
    architecture = "riscv";
    operands = ["a:gpr"];
    encoding = "1001 a:5 00000 10";
    features = ["zca"];
    reads = ["a"];
    writes = ["x1"];
    control = "exit";
    builtin = false;
}

instruction "c.mv" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr"];
    encoding = "1000 d:5 s:5 10";
    features = ["zca"];
    reads = ["s"];
    writes = ["d"];
    builtin = false;
}

instruction "c.add" {
    architecture = "riscv";
    operands = ["d:gpr", "s:gpr"];
    encoding = "1001 d:5 s:5 10";
    features = ["zca"];
    reads = ["d", "s"];
    writes = ["d"];
    builtin = false;
}

instruction "c.ebreak" {
    architecture = "riscv";
    encoding = "1001000000000010";
    features = ["zca"];
    control = "trap";
    builtin = false;
}

instruction "c.unimp" {
    architecture = "riscv";
    encoding = "0000000000000000";
    features = ["zca"];
    control = "trap";
    builtin = false;
}

# Zcb, Zcmp, Zcmt, Zcmop.
instruction "c.lbu" {
    architecture = "riscv";
    operands = ["cd:cgpr", "m:cm1"];
    encoding = "100 000 m.base:3 m.offset[0] m.offset[1] cd:3 00";
    features = ["zcb"];
    reads = ["memory"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.lhu" {
    architecture = "riscv";
    operands = ["cd:cgpr", "m:cm2"];
    encoding = "100 001 m.base:3 0 m.offset:1 cd:3 00";
    features = ["zcb"];
    reads = ["memory"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.lh" {
    architecture = "riscv";
    operands = ["cd:cgpr", "m:cm2"];
    encoding = "100 001 m.base:3 1 m.offset:1 cd:3 00";
    features = ["zcb"];
    reads = ["memory"];
    writes = ["cd"];
    builtin = false;
}

instruction "c.sb" {
    architecture = "riscv";
    operands = ["cs:cgpr", "m:cm1"];
    encoding = "100 010 m.base:3 m.offset[0] m.offset[1] cs:3 00";
    features = ["zcb"];
    reads = ["cs"];
    writes = ["memory"];
    builtin = false;
}

instruction "c.sh" {
    architecture = "riscv";
    operands = ["cs:cgpr", "m:cm2"];
    encoding = "100 011 m.base:3 0 m.offset:1 cs:3 00";
    features = ["zcb"];
    reads = ["cs"];
    writes = ["memory"];
    builtin = false;
}

instruction "cm.push" {
    architecture = "riscv";
    operands = ["regs:rlist", "adj:spimm"];
    encoding = "10111 00 0 regs:4 adj:2 10";
    features = ["zcmp"];
    reads = ["x2"];
    writes = ["x2", "memory"];
    builtin = false;
}

instruction "cm.pop" {
    architecture = "riscv";
    operands = ["regs:rlist", "adj:spimm"];
    encoding = "10111 01 0 regs:4 adj:2 10";
    features = ["zcmp"];
    reads = ["x2", "memory"];
    writes = ["x2"];
    builtin = false;
}

instruction "cm.popretz" {
    architecture = "riscv";
    operands = ["regs:rlist", "adj:spimm"];
    encoding = "10111 10 0 regs:4 adj:2 10";
    features = ["zcmp"];
    reads = ["x2", "memory"];
    writes = ["x2"];
    control = "exit";
    builtin = false;
}

instruction "cm.popret" {
    architecture = "riscv";
    operands = ["regs:rlist", "adj:spimm"];
    encoding = "10111 11 0 regs:4 adj:2 10";
    features = ["zcmp"];
    reads = ["x2", "memory"];
    writes = ["x2"];
    control = "exit";
    builtin = false;
}

instruction "cm.mvsa01" {
    architecture = "riscv";
    operands = ["r1:sreg", "r2:sreg"];
    encoding = "101011 r1:3 01 r2:3 10";
    features = ["zcmp"];
    reads = ["x10", "x11"];
    writes = ["r1", "r2"];
    builtin = false;
}

instruction "cm.mva01s" {
    architecture = "riscv";
    operands = ["r1:sreg", "r2:sreg"];
    encoding = "101011 r1:3 11 r2:3 10";
    features = ["zcmp"];
    reads = ["r1", "r2"];
    writes = ["x10", "x11"];
    builtin = false;
}

instruction "cm.jt" {
    architecture = "riscv";
    operands = ["index:u8"];
    encoding = "101000 index:8 10";
    features = ["zcmt"];
    reads = ["memory"];
    control = "exit";
    builtin = false;
}

instruction "cm.jalt" {
    architecture = "riscv";
    operands = ["index:u8"];
    encoding = "101000 index:8 10";
    features = ["zcmt"];
    reads = ["memory"];
    writes = ["x1"];
    control = "exit";
    builtin = false;
}

instruction "c.mop.1" {
    architecture = "riscv";
    encoding = "0110 00001 00000 01";
    features = ["zcmop"];
    builtin = false;
}

instruction "c.mop.3" {
    architecture = "riscv";
    encoding = "0110 00011 00000 01";
    features = ["zcmop"];
    builtin = false;
}

instruction "c.mop.5" {
    architecture = "riscv";
    encoding = "0110 00101 00000 01";
    features = ["zcmop"];
    builtin = false;
}

instruction "c.mop.7" {
    architecture = "riscv";
    encoding = "0110 00111 00000 01";
    features = ["zcmop"];
    builtin = false;
}

instruction "c.mop.9" {
    architecture = "riscv";
    encoding = "0110 01001 00000 01";
    features = ["zcmop"];
    builtin = false;
}

instruction "c.mop.11" {
    architecture = "riscv";
    encoding = "0110 01011 00000 01";
    features = ["zcmop"];
    builtin = false;
}

instruction "c.mop.13" {
    architecture = "riscv";
    encoding = "0110 01101 00000 01";
    features = ["zcmop"];
    builtin = false;
}

instruction "c.mop.15" {
    architecture = "riscv";
    encoding = "0110 01111 00000 01";
    features = ["zcmop"];
    builtin = false;
}
