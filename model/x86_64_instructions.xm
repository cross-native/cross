// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// x86-64 instruction costs and machine instruction built-ins.

instruction "movabsq" {
    architecture = "x86-64";
    builtin = "movabs";
    operands = ["dst:gpr64", "src:patch64(i64,u64,iptr,uptr)"];
    encoding = "forms";
    writes = ["dst"];
}

instruction "addq" {
    architecture = "x86-64";
    builtin = "add";
    operands = ["dst:gpr64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "subq" {
    architecture = "x86-64";
    builtin = "sub";
    operands = ["dst:gpr64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "xorq" {
    architecture = "x86-64";
    builtin = "xor";
    operands = ["dst:gpr64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "andq" {
    architecture = "x86-64";
    builtin = "and";
    operands = ["dst:gpr64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "orq" {
    architecture = "x86-64";
    builtin = "or";
    operands = ["dst:gpr64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "imulq" {
    architecture = "x86-64";
    builtin = "imul";
    operands = ["dst:gpr64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "shlq" {
    architecture = "x86-64";
    builtin = "shl";
    operands = ["dst:gpr64", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "shrq" {
    architecture = "x86-64";
    builtin = "shr";
    operands = ["dst:gpr64", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "cmpq" {
    architecture = "x86-64";
    builtin = "cmp";
    operands = ["op0:gpr64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "movb" {
    architecture = "x86-64";
    builtin = "mov";
    operands = ["dst:gpr8", "src:gpr8+i8"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movw" {
    architecture = "x86-64";
    builtin = "mov";
    operands = ["dst:gpr16", "src:gpr16+i16"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movl" {
    architecture = "x86-64";
    builtin = "mov";
    operands = ["dst:gpr32", "src:gpr32+i32"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movq" {
    architecture = "x86-64";
    builtin = "mov";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "addb" {
    architecture = "x86-64";
    builtin = "add";
    operands = ["dst:gpr8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "addw" {
    architecture = "x86-64";
    builtin = "add";
    operands = ["dst:gpr16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "addl" {
    architecture = "x86-64";
    builtin = "add";
    operands = ["dst:gpr32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "subb" {
    architecture = "x86-64";
    builtin = "sub";
    operands = ["dst:gpr8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "subw" {
    architecture = "x86-64";
    builtin = "sub";
    operands = ["dst:gpr16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "subl" {
    architecture = "x86-64";
    builtin = "sub";
    operands = ["dst:gpr32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "xorb" {
    architecture = "x86-64";
    builtin = "xor";
    operands = ["dst:gpr8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "xorw" {
    architecture = "x86-64";
    builtin = "xor";
    operands = ["dst:gpr16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "xorl" {
    architecture = "x86-64";
    builtin = "xor";
    operands = ["dst:gpr32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "andb" {
    architecture = "x86-64";
    builtin = "and";
    operands = ["dst:gpr8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "andw" {
    architecture = "x86-64";
    builtin = "and";
    operands = ["dst:gpr16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "andl" {
    architecture = "x86-64";
    builtin = "and";
    operands = ["dst:gpr32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "orb" {
    architecture = "x86-64";
    builtin = "or";
    operands = ["dst:gpr8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "orw" {
    architecture = "x86-64";
    builtin = "or";
    operands = ["dst:gpr16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "orl" {
    architecture = "x86-64";
    builtin = "or";
    operands = ["dst:gpr32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "imulw" {
    architecture = "x86-64";
    builtin = "imul";
    operands = ["dst:gpr16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "imull" {
    architecture = "x86-64";
    builtin = "imul";
    operands = ["dst:gpr32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "shlb" {
    architecture = "x86-64";
    builtin = "shl";
    operands = ["dst:gpr8", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "shlw" {
    architecture = "x86-64";
    builtin = "shl";
    operands = ["dst:gpr16", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "shll" {
    architecture = "x86-64";
    builtin = "shl";
    operands = ["dst:gpr32", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "shrb" {
    architecture = "x86-64";
    builtin = "shr";
    operands = ["dst:gpr8", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "shrw" {
    architecture = "x86-64";
    builtin = "shr";
    operands = ["dst:gpr16", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "shrl" {
    architecture = "x86-64";
    builtin = "shr";
    operands = ["dst:gpr32", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "sarb" {
    architecture = "x86-64";
    builtin = "sar";
    operands = ["dst:gpr8", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "sarw" {
    architecture = "x86-64";
    builtin = "sar";
    operands = ["dst:gpr16", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "sarl" {
    architecture = "x86-64";
    builtin = "sar";
    operands = ["dst:gpr32", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "sarq" {
    architecture = "x86-64";
    builtin = "sar";
    operands = ["dst:gpr64", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "rolb" {
    architecture = "x86-64";
    builtin = "rol";
    operands = ["dst:gpr8", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "rolw" {
    architecture = "x86-64";
    builtin = "rol";
    operands = ["dst:gpr16", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "roll" {
    architecture = "x86-64";
    builtin = "rol";
    operands = ["dst:gpr32", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "rolq" {
    architecture = "x86-64";
    builtin = "rol";
    operands = ["dst:gpr64", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "rorb" {
    architecture = "x86-64";
    builtin = "ror";
    operands = ["dst:gpr8", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "rorw" {
    architecture = "x86-64";
    builtin = "ror";
    operands = ["dst:gpr16", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "rorl" {
    architecture = "x86-64";
    builtin = "ror";
    operands = ["dst:gpr32", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "rorq" {
    architecture = "x86-64";
    builtin = "ror";
    operands = ["dst:gpr64", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "cmpb" {
    architecture = "x86-64";
    builtin = "cmp";
    operands = ["op0:gpr8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "cmpw" {
    architecture = "x86-64";
    builtin = "cmp";
    operands = ["op0:gpr16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "cmpl" {
    architecture = "x86-64";
    builtin = "cmp";
    operands = ["op0:gpr32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "testb" {
    architecture = "x86-64";
    builtin = "test";
    operands = ["op0:gpr8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "testw" {
    architecture = "x86-64";
    builtin = "test";
    operands = ["op0:gpr16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "testl" {
    architecture = "x86-64";
    builtin = "test";
    operands = ["op0:gpr32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "testq" {
    architecture = "x86-64";
    builtin = "test";
    operands = ["op0:gpr64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "adcb" {
    architecture = "x86-64";
    builtin = "adc";
    operands = ["dst:gpr8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst", "flags"];
}

instruction "adcw" {
    architecture = "x86-64";
    builtin = "adc";
    operands = ["dst:gpr16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst", "flags"];
}

instruction "adcl" {
    architecture = "x86-64";
    builtin = "adc";
    operands = ["dst:gpr32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst", "flags"];
}

instruction "adcq" {
    architecture = "x86-64";
    builtin = "adc";
    operands = ["dst:gpr64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst", "flags"];
}

instruction "sbbb" {
    architecture = "x86-64";
    builtin = "sbb";
    operands = ["dst:gpr8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst", "flags"];
}

instruction "sbbw" {
    architecture = "x86-64";
    builtin = "sbb";
    operands = ["dst:gpr16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst", "flags"];
}

instruction "sbbl" {
    architecture = "x86-64";
    builtin = "sbb";
    operands = ["dst:gpr32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst", "flags"];
}

instruction "sbbq" {
    architecture = "x86-64";
    builtin = "sbb";
    operands = ["dst:gpr64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst", "flags"];
}

instruction "incb" {
    architecture = "x86-64";
    builtin = "inc";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["dst", "flags"];
    writes = ["dst", "flags"];
}

instruction "incw" {
    architecture = "x86-64";
    builtin = "inc";
    operands = ["dst:gpr16"];
    encoding = "forms";
    reads = ["dst", "flags"];
    writes = ["dst", "flags"];
}

instruction "incl" {
    architecture = "x86-64";
    builtin = "inc";
    operands = ["dst:gpr32"];
    encoding = "forms";
    reads = ["dst", "flags"];
    writes = ["dst", "flags"];
}

instruction "incq" {
    architecture = "x86-64";
    builtin = "inc";
    operands = ["dst:gpr64"];
    encoding = "forms";
    reads = ["dst", "flags"];
    writes = ["dst", "flags"];
}

instruction "decb" {
    architecture = "x86-64";
    builtin = "dec";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["dst", "flags"];
    writes = ["dst", "flags"];
}

instruction "decw" {
    architecture = "x86-64";
    builtin = "dec";
    operands = ["dst:gpr16"];
    encoding = "forms";
    reads = ["dst", "flags"];
    writes = ["dst", "flags"];
}

instruction "decl" {
    architecture = "x86-64";
    builtin = "dec";
    operands = ["dst:gpr32"];
    encoding = "forms";
    reads = ["dst", "flags"];
    writes = ["dst", "flags"];
}

instruction "decq" {
    architecture = "x86-64";
    builtin = "dec";
    operands = ["dst:gpr64"];
    encoding = "forms";
    reads = ["dst", "flags"];
    writes = ["dst", "flags"];
}

instruction "negb" {
    architecture = "x86-64";
    builtin = "neg";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "negw" {
    architecture = "x86-64";
    builtin = "neg";
    operands = ["dst:gpr16"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "negl" {
    architecture = "x86-64";
    builtin = "neg";
    operands = ["dst:gpr32"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "negq" {
    architecture = "x86-64";
    builtin = "neg";
    operands = ["dst:gpr64"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst", "flags"];
}

instruction "notb" {
    architecture = "x86-64";
    builtin = "not";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "notw" {
    architecture = "x86-64";
    builtin = "not";
    operands = ["dst:gpr16"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "notl" {
    architecture = "x86-64";
    builtin = "not";
    operands = ["dst:gpr32"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "notq" {
    architecture = "x86-64";
    builtin = "not";
    operands = ["dst:gpr64"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "bswapl" {
    architecture = "x86-64";
    builtin = "bswap";
    operands = ["dst:gpr32"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "bswapq" {
    architecture = "x86-64";
    builtin = "bswap";
    operands = ["dst:gpr64"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "xchgb" {
    architecture = "x86-64";
    builtin = "xchg";
    operands = ["dst:gpr8", "src:gpr8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "src"];
}

instruction "xchgw" {
    architecture = "x86-64";
    builtin = "xchg";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "src"];
}

instruction "xchgl" {
    architecture = "x86-64";
    builtin = "xchg";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "src"];
}

instruction "xchgq" {
    architecture = "x86-64";
    builtin = "xchg";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "src"];
}

instruction "xaddb" {
    architecture = "x86-64";
    builtin = "xadd";
    operands = ["dst:gpr8", "src:gpr8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "src", "flags"];
}

instruction "xaddw" {
    architecture = "x86-64";
    builtin = "xadd";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "src", "flags"];
}

instruction "xaddl" {
    architecture = "x86-64";
    builtin = "xadd";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "src", "flags"];
}

instruction "xaddq" {
    architecture = "x86-64";
    builtin = "xadd";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "src", "flags"];
}

instruction "btw" {
    architecture = "x86-64";
    builtin = "bt";
    operands = ["op0:gpr16", "src:gpr16+i8"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "btl" {
    architecture = "x86-64";
    builtin = "bt";
    operands = ["op0:gpr32", "src:gpr32+i8"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "btq" {
    architecture = "x86-64";
    builtin = "bt";
    operands = ["op0:gpr64", "src:gpr64+i8"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "btsw" {
    architecture = "x86-64";
    builtin = "bts";
    operands = ["dst:gpr16", "src:gpr16+i8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "btsl" {
    architecture = "x86-64";
    builtin = "bts";
    operands = ["dst:gpr32", "src:gpr32+i8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "btsq" {
    architecture = "x86-64";
    builtin = "bts";
    operands = ["dst:gpr64", "src:gpr64+i8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "btrw" {
    architecture = "x86-64";
    builtin = "btr";
    operands = ["dst:gpr16", "src:gpr16+i8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "btrl" {
    architecture = "x86-64";
    builtin = "btr";
    operands = ["dst:gpr32", "src:gpr32+i8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "btrq" {
    architecture = "x86-64";
    builtin = "btr";
    operands = ["dst:gpr64", "src:gpr64+i8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "btcw" {
    architecture = "x86-64";
    builtin = "btc";
    operands = ["dst:gpr16", "src:gpr16+i8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "btcl" {
    architecture = "x86-64";
    builtin = "btc";
    operands = ["dst:gpr32", "src:gpr32+i8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "btcq" {
    architecture = "x86-64";
    builtin = "btc";
    operands = ["dst:gpr64", "src:gpr64+i8"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "cmovew" {
    architecture = "x86-64";
    builtin = "cmove";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovel" {
    architecture = "x86-64";
    builtin = "cmove";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmoveq" {
    architecture = "x86-64";
    builtin = "cmove";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovnew" {
    architecture = "x86-64";
    builtin = "cmovne";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovnel" {
    architecture = "x86-64";
    builtin = "cmovne";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovneq" {
    architecture = "x86-64";
    builtin = "cmovne";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovaw" {
    architecture = "x86-64";
    builtin = "cmova";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmoval" {
    architecture = "x86-64";
    builtin = "cmova";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovaq" {
    architecture = "x86-64";
    builtin = "cmova";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovaew" {
    architecture = "x86-64";
    builtin = "cmovae";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovael" {
    architecture = "x86-64";
    builtin = "cmovae";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovaeq" {
    architecture = "x86-64";
    builtin = "cmovae";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovbw" {
    architecture = "x86-64";
    builtin = "cmovb";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovbl" {
    architecture = "x86-64";
    builtin = "cmovb";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovbq" {
    architecture = "x86-64";
    builtin = "cmovb";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovbew" {
    architecture = "x86-64";
    builtin = "cmovbe";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovbel" {
    architecture = "x86-64";
    builtin = "cmovbe";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovbeq" {
    architecture = "x86-64";
    builtin = "cmovbe";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovgw" {
    architecture = "x86-64";
    builtin = "cmovg";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovgl" {
    architecture = "x86-64";
    builtin = "cmovg";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovgq" {
    architecture = "x86-64";
    builtin = "cmovg";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovgew" {
    architecture = "x86-64";
    builtin = "cmovge";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovgel" {
    architecture = "x86-64";
    builtin = "cmovge";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovgeq" {
    architecture = "x86-64";
    builtin = "cmovge";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovlw" {
    architecture = "x86-64";
    builtin = "cmovl";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovll" {
    architecture = "x86-64";
    builtin = "cmovl";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovlq" {
    architecture = "x86-64";
    builtin = "cmovl";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovlew" {
    architecture = "x86-64";
    builtin = "cmovle";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovlel" {
    architecture = "x86-64";
    builtin = "cmovle";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "cmovleq" {
    architecture = "x86-64";
    builtin = "cmovle";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "flags"];
    writes = ["dst"];
}

instruction "sete" {
    architecture = "x86-64";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["flags"];
    writes = ["dst"];
}

instruction "setne" {
    architecture = "x86-64";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["flags"];
    writes = ["dst"];
}

instruction "seta" {
    architecture = "x86-64";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["flags"];
    writes = ["dst"];
}

instruction "setae" {
    architecture = "x86-64";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["flags"];
    writes = ["dst"];
}

instruction "setb" {
    architecture = "x86-64";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["flags"];
    writes = ["dst"];
}

instruction "setbe" {
    architecture = "x86-64";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["flags"];
    writes = ["dst"];
}

instruction "setg" {
    architecture = "x86-64";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["flags"];
    writes = ["dst"];
}

instruction "setge" {
    architecture = "x86-64";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["flags"];
    writes = ["dst"];
}

instruction "setl" {
    architecture = "x86-64";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["flags"];
    writes = ["dst"];
}

instruction "setle" {
    architecture = "x86-64";
    operands = ["dst:gpr8"];
    encoding = "forms";
    reads = ["flags"];
    writes = ["dst"];
}

instruction "clc" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["flags"];
}

instruction "stc" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["flags"];
}

instruction "cmc" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["flags"];
    writes = ["flags"];
}

instruction "nop" {
    architecture = "x86-64";
    encoding = "forms";
}

instruction "cpuid" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["rax", "rcx"];
    writes = ["rax", "rbx", "rcx", "rdx"];
}

instruction "rdtsc" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["rax", "rdx"];
}

instruction "syscall" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["memory"];
    writes = ["rcx", "r11", "flags", "memory"];
}

instruction "ud2" {
    architecture = "x86-64";
    encoding = "forms";
    control = "trap";
}

instruction "int3" {
    architecture = "x86-64";
    encoding = "forms";
    control = "trap";
}

instruction "movb.2" {
    architecture = "x86-64";
    mnemonic = "movb";
    builtin = "mov";
    operands = ["dst:gpr8", "src:mem8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movw.2" {
    architecture = "x86-64";
    mnemonic = "movw";
    builtin = "mov";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movl.2" {
    architecture = "x86-64";
    mnemonic = "movl";
    builtin = "mov";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movq.2" {
    architecture = "x86-64";
    mnemonic = "movq";
    builtin = "mov";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movb.3" {
    architecture = "x86-64";
    mnemonic = "movb";
    builtin = "mov";
    operands = ["dst:mem8", "src:gpr8"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "movw.3" {
    architecture = "x86-64";
    mnemonic = "movw";
    builtin = "mov";
    operands = ["dst:mem16", "src:gpr16"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "movl.3" {
    architecture = "x86-64";
    mnemonic = "movl";
    builtin = "mov";
    operands = ["dst:mem32", "src:gpr32"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "movq.3" {
    architecture = "x86-64";
    mnemonic = "movq";
    builtin = "mov";
    operands = ["dst:mem64", "src:gpr64"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "addb.2" {
    architecture = "x86-64";
    mnemonic = "addb";
    builtin = "add";
    operands = ["dst:gpr8", "src:mem8"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "addw.2" {
    architecture = "x86-64";
    mnemonic = "addw";
    builtin = "add";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "addl.2" {
    architecture = "x86-64";
    mnemonic = "addl";
    builtin = "add";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "addq.2" {
    architecture = "x86-64";
    mnemonic = "addq";
    builtin = "add";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "addb.3" {
    architecture = "x86-64";
    mnemonic = "addb";
    builtin = "add";
    operands = ["dst:mem8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "addw.3" {
    architecture = "x86-64";
    mnemonic = "addw";
    builtin = "add";
    operands = ["dst:mem16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "addl.3" {
    architecture = "x86-64";
    mnemonic = "addl";
    builtin = "add";
    operands = ["dst:mem32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "addq.3" {
    architecture = "x86-64";
    mnemonic = "addq";
    builtin = "add";
    operands = ["dst:mem64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "subb.2" {
    architecture = "x86-64";
    mnemonic = "subb";
    builtin = "sub";
    operands = ["dst:gpr8", "src:mem8"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "subw.2" {
    architecture = "x86-64";
    mnemonic = "subw";
    builtin = "sub";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "subl.2" {
    architecture = "x86-64";
    mnemonic = "subl";
    builtin = "sub";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "subq.2" {
    architecture = "x86-64";
    mnemonic = "subq";
    builtin = "sub";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "subb.3" {
    architecture = "x86-64";
    mnemonic = "subb";
    builtin = "sub";
    operands = ["dst:mem8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "subw.3" {
    architecture = "x86-64";
    mnemonic = "subw";
    builtin = "sub";
    operands = ["dst:mem16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "subl.3" {
    architecture = "x86-64";
    mnemonic = "subl";
    builtin = "sub";
    operands = ["dst:mem32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "subq.3" {
    architecture = "x86-64";
    mnemonic = "subq";
    builtin = "sub";
    operands = ["dst:mem64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "xorb.2" {
    architecture = "x86-64";
    mnemonic = "xorb";
    builtin = "xor";
    operands = ["dst:gpr8", "src:mem8"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "xorw.2" {
    architecture = "x86-64";
    mnemonic = "xorw";
    builtin = "xor";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "xorl.2" {
    architecture = "x86-64";
    mnemonic = "xorl";
    builtin = "xor";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "xorq.2" {
    architecture = "x86-64";
    mnemonic = "xorq";
    builtin = "xor";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "xorb.3" {
    architecture = "x86-64";
    mnemonic = "xorb";
    builtin = "xor";
    operands = ["dst:mem8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "xorw.3" {
    architecture = "x86-64";
    mnemonic = "xorw";
    builtin = "xor";
    operands = ["dst:mem16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "xorl.3" {
    architecture = "x86-64";
    mnemonic = "xorl";
    builtin = "xor";
    operands = ["dst:mem32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "xorq.3" {
    architecture = "x86-64";
    mnemonic = "xorq";
    builtin = "xor";
    operands = ["dst:mem64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "andb.2" {
    architecture = "x86-64";
    mnemonic = "andb";
    builtin = "and";
    operands = ["dst:gpr8", "src:mem8"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "andw.2" {
    architecture = "x86-64";
    mnemonic = "andw";
    builtin = "and";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "andl.2" {
    architecture = "x86-64";
    mnemonic = "andl";
    builtin = "and";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "andq.2" {
    architecture = "x86-64";
    mnemonic = "andq";
    builtin = "and";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "andb.3" {
    architecture = "x86-64";
    mnemonic = "andb";
    builtin = "and";
    operands = ["dst:mem8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "andw.3" {
    architecture = "x86-64";
    mnemonic = "andw";
    builtin = "and";
    operands = ["dst:mem16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "andl.3" {
    architecture = "x86-64";
    mnemonic = "andl";
    builtin = "and";
    operands = ["dst:mem32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "andq.3" {
    architecture = "x86-64";
    mnemonic = "andq";
    builtin = "and";
    operands = ["dst:mem64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "orb.2" {
    architecture = "x86-64";
    mnemonic = "orb";
    builtin = "or";
    operands = ["dst:gpr8", "src:mem8"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "orw.2" {
    architecture = "x86-64";
    mnemonic = "orw";
    builtin = "or";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "orl.2" {
    architecture = "x86-64";
    mnemonic = "orl";
    builtin = "or";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "orq.2" {
    architecture = "x86-64";
    mnemonic = "orq";
    builtin = "or";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst", "flags"];
}

instruction "orb.3" {
    architecture = "x86-64";
    mnemonic = "orb";
    builtin = "or";
    operands = ["dst:mem8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "orw.3" {
    architecture = "x86-64";
    mnemonic = "orw";
    builtin = "or";
    operands = ["dst:mem16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "orl.3" {
    architecture = "x86-64";
    mnemonic = "orl";
    builtin = "or";
    operands = ["dst:mem32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "orq.3" {
    architecture = "x86-64";
    mnemonic = "orq";
    builtin = "or";
    operands = ["dst:mem64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "adcb.2" {
    architecture = "x86-64";
    mnemonic = "adcb";
    builtin = "adc";
    operands = ["dst:gpr8", "src:mem8"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst", "flags"];
}

instruction "adcw.2" {
    architecture = "x86-64";
    mnemonic = "adcw";
    builtin = "adc";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst", "flags"];
}

instruction "adcl.2" {
    architecture = "x86-64";
    mnemonic = "adcl";
    builtin = "adc";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst", "flags"];
}

instruction "adcq.2" {
    architecture = "x86-64";
    mnemonic = "adcq";
    builtin = "adc";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst", "flags"];
}

instruction "adcb.3" {
    architecture = "x86-64";
    mnemonic = "adcb";
    builtin = "adc";
    operands = ["dst:mem8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["src", "memory", "flags"];
    writes = ["flags", "memory"];
}

instruction "adcw.3" {
    architecture = "x86-64";
    mnemonic = "adcw";
    builtin = "adc";
    operands = ["dst:mem16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["src", "memory", "flags"];
    writes = ["flags", "memory"];
}

instruction "adcl.3" {
    architecture = "x86-64";
    mnemonic = "adcl";
    builtin = "adc";
    operands = ["dst:mem32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["src", "memory", "flags"];
    writes = ["flags", "memory"];
}

instruction "adcq.3" {
    architecture = "x86-64";
    mnemonic = "adcq";
    builtin = "adc";
    operands = ["dst:mem64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["src", "memory", "flags"];
    writes = ["flags", "memory"];
}

instruction "sbbb.2" {
    architecture = "x86-64";
    mnemonic = "sbbb";
    builtin = "sbb";
    operands = ["dst:gpr8", "src:mem8"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst", "flags"];
}

instruction "sbbw.2" {
    architecture = "x86-64";
    mnemonic = "sbbw";
    builtin = "sbb";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst", "flags"];
}

instruction "sbbl.2" {
    architecture = "x86-64";
    mnemonic = "sbbl";
    builtin = "sbb";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst", "flags"];
}

instruction "sbbq.2" {
    architecture = "x86-64";
    mnemonic = "sbbq";
    builtin = "sbb";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst", "flags"];
}

instruction "sbbb.3" {
    architecture = "x86-64";
    mnemonic = "sbbb";
    builtin = "sbb";
    operands = ["dst:mem8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["src", "memory", "flags"];
    writes = ["flags", "memory"];
}

instruction "sbbw.3" {
    architecture = "x86-64";
    mnemonic = "sbbw";
    builtin = "sbb";
    operands = ["dst:mem16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["src", "memory", "flags"];
    writes = ["flags", "memory"];
}

instruction "sbbl.3" {
    architecture = "x86-64";
    mnemonic = "sbbl";
    builtin = "sbb";
    operands = ["dst:mem32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["src", "memory", "flags"];
    writes = ["flags", "memory"];
}

instruction "sbbq.3" {
    architecture = "x86-64";
    mnemonic = "sbbq";
    builtin = "sbb";
    operands = ["dst:mem64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["src", "memory", "flags"];
    writes = ["flags", "memory"];
}

instruction "cmpb.2" {
    architecture = "x86-64";
    mnemonic = "cmpb";
    builtin = "cmp";
    operands = ["op0:gpr8", "src:mem8"];
    encoding = "forms";
    reads = ["op0", "memory"];
    writes = ["flags"];
}

instruction "cmpw.2" {
    architecture = "x86-64";
    mnemonic = "cmpw";
    builtin = "cmp";
    operands = ["op0:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["op0", "memory"];
    writes = ["flags"];
}

instruction "cmpl.2" {
    architecture = "x86-64";
    mnemonic = "cmpl";
    builtin = "cmp";
    operands = ["op0:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["op0", "memory"];
    writes = ["flags"];
}

instruction "cmpq.2" {
    architecture = "x86-64";
    mnemonic = "cmpq";
    builtin = "cmp";
    operands = ["op0:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["op0", "memory"];
    writes = ["flags"];
}

instruction "cmpb.3" {
    architecture = "x86-64";
    mnemonic = "cmpb";
    builtin = "cmp";
    operands = ["op0:mem8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "cmpw.3" {
    architecture = "x86-64";
    mnemonic = "cmpw";
    builtin = "cmp";
    operands = ["op0:mem16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "cmpl.3" {
    architecture = "x86-64";
    mnemonic = "cmpl";
    builtin = "cmp";
    operands = ["op0:mem32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "cmpq.3" {
    architecture = "x86-64";
    mnemonic = "cmpq";
    builtin = "cmp";
    operands = ["op0:mem64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "testb.2" {
    architecture = "x86-64";
    mnemonic = "testb";
    builtin = "test";
    operands = ["op0:gpr8", "src:mem8"];
    encoding = "forms";
    reads = ["op0", "memory"];
    writes = ["flags"];
}

instruction "testw.2" {
    architecture = "x86-64";
    mnemonic = "testw";
    builtin = "test";
    operands = ["op0:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["op0", "memory"];
    writes = ["flags"];
}

instruction "testl.2" {
    architecture = "x86-64";
    mnemonic = "testl";
    builtin = "test";
    operands = ["op0:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["op0", "memory"];
    writes = ["flags"];
}

instruction "testq.2" {
    architecture = "x86-64";
    mnemonic = "testq";
    builtin = "test";
    operands = ["op0:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["op0", "memory"];
    writes = ["flags"];
}

instruction "testb.3" {
    architecture = "x86-64";
    mnemonic = "testb";
    builtin = "test";
    operands = ["op0:mem8", "src:gpr8+s8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "testw.3" {
    architecture = "x86-64";
    mnemonic = "testw";
    builtin = "test";
    operands = ["op0:mem16", "src:gpr16+s16"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "testl.3" {
    architecture = "x86-64";
    mnemonic = "testl";
    builtin = "test";
    operands = ["op0:mem32", "src:gpr32+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "testq.3" {
    architecture = "x86-64";
    mnemonic = "testq";
    builtin = "test";
    operands = ["op0:mem64", "src:gpr64+s32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "shlb.2" {
    architecture = "x86-64";
    mnemonic = "shlb";
    builtin = "shl";
    operands = ["dst:mem8", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "shlw.2" {
    architecture = "x86-64";
    mnemonic = "shlw";
    builtin = "shl";
    operands = ["dst:mem16", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "shll.2" {
    architecture = "x86-64";
    mnemonic = "shll";
    builtin = "shl";
    operands = ["dst:mem32", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "shlq.2" {
    architecture = "x86-64";
    mnemonic = "shlq";
    builtin = "shl";
    operands = ["dst:mem64", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "shrb.2" {
    architecture = "x86-64";
    mnemonic = "shrb";
    builtin = "shr";
    operands = ["dst:mem8", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "shrw.2" {
    architecture = "x86-64";
    mnemonic = "shrw";
    builtin = "shr";
    operands = ["dst:mem16", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "shrl.2" {
    architecture = "x86-64";
    mnemonic = "shrl";
    builtin = "shr";
    operands = ["dst:mem32", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "shrq.2" {
    architecture = "x86-64";
    mnemonic = "shrq";
    builtin = "shr";
    operands = ["dst:mem64", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "sarb.2" {
    architecture = "x86-64";
    mnemonic = "sarb";
    builtin = "sar";
    operands = ["dst:mem8", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "sarw.2" {
    architecture = "x86-64";
    mnemonic = "sarw";
    builtin = "sar";
    operands = ["dst:mem16", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "sarl.2" {
    architecture = "x86-64";
    mnemonic = "sarl";
    builtin = "sar";
    operands = ["dst:mem32", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "sarq.2" {
    architecture = "x86-64";
    mnemonic = "sarq";
    builtin = "sar";
    operands = ["dst:mem64", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "rolb.2" {
    architecture = "x86-64";
    mnemonic = "rolb";
    builtin = "rol";
    operands = ["dst:mem8", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "rolw.2" {
    architecture = "x86-64";
    mnemonic = "rolw";
    builtin = "rol";
    operands = ["dst:mem16", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "roll.2" {
    architecture = "x86-64";
    mnemonic = "roll";
    builtin = "rol";
    operands = ["dst:mem32", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "rolq.2" {
    architecture = "x86-64";
    mnemonic = "rolq";
    builtin = "rol";
    operands = ["dst:mem64", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "rorb.2" {
    architecture = "x86-64";
    mnemonic = "rorb";
    builtin = "ror";
    operands = ["dst:mem8", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "rorw.2" {
    architecture = "x86-64";
    mnemonic = "rorw";
    builtin = "ror";
    operands = ["dst:mem16", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "rorl.2" {
    architecture = "x86-64";
    mnemonic = "rorl";
    builtin = "ror";
    operands = ["dst:mem32", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "rorq.2" {
    architecture = "x86-64";
    mnemonic = "rorq";
    builtin = "ror";
    operands = ["dst:mem64", "src:i8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["flags", "memory"];
}

instruction "incb.2" {
    architecture = "x86-64";
    mnemonic = "incb";
    builtin = "inc";
    operands = ["dst:mem8"];
    encoding = "forms";
    reads = ["memory", "flags"];
    writes = ["memory", "flags"];
}

instruction "incw.2" {
    architecture = "x86-64";
    mnemonic = "incw";
    builtin = "inc";
    operands = ["dst:mem16"];
    encoding = "forms";
    reads = ["memory", "flags"];
    writes = ["memory", "flags"];
}

instruction "incl.2" {
    architecture = "x86-64";
    mnemonic = "incl";
    builtin = "inc";
    operands = ["dst:mem32"];
    encoding = "forms";
    reads = ["memory", "flags"];
    writes = ["memory", "flags"];
}

instruction "incq.2" {
    architecture = "x86-64";
    mnemonic = "incq";
    builtin = "inc";
    operands = ["dst:mem64"];
    encoding = "forms";
    reads = ["memory", "flags"];
    writes = ["memory", "flags"];
}

instruction "decb.2" {
    architecture = "x86-64";
    mnemonic = "decb";
    builtin = "dec";
    operands = ["dst:mem8"];
    encoding = "forms";
    reads = ["memory", "flags"];
    writes = ["memory", "flags"];
}

instruction "decw.2" {
    architecture = "x86-64";
    mnemonic = "decw";
    builtin = "dec";
    operands = ["dst:mem16"];
    encoding = "forms";
    reads = ["memory", "flags"];
    writes = ["memory", "flags"];
}

instruction "decl.2" {
    architecture = "x86-64";
    mnemonic = "decl";
    builtin = "dec";
    operands = ["dst:mem32"];
    encoding = "forms";
    reads = ["memory", "flags"];
    writes = ["memory", "flags"];
}

instruction "decq.2" {
    architecture = "x86-64";
    mnemonic = "decq";
    builtin = "dec";
    operands = ["dst:mem64"];
    encoding = "forms";
    reads = ["memory", "flags"];
    writes = ["memory", "flags"];
}

instruction "negb.2" {
    architecture = "x86-64";
    mnemonic = "negb";
    builtin = "neg";
    operands = ["dst:mem8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["memory", "flags"];
}

instruction "negw.2" {
    architecture = "x86-64";
    mnemonic = "negw";
    builtin = "neg";
    operands = ["dst:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["memory", "flags"];
}

instruction "negl.2" {
    architecture = "x86-64";
    mnemonic = "negl";
    builtin = "neg";
    operands = ["dst:mem32"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["memory", "flags"];
}

instruction "negq.2" {
    architecture = "x86-64";
    mnemonic = "negq";
    builtin = "neg";
    operands = ["dst:mem64"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["memory", "flags"];
}

instruction "notb.2" {
    architecture = "x86-64";
    mnemonic = "notb";
    builtin = "not";
    operands = ["dst:mem8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["memory"];
}

instruction "notw.2" {
    architecture = "x86-64";
    mnemonic = "notw";
    builtin = "not";
    operands = ["dst:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["memory"];
}

instruction "notl.2" {
    architecture = "x86-64";
    mnemonic = "notl";
    builtin = "not";
    operands = ["dst:mem32"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["memory"];
}

instruction "notq.2" {
    architecture = "x86-64";
    mnemonic = "notq";
    builtin = "not";
    operands = ["dst:mem64"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["memory"];
}

instruction "xchgb.2" {
    architecture = "x86-64";
    mnemonic = "xchgb";
    builtin = "xchg";
    operands = ["dst:atomic8", "src:gpr8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "memory"];
}

instruction "xchgw.2" {
    architecture = "x86-64";
    mnemonic = "xchgw";
    builtin = "xchg";
    operands = ["dst:atomic16", "src:gpr16"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "memory"];
}

instruction "xchgl.2" {
    architecture = "x86-64";
    mnemonic = "xchgl";
    builtin = "xchg";
    operands = ["dst:atomic32", "src:gpr32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "memory"];
}

instruction "xchgq.2" {
    architecture = "x86-64";
    mnemonic = "xchgq";
    builtin = "xchg";
    operands = ["dst:atomic64", "src:gpr64"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "memory"];
}

instruction "xaddb.2" {
    architecture = "x86-64";
    mnemonic = "xaddb";
    builtin = "xadd";
    operands = ["dst:mem8", "src:gpr8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "memory", "flags"];
}

instruction "xaddw.2" {
    architecture = "x86-64";
    mnemonic = "xaddw";
    builtin = "xadd";
    operands = ["dst:mem16", "src:gpr16"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "memory", "flags"];
}

instruction "xaddl.2" {
    architecture = "x86-64";
    mnemonic = "xaddl";
    builtin = "xadd";
    operands = ["dst:mem32", "src:gpr32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "memory", "flags"];
}

instruction "xaddq.2" {
    architecture = "x86-64";
    mnemonic = "xaddq";
    builtin = "xadd";
    operands = ["dst:mem64", "src:gpr64"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "memory", "flags"];
}

instruction "cmpxchgb" {
    architecture = "x86-64";
    builtin = "cmpxchg";
    operands = ["dst:gpr8", "src:gpr8"];
    encoding = "forms";
    reads = ["dst", "src", "rax"];
    writes = ["dst", "rax", "flags"];
}

instruction "cmpxchgb.2" {
    architecture = "x86-64";
    mnemonic = "cmpxchgb";
    builtin = "cmpxchg";
    operands = ["dst:mem8", "src:gpr8"];
    encoding = "forms";
    reads = ["src", "rax", "memory"];
    writes = ["rax", "flags", "memory"];
}

instruction "cmpxchgb.3" {
    architecture = "x86-64";
    mnemonic = "cmpxchgb";
    builtin = "lock_cmpxchg";
    lock = true;
    operands = ["dst:atomic8", "src:gpr8"];
    encoding = "forms";
    reads = ["src", "rax", "memory"];
    writes = ["rax", "flags", "memory"];
}

instruction "xaddb.3" {
    architecture = "x86-64";
    mnemonic = "xaddb";
    builtin = "lock_xadd";
    lock = true;
    operands = ["dst:atomic8", "src:gpr8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "flags", "memory"];
}

instruction "cmpxchgw" {
    architecture = "x86-64";
    builtin = "cmpxchg";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["dst", "src", "rax"];
    writes = ["dst", "rax", "flags"];
}

instruction "cmpxchgw.2" {
    architecture = "x86-64";
    mnemonic = "cmpxchgw";
    builtin = "cmpxchg";
    operands = ["dst:mem16", "src:gpr16"];
    encoding = "forms";
    reads = ["src", "rax", "memory"];
    writes = ["rax", "flags", "memory"];
}

instruction "cmpxchgw.3" {
    architecture = "x86-64";
    mnemonic = "cmpxchgw";
    builtin = "lock_cmpxchg";
    lock = true;
    operands = ["dst:atomic16", "src:gpr16"];
    encoding = "forms";
    reads = ["src", "rax", "memory"];
    writes = ["rax", "flags", "memory"];
}

instruction "xaddw.3" {
    architecture = "x86-64";
    mnemonic = "xaddw";
    builtin = "lock_xadd";
    lock = true;
    operands = ["dst:atomic16", "src:gpr16"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "flags", "memory"];
}

instruction "cmpxchgl" {
    architecture = "x86-64";
    builtin = "cmpxchg";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["dst", "src", "rax"];
    writes = ["dst", "rax", "flags"];
}

instruction "cmpxchgl.2" {
    architecture = "x86-64";
    mnemonic = "cmpxchgl";
    builtin = "cmpxchg";
    operands = ["dst:mem32", "src:gpr32"];
    encoding = "forms";
    reads = ["src", "rax", "memory"];
    writes = ["rax", "flags", "memory"];
}

instruction "cmpxchgl.3" {
    architecture = "x86-64";
    mnemonic = "cmpxchgl";
    builtin = "lock_cmpxchg";
    lock = true;
    operands = ["dst:atomic32", "src:gpr32"];
    encoding = "forms";
    reads = ["src", "rax", "memory"];
    writes = ["rax", "flags", "memory"];
}

instruction "xaddl.3" {
    architecture = "x86-64";
    mnemonic = "xaddl";
    builtin = "lock_xadd";
    lock = true;
    operands = ["dst:atomic32", "src:gpr32"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "flags", "memory"];
}

instruction "cmpxchgq" {
    architecture = "x86-64";
    builtin = "cmpxchg";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["dst", "src", "rax"];
    writes = ["dst", "rax", "flags"];
}

instruction "cmpxchgq.2" {
    architecture = "x86-64";
    mnemonic = "cmpxchgq";
    builtin = "cmpxchg";
    operands = ["dst:mem64", "src:gpr64"];
    encoding = "forms";
    reads = ["src", "rax", "memory"];
    writes = ["rax", "flags", "memory"];
}

instruction "cmpxchgq.3" {
    architecture = "x86-64";
    mnemonic = "cmpxchgq";
    builtin = "lock_cmpxchg";
    lock = true;
    operands = ["dst:atomic64", "src:gpr64"];
    encoding = "forms";
    reads = ["src", "rax", "memory"];
    writes = ["rax", "flags", "memory"];
}

instruction "xaddq.3" {
    architecture = "x86-64";
    mnemonic = "xaddq";
    builtin = "lock_xadd";
    lock = true;
    operands = ["dst:atomic64", "src:gpr64"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["src", "flags", "memory"];
}

instruction "movbew" {
    architecture = "x86-64";
    builtin = "movbe";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    features = ["movbe"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movbel" {
    architecture = "x86-64";
    builtin = "movbe";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    features = ["movbe"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movbeq" {
    architecture = "x86-64";
    builtin = "movbe";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    features = ["movbe"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movbew.2" {
    architecture = "x86-64";
    mnemonic = "movbew";
    builtin = "movbe";
    operands = ["dst:mem16", "src:gpr16"];
    encoding = "forms";
    features = ["movbe"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "movbel.2" {
    architecture = "x86-64";
    mnemonic = "movbel";
    builtin = "movbe";
    operands = ["dst:mem32", "src:gpr32"];
    encoding = "forms";
    features = ["movbe"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "movbeq.2" {
    architecture = "x86-64";
    mnemonic = "movbeq";
    builtin = "movbe";
    operands = ["dst:mem64", "src:gpr64"];
    encoding = "forms";
    features = ["movbe"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "movzbw" {
    architecture = "x86-64";
    builtin = "movzx";
    operands = ["dst:gpr16", "src:gpr8"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movzbw.2" {
    architecture = "x86-64";
    mnemonic = "movzbw";
    builtin = "movzx";
    operands = ["dst:gpr16", "src:mem8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movzbl" {
    architecture = "x86-64";
    builtin = "movzx";
    operands = ["dst:gpr32", "src:gpr8"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movzbl.2" {
    architecture = "x86-64";
    mnemonic = "movzbl";
    builtin = "movzx";
    operands = ["dst:gpr32", "src:mem8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movzbq" {
    architecture = "x86-64";
    builtin = "movzx";
    operands = ["dst:gpr64", "src:gpr8"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movzbq.2" {
    architecture = "x86-64";
    mnemonic = "movzbq";
    builtin = "movzx";
    operands = ["dst:gpr64", "src:mem8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movzwl" {
    architecture = "x86-64";
    builtin = "movzx";
    operands = ["dst:gpr32", "src:gpr16"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movzwl.2" {
    architecture = "x86-64";
    mnemonic = "movzwl";
    builtin = "movzx";
    operands = ["dst:gpr32", "src:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movzwq" {
    architecture = "x86-64";
    builtin = "movzx";
    operands = ["dst:gpr64", "src:gpr16"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movzwq.2" {
    architecture = "x86-64";
    mnemonic = "movzwq";
    builtin = "movzx";
    operands = ["dst:gpr64", "src:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movsbw" {
    architecture = "x86-64";
    builtin = "movsx";
    operands = ["dst:gpr16", "src:gpr8"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movsbw.2" {
    architecture = "x86-64";
    mnemonic = "movsbw";
    builtin = "movsx";
    operands = ["dst:gpr16", "src:mem8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movsbl" {
    architecture = "x86-64";
    builtin = "movsx";
    operands = ["dst:gpr32", "src:gpr8"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movsbl.2" {
    architecture = "x86-64";
    mnemonic = "movsbl";
    builtin = "movsx";
    operands = ["dst:gpr32", "src:mem8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movsbq" {
    architecture = "x86-64";
    builtin = "movsx";
    operands = ["dst:gpr64", "src:gpr8"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movsbq.2" {
    architecture = "x86-64";
    mnemonic = "movsbq";
    builtin = "movsx";
    operands = ["dst:gpr64", "src:mem8"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movswl" {
    architecture = "x86-64";
    builtin = "movsx";
    operands = ["dst:gpr32", "src:gpr16"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movswl.2" {
    architecture = "x86-64";
    mnemonic = "movswl";
    builtin = "movsx";
    operands = ["dst:gpr32", "src:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movswq" {
    architecture = "x86-64";
    builtin = "movsx";
    operands = ["dst:gpr64", "src:gpr16"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movswq.2" {
    architecture = "x86-64";
    mnemonic = "movswq";
    builtin = "movsx";
    operands = ["dst:gpr64", "src:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movslq" {
    architecture = "x86-64";
    builtin = "movsx";
    operands = ["dst:gpr64", "src:gpr32"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movslq.2" {
    architecture = "x86-64";
    mnemonic = "movslq";
    builtin = "movsx";
    operands = ["dst:gpr64", "src:mem32"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "leaq" {
    architecture = "x86-64";
    builtin = "lea";
    operands = ["dst:gpr64", "src:atomic"];
    encoding = "forms";
    writes = ["dst"];
    latency = 2;
}

instruction "bsfw" {
    architecture = "x86-64";
    builtin = "bsf";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst", "flags"];
}

instruction "bsfw.2" {
    architecture = "x86-64";
    mnemonic = "bsfw";
    builtin = "bsf";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst", "flags"];
}

instruction "bsfl" {
    architecture = "x86-64";
    builtin = "bsf";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "bsfl.2" {
    architecture = "x86-64";
    mnemonic = "bsfl";
    builtin = "bsf";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst", "flags"];
}

instruction "bsfq" {
    architecture = "x86-64";
    builtin = "bsf";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "bsfq.2" {
    architecture = "x86-64";
    mnemonic = "bsfq";
    builtin = "bsf";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst", "flags"];
}

instruction "bsrw" {
    architecture = "x86-64";
    builtin = "bsr";
    operands = ["dst:gpr16", "src:gpr16"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst", "flags"];
}

instruction "bsrw.2" {
    architecture = "x86-64";
    mnemonic = "bsrw";
    builtin = "bsr";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst", "flags"];
}

instruction "bsrl" {
    architecture = "x86-64";
    builtin = "bsr";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "bsrl.2" {
    architecture = "x86-64";
    mnemonic = "bsrl";
    builtin = "bsr";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst", "flags"];
}

instruction "bsrq" {
    architecture = "x86-64";
    builtin = "bsr";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "bsrq.2" {
    architecture = "x86-64";
    mnemonic = "bsrq";
    builtin = "bsr";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst", "flags"];
}

instruction "mulb" {
    architecture = "x86-64";
    builtin = "mul";
    operands = ["op0:gpr8"];
    encoding = "forms";
    reads = ["op0", "rax"];
    writes = ["rax", "flags"];
}

instruction "mulw" {
    architecture = "x86-64";
    builtin = "mul";
    operands = ["op0:gpr16"];
    encoding = "forms";
    reads = ["op0", "rax"];
    writes = ["rax", "flags", "rdx"];
}

instruction "mull" {
    architecture = "x86-64";
    builtin = "mul";
    operands = ["op0:gpr32"];
    encoding = "forms";
    reads = ["op0", "rax"];
    writes = ["rax", "flags", "rdx"];
    latency = 3;
}

instruction "mulq" {
    architecture = "x86-64";
    builtin = "mul";
    operands = ["op0:gpr64"];
    encoding = "forms";
    reads = ["op0", "rax"];
    writes = ["rax", "flags", "rdx"];
    latency = 3;
}

instruction "imulb" {
    architecture = "x86-64";
    builtin = "imul_full";
    operands = ["op0:gpr8"];
    encoding = "forms";
    reads = ["op0", "rax"];
    writes = ["rax", "flags"];
}

instruction "imulw.2" {
    architecture = "x86-64";
    mnemonic = "imulw";
    builtin = "imul_full";
    operands = ["op0:gpr16"];
    encoding = "forms";
    reads = ["op0", "rax"];
    writes = ["rax", "flags", "rdx"];
}

instruction "imull.2" {
    architecture = "x86-64";
    mnemonic = "imull";
    builtin = "imul_full";
    operands = ["op0:gpr32"];
    encoding = "forms";
    reads = ["op0", "rax"];
    writes = ["rax", "flags", "rdx"];
}

instruction "imulq.2" {
    architecture = "x86-64";
    mnemonic = "imulq";
    builtin = "imul_full";
    operands = ["op0:gpr64"];
    encoding = "forms";
    reads = ["op0", "rax"];
    writes = ["rax", "flags", "rdx"];
}

instruction "divb" {
    architecture = "x86-64";
    builtin = "div";
    operands = ["op0:gpr8"];
    encoding = "forms";
    reads = ["op0", "rax"];
    writes = ["rax", "flags"];
}

instruction "divw" {
    architecture = "x86-64";
    builtin = "div";
    operands = ["op0:gpr16"];
    encoding = "forms";
    reads = ["op0", "rax", "rdx"];
    writes = ["rax", "flags", "rdx"];
}

instruction "divl" {
    architecture = "x86-64";
    builtin = "div";
    operands = ["op0:gpr32"];
    encoding = "forms";
    reads = ["op0", "rax", "rdx"];
    writes = ["rax", "flags", "rdx"];
    latency = 26;
}

instruction "divq" {
    architecture = "x86-64";
    builtin = "div";
    operands = ["op0:gpr64"];
    encoding = "forms";
    reads = ["op0", "rax", "rdx"];
    writes = ["rax", "flags", "rdx"];
    latency = 40;
}

instruction "idivb" {
    architecture = "x86-64";
    builtin = "idiv";
    operands = ["op0:gpr8"];
    encoding = "forms";
    reads = ["op0", "rax"];
    writes = ["rax", "flags"];
}

instruction "idivw" {
    architecture = "x86-64";
    builtin = "idiv";
    operands = ["op0:gpr16"];
    encoding = "forms";
    reads = ["op0", "rax", "rdx"];
    writes = ["rax", "flags", "rdx"];
}

instruction "idivl" {
    architecture = "x86-64";
    builtin = "idiv";
    operands = ["op0:gpr32"];
    encoding = "forms";
    reads = ["op0", "rax", "rdx"];
    writes = ["rax", "flags", "rdx"];
    latency = 26;
}

instruction "idivq" {
    architecture = "x86-64";
    builtin = "idiv";
    operands = ["op0:gpr64"];
    encoding = "forms";
    reads = ["op0", "rax", "rdx"];
    writes = ["rax", "flags", "rdx"];
    latency = 40;
}

instruction "cwd" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["rax"];
    writes = ["rdx"];
}

instruction "cdq" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["rax"];
    writes = ["rdx"];
}

instruction "cqo" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["rax"];
    writes = ["rdx"];
}

instruction "flds" {
    architecture = "x86-64";
    builtin = "fld";
    operands = ["op0:mem32"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fldl" {
    architecture = "x86-64";
    builtin = "fld";
    operands = ["op0:mem64"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fldt" {
    architecture = "x86-64";
    builtin = "fld";
    operands = ["op0:mem80"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "filds" {
    architecture = "x86-64";
    builtin = "fild";
    operands = ["op0:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fildl" {
    architecture = "x86-64";
    builtin = "fild";
    operands = ["op0:mem32"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fildll" {
    architecture = "x86-64";
    builtin = "fild";
    operands = ["op0:mem64"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fsts" {
    architecture = "x86-64";
    builtin = "fst";
    operands = ["dst:mem32"];
    encoding = "forms";
    reads = ["st0"];
    writes = ["memory", "x87-status"];
}

instruction "fstl" {
    architecture = "x86-64";
    builtin = "fst";
    operands = ["dst:mem64"];
    encoding = "forms";
    reads = ["st0"];
    writes = ["memory", "x87-status"];
}

instruction "fstps" {
    architecture = "x86-64";
    builtin = "fstp";
    operands = ["dst:mem32"];
    encoding = "forms";
    reads = ["st0"];
    writes = ["memory", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fstpl" {
    architecture = "x86-64";
    builtin = "fstp";
    operands = ["dst:mem64"];
    encoding = "forms";
    reads = ["st0"];
    writes = ["memory", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fstpt" {
    architecture = "x86-64";
    builtin = "fstp";
    operands = ["dst:mem80"];
    encoding = "forms";
    reads = ["st0"];
    writes = ["memory", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fistps" {
    architecture = "x86-64";
    builtin = "fistp";
    operands = ["dst:mem16"];
    encoding = "forms";
    reads = ["st0"];
    writes = ["memory", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fistpl" {
    architecture = "x86-64";
    builtin = "fistp";
    operands = ["dst:mem32"];
    encoding = "forms";
    reads = ["st0"];
    writes = ["memory", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fistpll" {
    architecture = "x86-64";
    builtin = "fistp";
    operands = ["dst:mem64"];
    encoding = "forms";
    reads = ["st0"];
    writes = ["memory", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fadds" {
    architecture = "x86-64";
    builtin = "fadd";
    operands = ["op0:mem32"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "faddl" {
    architecture = "x86-64";
    builtin = "fadd";
    operands = ["op0:mem64"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fsubs" {
    architecture = "x86-64";
    builtin = "fsub";
    operands = ["op0:mem32"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fsubl" {
    architecture = "x86-64";
    builtin = "fsub";
    operands = ["op0:mem64"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fsubrs" {
    architecture = "x86-64";
    builtin = "fsubr";
    operands = ["op0:mem32"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fsubrl" {
    architecture = "x86-64";
    builtin = "fsubr";
    operands = ["op0:mem64"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fmuls" {
    architecture = "x86-64";
    builtin = "fmul";
    operands = ["op0:mem32"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fmull" {
    architecture = "x86-64";
    builtin = "fmul";
    operands = ["op0:mem64"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fdivs" {
    architecture = "x86-64";
    builtin = "fdiv";
    operands = ["op0:mem32"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fdivl" {
    architecture = "x86-64";
    builtin = "fdiv";
    operands = ["op0:mem64"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fdivrs" {
    architecture = "x86-64";
    builtin = "fdivr";
    operands = ["op0:mem32"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fdivrl" {
    architecture = "x86-64";
    builtin = "fdivr";
    operands = ["op0:mem64"];
    encoding = "forms";
    reads = ["st0", "memory"];
    writes = ["st0", "x87-status"];
}

instruction "fadd" {
    architecture = "x86-64";
    operands = ["dst:st@st0", "src:st@st1"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fadd.2" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub" {
    architecture = "x86-64";
    operands = ["dst:st@st0", "src:st@st1"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.2" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr" {
    architecture = "x86-64";
    operands = ["dst:st@st0", "src:st@st1"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.2" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul" {
    architecture = "x86-64";
    operands = ["dst:st@st0", "src:st@st1"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.2" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv" {
    architecture = "x86-64";
    operands = ["dst:st@st0", "src:st@st1"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.2" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr" {
    architecture = "x86-64";
    operands = ["dst:st@st0", "src:st@st1"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.2" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "faddp" {
    architecture = "x86-64";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubp" {
    architecture = "x86-64";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubrp" {
    architecture = "x86-64";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fmulp" {
    architecture = "x86-64";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivp" {
    architecture = "x86-64";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivrp" {
    architecture = "x86-64";
    operands = ["dst:st@st1", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcomi" {
    architecture = "x86-64";
    operands = ["dst:st@st0", "src:st@st1"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fucomi" {
    architecture = "x86-64";
    operands = ["dst:st@st0", "src:st@st1"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fcomip" {
    architecture = "x86-64";
    operands = ["dst:st@st0", "src:st@st1"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fucomip" {
    architecture = "x86-64";
    operands = ["dst:st@st0", "src:st@st1"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fxch" {
    architecture = "x86-64";
    operands = ["dst:st@st1"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "st0"];
}

instruction "fld" {
    architecture = "x86-64";
    operands = ["op0:st@st1"];
    encoding = "forms";
    reads = ["op0"];
    writes = ["st0"];
    x87_stack_delta = 1;
}

instruction "fstp" {
    architecture = "x86-64";
    operands = ["dst:st@st1"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcom" {
    architecture = "x86-64";
    operands = ["op0:st@st1"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fucom" {
    architecture = "x86-64";
    operands = ["op0:st@st1"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fadd.3" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st0", "src:st@st2"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fadd.4" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.3" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st0", "src:st@st2"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.4" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.3" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st0", "src:st@st2"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.4" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.3" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st0", "src:st@st2"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.4" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.3" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st0", "src:st@st2"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.4" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.3" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st0", "src:st@st2"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.4" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "faddp.2" {
    architecture = "x86-64";
    mnemonic = "faddp";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubp.2" {
    architecture = "x86-64";
    mnemonic = "fsubp";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubrp.2" {
    architecture = "x86-64";
    mnemonic = "fsubrp";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fmulp.2" {
    architecture = "x86-64";
    mnemonic = "fmulp";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivp.2" {
    architecture = "x86-64";
    mnemonic = "fdivp";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivrp.2" {
    architecture = "x86-64";
    mnemonic = "fdivrp";
    operands = ["dst:st@st2", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcomi.2" {
    architecture = "x86-64";
    mnemonic = "fcomi";
    operands = ["dst:st@st0", "src:st@st2"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fucomi.2" {
    architecture = "x86-64";
    mnemonic = "fucomi";
    operands = ["dst:st@st0", "src:st@st2"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fcomip.2" {
    architecture = "x86-64";
    mnemonic = "fcomip";
    operands = ["dst:st@st0", "src:st@st2"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fucomip.2" {
    architecture = "x86-64";
    mnemonic = "fucomip";
    operands = ["dst:st@st0", "src:st@st2"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fxch.2" {
    architecture = "x86-64";
    mnemonic = "fxch";
    operands = ["dst:st@st2"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "st0"];
}

instruction "fld.2" {
    architecture = "x86-64";
    mnemonic = "fld";
    operands = ["op0:st@st2"];
    encoding = "forms";
    reads = ["op0"];
    writes = ["st0"];
    x87_stack_delta = 1;
}

instruction "fstp.2" {
    architecture = "x86-64";
    mnemonic = "fstp";
    operands = ["dst:st@st2"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcom.2" {
    architecture = "x86-64";
    mnemonic = "fcom";
    operands = ["op0:st@st2"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fucom.2" {
    architecture = "x86-64";
    mnemonic = "fucom";
    operands = ["op0:st@st2"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fadd.5" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st0", "src:st@st3"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fadd.6" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.5" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st0", "src:st@st3"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.6" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.5" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st0", "src:st@st3"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.6" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.5" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st0", "src:st@st3"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.6" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.5" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st0", "src:st@st3"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.6" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.5" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st0", "src:st@st3"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.6" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "faddp.3" {
    architecture = "x86-64";
    mnemonic = "faddp";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubp.3" {
    architecture = "x86-64";
    mnemonic = "fsubp";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubrp.3" {
    architecture = "x86-64";
    mnemonic = "fsubrp";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fmulp.3" {
    architecture = "x86-64";
    mnemonic = "fmulp";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivp.3" {
    architecture = "x86-64";
    mnemonic = "fdivp";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivrp.3" {
    architecture = "x86-64";
    mnemonic = "fdivrp";
    operands = ["dst:st@st3", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcomi.3" {
    architecture = "x86-64";
    mnemonic = "fcomi";
    operands = ["dst:st@st0", "src:st@st3"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fucomi.3" {
    architecture = "x86-64";
    mnemonic = "fucomi";
    operands = ["dst:st@st0", "src:st@st3"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fcomip.3" {
    architecture = "x86-64";
    mnemonic = "fcomip";
    operands = ["dst:st@st0", "src:st@st3"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fucomip.3" {
    architecture = "x86-64";
    mnemonic = "fucomip";
    operands = ["dst:st@st0", "src:st@st3"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fxch.3" {
    architecture = "x86-64";
    mnemonic = "fxch";
    operands = ["dst:st@st3"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "st0"];
}

instruction "fld.3" {
    architecture = "x86-64";
    mnemonic = "fld";
    operands = ["op0:st@st3"];
    encoding = "forms";
    reads = ["op0"];
    writes = ["st0"];
    x87_stack_delta = 1;
}

instruction "fstp.3" {
    architecture = "x86-64";
    mnemonic = "fstp";
    operands = ["dst:st@st3"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcom.3" {
    architecture = "x86-64";
    mnemonic = "fcom";
    operands = ["op0:st@st3"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fucom.3" {
    architecture = "x86-64";
    mnemonic = "fucom";
    operands = ["op0:st@st3"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fadd.7" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st0", "src:st@st4"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fadd.8" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.7" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st0", "src:st@st4"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.8" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.7" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st0", "src:st@st4"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.8" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.7" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st0", "src:st@st4"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.8" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.7" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st0", "src:st@st4"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.8" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.7" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st0", "src:st@st4"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.8" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "faddp.4" {
    architecture = "x86-64";
    mnemonic = "faddp";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubp.4" {
    architecture = "x86-64";
    mnemonic = "fsubp";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubrp.4" {
    architecture = "x86-64";
    mnemonic = "fsubrp";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fmulp.4" {
    architecture = "x86-64";
    mnemonic = "fmulp";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivp.4" {
    architecture = "x86-64";
    mnemonic = "fdivp";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivrp.4" {
    architecture = "x86-64";
    mnemonic = "fdivrp";
    operands = ["dst:st@st4", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcomi.4" {
    architecture = "x86-64";
    mnemonic = "fcomi";
    operands = ["dst:st@st0", "src:st@st4"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fucomi.4" {
    architecture = "x86-64";
    mnemonic = "fucomi";
    operands = ["dst:st@st0", "src:st@st4"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fcomip.4" {
    architecture = "x86-64";
    mnemonic = "fcomip";
    operands = ["dst:st@st0", "src:st@st4"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fucomip.4" {
    architecture = "x86-64";
    mnemonic = "fucomip";
    operands = ["dst:st@st0", "src:st@st4"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fxch.4" {
    architecture = "x86-64";
    mnemonic = "fxch";
    operands = ["dst:st@st4"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "st0"];
}

instruction "fld.4" {
    architecture = "x86-64";
    mnemonic = "fld";
    operands = ["op0:st@st4"];
    encoding = "forms";
    reads = ["op0"];
    writes = ["st0"];
    x87_stack_delta = 1;
}

instruction "fstp.4" {
    architecture = "x86-64";
    mnemonic = "fstp";
    operands = ["dst:st@st4"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcom.4" {
    architecture = "x86-64";
    mnemonic = "fcom";
    operands = ["op0:st@st4"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fucom.4" {
    architecture = "x86-64";
    mnemonic = "fucom";
    operands = ["op0:st@st4"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fadd.9" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st0", "src:st@st5"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fadd.10" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.9" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st0", "src:st@st5"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.10" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.9" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st0", "src:st@st5"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.10" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.9" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st0", "src:st@st5"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.10" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.9" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st0", "src:st@st5"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.10" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.9" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st0", "src:st@st5"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.10" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "faddp.5" {
    architecture = "x86-64";
    mnemonic = "faddp";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubp.5" {
    architecture = "x86-64";
    mnemonic = "fsubp";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubrp.5" {
    architecture = "x86-64";
    mnemonic = "fsubrp";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fmulp.5" {
    architecture = "x86-64";
    mnemonic = "fmulp";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivp.5" {
    architecture = "x86-64";
    mnemonic = "fdivp";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivrp.5" {
    architecture = "x86-64";
    mnemonic = "fdivrp";
    operands = ["dst:st@st5", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcomi.5" {
    architecture = "x86-64";
    mnemonic = "fcomi";
    operands = ["dst:st@st0", "src:st@st5"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fucomi.5" {
    architecture = "x86-64";
    mnemonic = "fucomi";
    operands = ["dst:st@st0", "src:st@st5"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fcomip.5" {
    architecture = "x86-64";
    mnemonic = "fcomip";
    operands = ["dst:st@st0", "src:st@st5"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fucomip.5" {
    architecture = "x86-64";
    mnemonic = "fucomip";
    operands = ["dst:st@st0", "src:st@st5"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fxch.5" {
    architecture = "x86-64";
    mnemonic = "fxch";
    operands = ["dst:st@st5"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "st0"];
}

instruction "fld.5" {
    architecture = "x86-64";
    mnemonic = "fld";
    operands = ["op0:st@st5"];
    encoding = "forms";
    reads = ["op0"];
    writes = ["st0"];
    x87_stack_delta = 1;
}

instruction "fstp.5" {
    architecture = "x86-64";
    mnemonic = "fstp";
    operands = ["dst:st@st5"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcom.5" {
    architecture = "x86-64";
    mnemonic = "fcom";
    operands = ["op0:st@st5"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fucom.5" {
    architecture = "x86-64";
    mnemonic = "fucom";
    operands = ["op0:st@st5"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fadd.11" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st0", "src:st@st6"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fadd.12" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.11" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st0", "src:st@st6"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.12" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.11" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st0", "src:st@st6"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.12" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.11" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st0", "src:st@st6"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.12" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.11" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st0", "src:st@st6"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.12" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.11" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st0", "src:st@st6"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.12" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "faddp.6" {
    architecture = "x86-64";
    mnemonic = "faddp";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubp.6" {
    architecture = "x86-64";
    mnemonic = "fsubp";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubrp.6" {
    architecture = "x86-64";
    mnemonic = "fsubrp";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fmulp.6" {
    architecture = "x86-64";
    mnemonic = "fmulp";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivp.6" {
    architecture = "x86-64";
    mnemonic = "fdivp";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivrp.6" {
    architecture = "x86-64";
    mnemonic = "fdivrp";
    operands = ["dst:st@st6", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcomi.6" {
    architecture = "x86-64";
    mnemonic = "fcomi";
    operands = ["dst:st@st0", "src:st@st6"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fucomi.6" {
    architecture = "x86-64";
    mnemonic = "fucomi";
    operands = ["dst:st@st0", "src:st@st6"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fcomip.6" {
    architecture = "x86-64";
    mnemonic = "fcomip";
    operands = ["dst:st@st0", "src:st@st6"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fucomip.6" {
    architecture = "x86-64";
    mnemonic = "fucomip";
    operands = ["dst:st@st0", "src:st@st6"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fxch.6" {
    architecture = "x86-64";
    mnemonic = "fxch";
    operands = ["dst:st@st6"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "st0"];
}

instruction "fld.6" {
    architecture = "x86-64";
    mnemonic = "fld";
    operands = ["op0:st@st6"];
    encoding = "forms";
    reads = ["op0"];
    writes = ["st0"];
    x87_stack_delta = 1;
}

instruction "fstp.6" {
    architecture = "x86-64";
    mnemonic = "fstp";
    operands = ["dst:st@st6"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcom.6" {
    architecture = "x86-64";
    mnemonic = "fcom";
    operands = ["op0:st@st6"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fucom.6" {
    architecture = "x86-64";
    mnemonic = "fucom";
    operands = ["op0:st@st6"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fadd.13" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st0", "src:st@st7"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fadd.14" {
    architecture = "x86-64";
    mnemonic = "fadd";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.13" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st0", "src:st@st7"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsub.14" {
    architecture = "x86-64";
    mnemonic = "fsub";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.13" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st0", "src:st@st7"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fsubr.14" {
    architecture = "x86-64";
    mnemonic = "fsubr";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.13" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st0", "src:st@st7"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fmul.14" {
    architecture = "x86-64";
    mnemonic = "fmul";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.13" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st0", "src:st@st7"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdiv.14" {
    architecture = "x86-64";
    mnemonic = "fdiv";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.13" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st0", "src:st@st7"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "fdivr.14" {
    architecture = "x86-64";
    mnemonic = "fdivr";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
}

instruction "faddp.7" {
    architecture = "x86-64";
    mnemonic = "faddp";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubp.7" {
    architecture = "x86-64";
    mnemonic = "fsubp";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fsubrp.7" {
    architecture = "x86-64";
    mnemonic = "fsubrp";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fmulp.7" {
    architecture = "x86-64";
    mnemonic = "fmulp";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivp.7" {
    architecture = "x86-64";
    mnemonic = "fdivp";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fdivrp.7" {
    architecture = "x86-64";
    mnemonic = "fdivrp";
    operands = ["dst:st@st7", "src:st@st0"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcomi.7" {
    architecture = "x86-64";
    mnemonic = "fcomi";
    operands = ["dst:st@st0", "src:st@st7"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fucomi.7" {
    architecture = "x86-64";
    mnemonic = "fucomi";
    operands = ["dst:st@st0", "src:st@st7"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
}

instruction "fcomip.7" {
    architecture = "x86-64";
    mnemonic = "fcomip";
    operands = ["dst:st@st0", "src:st@st7"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fucomip.7" {
    architecture = "x86-64";
    mnemonic = "fucomip";
    operands = ["dst:st@st0", "src:st@st7"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst", "flags"];
    x87_stack_delta = -1;
}

instruction "fxch.7" {
    architecture = "x86-64";
    mnemonic = "fxch";
    operands = ["dst:st@st7"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "st0"];
}

instruction "fld.7" {
    architecture = "x86-64";
    mnemonic = "fld";
    operands = ["op0:st@st7"];
    encoding = "forms";
    reads = ["op0"];
    writes = ["st0"];
    x87_stack_delta = 1;
}

instruction "fstp.7" {
    architecture = "x86-64";
    mnemonic = "fstp";
    operands = ["dst:st@st7"];
    encoding = "forms";
    reads = ["dst", "st0"];
    writes = ["dst", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fcom.7" {
    architecture = "x86-64";
    mnemonic = "fcom";
    operands = ["op0:st@st7"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fucom.7" {
    architecture = "x86-64";
    mnemonic = "fucom";
    operands = ["op0:st@st7"];
    encoding = "forms";
    reads = ["op0", "st0"];
    writes = ["x87-status"];
}

instruction "fabs" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["st0", "x87-status"];
}

instruction "fchs" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["st0", "x87-status"];
}

instruction "fsqrt" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["st0", "x87-status"];
}

instruction "frndint" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["st0", "x87-status"];
}

instruction "fsin" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["st0", "x87-status"];
}

instruction "fcos" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["st0", "x87-status"];
}

instruction "f2xm1" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["st0", "x87-status"];
}

instruction "ftst" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["x87-status"];
}

instruction "fxam" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["x87-status"];
}

instruction "fyl2x" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0", "st1"];
    writes = ["st0", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fpatan" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0", "st1"];
    writes = ["st0", "x87-status"];
    x87_stack_delta = -1;
}

instruction "fprem" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0", "st1"];
    writes = ["st0", "x87-status"];
}

instruction "fprem1" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0", "st1"];
    writes = ["st0", "x87-status"];
}

instruction "fscale" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0", "st1"];
    writes = ["st0", "x87-status"];
}

instruction "fptan" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["st0", "st1", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fsincos" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["st0", "st1", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fxtract" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0"];
    writes = ["st0", "st1", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fcompp" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0", "st1"];
    writes = ["x87-status"];
    x87_stack_delta = -2;
}

instruction "fucompp" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["st0", "st1"];
    writes = ["x87-status"];
    x87_stack_delta = -2;
}

instruction "fld1" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fldz" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fldpi" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fldl2e" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fldl2t" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fldlg2" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fldln2" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["st0", "x87-status"];
    x87_stack_delta = 1;
}

instruction "fldcw" {
    architecture = "x86-64";
    operands = ["op0:mem16"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["x87-control"];
}

instruction "fnstcw" {
    architecture = "x86-64";
    operands = ["dst:mem16"];
    encoding = "forms";
    reads = ["x87-control"];
    writes = ["memory"];
}

instruction "fnstsw" {
    architecture = "x86-64";
    operands = ["dst:mem16"];
    encoding = "forms";
    reads = ["x87-status"];
    writes = ["memory"];
}

instruction "fnstsw.2" {
    architecture = "x86-64";
    mnemonic = "fnstsw";
    operands = ["dst:gpr16@rax"];
    encoding = "forms";
    reads = ["x87-status"];
    writes = ["dst"];
}

instruction "fnclex" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["x87-status"];
}

instruction "fclex" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["x87-status"];
}

instruction "fwait" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["x87-status"];
}

instruction "fninit" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["x87-control", "x87-status"];
    x87_stack_reset = true;
}

instruction "finit" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["x87-control", "x87-status"];
    x87_stack_reset = true;
}

instruction "emms" {
    architecture = "x86-64";
    encoding = "forms";
    writes = ["x87-status"];
    x87_stack_reset = true;
}

instruction "sahf" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["rax"];
    writes = ["flags"];
}

instruction "lahf" {
    architecture = "x86-64";
    encoding = "forms";
    reads = ["flags"];
    writes = ["rax"];
}

instruction "btw.2" {
    architecture = "x86-64";
    mnemonic = "btw";
    builtin = "bt";
    operands = ["op0:mem16", "src:gpr16+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "btl.2" {
    architecture = "x86-64";
    mnemonic = "btl";
    builtin = "bt";
    operands = ["op0:mem32", "src:gpr32+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "btq.2" {
    architecture = "x86-64";
    mnemonic = "btq";
    builtin = "bt";
    operands = ["op0:mem64", "src:gpr64+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags"];
}

instruction "btsw.2" {
    architecture = "x86-64";
    mnemonic = "btsw";
    builtin = "bts";
    operands = ["dst:mem16", "src:gpr16+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "btsl.2" {
    architecture = "x86-64";
    mnemonic = "btsl";
    builtin = "bts";
    operands = ["dst:mem32", "src:gpr32+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "btsq.2" {
    architecture = "x86-64";
    mnemonic = "btsq";
    builtin = "bts";
    operands = ["dst:mem64", "src:gpr64+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "btrw.2" {
    architecture = "x86-64";
    mnemonic = "btrw";
    builtin = "btr";
    operands = ["dst:mem16", "src:gpr16+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "btrl.2" {
    architecture = "x86-64";
    mnemonic = "btrl";
    builtin = "btr";
    operands = ["dst:mem32", "src:gpr32+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "btrq.2" {
    architecture = "x86-64";
    mnemonic = "btrq";
    builtin = "btr";
    operands = ["dst:mem64", "src:gpr64+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "btcw.2" {
    architecture = "x86-64";
    mnemonic = "btcw";
    builtin = "btc";
    operands = ["dst:mem16", "src:gpr16+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "btcl.2" {
    architecture = "x86-64";
    mnemonic = "btcl";
    builtin = "btc";
    operands = ["dst:mem32", "src:gpr32+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "btcq.2" {
    architecture = "x86-64";
    mnemonic = "btcq";
    builtin = "btc";
    operands = ["dst:mem64", "src:gpr64+i8"];
    encoding = "forms";
    reads = ["src", "memory"];
    writes = ["flags", "memory"];
}

instruction "cmovew.2" {
    architecture = "x86-64";
    mnemonic = "cmovew";
    builtin = "cmove";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovel.2" {
    architecture = "x86-64";
    mnemonic = "cmovel";
    builtin = "cmove";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmoveq.2" {
    architecture = "x86-64";
    mnemonic = "cmoveq";
    builtin = "cmove";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovnew.2" {
    architecture = "x86-64";
    mnemonic = "cmovnew";
    builtin = "cmovne";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovnel.2" {
    architecture = "x86-64";
    mnemonic = "cmovnel";
    builtin = "cmovne";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovneq.2" {
    architecture = "x86-64";
    mnemonic = "cmovneq";
    builtin = "cmovne";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovaw.2" {
    architecture = "x86-64";
    mnemonic = "cmovaw";
    builtin = "cmova";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmoval.2" {
    architecture = "x86-64";
    mnemonic = "cmoval";
    builtin = "cmova";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovaq.2" {
    architecture = "x86-64";
    mnemonic = "cmovaq";
    builtin = "cmova";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovaew.2" {
    architecture = "x86-64";
    mnemonic = "cmovaew";
    builtin = "cmovae";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovael.2" {
    architecture = "x86-64";
    mnemonic = "cmovael";
    builtin = "cmovae";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovaeq.2" {
    architecture = "x86-64";
    mnemonic = "cmovaeq";
    builtin = "cmovae";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovbw.2" {
    architecture = "x86-64";
    mnemonic = "cmovbw";
    builtin = "cmovb";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovbl.2" {
    architecture = "x86-64";
    mnemonic = "cmovbl";
    builtin = "cmovb";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovbq.2" {
    architecture = "x86-64";
    mnemonic = "cmovbq";
    builtin = "cmovb";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovbew.2" {
    architecture = "x86-64";
    mnemonic = "cmovbew";
    builtin = "cmovbe";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovbel.2" {
    architecture = "x86-64";
    mnemonic = "cmovbel";
    builtin = "cmovbe";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovbeq.2" {
    architecture = "x86-64";
    mnemonic = "cmovbeq";
    builtin = "cmovbe";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovgw.2" {
    architecture = "x86-64";
    mnemonic = "cmovgw";
    builtin = "cmovg";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovgl.2" {
    architecture = "x86-64";
    mnemonic = "cmovgl";
    builtin = "cmovg";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovgq.2" {
    architecture = "x86-64";
    mnemonic = "cmovgq";
    builtin = "cmovg";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovgew.2" {
    architecture = "x86-64";
    mnemonic = "cmovgew";
    builtin = "cmovge";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovgel.2" {
    architecture = "x86-64";
    mnemonic = "cmovgel";
    builtin = "cmovge";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovgeq.2" {
    architecture = "x86-64";
    mnemonic = "cmovgeq";
    builtin = "cmovge";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovlw.2" {
    architecture = "x86-64";
    mnemonic = "cmovlw";
    builtin = "cmovl";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovll.2" {
    architecture = "x86-64";
    mnemonic = "cmovll";
    builtin = "cmovl";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovlq.2" {
    architecture = "x86-64";
    mnemonic = "cmovlq";
    builtin = "cmovl";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovlew.2" {
    architecture = "x86-64";
    mnemonic = "cmovlew";
    builtin = "cmovle";
    operands = ["dst:gpr16", "src:mem16"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovlel.2" {
    architecture = "x86-64";
    mnemonic = "cmovlel";
    builtin = "cmovle";
    operands = ["dst:gpr32", "src:mem32"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "cmovleq.2" {
    architecture = "x86-64";
    mnemonic = "cmovleq";
    builtin = "cmovle";
    operands = ["dst:gpr64", "src:mem64"];
    encoding = "forms";
    reads = ["dst", "flags", "memory"];
    writes = ["dst"];
}

instruction "pushq" {
    architecture = "x86-64";
    builtin = "push";
    operands = ["op0:reg64+s32"];
    encoding = "forms";
    reads = ["op0", "rsp"];
    writes = ["rsp", "memory"];
    stack_delta = -8;
}

instruction "popq" {
    architecture = "x86-64";
    builtin = "pop";
    operands = ["dst:reg64"];
    encoding = "forms";
    reads = ["rsp", "memory"];
    writes = ["dst", "rsp"];
    stack_delta = 8;
}

instruction "vzeroupper" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["avx"];
    writes = ["simd-upper"];
}

instruction "movdqa" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movdqu" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movdqa.2" {
    architecture = "x86-64";
    mnemonic = "movdqa";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movdqa.3" {
    architecture = "x86-64";
    mnemonic = "movdqa";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "movdqu.2" {
    architecture = "x86-64";
    mnemonic = "movdqu";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movdqu.3" {
    architecture = "x86-64";
    mnemonic = "movdqu";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "movss" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movss.2" {
    architecture = "x86-64";
    mnemonic = "movss";
    operands = ["dst:xmm", "src:mem32"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movss.3" {
    architecture = "x86-64";
    mnemonic = "movss";
    operands = ["dst:mem32", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "movsd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
    latency = 4;
}

instruction "movsd.2" {
    architecture = "x86-64";
    mnemonic = "movsd";
    operands = ["dst:xmm", "src:mem64"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movsd.3" {
    architecture = "x86-64";
    mnemonic = "movsd";
    operands = ["dst:mem64", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "addss" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "subss" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "mulss" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "divss" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "addsd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "subsd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "mulsd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "divsd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "ucomiss" {
    architecture = "x86-64";
    operands = ["op0:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "ucomisd" {
    architecture = "x86-64";
    operands = ["op0:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "comiss" {
    architecture = "x86-64";
    operands = ["op0:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "comisd" {
    architecture = "x86-64";
    operands = ["op0:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "sqrtss" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "sqrtsd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvtdq2ps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "vcvtdq2ps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vcvtdq2ps.2" {
    architecture = "x86-64";
    mnemonic = "vcvtdq2ps";
    operands = ["dst:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvttps2dq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "vcvttps2dq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vcvttps2dq.2" {
    architecture = "x86-64";
    mnemonic = "vcvttps2dq";
    operands = ["dst:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvtss2sd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvtsi2ssl" {
    architecture = "x86-64";
    builtin = "cvtsi2ss";
    operands = ["dst:xmm", "src:gpr32"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvttss2sil" {
    architecture = "x86-64";
    builtin = "cvttss2si";
    operands = ["dst:gpr32", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvtsi2ssq" {
    architecture = "x86-64";
    builtin = "cvtsi2ss";
    operands = ["dst:xmm", "src:gpr64"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvttss2siq" {
    architecture = "x86-64";
    builtin = "cvttss2si";
    operands = ["dst:gpr64", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvtsd2ss" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvtsi2sdl" {
    architecture = "x86-64";
    builtin = "cvtsi2sd";
    operands = ["dst:xmm", "src:gpr32"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvttsd2sil" {
    architecture = "x86-64";
    builtin = "cvttsd2si";
    operands = ["dst:gpr32", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvtsi2sdq" {
    architecture = "x86-64";
    builtin = "cvtsi2sd";
    operands = ["dst:xmm", "src:gpr64"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "cvttsd2siq" {
    architecture = "x86-64";
    builtin = "cvttsd2si";
    operands = ["dst:gpr64", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:gpr32"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
    latency = 2;
}

instruction "movd.2" {
    architecture = "x86-64";
    mnemonic = "movd";
    operands = ["dst:gpr32", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movq.4" {
    architecture = "x86-64";
    mnemonic = "movq";
    operands = ["dst:xmm", "src:gpr64"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movq.5" {
    architecture = "x86-64";
    mnemonic = "movq";
    operands = ["dst:gpr64", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "addps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
    latency = 4;
}

instruction "addpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "subps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "subpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "mulps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
    latency = 4;
}

instruction "mulpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "divps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
    latency = 11;
}

instruction "divpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "minps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "minpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "maxps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "maxpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "sqrtps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "sqrtpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "andps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "andpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "orps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "orpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "xorps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "xorpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "paddb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "paddw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "paddd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "paddq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psubb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psubw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psubd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psubq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pand" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pandn" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "por" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pxor" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pcmpeqb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pcmpeqw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pcmpeqd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pcmpgtb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pcmpgtw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pcmpgtd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmullw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
    latency = 5;
}

instruction "pmuludq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
    latency = 5;
}

instruction "psllw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "pslld" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "psllq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "psrlw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "psrld" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "psrlq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "psraw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "psrad" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "unpcklps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm"];
    encoding = "forms";
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "vunpcklps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vunpcklps.2" {
    architecture = "x86-64";
    mnemonic = "vunpcklps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "unpckhps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm"];
    encoding = "forms";
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "vunpckhps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vunpckhps.2" {
    architecture = "x86-64";
    mnemonic = "vunpckhps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "unpcklpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm"];
    encoding = "forms";
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "vunpcklpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vunpcklpd.2" {
    architecture = "x86-64";
    mnemonic = "vunpcklpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "unpckhpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm"];
    encoding = "forms";
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "vunpckhpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vunpckhpd.2" {
    architecture = "x86-64";
    mnemonic = "vunpckhpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "movlhps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm"];
    encoding = "forms";
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "vmovlhps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "movhlps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm"];
    encoding = "forms";
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "vmovhlps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "insertps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "vinsertps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpermilps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpermilps.2" {
    architecture = "x86-64";
    mnemonic = "vpermilps";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "shufps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "pshufd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    reads = ["op1"];
    writes = ["dst"];
}

instruction "pshuflw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    reads = ["op1"];
    writes = ["dst"];
}

instruction "pshufhw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    reads = ["op1"];
    writes = ["dst"];
}

instruction "haddps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "haddpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "hsubps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "hsubpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "addsubps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "addsubpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pshufb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "phaddw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "phaddd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "phsubw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "phsubd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmaddubsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmulhrsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pabsb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "pabsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "pabsd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "pblendw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "blendps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "blendpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "pmulld" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
    latency = 10;
}

instruction "pcmpeqq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pminsb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pminsd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pminuw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pminud" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmaxsb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmaxsd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmaxuw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmaxud" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "ptest" {
    architecture = "x86-64";
    operands = ["op0:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "roundps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "roundpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "pcmpgtq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.2"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "addps.2" {
    architecture = "x86-64";
    mnemonic = "addps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "addpd.2" {
    architecture = "x86-64";
    mnemonic = "addpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "paddb.2" {
    architecture = "x86-64";
    mnemonic = "paddb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pxor.2" {
    architecture = "x86-64";
    mnemonic = "pxor";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "vaddps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaddps.2" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaddpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaddpd.2" {
    architecture = "x86-64";
    mnemonic = "vaddpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vsubps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vsubps.2" {
    architecture = "x86-64";
    mnemonic = "vsubps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vsubpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vsubpd.2" {
    architecture = "x86-64";
    mnemonic = "vsubpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmulps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmulps.2" {
    architecture = "x86-64";
    mnemonic = "vmulps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmulpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmulpd.2" {
    architecture = "x86-64";
    mnemonic = "vmulpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vdivps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vdivps.2" {
    architecture = "x86-64";
    mnemonic = "vdivps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vdivpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vdivpd.2" {
    architecture = "x86-64";
    mnemonic = "vdivpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vminps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vminps.2" {
    architecture = "x86-64";
    mnemonic = "vminps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vminpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vminpd.2" {
    architecture = "x86-64";
    mnemonic = "vminpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmaxps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmaxps.2" {
    architecture = "x86-64";
    mnemonic = "vmaxps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmaxpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmaxpd.2" {
    architecture = "x86-64";
    mnemonic = "vmaxpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vandps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vandps.2" {
    architecture = "x86-64";
    mnemonic = "vandps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vandpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vandpd.2" {
    architecture = "x86-64";
    mnemonic = "vandpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vorps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vorps.2" {
    architecture = "x86-64";
    mnemonic = "vorps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vorpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vorpd.2" {
    architecture = "x86-64";
    mnemonic = "vorpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vxorps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vxorps.2" {
    architecture = "x86-64";
    mnemonic = "vxorps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vxorpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vxorpd.2" {
    architecture = "x86-64";
    mnemonic = "vxorpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vsqrtps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vsqrtps.2" {
    architecture = "x86-64";
    mnemonic = "vsqrtps";
    operands = ["dst:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vsqrtpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vsqrtpd.2" {
    architecture = "x86-64";
    mnemonic = "vsqrtpd";
    operands = ["dst:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpaddb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddb.2" {
    architecture = "x86-64";
    mnemonic = "vpaddb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddw.2" {
    architecture = "x86-64";
    mnemonic = "vpaddw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddd.2" {
    architecture = "x86-64";
    mnemonic = "vpaddd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddq.2" {
    architecture = "x86-64";
    mnemonic = "vpaddq";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubb.2" {
    architecture = "x86-64";
    mnemonic = "vpsubb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubw.2" {
    architecture = "x86-64";
    mnemonic = "vpsubw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubd.2" {
    architecture = "x86-64";
    mnemonic = "vpsubd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubq.2" {
    architecture = "x86-64";
    mnemonic = "vpsubq";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpand" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpand.2" {
    architecture = "x86-64";
    mnemonic = "vpand";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpandn" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpandn.2" {
    architecture = "x86-64";
    mnemonic = "vpandn";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpor" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpor.2" {
    architecture = "x86-64";
    mnemonic = "vpor";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpxor" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpxor.2" {
    architecture = "x86-64";
    mnemonic = "vpxor";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmovsxbd" {
    architecture = "x86-64";
    operands = ["dst:ymm", "src:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpmovzxbd" {
    architecture = "x86-64";
    operands = ["dst:ymm", "src:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpmovsxbw" {
    architecture = "x86-64";
    operands = ["dst:ymm", "src:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpmovzxbw" {
    architecture = "x86-64";
    operands = ["dst:ymm", "src:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpmovsxdq" {
    architecture = "x86-64";
    operands = ["dst:ymm", "src:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpmovzxdq" {
    architecture = "x86-64";
    operands = ["dst:ymm", "src:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpmovsxwd" {
    architecture = "x86-64";
    operands = ["dst:ymm", "src:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpmovzxwd" {
    architecture = "x86-64";
    operands = ["dst:ymm", "src:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpmulld" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmulld.2" {
    architecture = "x86-64";
    mnemonic = "vpmulld";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpshufb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpshufb.2" {
    architecture = "x86-64";
    mnemonic = "vpshufb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpermq" {
    architecture = "x86-64";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpermd" {
    architecture = "x86-64";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsllvd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsllvd.2" {
    architecture = "x86-64";
    mnemonic = "vpsllvd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsrlvd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsrlvd.2" {
    architecture = "x86-64";
    mnemonic = "vpsrlvd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaddps.3" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vaddps.4" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vaddpd.3" {
    architecture = "x86-64";
    mnemonic = "vaddpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vaddpd.4" {
    architecture = "x86-64";
    mnemonic = "vaddpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddb.3" {
    architecture = "x86-64";
    mnemonic = "vpaddb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddb.4" {
    architecture = "x86-64";
    mnemonic = "vpaddb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpxor.3" {
    architecture = "x86-64";
    mnemonic = "vpxor";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpxor.4" {
    architecture = "x86-64";
    mnemonic = "vpxor";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "paddsb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "paddsb.2" {
    architecture = "x86-64";
    mnemonic = "paddsb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "paddsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "paddsw.2" {
    architecture = "x86-64";
    mnemonic = "paddsw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "paddusb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "paddusb.2" {
    architecture = "x86-64";
    mnemonic = "paddusb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "paddusw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "paddusw.2" {
    architecture = "x86-64";
    mnemonic = "paddusw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psubsb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psubsb.2" {
    architecture = "x86-64";
    mnemonic = "psubsb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psubsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psubsw.2" {
    architecture = "x86-64";
    mnemonic = "psubsw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psubusb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psubusb.2" {
    architecture = "x86-64";
    mnemonic = "psubusb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psubusw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psubusw.2" {
    architecture = "x86-64";
    mnemonic = "psubusw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pavgb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pavgb.2" {
    architecture = "x86-64";
    mnemonic = "pavgb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pavgw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pavgw.2" {
    architecture = "x86-64";
    mnemonic = "pavgw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmaxsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmaxsw.2" {
    architecture = "x86-64";
    mnemonic = "pmaxsw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmaxub" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmaxub.2" {
    architecture = "x86-64";
    mnemonic = "pmaxub";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pminsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pminsw.2" {
    architecture = "x86-64";
    mnemonic = "pminsw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pminub" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pminub.2" {
    architecture = "x86-64";
    mnemonic = "pminub";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmaddwd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmaddwd.2" {
    architecture = "x86-64";
    mnemonic = "pmaddwd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmulhw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmulhw.2" {
    architecture = "x86-64";
    mnemonic = "pmulhw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmulhuw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmulhuw.2" {
    architecture = "x86-64";
    mnemonic = "pmulhuw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psadbw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psadbw.2" {
    architecture = "x86-64";
    mnemonic = "psadbw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "packsswb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "packsswb.2" {
    architecture = "x86-64";
    mnemonic = "packsswb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "packssdw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "packssdw.2" {
    architecture = "x86-64";
    mnemonic = "packssdw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "packuswb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "packuswb.2" {
    architecture = "x86-64";
    mnemonic = "packuswb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "punpckhbw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "punpckhbw.2" {
    architecture = "x86-64";
    mnemonic = "punpckhbw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "punpckhwd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "punpckhwd.2" {
    architecture = "x86-64";
    mnemonic = "punpckhwd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "punpckhdq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "punpckhdq.2" {
    architecture = "x86-64";
    mnemonic = "punpckhdq";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "punpckhqdq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "punpckhqdq.2" {
    architecture = "x86-64";
    mnemonic = "punpckhqdq";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "punpcklbw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "punpcklbw.2" {
    architecture = "x86-64";
    mnemonic = "punpcklbw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "punpcklwd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "punpcklwd.2" {
    architecture = "x86-64";
    mnemonic = "punpcklwd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "punpckldq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "punpckldq.2" {
    architecture = "x86-64";
    mnemonic = "punpckldq";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "punpcklqdq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "punpcklqdq.2" {
    architecture = "x86-64";
    mnemonic = "punpcklqdq";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "phaddsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "phaddsw.2" {
    architecture = "x86-64";
    mnemonic = "phaddsw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "phsubsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "phsubsw.2" {
    architecture = "x86-64";
    mnemonic = "phsubsw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psignb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psignb.2" {
    architecture = "x86-64";
    mnemonic = "psignb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psignw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psignw.2" {
    architecture = "x86-64";
    mnemonic = "psignw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psignd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "psignd.2" {
    architecture = "x86-64";
    mnemonic = "psignd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "packusdw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "packusdw.2" {
    architecture = "x86-64";
    mnemonic = "packusdw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmuldq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "pmuldq.2" {
    architecture = "x86-64";
    mnemonic = "pmuldq";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "subps.2" {
    architecture = "x86-64";
    mnemonic = "subps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "subpd.2" {
    architecture = "x86-64";
    mnemonic = "subpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "mulps.2" {
    architecture = "x86-64";
    mnemonic = "mulps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "mulpd.2" {
    architecture = "x86-64";
    mnemonic = "mulpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "divps.2" {
    architecture = "x86-64";
    mnemonic = "divps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "divpd.2" {
    architecture = "x86-64";
    mnemonic = "divpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "minps.2" {
    architecture = "x86-64";
    mnemonic = "minps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "minpd.2" {
    architecture = "x86-64";
    mnemonic = "minpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "maxps.2" {
    architecture = "x86-64";
    mnemonic = "maxps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "maxpd.2" {
    architecture = "x86-64";
    mnemonic = "maxpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "andps.2" {
    architecture = "x86-64";
    mnemonic = "andps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "andpd.2" {
    architecture = "x86-64";
    mnemonic = "andpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "orps.2" {
    architecture = "x86-64";
    mnemonic = "orps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "orpd.2" {
    architecture = "x86-64";
    mnemonic = "orpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "xorps.2" {
    architecture = "x86-64";
    mnemonic = "xorps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "xorpd.2" {
    architecture = "x86-64";
    mnemonic = "xorpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "paddw.2" {
    architecture = "x86-64";
    mnemonic = "paddw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "paddd.2" {
    architecture = "x86-64";
    mnemonic = "paddd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "paddq.2" {
    architecture = "x86-64";
    mnemonic = "paddq";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psubb.2" {
    architecture = "x86-64";
    mnemonic = "psubb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psubw.2" {
    architecture = "x86-64";
    mnemonic = "psubw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psubd.2" {
    architecture = "x86-64";
    mnemonic = "psubd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "psubq.2" {
    architecture = "x86-64";
    mnemonic = "psubq";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pand.2" {
    architecture = "x86-64";
    mnemonic = "pand";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pandn.2" {
    architecture = "x86-64";
    mnemonic = "pandn";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "por.2" {
    architecture = "x86-64";
    mnemonic = "por";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pcmpeqb.2" {
    architecture = "x86-64";
    mnemonic = "pcmpeqb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pcmpeqw.2" {
    architecture = "x86-64";
    mnemonic = "pcmpeqw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pcmpeqd.2" {
    architecture = "x86-64";
    mnemonic = "pcmpeqd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pcmpgtb.2" {
    architecture = "x86-64";
    mnemonic = "pcmpgtb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pcmpgtw.2" {
    architecture = "x86-64";
    mnemonic = "pcmpgtw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pcmpgtd.2" {
    architecture = "x86-64";
    mnemonic = "pcmpgtd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmullw.2" {
    architecture = "x86-64";
    mnemonic = "pmullw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmuludq.2" {
    architecture = "x86-64";
    mnemonic = "pmuludq";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "haddps.2" {
    architecture = "x86-64";
    mnemonic = "haddps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "haddpd.2" {
    architecture = "x86-64";
    mnemonic = "haddpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "hsubps.2" {
    architecture = "x86-64";
    mnemonic = "hsubps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "hsubpd.2" {
    architecture = "x86-64";
    mnemonic = "hsubpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "addsubps.2" {
    architecture = "x86-64";
    mnemonic = "addsubps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "addsubpd.2" {
    architecture = "x86-64";
    mnemonic = "addsubpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pshufb.2" {
    architecture = "x86-64";
    mnemonic = "pshufb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "phaddw.2" {
    architecture = "x86-64";
    mnemonic = "phaddw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "phaddd.2" {
    architecture = "x86-64";
    mnemonic = "phaddd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "phsubw.2" {
    architecture = "x86-64";
    mnemonic = "phsubw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "phsubd.2" {
    architecture = "x86-64";
    mnemonic = "phsubd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmaddubsw.2" {
    architecture = "x86-64";
    mnemonic = "pmaddubsw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmulhrsw.2" {
    architecture = "x86-64";
    mnemonic = "pmulhrsw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmulld.2" {
    architecture = "x86-64";
    mnemonic = "pmulld";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pcmpeqq.2" {
    architecture = "x86-64";
    mnemonic = "pcmpeqq";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pminsb.2" {
    architecture = "x86-64";
    mnemonic = "pminsb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pminsd.2" {
    architecture = "x86-64";
    mnemonic = "pminsd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pminuw.2" {
    architecture = "x86-64";
    mnemonic = "pminuw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pminud.2" {
    architecture = "x86-64";
    mnemonic = "pminud";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmaxsb.2" {
    architecture = "x86-64";
    mnemonic = "pmaxsb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmaxsd.2" {
    architecture = "x86-64";
    mnemonic = "pmaxsd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmaxuw.2" {
    architecture = "x86-64";
    mnemonic = "pmaxuw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pmaxud.2" {
    architecture = "x86-64";
    mnemonic = "pmaxud";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pcmpgtq.2" {
    architecture = "x86-64";
    mnemonic = "pcmpgtq";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.2"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "pslldq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "psrldq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:i8"];
    encoding = "forms";
    reads = ["dst"];
    writes = ["dst"];
}

instruction "palignr" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "palignr.2" {
    architecture = "x86-64";
    mnemonic = "palignr";
    operands = ["dst:xmm", "op1:mem128", "op2:i8"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["dst", "memory"];
    writes = ["dst"];
}

instruction "dpps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "dppd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "mpsadbw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "phminposuw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "phminposuw.2" {
    architecture = "x86-64";
    mnemonic = "phminposuw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "pabsb.2" {
    architecture = "x86-64";
    mnemonic = "pabsb";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "pabsw.2" {
    architecture = "x86-64";
    mnemonic = "pabsw";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "pabsd.2" {
    architecture = "x86-64";
    mnemonic = "pabsd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["ssse3"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "roundps.2" {
    architecture = "x86-64";
    mnemonic = "roundps";
    operands = ["dst:xmm", "op1:mem128", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "roundpd.2" {
    architecture = "x86-64";
    mnemonic = "roundpd";
    operands = ["dst:xmm", "op1:mem128", "op2:i8"];
    encoding = "forms";
    features = ["sse4.1"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "sqrtps.2" {
    architecture = "x86-64";
    mnemonic = "sqrtps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "sqrtpd.2" {
    architecture = "x86-64";
    mnemonic = "sqrtpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vsqrtps.3" {
    architecture = "x86-64";
    mnemonic = "vsqrtps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vsqrtps.4" {
    architecture = "x86-64";
    mnemonic = "vsqrtps";
    operands = ["dst:ymm", "src:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vsqrtpd.3" {
    architecture = "x86-64";
    mnemonic = "vsqrtpd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vsqrtpd.4" {
    architecture = "x86-64";
    mnemonic = "vsqrtpd";
    operands = ["dst:ymm", "src:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vpermq.2" {
    architecture = "x86-64";
    mnemonic = "vpermq";
    operands = ["dst:ymm", "op1:mem256", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movaps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movaps.2" {
    architecture = "x86-64";
    mnemonic = "movaps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movaps.3" {
    architecture = "x86-64";
    mnemonic = "movaps";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "movups" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movups.2" {
    architecture = "x86-64";
    mnemonic = "movups";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movups.3" {
    architecture = "x86-64";
    mnemonic = "movups";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "movapd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movapd.2" {
    architecture = "x86-64";
    mnemonic = "movapd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movapd.3" {
    architecture = "x86-64";
    mnemonic = "movapd";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "movupd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movupd.2" {
    architecture = "x86-64";
    mnemonic = "movupd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["dst"];
}

instruction "movupd.3" {
    architecture = "x86-64";
    mnemonic = "movupd";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["memory"];
}

instruction "movmskps" {
    architecture = "x86-64";
    operands = ["dst:gpr32", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "movmskpd" {
    architecture = "x86-64";
    operands = ["dst:gpr32", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "pmovmskb" {
    architecture = "x86-64";
    operands = ["dst:gpr32", "src:xmm"];
    encoding = "forms";
    reads = ["src"];
    writes = ["dst"];
}

instruction "vhaddps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vhaddps.2" {
    architecture = "x86-64";
    mnemonic = "vhaddps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vhaddps.3" {
    architecture = "x86-64";
    mnemonic = "vhaddps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vhaddps.4" {
    architecture = "x86-64";
    mnemonic = "vhaddps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vhaddpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vhaddpd.2" {
    architecture = "x86-64";
    mnemonic = "vhaddpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vhaddpd.3" {
    architecture = "x86-64";
    mnemonic = "vhaddpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vhaddpd.4" {
    architecture = "x86-64";
    mnemonic = "vhaddpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vhsubps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vhsubps.2" {
    architecture = "x86-64";
    mnemonic = "vhsubps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vhsubps.3" {
    architecture = "x86-64";
    mnemonic = "vhsubps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vhsubps.4" {
    architecture = "x86-64";
    mnemonic = "vhsubps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vhsubpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vhsubpd.2" {
    architecture = "x86-64";
    mnemonic = "vhsubpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vhsubpd.3" {
    architecture = "x86-64";
    mnemonic = "vhsubpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vhsubpd.4" {
    architecture = "x86-64";
    mnemonic = "vhsubpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vaddsubps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaddsubps.2" {
    architecture = "x86-64";
    mnemonic = "vaddsubps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaddsubps.3" {
    architecture = "x86-64";
    mnemonic = "vaddsubps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vaddsubps.4" {
    architecture = "x86-64";
    mnemonic = "vaddsubps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vaddsubpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaddsubpd.2" {
    architecture = "x86-64";
    mnemonic = "vaddsubpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaddsubpd.3" {
    architecture = "x86-64";
    mnemonic = "vaddsubpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vaddsubpd.4" {
    architecture = "x86-64";
    mnemonic = "vaddsubpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddsb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddsb.2" {
    architecture = "x86-64";
    mnemonic = "vpaddsb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddsb.3" {
    architecture = "x86-64";
    mnemonic = "vpaddsb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddsb.4" {
    architecture = "x86-64";
    mnemonic = "vpaddsb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddsw.2" {
    architecture = "x86-64";
    mnemonic = "vpaddsw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddsw.3" {
    architecture = "x86-64";
    mnemonic = "vpaddsw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddsw.4" {
    architecture = "x86-64";
    mnemonic = "vpaddsw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddusb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddusb.2" {
    architecture = "x86-64";
    mnemonic = "vpaddusb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddusb.3" {
    architecture = "x86-64";
    mnemonic = "vpaddusb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddusb.4" {
    architecture = "x86-64";
    mnemonic = "vpaddusb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddusw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddusw.2" {
    architecture = "x86-64";
    mnemonic = "vpaddusw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddusw.3" {
    architecture = "x86-64";
    mnemonic = "vpaddusw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddusw.4" {
    architecture = "x86-64";
    mnemonic = "vpaddusw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubsb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubsb.2" {
    architecture = "x86-64";
    mnemonic = "vpsubsb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubsb.3" {
    architecture = "x86-64";
    mnemonic = "vpsubsb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubsb.4" {
    architecture = "x86-64";
    mnemonic = "vpsubsb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubsw.2" {
    architecture = "x86-64";
    mnemonic = "vpsubsw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubsw.3" {
    architecture = "x86-64";
    mnemonic = "vpsubsw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubsw.4" {
    architecture = "x86-64";
    mnemonic = "vpsubsw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubusb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubusb.2" {
    architecture = "x86-64";
    mnemonic = "vpsubusb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubusb.3" {
    architecture = "x86-64";
    mnemonic = "vpsubusb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubusb.4" {
    architecture = "x86-64";
    mnemonic = "vpsubusb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubusw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubusw.2" {
    architecture = "x86-64";
    mnemonic = "vpsubusw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubusw.3" {
    architecture = "x86-64";
    mnemonic = "vpsubusw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubusw.4" {
    architecture = "x86-64";
    mnemonic = "vpsubusw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpavgb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpavgb.2" {
    architecture = "x86-64";
    mnemonic = "vpavgb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpavgb.3" {
    architecture = "x86-64";
    mnemonic = "vpavgb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpavgb.4" {
    architecture = "x86-64";
    mnemonic = "vpavgb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpavgw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpavgw.2" {
    architecture = "x86-64";
    mnemonic = "vpavgw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpavgw.3" {
    architecture = "x86-64";
    mnemonic = "vpavgw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpavgw.4" {
    architecture = "x86-64";
    mnemonic = "vpavgw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmaxsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmaxsw.2" {
    architecture = "x86-64";
    mnemonic = "vpmaxsw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmaxsw.3" {
    architecture = "x86-64";
    mnemonic = "vpmaxsw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmaxsw.4" {
    architecture = "x86-64";
    mnemonic = "vpmaxsw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmaxub" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmaxub.2" {
    architecture = "x86-64";
    mnemonic = "vpmaxub";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmaxub.3" {
    architecture = "x86-64";
    mnemonic = "vpmaxub";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmaxub.4" {
    architecture = "x86-64";
    mnemonic = "vpmaxub";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpminsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpminsw.2" {
    architecture = "x86-64";
    mnemonic = "vpminsw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpminsw.3" {
    architecture = "x86-64";
    mnemonic = "vpminsw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpminsw.4" {
    architecture = "x86-64";
    mnemonic = "vpminsw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpminub" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpminub.2" {
    architecture = "x86-64";
    mnemonic = "vpminub";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpminub.3" {
    architecture = "x86-64";
    mnemonic = "vpminub";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpminub.4" {
    architecture = "x86-64";
    mnemonic = "vpminub";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmaddwd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmaddwd.2" {
    architecture = "x86-64";
    mnemonic = "vpmaddwd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmaddwd.3" {
    architecture = "x86-64";
    mnemonic = "vpmaddwd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmaddwd.4" {
    architecture = "x86-64";
    mnemonic = "vpmaddwd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmulhw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmulhw.2" {
    architecture = "x86-64";
    mnemonic = "vpmulhw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmulhw.3" {
    architecture = "x86-64";
    mnemonic = "vpmulhw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmulhw.4" {
    architecture = "x86-64";
    mnemonic = "vpmulhw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmulhuw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmulhuw.2" {
    architecture = "x86-64";
    mnemonic = "vpmulhuw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmulhuw.3" {
    architecture = "x86-64";
    mnemonic = "vpmulhuw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmulhuw.4" {
    architecture = "x86-64";
    mnemonic = "vpmulhuw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsadbw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsadbw.2" {
    architecture = "x86-64";
    mnemonic = "vpsadbw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsadbw.3" {
    architecture = "x86-64";
    mnemonic = "vpsadbw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsadbw.4" {
    architecture = "x86-64";
    mnemonic = "vpsadbw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpacksswb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpacksswb.2" {
    architecture = "x86-64";
    mnemonic = "vpacksswb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpacksswb.3" {
    architecture = "x86-64";
    mnemonic = "vpacksswb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpacksswb.4" {
    architecture = "x86-64";
    mnemonic = "vpacksswb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpackssdw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpackssdw.2" {
    architecture = "x86-64";
    mnemonic = "vpackssdw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpackssdw.3" {
    architecture = "x86-64";
    mnemonic = "vpackssdw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpackssdw.4" {
    architecture = "x86-64";
    mnemonic = "vpackssdw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpackuswb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpackuswb.2" {
    architecture = "x86-64";
    mnemonic = "vpackuswb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpackuswb.3" {
    architecture = "x86-64";
    mnemonic = "vpackuswb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpackuswb.4" {
    architecture = "x86-64";
    mnemonic = "vpackuswb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpackusdw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpackusdw.2" {
    architecture = "x86-64";
    mnemonic = "vpackusdw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpackusdw.3" {
    architecture = "x86-64";
    mnemonic = "vpackusdw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpackusdw.4" {
    architecture = "x86-64";
    mnemonic = "vpackusdw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpckhbw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpckhbw.2" {
    architecture = "x86-64";
    mnemonic = "vpunpckhbw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpckhbw.3" {
    architecture = "x86-64";
    mnemonic = "vpunpckhbw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpckhbw.4" {
    architecture = "x86-64";
    mnemonic = "vpunpckhbw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpckhwd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpckhwd.2" {
    architecture = "x86-64";
    mnemonic = "vpunpckhwd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpckhwd.3" {
    architecture = "x86-64";
    mnemonic = "vpunpckhwd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpckhwd.4" {
    architecture = "x86-64";
    mnemonic = "vpunpckhwd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpckhdq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpckhdq.2" {
    architecture = "x86-64";
    mnemonic = "vpunpckhdq";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpckhdq.3" {
    architecture = "x86-64";
    mnemonic = "vpunpckhdq";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpckhdq.4" {
    architecture = "x86-64";
    mnemonic = "vpunpckhdq";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpckhqdq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpckhqdq.2" {
    architecture = "x86-64";
    mnemonic = "vpunpckhqdq";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpckhqdq.3" {
    architecture = "x86-64";
    mnemonic = "vpunpckhqdq";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpckhqdq.4" {
    architecture = "x86-64";
    mnemonic = "vpunpckhqdq";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpcklbw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpcklbw.2" {
    architecture = "x86-64";
    mnemonic = "vpunpcklbw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpcklbw.3" {
    architecture = "x86-64";
    mnemonic = "vpunpcklbw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpcklbw.4" {
    architecture = "x86-64";
    mnemonic = "vpunpcklbw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpcklwd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpcklwd.2" {
    architecture = "x86-64";
    mnemonic = "vpunpcklwd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpcklwd.3" {
    architecture = "x86-64";
    mnemonic = "vpunpcklwd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpcklwd.4" {
    architecture = "x86-64";
    mnemonic = "vpunpcklwd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpckldq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpckldq.2" {
    architecture = "x86-64";
    mnemonic = "vpunpckldq";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpckldq.3" {
    architecture = "x86-64";
    mnemonic = "vpunpckldq";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpckldq.4" {
    architecture = "x86-64";
    mnemonic = "vpunpckldq";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpcklqdq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpcklqdq.2" {
    architecture = "x86-64";
    mnemonic = "vpunpcklqdq";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpunpcklqdq.3" {
    architecture = "x86-64";
    mnemonic = "vpunpcklqdq";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpunpcklqdq.4" {
    architecture = "x86-64";
    mnemonic = "vpunpcklqdq";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphaddw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphaddw.2" {
    architecture = "x86-64";
    mnemonic = "vphaddw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphaddw.3" {
    architecture = "x86-64";
    mnemonic = "vphaddw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphaddw.4" {
    architecture = "x86-64";
    mnemonic = "vphaddw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphaddd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphaddd.2" {
    architecture = "x86-64";
    mnemonic = "vphaddd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphaddd.3" {
    architecture = "x86-64";
    mnemonic = "vphaddd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphaddd.4" {
    architecture = "x86-64";
    mnemonic = "vphaddd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphaddsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphaddsw.2" {
    architecture = "x86-64";
    mnemonic = "vphaddsw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphaddsw.3" {
    architecture = "x86-64";
    mnemonic = "vphaddsw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphaddsw.4" {
    architecture = "x86-64";
    mnemonic = "vphaddsw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphsubw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphsubw.2" {
    architecture = "x86-64";
    mnemonic = "vphsubw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphsubw.3" {
    architecture = "x86-64";
    mnemonic = "vphsubw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphsubw.4" {
    architecture = "x86-64";
    mnemonic = "vphsubw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphsubd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphsubd.2" {
    architecture = "x86-64";
    mnemonic = "vphsubd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphsubd.3" {
    architecture = "x86-64";
    mnemonic = "vphsubd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphsubd.4" {
    architecture = "x86-64";
    mnemonic = "vphsubd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphsubsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphsubsw.2" {
    architecture = "x86-64";
    mnemonic = "vphsubsw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vphsubsw.3" {
    architecture = "x86-64";
    mnemonic = "vphsubsw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vphsubsw.4" {
    architecture = "x86-64";
    mnemonic = "vphsubsw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsignb" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsignb.2" {
    architecture = "x86-64";
    mnemonic = "vpsignb";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsignb.3" {
    architecture = "x86-64";
    mnemonic = "vpsignb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsignb.4" {
    architecture = "x86-64";
    mnemonic = "vpsignb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsignw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsignw.2" {
    architecture = "x86-64";
    mnemonic = "vpsignw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsignw.3" {
    architecture = "x86-64";
    mnemonic = "vpsignw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsignw.4" {
    architecture = "x86-64";
    mnemonic = "vpsignw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsignd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsignd.2" {
    architecture = "x86-64";
    mnemonic = "vpsignd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsignd.3" {
    architecture = "x86-64";
    mnemonic = "vpsignd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsignd.4" {
    architecture = "x86-64";
    mnemonic = "vpsignd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmaddubsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmaddubsw.2" {
    architecture = "x86-64";
    mnemonic = "vpmaddubsw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmaddubsw.3" {
    architecture = "x86-64";
    mnemonic = "vpmaddubsw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmaddubsw.4" {
    architecture = "x86-64";
    mnemonic = "vpmaddubsw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmulhrsw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmulhrsw.2" {
    architecture = "x86-64";
    mnemonic = "vpmulhrsw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmulhrsw.3" {
    architecture = "x86-64";
    mnemonic = "vpmulhrsw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmulhrsw.4" {
    architecture = "x86-64";
    mnemonic = "vpmulhrsw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmuldq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmuldq.2" {
    architecture = "x86-64";
    mnemonic = "vpmuldq";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmuldq.3" {
    architecture = "x86-64";
    mnemonic = "vpmuldq";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmuldq.4" {
    architecture = "x86-64";
    mnemonic = "vpmuldq";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmuludq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmuludq.2" {
    architecture = "x86-64";
    mnemonic = "vpmuludq";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmuludq.3" {
    architecture = "x86-64";
    mnemonic = "vpmuludq";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmuludq.4" {
    architecture = "x86-64";
    mnemonic = "vpmuludq";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpminud" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpminud.2" {
    architecture = "x86-64";
    mnemonic = "vpminud";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpminud.3" {
    architecture = "x86-64";
    mnemonic = "vpminud";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpminud.4" {
    architecture = "x86-64";
    mnemonic = "vpminud";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vsubps.3" {
    architecture = "x86-64";
    mnemonic = "vsubps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vsubps.4" {
    architecture = "x86-64";
    mnemonic = "vsubps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vsubpd.3" {
    architecture = "x86-64";
    mnemonic = "vsubpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vsubpd.4" {
    architecture = "x86-64";
    mnemonic = "vsubpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmulps.3" {
    architecture = "x86-64";
    mnemonic = "vmulps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmulps.4" {
    architecture = "x86-64";
    mnemonic = "vmulps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmulpd.3" {
    architecture = "x86-64";
    mnemonic = "vmulpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmulpd.4" {
    architecture = "x86-64";
    mnemonic = "vmulpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vdivps.3" {
    architecture = "x86-64";
    mnemonic = "vdivps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vdivps.4" {
    architecture = "x86-64";
    mnemonic = "vdivps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vdivpd.3" {
    architecture = "x86-64";
    mnemonic = "vdivpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vdivpd.4" {
    architecture = "x86-64";
    mnemonic = "vdivpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vminps.3" {
    architecture = "x86-64";
    mnemonic = "vminps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vminps.4" {
    architecture = "x86-64";
    mnemonic = "vminps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vminpd.3" {
    architecture = "x86-64";
    mnemonic = "vminpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vminpd.4" {
    architecture = "x86-64";
    mnemonic = "vminpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmaxps.3" {
    architecture = "x86-64";
    mnemonic = "vmaxps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmaxps.4" {
    architecture = "x86-64";
    mnemonic = "vmaxps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmaxpd.3" {
    architecture = "x86-64";
    mnemonic = "vmaxpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmaxpd.4" {
    architecture = "x86-64";
    mnemonic = "vmaxpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vandps.3" {
    architecture = "x86-64";
    mnemonic = "vandps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vandps.4" {
    architecture = "x86-64";
    mnemonic = "vandps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vandpd.3" {
    architecture = "x86-64";
    mnemonic = "vandpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vandpd.4" {
    architecture = "x86-64";
    mnemonic = "vandpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vorps.3" {
    architecture = "x86-64";
    mnemonic = "vorps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vorps.4" {
    architecture = "x86-64";
    mnemonic = "vorps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vorpd.3" {
    architecture = "x86-64";
    mnemonic = "vorpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vorpd.4" {
    architecture = "x86-64";
    mnemonic = "vorpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vxorps.3" {
    architecture = "x86-64";
    mnemonic = "vxorps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vxorps.4" {
    architecture = "x86-64";
    mnemonic = "vxorps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vxorpd.3" {
    architecture = "x86-64";
    mnemonic = "vxorpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vxorpd.4" {
    architecture = "x86-64";
    mnemonic = "vxorpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddw.3" {
    architecture = "x86-64";
    mnemonic = "vpaddw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddw.4" {
    architecture = "x86-64";
    mnemonic = "vpaddw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddd.3" {
    architecture = "x86-64";
    mnemonic = "vpaddd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddd.4" {
    architecture = "x86-64";
    mnemonic = "vpaddd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddq.3" {
    architecture = "x86-64";
    mnemonic = "vpaddq";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddq.4" {
    architecture = "x86-64";
    mnemonic = "vpaddq";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubb.3" {
    architecture = "x86-64";
    mnemonic = "vpsubb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubb.4" {
    architecture = "x86-64";
    mnemonic = "vpsubb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubw.3" {
    architecture = "x86-64";
    mnemonic = "vpsubw";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubw.4" {
    architecture = "x86-64";
    mnemonic = "vpsubw";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubd.3" {
    architecture = "x86-64";
    mnemonic = "vpsubd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubd.4" {
    architecture = "x86-64";
    mnemonic = "vpsubd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubq.3" {
    architecture = "x86-64";
    mnemonic = "vpsubq";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubq.4" {
    architecture = "x86-64";
    mnemonic = "vpsubq";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpand.3" {
    architecture = "x86-64";
    mnemonic = "vpand";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpand.4" {
    architecture = "x86-64";
    mnemonic = "vpand";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpandn.3" {
    architecture = "x86-64";
    mnemonic = "vpandn";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpandn.4" {
    architecture = "x86-64";
    mnemonic = "vpandn";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpor.3" {
    architecture = "x86-64";
    mnemonic = "vpor";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpor.4" {
    architecture = "x86-64";
    mnemonic = "vpor";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmulld.3" {
    architecture = "x86-64";
    mnemonic = "vpmulld";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmulld.4" {
    architecture = "x86-64";
    mnemonic = "vpmulld";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpshufb.3" {
    architecture = "x86-64";
    mnemonic = "vpshufb";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpshufb.4" {
    architecture = "x86-64";
    mnemonic = "vpshufb";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsllw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsllw.2" {
    architecture = "x86-64";
    mnemonic = "vpsllw";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpslld" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpslld.2" {
    architecture = "x86-64";
    mnemonic = "vpslld";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsllq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsllq.2" {
    architecture = "x86-64";
    mnemonic = "vpsllq";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsrlw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsrlw.2" {
    architecture = "x86-64";
    mnemonic = "vpsrlw";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsrld" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsrld.2" {
    architecture = "x86-64";
    mnemonic = "vpsrld";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsrlq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsrlq.2" {
    architecture = "x86-64";
    mnemonic = "vpsrlq";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsraw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsraw.2" {
    architecture = "x86-64";
    mnemonic = "vpsraw";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsrad" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsrad.2" {
    architecture = "x86-64";
    mnemonic = "vpsrad";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpslldq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpslldq.2" {
    architecture = "x86-64";
    mnemonic = "vpslldq";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsrldq" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vpsrldq.2" {
    architecture = "x86-64";
    mnemonic = "vpsrldq";
    operands = ["dst:ymm", "op1:ymm", "op2:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vshufps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vshufps.2" {
    architecture = "x86-64";
    mnemonic = "vshufps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vshufpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vshufpd.2" {
    architecture = "x86-64";
    mnemonic = "vshufpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vblendps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vblendps.2" {
    architecture = "x86-64";
    mnemonic = "vblendps";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vblendpd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vblendpd.2" {
    architecture = "x86-64";
    mnemonic = "vblendpd";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpalignr" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm", "op3:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpalignr.2" {
    architecture = "x86-64";
    mnemonic = "vpalignr";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm", "op3:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpblendw" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm", "op3:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpblendw.2" {
    architecture = "x86-64";
    mnemonic = "vpblendw";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm", "op3:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vshufi32x4" {
    architecture = "x86-64";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm", "op3:i8"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vperm2f128" {
    architecture = "x86-64";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vperm2i128" {
    architecture = "x86-64";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm", "op3:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vshufps.3" {
    architecture = "x86-64";
    mnemonic = "vshufps";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vshufps.4" {
    architecture = "x86-64";
    mnemonic = "vshufps";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vshufpd.3" {
    architecture = "x86-64";
    mnemonic = "vshufpd";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vshufpd.4" {
    architecture = "x86-64";
    mnemonic = "vshufpd";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256", "op3:i8"];
    encoding = "forms";
    features = ["avx"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpalignr.3" {
    architecture = "x86-64";
    mnemonic = "vpalignr";
    operands = ["dst:xmm", "op1:xmm", "op2:mem128", "op3:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpalignr.4" {
    architecture = "x86-64";
    mnemonic = "vpalignr";
    operands = ["dst:ymm", "op1:ymm", "op2:mem256", "op3:i8"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmaskmovps" {
    architecture = "x86-64";
    operands = ["dst:mem128", "mask:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["mask", "src"];
    writes = ["memory"];
}

instruction "vmaskmovps.2" {
    architecture = "x86-64";
    mnemonic = "vmaskmovps";
    operands = ["dst:mem256", "mask:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["mask", "src"];
    writes = ["memory"];
}

instruction "vmaskmovpd" {
    architecture = "x86-64";
    operands = ["dst:mem128", "mask:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["mask", "src"];
    writes = ["memory"];
}

instruction "vmaskmovpd.2" {
    architecture = "x86-64";
    mnemonic = "vmaskmovpd";
    operands = ["dst:mem256", "mask:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["mask", "src"];
    writes = ["memory"];
}

instruction "vmovdqa" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovdqa.2" {
    architecture = "x86-64";
    mnemonic = "vmovdqa";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovdqa.3" {
    architecture = "x86-64";
    mnemonic = "vmovdqa";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovdqa.4" {
    architecture = "x86-64";
    mnemonic = "vmovdqa";
    operands = ["dst:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovdqa.5" {
    architecture = "x86-64";
    mnemonic = "vmovdqa";
    operands = ["dst:ymm", "src:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovdqa.6" {
    architecture = "x86-64";
    mnemonic = "vmovdqa";
    operands = ["dst:mem256", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovdqu" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovdqu.2" {
    architecture = "x86-64";
    mnemonic = "vmovdqu";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovdqu.3" {
    architecture = "x86-64";
    mnemonic = "vmovdqu";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovdqu.4" {
    architecture = "x86-64";
    mnemonic = "vmovdqu";
    operands = ["dst:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovdqu.5" {
    architecture = "x86-64";
    mnemonic = "vmovdqu";
    operands = ["dst:ymm", "src:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovdqu.6" {
    architecture = "x86-64";
    mnemonic = "vmovdqu";
    operands = ["dst:mem256", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovaps" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovaps.2" {
    architecture = "x86-64";
    mnemonic = "vmovaps";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovaps.3" {
    architecture = "x86-64";
    mnemonic = "vmovaps";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovaps.4" {
    architecture = "x86-64";
    mnemonic = "vmovaps";
    operands = ["dst:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovaps.5" {
    architecture = "x86-64";
    mnemonic = "vmovaps";
    operands = ["dst:ymm", "src:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovaps.6" {
    architecture = "x86-64";
    mnemonic = "vmovaps";
    operands = ["dst:mem256", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovups" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovups.2" {
    architecture = "x86-64";
    mnemonic = "vmovups";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovups.3" {
    architecture = "x86-64";
    mnemonic = "vmovups";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovups.4" {
    architecture = "x86-64";
    mnemonic = "vmovups";
    operands = ["dst:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovups.5" {
    architecture = "x86-64";
    mnemonic = "vmovups";
    operands = ["dst:ymm", "src:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovups.6" {
    architecture = "x86-64";
    mnemonic = "vmovups";
    operands = ["dst:mem256", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovapd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovapd.2" {
    architecture = "x86-64";
    mnemonic = "vmovapd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovapd.3" {
    architecture = "x86-64";
    mnemonic = "vmovapd";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovapd.4" {
    architecture = "x86-64";
    mnemonic = "vmovapd";
    operands = ["dst:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovapd.5" {
    architecture = "x86-64";
    mnemonic = "vmovapd";
    operands = ["dst:ymm", "src:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovapd.6" {
    architecture = "x86-64";
    mnemonic = "vmovapd";
    operands = ["dst:mem256", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovupd" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovupd.2" {
    architecture = "x86-64";
    mnemonic = "vmovupd";
    operands = ["dst:xmm", "src:mem128"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovupd.3" {
    architecture = "x86-64";
    mnemonic = "vmovupd";
    operands = ["dst:mem128", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovupd.4" {
    architecture = "x86-64";
    mnemonic = "vmovupd";
    operands = ["dst:ymm", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovupd.5" {
    architecture = "x86-64";
    mnemonic = "vmovupd";
    operands = ["dst:ymm", "src:mem256"];
    encoding = "forms";
    features = ["avx"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovupd.6" {
    architecture = "x86-64";
    mnemonic = "vmovupd";
    operands = ["dst:mem256", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovmskps" {
    architecture = "x86-64";
    operands = ["dst:gpr32", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovmskps.2" {
    architecture = "x86-64";
    mnemonic = "vmovmskps";
    operands = ["dst:gpr32", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovmskpd" {
    architecture = "x86-64";
    operands = ["dst:gpr32", "src:xmm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovmskpd.2" {
    architecture = "x86-64";
    mnemonic = "vmovmskpd";
    operands = ["dst:gpr32", "src:ymm"];
    encoding = "forms";
    features = ["avx"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpmovmskb" {
    architecture = "x86-64";
    operands = ["dst:gpr32", "src:xmm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpmovmskb.2" {
    architecture = "x86-64";
    mnemonic = "vpmovmskb";
    operands = ["dst:gpr32", "src:ymm"];
    encoding = "forms";
    features = ["avx2"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "popcntl" {
    architecture = "x86-64";
    builtin = "popcnt";
    operands = ["dst:gpr32", "src:gpr32"];
    encoding = "forms";
    features = ["popcnt"];
    reads = ["src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "popcntq" {
    architecture = "x86-64";
    builtin = "popcnt";
    operands = ["dst:reg64", "src:reg64"];
    encoding = "forms";
    features = ["popcnt"];
    reads = ["src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "lzcntq" {
    architecture = "x86-64";
    builtin = "lzcnt";
    operands = ["dst:reg64", "src:reg64"];
    encoding = "forms";
    features = ["lzcnt"];
    reads = ["src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "tzcntq" {
    architecture = "x86-64";
    builtin = "tzcnt";
    operands = ["dst:reg64", "src:reg64"];
    encoding = "forms";
    features = ["bmi"];
    reads = ["src"];
    writes = ["dst", "flags"];
    latency = 3;
}

instruction "blsiq" {
    architecture = "x86-64";
    builtin = "blsi";
    operands = ["dst:reg64", "src:reg64"];
    encoding = "forms";
    features = ["bmi"];
    reads = ["src"];
    writes = ["dst", "flags"];
}

instruction "blsrq" {
    architecture = "x86-64";
    builtin = "blsr";
    operands = ["dst:reg64", "src:reg64"];
    encoding = "forms";
    features = ["bmi"];
    reads = ["src"];
    writes = ["dst", "flags"];
}

instruction "blsmskq" {
    architecture = "x86-64";
    builtin = "blsmsk";
    operands = ["dst:reg64", "src:reg64"];
    encoding = "forms";
    features = ["bmi"];
    reads = ["src"];
    writes = ["dst", "flags"];
}

instruction "andnq" {
    architecture = "x86-64";
    builtin = "andn";
    operands = ["dst:reg64", "op1:reg64", "op2:reg64"];
    encoding = "forms";
    features = ["bmi"];
    reads = ["op1", "op2"];
    writes = ["dst", "flags"];
}

instruction "shlxq" {
    architecture = "x86-64";
    builtin = "shlx";
    operands = ["dst:reg64", "op1:reg64", "op2:reg64"];
    encoding = "forms";
    features = ["bmi2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "shrxq" {
    architecture = "x86-64";
    builtin = "shrx";
    operands = ["dst:reg64", "op1:reg64", "op2:reg64"];
    encoding = "forms";
    features = ["bmi2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "sarxq" {
    architecture = "x86-64";
    builtin = "sarx";
    operands = ["dst:reg64", "op1:reg64", "op2:reg64"];
    encoding = "forms";
    features = ["bmi2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "pdepq" {
    architecture = "x86-64";
    builtin = "pdep";
    operands = ["dst:reg64", "op1:reg64", "op2:reg64"];
    encoding = "forms";
    features = ["bmi2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "pextq" {
    architecture = "x86-64";
    builtin = "pext";
    operands = ["dst:reg64", "op1:reg64", "op2:reg64"];
    encoding = "forms";
    features = ["bmi2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "rorxq" {
    architecture = "x86-64";
    builtin = "rorx";
    operands = ["dst:reg64", "op1:reg64", "op2:i8"];
    encoding = "forms";
    features = ["bmi2"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "crc32b" {
    architecture = "x86-64";
    builtin = "crc32";
    operands = ["dst:gpr32", "src:gpr8"];
    encoding = "forms";
    features = ["sse4.2"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "crc32q" {
    architecture = "x86-64";
    builtin = "crc32";
    operands = ["dst:reg64", "src:reg64"];
    encoding = "forms";
    features = ["sse4.2"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "aesenc" {
    architecture = "x86-64";
    operands = ["dst:reg128", "src:reg128"];
    encoding = "forms";
    features = ["aes"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "aesenclast" {
    architecture = "x86-64";
    operands = ["dst:reg128", "src:reg128"];
    encoding = "forms";
    features = ["aes"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "aesdec" {
    architecture = "x86-64";
    operands = ["dst:reg128", "src:reg128"];
    encoding = "forms";
    features = ["aes"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "aesdeclast" {
    architecture = "x86-64";
    operands = ["dst:reg128", "src:reg128"];
    encoding = "forms";
    features = ["aes"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "aesimc" {
    architecture = "x86-64";
    operands = ["dst:reg128", "src:reg128"];
    encoding = "forms";
    features = ["aes"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "aeskeygenassist" {
    architecture = "x86-64";
    operands = ["dst:reg128", "op1:reg128", "op2:i8"];
    encoding = "forms";
    features = ["aes"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "pclmulqdq" {
    architecture = "x86-64";
    operands = ["dst:reg128", "op1:reg128", "op2:i8"];
    encoding = "forms";
    features = ["pclmul"];
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "vcvtps2ph" {
    architecture = "x86-64";
    builtin = "vcvtps2ph128";
    operands = ["dst:reg128", "op1:reg128", "op2:i8"];
    encoding = "forms";
    features = ["f16c"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vcvtps2ph.2" {
    architecture = "x86-64";
    mnemonic = "vcvtps2ph";
    builtin = "vcvtps2ph256";
    operands = ["dst:reg128", "op1:reg256", "op2:i8"];
    encoding = "forms";
    features = ["f16c"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "vcvtph2ps" {
    architecture = "x86-64";
    builtin = "vcvtph2ps128";
    operands = ["dst:reg128", "src:reg128"];
    encoding = "forms";
    features = ["f16c"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vcvtph2ps.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2ps";
    builtin = "vcvtph2ps256";
    operands = ["dst:reg256", "src:reg128"];
    encoding = "forms";
    features = ["f16c"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vfmadd132ps" {
    architecture = "x86-64";
    builtin = "vfmadd132ps128";
    operands = ["dst:reg128", "op1:reg128", "op2:reg128"];
    encoding = "forms";
    features = ["fma"];
    reads = ["dst", "op1", "op2"];
    writes = ["dst"];
}

instruction "vfmadd132ps.2" {
    architecture = "x86-64";
    mnemonic = "vfmadd132ps";
    builtin = "vfmadd132ps256";
    operands = ["dst:reg256", "op1:reg256", "op2:reg256"];
    encoding = "forms";
    features = ["fma"];
    reads = ["dst", "op1", "op2"];
    writes = ["dst"];
}

instruction "vaddps.5" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaddps.6" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vaddpd.5" {
    architecture = "x86-64";
    mnemonic = "vaddpd";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaddpd.6" {
    architecture = "x86-64";
    mnemonic = "vaddpd";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vsubps.5" {
    architecture = "x86-64";
    mnemonic = "vsubps";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vsubps.6" {
    architecture = "x86-64";
    mnemonic = "vsubps";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vsubpd.5" {
    architecture = "x86-64";
    mnemonic = "vsubpd";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vsubpd.6" {
    architecture = "x86-64";
    mnemonic = "vsubpd";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmulps.5" {
    architecture = "x86-64";
    mnemonic = "vmulps";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmulps.6" {
    architecture = "x86-64";
    mnemonic = "vmulps";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmulpd.5" {
    architecture = "x86-64";
    mnemonic = "vmulpd";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmulpd.6" {
    architecture = "x86-64";
    mnemonic = "vmulpd";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vdivps.5" {
    architecture = "x86-64";
    mnemonic = "vdivps";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vdivps.6" {
    architecture = "x86-64";
    mnemonic = "vdivps";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vdivpd.5" {
    architecture = "x86-64";
    mnemonic = "vdivpd";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vdivpd.6" {
    architecture = "x86-64";
    mnemonic = "vdivpd";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vminps.5" {
    architecture = "x86-64";
    mnemonic = "vminps";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vminps.6" {
    architecture = "x86-64";
    mnemonic = "vminps";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vminpd.5" {
    architecture = "x86-64";
    mnemonic = "vminpd";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vminpd.6" {
    architecture = "x86-64";
    mnemonic = "vminpd";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmaxps.5" {
    architecture = "x86-64";
    mnemonic = "vmaxps";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmaxps.6" {
    architecture = "x86-64";
    mnemonic = "vmaxps";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vmaxpd.5" {
    architecture = "x86-64";
    mnemonic = "vmaxpd";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vmaxpd.6" {
    architecture = "x86-64";
    mnemonic = "vmaxpd";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddd.5" {
    architecture = "x86-64";
    mnemonic = "vpaddd";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddd.6" {
    architecture = "x86-64";
    mnemonic = "vpaddd";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpaddq.5" {
    architecture = "x86-64";
    mnemonic = "vpaddq";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddq.6" {
    architecture = "x86-64";
    mnemonic = "vpaddq";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubd.5" {
    architecture = "x86-64";
    mnemonic = "vpsubd";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubd.6" {
    architecture = "x86-64";
    mnemonic = "vpsubd";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpsubq.5" {
    architecture = "x86-64";
    mnemonic = "vpsubq";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpsubq.6" {
    architecture = "x86-64";
    mnemonic = "vpsubq";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpmulld.5" {
    architecture = "x86-64";
    mnemonic = "vpmulld";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmulld.6" {
    architecture = "x86-64";
    mnemonic = "vpmulld";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpandd" {
    architecture = "x86-64";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpandd.2" {
    architecture = "x86-64";
    mnemonic = "vpandd";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpandq" {
    architecture = "x86-64";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpandq.2" {
    architecture = "x86-64";
    mnemonic = "vpandq";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpord" {
    architecture = "x86-64";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpord.2" {
    architecture = "x86-64";
    mnemonic = "vpord";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vporq" {
    architecture = "x86-64";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vporq.2" {
    architecture = "x86-64";
    mnemonic = "vporq";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpxord" {
    architecture = "x86-64";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpxord.2" {
    architecture = "x86-64";
    mnemonic = "vpxord";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vpxorq" {
    architecture = "x86-64";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpxorq.2" {
    architecture = "x86-64";
    mnemonic = "vpxorq";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "memory"];
    writes = ["dst"];
}

instruction "vsqrtps.5" {
    architecture = "x86-64";
    mnemonic = "vsqrtps";
    operands = ["dst:zmm", "src:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vsqrtpd.5" {
    architecture = "x86-64";
    mnemonic = "vsqrtpd";
    operands = ["dst:zmm", "src:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vsqrtps.6" {
    architecture = "x86-64";
    mnemonic = "vsqrtps";
    operands = ["dst:zmm", "src:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vsqrtpd.6" {
    architecture = "x86-64";
    mnemonic = "vsqrtpd";
    operands = ["dst:zmm", "src:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovdqa32" {
    architecture = "x86-64";
    operands = ["dst:zmm", "src:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovdqa32.2" {
    architecture = "x86-64";
    mnemonic = "vmovdqa32";
    operands = ["dst:zmm", "src:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovdqa32.3" {
    architecture = "x86-64";
    mnemonic = "vmovdqa32";
    operands = ["dst:mem512", "src:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vmovdqu32" {
    architecture = "x86-64";
    operands = ["dst:zmm", "src:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vmovdqu32.2" {
    architecture = "x86-64";
    mnemonic = "vmovdqu32";
    operands = ["dst:zmm", "src:mem512"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["memory"];
    writes = ["dst"];
}

instruction "vmovdqu32.3" {
    architecture = "x86-64";
    mnemonic = "vmovdqu32";
    operands = ["dst:mem512", "src:zmm"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "vaddps.7" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    builtin = "vaddps_mask";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm", "mask:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["dst", "op1", "op2", "mask"];
    writes = ["dst"];
    mask = "mask";
}

instruction "vaddps.8" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    builtin = "vaddps_mask";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512", "mask:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["dst", "op1", "mask", "memory"];
    writes = ["dst"];
    mask = "mask";
}

instruction "vaddps.9" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    builtin = "vaddps_maskz";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm", "mask:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2", "mask"];
    writes = ["dst"];
    mask = "mask";
    zeroing = true;
}

instruction "vaddps.10" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    builtin = "vaddps_maskz";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512", "mask:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "mask", "memory"];
    writes = ["dst"];
    mask = "mask";
    zeroing = true;
}

instruction "vaddps.11" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    builtin = "vaddps_broadcast_maskz";
    operands = ["dst:zmm", "op1:zmm", "op2:mem32", "mask:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "mask", "memory"];
    writes = ["dst"];
    mask = "mask";
    zeroing = true;
    broadcast = "op2";
    broadcast_count = 16;
}

instruction "vaddps.12" {
    architecture = "x86-64";
    mnemonic = "vaddps";
    builtin = "vaddps_rn_sae_maskz";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm", "mask:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2", "mask"];
    writes = ["dst"];
    mask = "mask";
    zeroing = true;
    rounding = "rn-sae";
}

instruction "vpaddd.7" {
    architecture = "x86-64";
    mnemonic = "vpaddd";
    builtin = "vpaddd_mask";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm", "mask:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["dst", "op1", "op2", "mask"];
    writes = ["dst"];
    mask = "mask";
}

instruction "vpaddd.8" {
    architecture = "x86-64";
    mnemonic = "vpaddd";
    builtin = "vpaddd_mask";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512", "mask:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["dst", "op1", "mask", "memory"];
    writes = ["dst"];
    mask = "mask";
}

instruction "vpaddd.9" {
    architecture = "x86-64";
    mnemonic = "vpaddd";
    builtin = "vpaddd_maskz";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm", "mask:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2", "mask"];
    writes = ["dst"];
    mask = "mask";
    zeroing = true;
}

instruction "vpaddd.10" {
    architecture = "x86-64";
    mnemonic = "vpaddd";
    builtin = "vpaddd_maskz";
    operands = ["dst:zmm", "op1:zmm", "op2:mem512", "mask:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "mask", "memory"];
    writes = ["dst"];
    mask = "mask";
    zeroing = true;
}

instruction "vpcmpd" {
    architecture = "x86-64";
    builtin = "vpcmpd512";
    operands = ["dst:k", "op1:zmm", "op2:zmm", "op3:i8"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpcmpud" {
    architecture = "x86-64";
    builtin = "vpcmpud512";
    operands = ["dst:k", "op1:zmm", "op2:zmm", "op3:i8"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vcmpps" {
    architecture = "x86-64";
    builtin = "vcmpps512";
    operands = ["dst:k", "op1:zmm", "op2:zmm", "op3:i8"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vcmppd" {
    architecture = "x86-64";
    builtin = "vcmppd512";
    operands = ["dst:k", "op1:zmm", "op2:zmm", "op3:i8"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpmullq" {
    architecture = "x86-64";
    builtin = "vpmullq512";
    operands = ["dst:reg512", "op1:reg512", "op2:reg512"];
    encoding = "forms";
    features = ["avx512dq"];
    reads = ["op1", "op2"];
    writes = ["dst"];
    latency = 15;
}

instruction "vpmullq.2" {
    architecture = "x86-64";
    mnemonic = "vpmullq";
    builtin = "vpmullq256";
    operands = ["dst:reg256", "op1:reg256", "op2:reg256"];
    encoding = "forms";
    features = ["avx512dq"];
    requires = ["avx512vl"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpconflictd" {
    architecture = "x86-64";
    builtin = "vpconflictd512";
    operands = ["dst:reg512", "src:reg512"];
    encoding = "forms";
    features = ["avx512cd"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpconflictd.2" {
    architecture = "x86-64";
    mnemonic = "vpconflictd";
    builtin = "vpconflictd256";
    operands = ["dst:reg256", "src:reg256"];
    encoding = "forms";
    features = ["avx512cd"];
    requires = ["avx512vl"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpaddb.5" {
    architecture = "x86-64";
    mnemonic = "vpaddb";
    builtin = "vpaddb512";
    operands = ["dst:reg512", "op1:reg512", "op2:reg512"];
    encoding = "forms";
    features = ["avx512bw"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpaddb.6" {
    architecture = "x86-64";
    mnemonic = "vpaddb";
    builtin = "vpaddb256_evex";
    operands = ["dst:reg256", "op1:reg256", "op2:reg256"];
    encoding = "forms";
    features = ["avx512bw"];
    requires = ["avx512vl"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "kandw" {
    architecture = "x86-64";
    operands = ["dst:k", "op1:k", "op2:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "korw" {
    architecture = "x86-64";
    operands = ["dst:k", "op1:k", "op2:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "kxorw" {
    architecture = "x86-64";
    operands = ["dst:k", "op1:k", "op2:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "knotw" {
    architecture = "x86-64";
    operands = ["dst:k", "src:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "kortestw" {
    architecture = "x86-64";
    operands = ["op0:k", "src:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "kmovw" {
    architecture = "x86-64";
    builtin = "kmovw_to_mask";
    operands = ["dst:k", "src:gpr32"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "kmovw.2" {
    architecture = "x86-64";
    mnemonic = "kmovw";
    builtin = "kmovw_from_mask";
    operands = ["dst:gpr32", "src:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "kandnw" {
    architecture = "x86-64";
    operands = ["dst:k", "op1:k", "op2:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "kxnorw" {
    architecture = "x86-64";
    operands = ["dst:k", "op1:k", "op2:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "kaddw" {
    architecture = "x86-64";
    operands = ["dst:k", "op1:k", "op2:k"];
    encoding = "forms";
    features = ["avx512dq"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "kunpckbw" {
    architecture = "x86-64";
    operands = ["dst:k", "op1:k", "op2:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "kshiftlw" {
    architecture = "x86-64";
    operands = ["dst:k", "op1:k", "op2:i8"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "kshiftrw" {
    architecture = "x86-64";
    operands = ["dst:k", "op1:k", "op2:i8"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op1"];
    writes = ["dst"];
}

instruction "ktestw" {
    architecture = "x86-64";
    operands = ["op0:k", "src:k"];
    encoding = "forms";
    features = ["avx512f"];
    reads = ["op0", "src"];
    writes = ["flags"];
}

instruction "adcxq" {
    architecture = "x86-64";
    builtin = "adcx";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    features = ["adx"];
    reads = ["dst", "src", "flags"];
    writes = ["dst", "flags"];
}

instruction "adoxq" {
    architecture = "x86-64";
    builtin = "adox";
    operands = ["dst:gpr64", "src:gpr64"];
    encoding = "forms";
    features = ["adx"];
    reads = ["dst", "src", "flags"];
    writes = ["dst", "flags"];
}

instruction "rdrandq" {
    architecture = "x86-64";
    mnemonic = "rdrand";
    builtin = "rdrand";
    operands = ["dst:gpr64"];
    encoding = "forms";
    features = ["rdrnd"];
    writes = ["dst", "flags"];
}

instruction "rdseedq" {
    architecture = "x86-64";
    mnemonic = "rdseed";
    builtin = "rdseed";
    operands = ["dst:gpr64"];
    encoding = "forms";
    features = ["rdseed"];
    writes = ["dst", "flags"];
}

instruction "sha1rnds4" {
    architecture = "x86-64";
    operands = ["dst:xmm", "op1:xmm", "op2:i8"];
    encoding = "forms";
    features = ["sha"];
    reads = ["dst", "op1"];
    writes = ["dst"];
}

instruction "sha1msg1" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sha"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "sha1msg2" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sha"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "sha256msg1" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sha"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "sha256msg2" {
    architecture = "x86-64";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["sha"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "gf2p8mulb" {
    architecture = "x86-64";
    builtin = "gf2p8mulb128";
    operands = ["dst:xmm", "src:xmm"];
    encoding = "forms";
    features = ["gfni"];
    reads = ["dst", "src"];
    writes = ["dst"];
}

instruction "vpclmulqdq" {
    architecture = "x86-64";
    builtin = "vpclmulqdq128";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm", "op3:i8"];
    encoding = "forms";
    features = ["vpclmulqdq"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpclmulqdq.2" {
    architecture = "x86-64";
    mnemonic = "vpclmulqdq";
    builtin = "vpclmulqdq256";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm", "op3:i8"];
    encoding = "forms";
    features = ["vpclmulqdq"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaesenc" {
    architecture = "x86-64";
    builtin = "vaesenc128";
    operands = ["dst:xmm", "op1:xmm", "op2:xmm"];
    encoding = "forms";
    features = ["vaes"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vaesenc.2" {
    architecture = "x86-64";
    mnemonic = "vaesenc";
    builtin = "vaesenc256";
    operands = ["dst:ymm", "op1:ymm", "op2:ymm"];
    encoding = "forms";
    features = ["vaes"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpdpbusd" {
    architecture = "x86-64";
    builtin = "vpdpbusd512";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512vnni"];
    reads = ["dst", "op1", "op2"];
    writes = ["dst"];
}

instruction "vpermb" {
    architecture = "x86-64";
    builtin = "vpermb512";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512vbmi"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpshldvd" {
    architecture = "x86-64";
    builtin = "vpshldvd512";
    operands = ["dst:zmm", "op1:zmm", "op2:zmm"];
    encoding = "forms";
    features = ["avx512vbmi2"];
    reads = ["op1", "op2"];
    writes = ["dst"];
}

instruction "vpopcntb" {
    architecture = "x86-64";
    builtin = "vpopcntb512";
    operands = ["dst:zmm", "src:zmm"];
    encoding = "forms";
    features = ["avx512bitalg"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "vpopcntq" {
    architecture = "x86-64";
    builtin = "vpopcntq512";
    operands = ["dst:zmm", "src:zmm"];
    encoding = "forms";
    features = ["avx512vpopcntdq"];
    reads = ["src"];
    writes = ["dst"];
}

instruction "serialize" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["serialize"];
    reads = ["memory"];
    writes = ["memory"];
}

instruction "rdtscp" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["rdtscp"];
    reads = ["memory"];
    writes = ["rax", "rdx", "rcx"];
}

instruction "xgetbv" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["xsave"];
    reads = ["rcx"];
    writes = ["rax", "rdx"];
}

instruction "xsetbv" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["xsave"];
    reads = ["rax", "rcx", "rdx", "memory"];
    writes = ["memory"];
}

instruction "rdfsbaseq" {
    architecture = "x86-64";
    mnemonic = "rdfsbase";
    builtin = "rdfsbase";
    operands = ["dst:gpr64"];
    encoding = "forms";
    features = ["fsgsbase"];
    writes = ["dst"];
}

instruction "rdgsbaseq" {
    architecture = "x86-64";
    mnemonic = "rdgsbase";
    builtin = "rdgsbase";
    operands = ["dst:gpr64"];
    encoding = "forms";
    features = ["fsgsbase"];
    writes = ["dst"];
}

instruction "wrfsbaseq" {
    architecture = "x86-64";
    mnemonic = "wrfsbase";
    builtin = "wrfsbase";
    operands = ["op0:gpr64"];
    encoding = "forms";
    features = ["fsgsbase"];
    reads = ["op0"];
    writes = ["memory"];
}

instruction "wrgsbaseq" {
    architecture = "x86-64";
    mnemonic = "wrgsbase";
    builtin = "wrgsbase";
    operands = ["op0:gpr64"];
    encoding = "forms";
    features = ["fsgsbase"];
    reads = ["op0"];
    writes = ["memory"];
}

instruction "rdpid" {
    architecture = "x86-64";
    operands = ["dst:gpr64"];
    encoding = "forms";
    features = ["rdpid"];
    writes = ["dst"];
}

instruction "rdpkru" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["pku"];
    reads = ["rcx"];
    writes = ["rax", "rdx"];
}

instruction "wrpkru" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["pku"];
    reads = ["rax", "rcx", "rdx", "memory"];
    writes = ["memory"];
}

instruction "prefetchnta" {
    architecture = "x86-64";
    operands = ["op0:mem"];
    encoding = "forms";
    reads = ["memory"];
}

instruction "prefetcht0" {
    architecture = "x86-64";
    operands = ["op0:mem"];
    encoding = "forms";
    reads = ["memory"];
}

instruction "prefetcht1" {
    architecture = "x86-64";
    operands = ["op0:mem"];
    encoding = "forms";
    reads = ["memory"];
}

instruction "prefetcht2" {
    architecture = "x86-64";
    operands = ["op0:mem"];
    encoding = "forms";
    reads = ["memory"];
}

instruction "prefetchw" {
    architecture = "x86-64";
    operands = ["op0:mem"];
    encoding = "forms";
    features = ["prefetchw"];
    reads = ["memory"];
}

instruction "clflush" {
    architecture = "x86-64";
    operands = ["op0:mem@in"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["memory"];
}

instruction "clflushopt" {
    architecture = "x86-64";
    operands = ["op0:mem@in"];
    encoding = "forms";
    features = ["clflushopt"];
    reads = ["memory"];
    writes = ["memory"];
}

instruction "clwb" {
    architecture = "x86-64";
    operands = ["op0:mem@in"];
    encoding = "forms";
    features = ["clwb"];
    reads = ["memory"];
    writes = ["memory"];
}

instruction "cldemote" {
    architecture = "x86-64";
    operands = ["op0:mem@in"];
    encoding = "forms";
    features = ["cldemote"];
    reads = ["memory"];
    writes = ["memory"];
}

instruction "fxsave64" {
    architecture = "x86-64";
    builtin = "fxsave";
    operands = ["dst:mem@out"];
    encoding = "forms";
    reads = ["memory"];
    writes = ["memory"];
}

instruction "fxrstor64" {
    architecture = "x86-64";
    builtin = "fxrstor";
    operands = ["op0:mem"];
    encoding = "forms";
    reads = ["memory"];
}

instruction "xsave64" {
    architecture = "x86-64";
    builtin = "xsave";
    operands = ["dst:mem@out"];
    encoding = "forms";
    features = ["xsave"];
    reads = ["rax", "rdx", "memory"];
    writes = ["memory"];
}

instruction "xrstor64" {
    architecture = "x86-64";
    builtin = "xrstor";
    operands = ["op0:mem"];
    encoding = "forms";
    features = ["xsave"];
    reads = ["rax", "rdx", "memory"];
}

instruction "xsaveopt64" {
    architecture = "x86-64";
    builtin = "xsaveopt";
    operands = ["dst:mem@out"];
    encoding = "forms";
    features = ["xsaveopt"];
    reads = ["rax", "rdx", "memory"];
    writes = ["memory"];
}

instruction "xsavec64" {
    architecture = "x86-64";
    builtin = "xsavec";
    operands = ["dst:mem@out"];
    encoding = "forms";
    features = ["xsavec"];
    reads = ["rax", "rdx", "memory"];
    writes = ["memory"];
}

instruction "xsaves64" {
    architecture = "x86-64";
    builtin = "xsaves";
    operands = ["dst:mem@out"];
    encoding = "forms";
    features = ["xsaves"];
    reads = ["rax", "rdx", "memory"];
    writes = ["memory"];
}

instruction "xrstors64" {
    architecture = "x86-64";
    builtin = "xrstors";
    operands = ["op0:mem"];
    encoding = "forms";
    features = ["xsaves"];
    reads = ["rax", "rdx", "memory"];
}

instruction "stmxcsr" {
    architecture = "x86-64";
    operands = ["dst:mem32"];
    encoding = "forms";
    writes = ["memory"];
}

instruction "ldmxcsr" {
    architecture = "x86-64";
    operands = ["op0:mem32"];
    encoding = "forms";
    reads = ["memory"];
}

instruction "cmpxchg8b" {
    architecture = "x86-64";
    operands = ["dst:mem64"];
    encoding = "forms";
    reads = ["rax", "rdx", "rbx", "rcx", "memory"];
    writes = ["rax", "rdx", "flags", "memory"];
}

instruction "cmpxchg8b.2" {
    architecture = "x86-64";
    mnemonic = "cmpxchg8b";
    builtin = "lock_cmpxchg8b";
    lock = true;
    operands = ["dst:atomic64"];
    encoding = "forms";
    reads = ["rax", "rdx", "rbx", "rcx", "memory"];
    writes = ["rax", "rdx", "flags", "memory"];
}

instruction "cmpxchg16b" {
    architecture = "x86-64";
    operands = ["dst:mem128"];
    encoding = "forms";
    features = ["cx16"];
    reads = ["rax", "rdx", "rbx", "rcx", "memory"];
    writes = ["rax", "rdx", "flags", "memory"];
}

instruction "cmpxchg16b.2" {
    architecture = "x86-64";
    mnemonic = "cmpxchg16b";
    builtin = "lock_cmpxchg16b";
    lock = true;
    operands = ["dst:atomic128"];
    encoding = "forms";
    features = ["cx16"];
    reads = ["rax", "rdx", "rbx", "rcx", "memory"];
    writes = ["rax", "rdx", "flags", "memory"];
}

instruction "monitor" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["monitor"];
    reads = ["rax", "rcx", "rdx", "memory"];
    writes = ["memory"];
}

instruction "mwait" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["monitor"];
    reads = ["rax", "rcx", "memory"];
    writes = ["memory"];
}

instruction "umonitor" {
    architecture = "x86-64";
    operands = ["op0:gpr64"];
    encoding = "forms";
    features = ["waitpkg"];
    reads = ["op0", "memory"];
    writes = ["memory"];
}

instruction "umwait" {
    architecture = "x86-64";
    operands = ["op0:gpr32"];
    encoding = "forms";
    features = ["waitpkg"];
    reads = ["op0", "rax", "rdx", "memory"];
    writes = ["flags", "memory"];
}

instruction "tpause" {
    architecture = "x86-64";
    operands = ["op0:gpr32"];
    encoding = "forms";
    features = ["waitpkg"];
    reads = ["op0", "rax", "rdx", "memory"];
    writes = ["flags", "memory"];
}

instruction "invpcid" {
    architecture = "x86-64";
    operands = ["op0:gpr64", "src:mem128@in"];
    encoding = "forms";
    features = ["invpcid"];
    reads = ["op0", "memory"];
    writes = ["memory"];
}

instruction "movdiri" {
    architecture = "x86-64";
    operands = ["dst:mem32", "src:gpr32"];
    encoding = "forms";
    features = ["movdiri"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "movdiri.2" {
    architecture = "x86-64";
    mnemonic = "movdiri";
    operands = ["dst:mem64", "src:gpr64"];
    encoding = "forms";
    features = ["movdiri"];
    reads = ["src"];
    writes = ["memory"];
}

instruction "movdir64b" {
    architecture = "x86-64";
    operands = ["op0:gpr64", "src:mem@in"];
    encoding = "forms";
    features = ["movdir64b"];
    reads = ["op0", "memory"];
    writes = ["memory"];
}

instruction "enqcmd" {
    architecture = "x86-64";
    operands = ["op0:gpr64", "src:mem@in"];
    encoding = "forms";
    features = ["enqcmd"];
    reads = ["op0", "memory"];
    writes = ["flags", "memory"];
}

instruction "enqcmds" {
    architecture = "x86-64";
    operands = ["op0:gpr64", "src:mem@in"];
    encoding = "forms";
    features = ["enqcmd"];
    reads = ["op0", "memory"];
    writes = ["flags", "memory"];
}

instruction "wbnoinvd" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["wbnoinvd"];
    reads = ["memory"];
    writes = ["memory"];
}

instruction "pause" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["base"];
}

instruction "lfence" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["base"];
    reads = ["memory"];
    writes = ["memory"];
}

instruction "sfence" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["base"];
    reads = ["memory"];
    writes = ["memory"];
}

instruction "mfence" {
    architecture = "x86-64";
    encoding = "forms";
    features = ["base"];
    reads = ["memory"];
    writes = ["memory"];
}

instruction "retq" {
    architecture = "x86-64";
    builtin = "ret";
    encoding = "forms";
    reads = ["rsp", "memory"];
    writes = ["rsp"];
    control = "exit";
}

instruction "jmp" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    control = "jump";
}

instruction "jmp.2" {
    architecture = "x86-64";
    mnemonic = "jmp";
    builtin = "jmp_indirect";
    operands = ["op0:gpr64*"];
    encoding = "forms";
    reads = ["op0"];
    control = "jump";
}

instruction "je" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "jne" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "jp" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "jnp" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "ja" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "jae" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "jb" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "jbe" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "jg" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "jge" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "jl" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

instruction "jle" {
    architecture = "x86-64";
    operands = ["op0:rel32"];
    encoding = "forms";
    reads = ["flags"];
    control = "branch";
}

// Compiler cost entries without a corresponding machine built-in.

instruction "shlxl" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
}

instruction "sarxl" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
}

instruction "shrxl" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
}

instruction "rorxl" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
}

instruction "lzcntl" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
    latency = 3;
}

instruction "tzcntl" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
    latency = 3;
}

instruction "leal" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
}

instruction "andnps" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
}

instruction "andnpd" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
}

instruction "blendvps" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
    latency = 2;
}

instruction "blendvpd" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
    latency = 2;
}

instruction "vblendvps" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
    latency = 2;
}

instruction "vblendvpd" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
    latency = 2;
}

instruction "psllvd" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
}

instruction "cmpps" {
    architecture = "x86-64";
    encoding = "forms";
    builtin = false;
    latency = 4;
}

// EVEX vector-indexed memory. The larger of data and index element sizes
// determines the register that spans the full encoded vector length.

instruction "vpgatherdd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpgatherdd";
    builtin = false;
    operands = ["op0:xmm", "op1:vsibx"];
    encoding = "evex 0f38 90 rm pp=66 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpscatterdd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpscatterdd";
    builtin = false;
    operands = ["op0:vsibx", "op1:xmm"];
    encoding = "evex 0f38 a0 mr pp=66 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpgatherdd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpgatherdd";
    builtin = false;
    operands = ["op0:ymm", "op1:vsiby"];
    encoding = "evex 0f38 90 rm pp=66 l256 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpscatterdd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpscatterdd";
    builtin = false;
    operands = ["op0:vsiby", "op1:ymm"];
    encoding = "evex 0f38 a0 mr pp=66 l256 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpgatherdd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpgatherdd";
    builtin = false;
    operands = ["op0:zmm", "op1:vsibz"];
    encoding = "evex 0f38 90 rm pp=66 l512 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f"];
}

instruction "vpscatterdd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpscatterdd";
    builtin = false;
    operands = ["op0:vsibz", "op1:zmm"];
    encoding = "evex 0f38 a0 mr pp=66 l512 mask mask-required tuple=scalar";
    requires = ["avx512f"];
}

instruction "vpgatherdq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpgatherdq";
    builtin = false;
    operands = ["op0:xmm", "op1:vsibx"];
    encoding = "evex 0f38 90 rm pp=66 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpscatterdq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpscatterdq";
    builtin = false;
    operands = ["op0:vsibx", "op1:xmm"];
    encoding = "evex 0f38 a0 mr pp=66 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpgatherdq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpgatherdq";
    builtin = false;
    operands = ["op0:ymm", "op1:vsibx"];
    encoding = "evex 0f38 90 rm pp=66 l256 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpscatterdq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpscatterdq";
    builtin = false;
    operands = ["op0:vsibx", "op1:ymm"];
    encoding = "evex 0f38 a0 mr pp=66 l256 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpgatherdq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpgatherdq";
    builtin = false;
    operands = ["op0:zmm", "op1:vsiby"];
    encoding = "evex 0f38 90 rm pp=66 l512 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f"];
}

instruction "vpscatterdq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpscatterdq";
    builtin = false;
    operands = ["op0:vsiby", "op1:zmm"];
    encoding = "evex 0f38 a0 mr pp=66 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f"];
}

instruction "vpgatherqd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpgatherqd";
    builtin = false;
    operands = ["op0:xmm", "op1:vsibx"];
    encoding = "evex 0f38 91 rm pp=66 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpscatterqd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpscatterqd";
    builtin = false;
    operands = ["op0:vsibx", "op1:xmm"];
    encoding = "evex 0f38 a1 mr pp=66 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpgatherqd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpgatherqd";
    builtin = false;
    operands = ["op0:xmm", "op1:vsiby"];
    encoding = "evex 0f38 91 rm pp=66 l256 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpscatterqd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpscatterqd";
    builtin = false;
    operands = ["op0:vsiby", "op1:xmm"];
    encoding = "evex 0f38 a1 mr pp=66 l256 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpgatherqd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpgatherqd";
    builtin = false;
    operands = ["op0:ymm", "op1:vsibz"];
    encoding = "evex 0f38 91 rm pp=66 l512 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f"];
}

instruction "vpscatterqd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpscatterqd";
    builtin = false;
    operands = ["op0:vsibz", "op1:ymm"];
    encoding = "evex 0f38 a1 mr pp=66 l512 mask mask-required tuple=scalar";
    requires = ["avx512f"];
}

instruction "vpgatherqq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpgatherqq";
    builtin = false;
    operands = ["op0:xmm", "op1:vsibx"];
    encoding = "evex 0f38 91 rm pp=66 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpscatterqq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpscatterqq";
    builtin = false;
    operands = ["op0:vsibx", "op1:xmm"];
    encoding = "evex 0f38 a1 mr pp=66 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpgatherqq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpgatherqq";
    builtin = false;
    operands = ["op0:ymm", "op1:vsiby"];
    encoding = "evex 0f38 91 rm pp=66 l256 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpscatterqq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpscatterqq";
    builtin = false;
    operands = ["op0:vsiby", "op1:ymm"];
    encoding = "evex 0f38 a1 mr pp=66 l256 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vpgatherqq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpgatherqq";
    builtin = false;
    operands = ["op0:zmm", "op1:vsibz"];
    encoding = "evex 0f38 91 rm pp=66 l512 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f"];
}

instruction "vpscatterqq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpscatterqq";
    builtin = false;
    operands = ["op0:vsibz", "op1:zmm"];
    encoding = "evex 0f38 a1 mr pp=66 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f"];
}

instruction "vgatherdps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherdps";
    builtin = false;
    operands = ["op0:xmm", "op1:vsibx"];
    encoding = "evex 0f38 92 rm pp=66 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vscatterdps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterdps";
    builtin = false;
    operands = ["op0:vsibx", "op1:xmm"];
    encoding = "evex 0f38 a2 mr pp=66 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vgatherdps.evex.2" {
    architecture = "x86-64";
    mnemonic = "vgatherdps";
    builtin = false;
    operands = ["op0:ymm", "op1:vsiby"];
    encoding = "evex 0f38 92 rm pp=66 l256 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vscatterdps.evex.2" {
    architecture = "x86-64";
    mnemonic = "vscatterdps";
    builtin = false;
    operands = ["op0:vsiby", "op1:ymm"];
    encoding = "evex 0f38 a2 mr pp=66 l256 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vgatherdps.evex.3" {
    architecture = "x86-64";
    mnemonic = "vgatherdps";
    builtin = false;
    operands = ["op0:zmm", "op1:vsibz"];
    encoding = "evex 0f38 92 rm pp=66 l512 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f"];
}

instruction "vscatterdps.evex.3" {
    architecture = "x86-64";
    mnemonic = "vscatterdps";
    builtin = false;
    operands = ["op0:vsibz", "op1:zmm"];
    encoding = "evex 0f38 a2 mr pp=66 l512 mask mask-required tuple=scalar";
    requires = ["avx512f"];
}

instruction "vgatherdpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherdpd";
    builtin = false;
    operands = ["op0:xmm", "op1:vsibx"];
    encoding = "evex 0f38 92 rm pp=66 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vscatterdpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterdpd";
    builtin = false;
    operands = ["op0:vsibx", "op1:xmm"];
    encoding = "evex 0f38 a2 mr pp=66 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vgatherdpd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vgatherdpd";
    builtin = false;
    operands = ["op0:ymm", "op1:vsibx"];
    encoding = "evex 0f38 92 rm pp=66 l256 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vscatterdpd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vscatterdpd";
    builtin = false;
    operands = ["op0:vsibx", "op1:ymm"];
    encoding = "evex 0f38 a2 mr pp=66 l256 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vgatherdpd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vgatherdpd";
    builtin = false;
    operands = ["op0:zmm", "op1:vsiby"];
    encoding = "evex 0f38 92 rm pp=66 l512 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f"];
}

instruction "vscatterdpd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vscatterdpd";
    builtin = false;
    operands = ["op0:vsiby", "op1:zmm"];
    encoding = "evex 0f38 a2 mr pp=66 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f"];
}

instruction "vgatherqps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherqps";
    builtin = false;
    operands = ["op0:xmm", "op1:vsibx"];
    encoding = "evex 0f38 93 rm pp=66 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vscatterqps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterqps";
    builtin = false;
    operands = ["op0:vsibx", "op1:xmm"];
    encoding = "evex 0f38 a3 mr pp=66 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vgatherqps.evex.2" {
    architecture = "x86-64";
    mnemonic = "vgatherqps";
    builtin = false;
    operands = ["op0:xmm", "op1:vsiby"];
    encoding = "evex 0f38 93 rm pp=66 l256 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vscatterqps.evex.2" {
    architecture = "x86-64";
    mnemonic = "vscatterqps";
    builtin = false;
    operands = ["op0:vsiby", "op1:xmm"];
    encoding = "evex 0f38 a3 mr pp=66 l256 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vgatherqps.evex.3" {
    architecture = "x86-64";
    mnemonic = "vgatherqps";
    builtin = false;
    operands = ["op0:ymm", "op1:vsibz"];
    encoding = "evex 0f38 93 rm pp=66 l512 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f"];
}

instruction "vscatterqps.evex.3" {
    architecture = "x86-64";
    mnemonic = "vscatterqps";
    builtin = false;
    operands = ["op0:vsibz", "op1:ymm"];
    encoding = "evex 0f38 a3 mr pp=66 l512 mask mask-required tuple=scalar";
    requires = ["avx512f"];
}

instruction "vgatherqpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherqpd";
    builtin = false;
    operands = ["op0:xmm", "op1:vsibx"];
    encoding = "evex 0f38 93 rm pp=66 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vscatterqpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterqpd";
    builtin = false;
    operands = ["op0:vsibx", "op1:xmm"];
    encoding = "evex 0f38 a3 mr pp=66 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vgatherqpd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vgatherqpd";
    builtin = false;
    operands = ["op0:ymm", "op1:vsiby"];
    encoding = "evex 0f38 93 rm pp=66 l256 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f", "avx512vl"];
}

instruction "vscatterqpd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vscatterqpd";
    builtin = false;
    operands = ["op0:vsiby", "op1:ymm"];
    encoding = "evex 0f38 a3 mr pp=66 l256 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f", "avx512vl"];
}

instruction "vgatherqpd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vgatherqpd";
    builtin = false;
    operands = ["op0:zmm", "op1:vsibz"];
    encoding = "evex 0f38 93 rm pp=66 l512 w element64 mask mask-required tuple=scalar distinct-vsib";
    requires = ["avx512f"];
}

instruction "vscatterqpd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vscatterqpd";
    builtin = false;
    operands = ["op0:vsibz", "op1:zmm"];
    encoding = "evex 0f38 a3 mr pp=66 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512f"];
}

instruction "vgatherpf0dps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherpf0dps";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c6 m pp=66 digit=1 l512 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vgatherpf0dpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherpf0dpd";
    builtin = false;
    operands = ["op0:vsiby"];
    encoding = "evex 0f38 c6 m pp=66 digit=1 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vgatherpf0qps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherpf0qps";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c7 m pp=66 digit=1 l512 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vgatherpf0qpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherpf0qpd";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c7 m pp=66 digit=1 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vgatherpf1dps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherpf1dps";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c6 m pp=66 digit=2 l512 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vgatherpf1dpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherpf1dpd";
    builtin = false;
    operands = ["op0:vsiby"];
    encoding = "evex 0f38 c6 m pp=66 digit=2 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vgatherpf1qps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherpf1qps";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c7 m pp=66 digit=2 l512 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vgatherpf1qpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgatherpf1qpd";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c7 m pp=66 digit=2 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vscatterpf0dps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterpf0dps";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c6 m pp=66 digit=5 l512 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vscatterpf0dpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterpf0dpd";
    builtin = false;
    operands = ["op0:vsiby"];
    encoding = "evex 0f38 c6 m pp=66 digit=5 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vscatterpf0qps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterpf0qps";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c7 m pp=66 digit=5 l512 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vscatterpf0qpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterpf0qpd";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c7 m pp=66 digit=5 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vscatterpf1dps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterpf1dps";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c6 m pp=66 digit=6 l512 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vscatterpf1dpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterpf1dpd";
    builtin = false;
    operands = ["op0:vsiby"];
    encoding = "evex 0f38 c6 m pp=66 digit=6 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vscatterpf1qps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterpf1qps";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c7 m pp=66 digit=6 l512 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

instruction "vscatterpf1qpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscatterpf1qpd";
    builtin = false;
    operands = ["op0:vsibz"];
    encoding = "evex 0f38 c7 m pp=66 digit=6 l512 w element64 mask mask-required tuple=scalar";
    requires = ["avx512pf"];
}

// Four-register source groups. The encoded register selects its containing
// block of four and the memory tuple is 16 bytes.

instruction "v4fmaddps.evex.1" {
    architecture = "x86-64";
    mnemonic = "v4fmaddps";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:mem128"];
    encoding = "evex 0f38 9a rvm pp=f2 l512 mask zero tuple=mem128";
    requires = ["avx5124fmaps"];
}

instruction "v4fnmaddps.evex.1" {
    architecture = "x86-64";
    mnemonic = "v4fnmaddps";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:mem128"];
    encoding = "evex 0f38 aa rvm pp=f2 l512 mask zero tuple=mem128";
    requires = ["avx5124fmaps"];
}

instruction "v4fmaddss.evex.1" {
    architecture = "x86-64";
    mnemonic = "v4fmaddss";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:mem128"];
    encoding = "evex 0f38 9b rvm pp=f2 mask zero tuple=mem128";
    requires = ["avx5124fmaps"];
}

instruction "v4fnmaddss.evex.1" {
    architecture = "x86-64";
    mnemonic = "v4fnmaddss";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:mem128"];
    encoding = "evex 0f38 ab rvm pp=f2 mask zero tuple=mem128";
    requires = ["avx5124fmaps"];
}

instruction "vp4dpwssd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vp4dpwssd";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:mem128"];
    encoding = "evex 0f38 52 rvm pp=f2 l512 mask zero tuple=mem128";
    requires = ["avx5124vnniw"];
}

instruction "vp4dpwssds.evex.1" {
    architecture = "x86-64";
    mnemonic = "vp4dpwssds";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:mem128"];
    encoding = "evex 0f38 53 rvm pp=f2 l512 mask zero tuple=mem128";
    requires = ["avx5124vnniw"];
}

// AVX-512 FP16. The tuple describes the memory width relative to the
// encoded vector length and the element width for compressed disp8.

instruction "vaddph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vaddph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 58 rvm mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vaddph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vaddph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 58 rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vaddph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vaddph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 58 rvm l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vaddsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vaddsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 5 58 rvm pp=f3 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vcomish.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcomish";
    builtin = false;
    operands = ["op0:xmm", "op1:xm16"];
    encoding = "evex 5 2f rm sae element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vcvtdq2ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtdq2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 5b rm mask zero broadcast32 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtdq2ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtdq2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 5b rm l256 mask zero broadcast32 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtdq2ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtdq2ph";
    builtin = false;
    operands = ["op0:ymm", "op1:zm512"];
    encoding = "evex 5 5b rm l512 mask zero rounding broadcast32 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vcvtpd2ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtpd2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 5a rm pp=66 w mask zero broadcast64 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtpd2ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtpd2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 5a rm pp=66 w l256 mask zero broadcast64 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtpd2ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtpd2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:zm512"];
    encoding = "evex 5 5a rm pp=66 w l512 mask zero rounding broadcast64 tuple=full vector-suffix";
    requires = ["avx512fp16"];
}

instruction "vcvtph2dq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2dq";
    builtin = false;
    operands = ["op0:xmm", "op1:xm64"];
    encoding = "evex 5 5b rm pp=66 mask zero broadcast16 tuple=half";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2dq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2dq";
    builtin = false;
    operands = ["op0:ymm", "op1:xm128"];
    encoding = "evex 5 5b rm pp=66 l256 mask zero broadcast16 tuple=half";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2dq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2dq";
    builtin = false;
    operands = ["op0:zmm", "op1:ym256"];
    encoding = "evex 5 5b rm pp=66 l512 mask zero rounding broadcast16 tuple=half";
    requires = ["avx512fp16"];
}

instruction "vcvtph2pd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2pd";
    builtin = false;
    operands = ["op0:xmm", "op1:xm32"];
    encoding = "evex 5 5a rm mask zero broadcast16 tuple=quarter";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2pd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2pd";
    builtin = false;
    operands = ["op0:ymm", "op1:xm64"];
    encoding = "evex 5 5a rm l256 mask zero broadcast16 tuple=quarter";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2pd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2pd";
    builtin = false;
    operands = ["op0:zmm", "op1:xm128"];
    encoding = "evex 5 5a rm l512 mask zero sae broadcast16 tuple=quarter";
    requires = ["avx512fp16"];
}

instruction "vcvtph2psx.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2psx";
    builtin = false;
    operands = ["op0:xmm", "op1:xm64"];
    encoding = "evex 6 13 rm pp=66 mask zero broadcast16 tuple=half";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2psx.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2psx";
    builtin = false;
    operands = ["op0:ymm", "op1:xm128"];
    encoding = "evex 6 13 rm pp=66 l256 mask zero broadcast16 tuple=half";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2psx.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2psx";
    builtin = false;
    operands = ["op0:zmm", "op1:ym256"];
    encoding = "evex 6 13 rm pp=66 l512 mask zero sae broadcast16 tuple=half";
    requires = ["avx512fp16"];
}

instruction "vcvtph2qq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2qq";
    builtin = false;
    operands = ["op0:xmm", "op1:xm32"];
    encoding = "evex 5 7b rm pp=66 mask zero broadcast16 tuple=quarter";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2qq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2qq";
    builtin = false;
    operands = ["op0:ymm", "op1:xm64"];
    encoding = "evex 5 7b rm pp=66 l256 mask zero broadcast16 tuple=quarter";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2qq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2qq";
    builtin = false;
    operands = ["op0:zmm", "op1:xm128"];
    encoding = "evex 5 7b rm pp=66 l512 mask zero rounding broadcast16 tuple=quarter";
    requires = ["avx512fp16"];
}

instruction "vcvtph2udq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2udq";
    builtin = false;
    operands = ["op0:xmm", "op1:xm64"];
    encoding = "evex 5 79 rm mask zero broadcast16 tuple=half";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2udq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2udq";
    builtin = false;
    operands = ["op0:ymm", "op1:xm128"];
    encoding = "evex 5 79 rm l256 mask zero broadcast16 tuple=half";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2udq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2udq";
    builtin = false;
    operands = ["op0:zmm", "op1:ym256"];
    encoding = "evex 5 79 rm l512 mask zero rounding broadcast16 tuple=half";
    requires = ["avx512fp16"];
}

instruction "vcvtph2uqq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2uqq";
    builtin = false;
    operands = ["op0:xmm", "op1:xm32"];
    encoding = "evex 5 79 rm pp=66 mask zero broadcast16 tuple=quarter";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2uqq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2uqq";
    builtin = false;
    operands = ["op0:ymm", "op1:xm64"];
    encoding = "evex 5 79 rm pp=66 l256 mask zero broadcast16 tuple=quarter";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2uqq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2uqq";
    builtin = false;
    operands = ["op0:zmm", "op1:xm128"];
    encoding = "evex 5 79 rm pp=66 l512 mask zero rounding broadcast16 tuple=quarter";
    requires = ["avx512fp16"];
}

instruction "vcvtph2uw.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2uw";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 7d rm mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2uw.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2uw";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 7d rm l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2uw.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2uw";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 7d rm l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vcvtph2w.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2w";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 7d rm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2w.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2w";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 7d rm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtph2w.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2w";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 7d rm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vcvtps2phx.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtps2phx";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 1d rm pp=66 mask zero broadcast32 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtps2phx.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtps2phx";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 1d rm pp=66 l256 mask zero broadcast32 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtps2phx.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtps2phx";
    builtin = false;
    operands = ["op0:ymm", "op1:zm512"];
    encoding = "evex 5 1d rm pp=66 l512 mask zero rounding broadcast32 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vcvtqq2ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtqq2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 5b rm w mask zero broadcast64 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtqq2ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtqq2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 5b rm w l256 mask zero broadcast64 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtqq2ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtqq2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:zm512"];
    encoding = "evex 5 5b rm w l512 mask zero rounding broadcast64 tuple=full vector-suffix";
    requires = ["avx512fp16"];
}

instruction "vcvtsd2sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtsd2sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm64"];
    encoding = "evex 5 5a rvm pp=f2 w mask zero rounding element64 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vcvtsh2sd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtsh2sd";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 5 5a rvm pp=f3 mask zero sae element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vcvtsh2si.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtsh2si";
    builtin = false;
    operands = ["op0:gpr32", "op1:xm16"];
    encoding = "evex 5 2d rm pp=f3 rounding element16 tuple=scalar size=32";
    requires = ["avx512fp16"];
}

instruction "vcvtsh2si.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtsh2si";
    builtin = false;
    operands = ["op0:gpr64", "op1:xm16"];
    encoding = "evex 5 2d rm pp=f3 w rounding element16 tuple=scalar long-mode size=64";
    requires = ["avx512fp16"];
}

instruction "vcvtsh2ss.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtsh2ss";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 13 rvm mask zero sae element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vcvtsh2usi.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtsh2usi";
    builtin = false;
    operands = ["op0:gpr32", "op1:xm16"];
    encoding = "evex 5 79 rm pp=f3 rounding element16 tuple=scalar size=32";
    requires = ["avx512fp16"];
}

instruction "vcvtsh2usi.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtsh2usi";
    builtin = false;
    operands = ["op0:gpr64", "op1:xm16"];
    encoding = "evex 5 79 rm pp=f3 w rounding element16 tuple=scalar long-mode size=64";
    requires = ["avx512fp16"];
}

instruction "vcvtsi2sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtsi2sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:rm32"];
    encoding = "evex 5 2a rvm pp=f3 element32 tuple=scalar size=32 att-default32";
    requires = ["avx512fp16"];
}

instruction "vcvtsi2sh.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtsi2sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:rm64"];
    encoding = "evex 5 2a rvm pp=f3 w element64 tuple=scalar long-mode size=64 att-default32";
    requires = ["avx512fp16"];
}

instruction "vcvtss2sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtss2sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm32"];
    encoding = "evex 5 1d rvm mask zero rounding element32 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vcvttph2dq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttph2dq";
    builtin = false;
    operands = ["op0:xmm", "op1:xm64"];
    encoding = "evex 5 5b rm pp=f3 mask zero broadcast16 tuple=half";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2dq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttph2dq";
    builtin = false;
    operands = ["op0:ymm", "op1:xm128"];
    encoding = "evex 5 5b rm pp=f3 l256 mask zero broadcast16 tuple=half";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2dq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttph2dq";
    builtin = false;
    operands = ["op0:zmm", "op1:ym256"];
    encoding = "evex 5 5b rm pp=f3 l512 mask zero sae broadcast16 tuple=half";
    requires = ["avx512fp16"];
}

instruction "vcvttph2qq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttph2qq";
    builtin = false;
    operands = ["op0:xmm", "op1:xm32"];
    encoding = "evex 5 7a rm pp=66 mask zero broadcast16 tuple=quarter";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2qq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttph2qq";
    builtin = false;
    operands = ["op0:ymm", "op1:xm64"];
    encoding = "evex 5 7a rm pp=66 l256 mask zero broadcast16 tuple=quarter";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2qq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttph2qq";
    builtin = false;
    operands = ["op0:zmm", "op1:xm128"];
    encoding = "evex 5 7a rm pp=66 l512 mask zero sae broadcast16 tuple=quarter";
    requires = ["avx512fp16"];
}

instruction "vcvttph2udq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttph2udq";
    builtin = false;
    operands = ["op0:xmm", "op1:xm64"];
    encoding = "evex 5 78 rm mask zero broadcast16 tuple=half";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2udq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttph2udq";
    builtin = false;
    operands = ["op0:ymm", "op1:xm128"];
    encoding = "evex 5 78 rm l256 mask zero broadcast16 tuple=half";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2udq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttph2udq";
    builtin = false;
    operands = ["op0:zmm", "op1:ym256"];
    encoding = "evex 5 78 rm l512 mask zero sae broadcast16 tuple=half";
    requires = ["avx512fp16"];
}

instruction "vcvttph2uqq.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttph2uqq";
    builtin = false;
    operands = ["op0:xmm", "op1:xm32"];
    encoding = "evex 5 78 rm pp=66 mask zero broadcast16 tuple=quarter";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2uqq.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttph2uqq";
    builtin = false;
    operands = ["op0:ymm", "op1:xm64"];
    encoding = "evex 5 78 rm pp=66 l256 mask zero broadcast16 tuple=quarter";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2uqq.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttph2uqq";
    builtin = false;
    operands = ["op0:zmm", "op1:xm128"];
    encoding = "evex 5 78 rm pp=66 l512 mask zero sae broadcast16 tuple=quarter";
    requires = ["avx512fp16"];
}

instruction "vcvttph2uw.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttph2uw";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 7c rm mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2uw.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttph2uw";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 7c rm l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2uw.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttph2uw";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 7c rm l512 mask zero sae broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vcvttph2w.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttph2w";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 7c rm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2w.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttph2w";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 7c rm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvttph2w.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttph2w";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 7c rm pp=66 l512 mask zero sae broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vcvttsh2si.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttsh2si";
    builtin = false;
    operands = ["op0:gpr32", "op1:xm16"];
    encoding = "evex 5 2c rm pp=f3 sae element16 tuple=scalar size=32";
    requires = ["avx512fp16"];
}

instruction "vcvttsh2si.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttsh2si";
    builtin = false;
    operands = ["op0:gpr64", "op1:xm16"];
    encoding = "evex 5 2c rm pp=f3 w sae element16 tuple=scalar long-mode size=64";
    requires = ["avx512fp16"];
}

instruction "vcvttsh2usi.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttsh2usi";
    builtin = false;
    operands = ["op0:gpr32", "op1:xm16"];
    encoding = "evex 5 78 rm pp=f3 sae element16 tuple=scalar size=32";
    requires = ["avx512fp16"];
}

instruction "vcvttsh2usi.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttsh2usi";
    builtin = false;
    operands = ["op0:gpr64", "op1:xm16"];
    encoding = "evex 5 78 rm pp=f3 w sae element16 tuple=scalar long-mode size=64";
    requires = ["avx512fp16"];
}

instruction "vcvtudq2ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtudq2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 7a rm pp=f2 mask zero broadcast32 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtudq2ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtudq2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 7a rm pp=f2 l256 mask zero broadcast32 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtudq2ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtudq2ph";
    builtin = false;
    operands = ["op0:ymm", "op1:zm512"];
    encoding = "evex 5 7a rm pp=f2 l512 mask zero rounding broadcast32 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vcvtuqq2ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtuqq2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 7a rm pp=f2 w mask zero broadcast64 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtuqq2ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtuqq2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 7a rm pp=f2 w l256 mask zero broadcast64 tuple=full vector-suffix";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtuqq2ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtuqq2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:zm512"];
    encoding = "evex 5 7a rm pp=f2 w l512 mask zero rounding broadcast64 tuple=full vector-suffix";
    requires = ["avx512fp16"];
}

instruction "vcvtusi2sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtusi2sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:rm32"];
    encoding = "evex 5 7b rvm pp=f3 element32 tuple=scalar size=32 att-default32";
    requires = ["avx512fp16"];
}

instruction "vcvtusi2sh.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtusi2sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:rm64"];
    encoding = "evex 5 7b rvm pp=f3 w element64 tuple=scalar long-mode size=64 att-default32";
    requires = ["avx512fp16"];
}

instruction "vcvtuw2ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtuw2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 7d rm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtuw2ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtuw2ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 7d rm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtuw2ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtuw2ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 7d rm pp=f2 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vcvtw2ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtw2ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 7d rm pp=f3 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtw2ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtw2ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 7d rm pp=f3 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vcvtw2ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtw2ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 7d rm pp=f3 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vdivph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vdivph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 5e rvm mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vdivph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vdivph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 5e rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vdivph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vdivph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 5e rvm l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vdivsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vdivsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 5 5e rvm pp=f3 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfcmaddcph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfcmaddcph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 56 rvm pp=f2 mask zero broadcast32 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfcmaddcph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfcmaddcph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 56 rvm pp=f2 l256 mask zero broadcast32 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfcmaddcph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfcmaddcph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 56 rvm pp=f2 l512 mask zero rounding broadcast32 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmaddcph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmaddcph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 56 rvm pp=f3 mask zero broadcast32 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmaddcph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmaddcph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 56 rvm pp=f3 l256 mask zero broadcast32 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmaddcph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmaddcph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 56 rvm pp=f3 l512 mask zero rounding broadcast32 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfcmaddcsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfcmaddcsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm32"];
    encoding = "evex 6 57 rvm pp=f2 mask zero rounding element32 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfmaddcsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmaddcsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm32"];
    encoding = "evex 6 57 rvm pp=f3 mask zero rounding element32 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfcmulcph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfcmulcph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 d6 rvm pp=f2 mask zero broadcast32 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfcmulcph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfcmulcph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 d6 rvm pp=f2 l256 mask zero broadcast32 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfcmulcph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfcmulcph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 d6 rvm pp=f2 l512 mask zero rounding broadcast32 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmulcph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmulcph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 d6 rvm pp=f3 mask zero broadcast32 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmulcph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmulcph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 d6 rvm pp=f3 l256 mask zero broadcast32 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmulcph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmulcph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 d6 rvm pp=f3 l512 mask zero rounding broadcast32 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfcmulcsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfcmulcsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm32"];
    encoding = "evex 6 d7 rvm pp=f2 mask zero rounding element32 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfmulcsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmulcsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm32"];
    encoding = "evex 6 d7 rvm pp=f3 mask zero rounding element32 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfmadd132ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmadd132ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 98 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmadd132ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmadd132ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 98 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmadd132ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmadd132ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 98 rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmadd213ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmadd213ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 a8 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmadd213ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmadd213ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 a8 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmadd213ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmadd213ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 a8 rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmadd231ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmadd231ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 b8 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmadd231ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmadd231ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 b8 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmadd231ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmadd231ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 b8 rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfnmadd132ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmadd132ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 9c rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmadd132ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmadd132ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 9c rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmadd132ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmadd132ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 9c rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfnmadd213ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmadd213ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 ac rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmadd213ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmadd213ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 ac rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmadd213ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmadd213ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 ac rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfnmadd231ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmadd231ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 bc rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmadd231ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmadd231ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 bc rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmadd231ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmadd231ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 bc rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmadd132sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmadd132sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 99 rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfmadd213sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmadd213sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 a9 rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfmadd231sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmadd231sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 b9 rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfnmadd132sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmadd132sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 9d rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfnmadd213sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmadd213sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 ad rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfnmadd231sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmadd231sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 bd rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfmaddsub132ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmaddsub132ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 96 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmaddsub132ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmaddsub132ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 96 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmaddsub132ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmaddsub132ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 96 rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmaddsub213ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmaddsub213ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 a6 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmaddsub213ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmaddsub213ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 a6 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmaddsub213ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmaddsub213ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 a6 rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmaddsub231ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmaddsub231ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 b6 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmaddsub231ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmaddsub231ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 b6 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmaddsub231ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmaddsub231ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 b6 rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmsub132ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsub132ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 9a rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsub132ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmsub132ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 9a rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsub132ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmsub132ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 9a rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmsub213ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsub213ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 aa rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsub213ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmsub213ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 aa rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsub213ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmsub213ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 aa rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmsub231ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsub231ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 ba rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsub231ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmsub231ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 ba rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsub231ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmsub231ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 ba rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfnmsub132ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmsub132ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 9e rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmsub132ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmsub132ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 9e rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmsub132ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmsub132ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 9e rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfnmsub213ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmsub213ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 ae rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmsub213ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmsub213ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 ae rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmsub213ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmsub213ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 ae rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfnmsub231ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmsub231ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 be rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmsub231ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmsub231ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 be rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfnmsub231ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmsub231ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 be rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmsub132sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsub132sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 9b rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfmsub213sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsub213sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 ab rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfmsub231sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsub231sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 bb rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfnmsub132sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmsub132sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 9f rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfnmsub213sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmsub213sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 af rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfnmsub231sh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmsub231sh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 bf rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vfmsubadd132ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsubadd132ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 97 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsubadd132ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmsubadd132ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 97 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsubadd132ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmsubadd132ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 97 rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmsubadd213ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsubadd213ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 a7 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsubadd213ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmsubadd213ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 a7 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsubadd213ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmsubadd213ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 a7 rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vfmsubadd231ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsubadd231ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 b7 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsubadd231ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmsubadd231ph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 b7 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vfmsubadd231ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmsubadd231ph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 b7 rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vgetexpph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgetexpph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 6 42 rm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vgetexpph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vgetexpph";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 6 42 rm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vgetexpph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vgetexpph";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 6 42 rm pp=66 l512 mask zero sae broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vgetexpsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgetexpsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 43 rvm pp=66 mask zero sae element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vmaxph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vmaxph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 5f rvm mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vmaxph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vmaxph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 5f rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vmaxph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vmaxph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 5f rvm l512 mask zero sae broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vmaxsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vmaxsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 5 5f rvm pp=f3 mask zero sae element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vminph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vminph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 5d rvm mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vminph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vminph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 5d rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vminph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vminph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 5d rvm l512 mask zero sae broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vminsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vminsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 5 5d rvm pp=f3 mask zero sae element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vmovsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vmovsh";
    builtin = false;
    operands = ["op0:xmm", "op1:mem16"];
    encoding = "evex 5 10 rm pp=f3 mask zero element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vmovsh.evex.2" {
    architecture = "x86-64";
    mnemonic = "vmovsh";
    builtin = false;
    operands = ["op0:mem16", "op1:xmm"];
    encoding = "evex 5 11 mr pp=f3 mask element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vmovsh.evex.3" {
    architecture = "x86-64";
    mnemonic = "vmovsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xmm"];
    encoding = "evex 5 10 rvm pp=f3 mask zero";
    requires = ["avx512fp16"];
}

instruction "vmovw.evex.1" {
    architecture = "x86-64";
    mnemonic = "vmovw";
    builtin = false;
    operands = ["op0:xmm", "op1:r32m16"];
    encoding = "evex 5 6e rm pp=66 element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vmovw.evex.2" {
    architecture = "x86-64";
    mnemonic = "vmovw";
    builtin = false;
    operands = ["op0:r32m16", "op1:xmm"];
    encoding = "evex 5 7e mr pp=66 element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vmulph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vmulph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 59 rvm mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vmulph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vmulph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 59 rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vmulph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vmulph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 59 rvm l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vmulsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vmulsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 5 59 rvm pp=f3 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vrcpph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vrcpph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 6 4c rm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vrcpph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vrcpph";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 6 4c rm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vrcpph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vrcpph";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 6 4c rm pp=66 l512 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vrcpsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vrcpsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 4d rvm pp=66 mask zero element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vrsqrtph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vrsqrtph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 6 4e rm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vrsqrtph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vrsqrtph";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 6 4e rm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vrsqrtph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vrsqrtph";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 6 4e rm pp=66 l512 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vrsqrtsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vrsqrtsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 4f rvm pp=66 mask zero element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vscalefph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscalefph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 2c rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vscalefph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vscalefph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 2c rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vscalefph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vscalefph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 2c rvm pp=66 l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vscalefsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscalefsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 6 2d rvm pp=66 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vsqrtph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vsqrtph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 51 rm mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vsqrtph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vsqrtph";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 51 rm l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vsqrtph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vsqrtph";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 51 rm l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vsqrtsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vsqrtsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 5 51 rvm pp=f3 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vsubph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vsubph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 5c rvm mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vsubph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vsubph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 5c rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx512fp16", "avx512vl"];
}

instruction "vsubph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vsubph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 5c rvm l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx512fp16"];
}

instruction "vsubsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vsubsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16"];
    encoding = "evex 5 5c rvm pp=f3 mask zero rounding element16 tuple=scalar";
    requires = ["avx512fp16"];
}

instruction "vucomish.evex.1" {
    architecture = "x86-64";
    mnemonic = "vucomish";
    builtin = false;
    operands = ["op0:xmm", "op1:xm16"];
    encoding = "evex 5 2e rm sae element16 tuple=scalar";
    requires = ["avx512fp16"];
}

// AVX10.2. Packed BF16, new comparisons and conversions, VNNI,
// MINMAX, saturating conversions and partial vector copies.

instruction "vaddbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vaddbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 58 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vaddbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vaddbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 58 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vaddbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vaddbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 58 rvm pp=66 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcmpbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcmpbf16";
    builtin = false;
    operands = ["op0:k", "op1:xmm", "op2:xm128", "op3:i8"];
    encoding = "evex 0f3a c2 rvm pp=f2 mask broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcmpbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcmpbf16";
    builtin = false;
    operands = ["op0:k", "op1:ymm", "op2:ym256", "op3:i8"];
    encoding = "evex 0f3a c2 rvm pp=f2 l256 mask broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcmpbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcmpbf16";
    builtin = false;
    operands = ["op0:k", "op1:zmm", "op2:zm512", "op3:i8"];
    encoding = "evex 0f3a c2 rvm pp=f2 l512 mask broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcomisbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcomisbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xm16"];
    encoding = "evex 5 2f rm pp=66 element16 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vdivbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vdivbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 5e rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vdivbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vdivbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 5e rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vdivbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vdivbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 5e rvm pp=66 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmadd132bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmadd132bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 98 rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmadd132bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmadd132bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 98 rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmadd132bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmadd132bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 98 rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmadd213bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmadd213bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 a8 rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmadd213bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmadd213bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 a8 rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmadd213bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmadd213bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 a8 rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmadd231bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmadd231bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 b8 rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmadd231bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmadd231bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 b8 rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmadd231bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmadd231bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 b8 rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmsub132bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsub132bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 9a rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmsub132bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmsub132bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 9a rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmsub132bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmsub132bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 9a rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmsub213bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsub213bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 aa rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmsub213bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmsub213bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 aa rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmsub213bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmsub213bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 aa rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmsub231bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfmsub231bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 ba rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmsub231bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfmsub231bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 ba rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfmsub231bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfmsub231bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 ba rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmadd132bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmadd132bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 9c rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmadd132bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmadd132bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 9c rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmadd132bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmadd132bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 9c rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmadd213bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmadd213bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 ac rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmadd213bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmadd213bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 ac rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmadd213bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmadd213bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 ac rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmadd231bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmadd231bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 bc rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmadd231bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmadd231bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 bc rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmadd231bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmadd231bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 bc rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmsub132bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmsub132bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 9e rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmsub132bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmsub132bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 9e rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmsub132bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmsub132bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 9e rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmsub213bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmsub213bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 ae rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmsub213bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmsub213bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 ae rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmsub213bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmsub213bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 ae rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmsub231bf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfnmsub231bf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 be rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmsub231bf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfnmsub231bf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 be rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfnmsub231bf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfnmsub231bf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 be rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vfpclassbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vfpclassbf16";
    builtin = false;
    operands = ["op0:k", "op1:xm128", "op2:i8"];
    encoding = "evex 0f3a 66 rm pp=f2 mask broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vfpclassbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vfpclassbf16";
    builtin = false;
    operands = ["op0:k", "op1:ym256", "op2:i8"];
    encoding = "evex 0f3a 66 rm pp=f2 l256 mask broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vfpclassbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vfpclassbf16";
    builtin = false;
    operands = ["op0:k", "op1:zm512", "op2:i8"];
    encoding = "evex 0f3a 66 rm pp=f2 l512 mask broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vgetexpbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgetexpbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 6 42 rm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vgetexpbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vgetexpbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 6 42 rm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vgetexpbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vgetexpbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 6 42 rm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vgetmantbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vgetmantbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128", "op2:i8"];
    encoding = "evex 0f3a 26 rm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vgetmantbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vgetmantbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256", "op2:i8"];
    encoding = "evex 0f3a 26 rm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vgetmantbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vgetmantbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512", "op2:i8"];
    encoding = "evex 0f3a 26 rm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vmaxbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vmaxbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 5f rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vmaxbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vmaxbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 5f rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vmaxbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vmaxbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 5f rvm pp=66 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vminbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 5d rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vminbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 5d rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vminbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 5d rvm pp=66 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vmulbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vmulbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 59 rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vmulbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vmulbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 59 rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vmulbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vmulbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 59 rvm pp=66 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vrcpbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vrcpbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 6 4c rm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vrcpbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vrcpbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 6 4c rm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vrcpbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vrcpbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 6 4c rm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vreducebf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vreducebf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128", "op2:i8"];
    encoding = "evex 0f3a 56 rm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vreducebf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vreducebf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256", "op2:i8"];
    encoding = "evex 0f3a 56 rm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vreducebf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vreducebf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512", "op2:i8"];
    encoding = "evex 0f3a 56 rm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vrndscalebf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vrndscalebf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128", "op2:i8"];
    encoding = "evex 0f3a 08 rm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vrndscalebf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vrndscalebf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256", "op2:i8"];
    encoding = "evex 0f3a 08 rm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vrndscalebf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vrndscalebf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512", "op2:i8"];
    encoding = "evex 0f3a 08 rm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vrsqrtbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vrsqrtbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 6 4e rm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vrsqrtbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vrsqrtbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 6 4e rm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vrsqrtbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vrsqrtbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 6 4e rm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vscalefbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vscalefbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 6 2c rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vscalefbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vscalefbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 6 2c rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vscalefbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vscalefbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 6 2c rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vsqrtbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vsqrtbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 51 rm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vsqrtbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vsqrtbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 51 rm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vsqrtbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vsqrtbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 51 rm pp=66 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vsubbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vsubbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 5c rvm pp=66 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vsubbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vsubbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 5c rvm pp=66 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vsubbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vsubbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 5c rvm pp=66 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcomxsd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcomxsd";
    builtin = false;
    operands = ["op0:xmm", "op1:xm64"];
    encoding = "evex 0f 2f rm pp=f2 w sae element64 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vcomxsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcomxsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xm16"];
    encoding = "evex 5 2f rm pp=f3 sae element16 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vcomxss.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcomxss";
    builtin = false;
    operands = ["op0:xmm", "op1:xm32"];
    encoding = "evex 0f 2f rm pp=f3 sae element32 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vucomxsd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vucomxsd";
    builtin = false;
    operands = ["op0:xmm", "op1:xm64"];
    encoding = "evex 0f 2e rm pp=f2 w sae element64 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vucomxsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vucomxsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xm16"];
    encoding = "evex 5 2e rm pp=f3 sae element16 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vucomxss.evex.1" {
    architecture = "x86-64";
    mnemonic = "vucomxss";
    builtin = false;
    operands = ["op0:xmm", "op1:xm32"];
    encoding = "evex 0f 2e rm pp=f3 sae element32 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2bf8.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2bf8";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 74 rvm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2bf8.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2bf8";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 74 rvm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2bf8.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2bf8";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 74 rvm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2bf8s.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2bf8s";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 74 rvm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2bf8s.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2bf8s";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 74 rvm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2bf8s.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2bf8s";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 74 rvm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2hf8.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2hf8";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 18 rvm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2hf8.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2hf8";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 18 rvm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2hf8.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2hf8";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 18 rvm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2hf8s.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2hf8s";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 1b rvm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2hf8s.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2hf8s";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 1b rvm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ph2hf8s.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvt2ph2hf8s";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 1b rvm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtph2bf8.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2bf8";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 0f38 74 rm pp=f3 mask zero broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvtph2bf8.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2bf8";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 0f38 74 rm pp=f3 l256 mask zero broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvtph2bf8.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2bf8";
    builtin = false;
    operands = ["op0:ymm", "op1:zm512"];
    encoding = "evex 0f38 74 rm pp=f3 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtph2bf8s.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2bf8s";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 74 rm pp=f3 mask zero broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvtph2bf8s.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2bf8s";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 74 rm pp=f3 l256 mask zero broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvtph2bf8s.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2bf8s";
    builtin = false;
    operands = ["op0:ymm", "op1:zm512"];
    encoding = "evex 5 74 rm pp=f3 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtph2hf8.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2hf8";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 18 rm pp=f3 mask zero broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvtph2hf8.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2hf8";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 18 rm pp=f3 l256 mask zero broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvtph2hf8.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2hf8";
    builtin = false;
    operands = ["op0:ymm", "op1:zm512"];
    encoding = "evex 5 18 rm pp=f3 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtph2hf8s.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2hf8s";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 1b rm pp=f3 mask zero broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvtph2hf8s.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2hf8s";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 1b rm pp=f3 l256 mask zero broadcast16 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvtph2hf8s.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2hf8s";
    builtin = false;
    operands = ["op0:ymm", "op1:zm512"];
    encoding = "evex 5 1b rm pp=f3 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ps2phx.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvt2ps2phx";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 67 rvm pp=66 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ps2phx.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvt2ps2phx";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 67 rvm pp=66 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvt2ps2phx.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvt2ps2phx";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 67 rvm pp=66 l512 mask zero rounding broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2bf8.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2bf8";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 74 rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2bf8.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2bf8";
    builtin = false;
    operands = ["op0:xmm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 74 rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2bf8.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2bf8";
    builtin = false;
    operands = ["op0:ymm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 74 rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2bf8s.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2bf8s";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 74 rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2bf8s.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2bf8s";
    builtin = false;
    operands = ["op0:xmm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 74 rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2bf8s.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2bf8s";
    builtin = false;
    operands = ["op0:ymm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 74 rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2hf8.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2hf8";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 18 rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2hf8.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2hf8";
    builtin = false;
    operands = ["op0:xmm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 18 rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2hf8.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2hf8";
    builtin = false;
    operands = ["op0:ymm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 18 rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2hf8s.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2hf8s";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 5 1b rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2hf8s.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2hf8s";
    builtin = false;
    operands = ["op0:xmm", "op1:ymm", "op2:ym256"];
    encoding = "evex 5 1b rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbiasph2hf8s.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtbiasph2hf8s";
    builtin = false;
    operands = ["op0:ymm", "op1:zmm", "op2:zm512"];
    encoding = "evex 5 1b rvm l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvthf82ph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvthf82ph";
    builtin = false;
    operands = ["op0:xmm", "op1:xm64"];
    encoding = "evex 5 1e rm pp=f2 mask zero tuple=half";
    requires = ["avx10.2"];
}

instruction "vcvthf82ph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvthf82ph";
    builtin = false;
    operands = ["op0:ymm", "op1:xm128"];
    encoding = "evex 5 1e rm pp=f2 l256 mask zero tuple=half";
    requires = ["avx10.2"];
}

instruction "vcvthf82ph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvthf82ph";
    builtin = false;
    operands = ["op0:zmm", "op1:ym256"];
    encoding = "evex 5 1e rm pp=f2 l512 mask zero tuple=half";
    requires = ["avx10.2"];
}

instruction "vdpphps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vdpphps";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 52 rvm mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vdpphps.evex.2" {
    architecture = "x86-64";
    mnemonic = "vdpphps";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 52 rvm l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vdpphps.evex.3" {
    architecture = "x86-64";
    mnemonic = "vdpphps";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 52 rvm l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vmpsadbw.evex.1" {
    architecture = "x86-64";
    mnemonic = "vmpsadbw";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128", "op3:i8"];
    encoding = "evex 0f3a 42 rvm pp=f3 mask zero tuple=full";
    requires = ["avx10.2"];
}

instruction "vmpsadbw.evex.2" {
    architecture = "x86-64";
    mnemonic = "vmpsadbw";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256", "op3:i8"];
    encoding = "evex 0f3a 42 rvm pp=f3 l256 mask zero tuple=full";
    requires = ["avx10.2"];
}

instruction "vmpsadbw.evex.3" {
    architecture = "x86-64";
    mnemonic = "vmpsadbw";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512", "op3:i8"];
    encoding = "evex 0f3a 42 rvm pp=f3 l512 mask zero tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbssd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpbssd";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 50 rvm pp=f2 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbssd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpbssd";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 50 rvm pp=f2 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbssd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpbssd";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 50 rvm pp=f2 l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbssds.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpbssds";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 51 rvm pp=f2 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbssds.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpbssds";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 51 rvm pp=f2 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbssds.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpbssds";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 51 rvm pp=f2 l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbsud.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpbsud";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 50 rvm pp=f3 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbsud.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpbsud";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 50 rvm pp=f3 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbsud.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpbsud";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 50 rvm pp=f3 l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbsuds.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpbsuds";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 51 rvm pp=f3 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbsuds.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpbsuds";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 51 rvm pp=f3 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbsuds.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpbsuds";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 51 rvm pp=f3 l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbuud.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpbuud";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 50 rvm mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbuud.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpbuud";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 50 rvm l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbuud.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpbuud";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 50 rvm l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbuuds.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpbuuds";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 51 rvm mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbuuds.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpbuuds";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 51 rvm l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpbuuds.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpbuuds";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 51 rvm l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwsud.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpwsud";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 d2 rvm pp=f3 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwsud.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpwsud";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 d2 rvm pp=f3 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwsud.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpwsud";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 d2 rvm pp=f3 l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwsuds.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpwsuds";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 d3 rvm pp=f3 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwsuds.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpwsuds";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 d3 rvm pp=f3 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwsuds.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpwsuds";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 d3 rvm pp=f3 l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwusd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpwusd";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 d2 rvm pp=66 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwusd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpwusd";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 d2 rvm pp=66 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwusd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpwusd";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 d2 rvm pp=66 l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwusds.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpwusds";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 d3 rvm pp=66 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwusds.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpwusds";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 d3 rvm pp=66 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwusds.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpwusds";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 d3 rvm pp=66 l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwuud.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpwuud";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 d2 rvm mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwuud.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpwuud";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 d2 rvm l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwuud.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpwuud";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 d2 rvm l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwuuds.evex.1" {
    architecture = "x86-64";
    mnemonic = "vpdpwuuds";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128"];
    encoding = "evex 0f38 d3 rvm mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwuuds.evex.2" {
    architecture = "x86-64";
    mnemonic = "vpdpwuuds";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256"];
    encoding = "evex 0f38 d3 rvm l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vpdpwuuds.evex.3" {
    architecture = "x86-64";
    mnemonic = "vpdpwuuds";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512"];
    encoding = "evex 0f38 d3 rvm l512 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxbf16.evex.1" {
    architecture = "x86-64";
    mnemonic = "vminmaxbf16";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128", "op3:i8"];
    encoding = "evex 0f3a 52 rvm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxbf16.evex.2" {
    architecture = "x86-64";
    mnemonic = "vminmaxbf16";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256", "op3:i8"];
    encoding = "evex 0f3a 52 rvm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxbf16.evex.3" {
    architecture = "x86-64";
    mnemonic = "vminmaxbf16";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512", "op3:i8"];
    encoding = "evex 0f3a 52 rvm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxpd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vminmaxpd";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128", "op3:i8"];
    encoding = "evex 0f3a 52 rvm pp=66 w mask zero broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxpd.evex.2" {
    architecture = "x86-64";
    mnemonic = "vminmaxpd";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256", "op3:i8"];
    encoding = "evex 0f3a 52 rvm pp=66 w l256 mask zero broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxpd.evex.3" {
    architecture = "x86-64";
    mnemonic = "vminmaxpd";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512", "op3:i8"];
    encoding = "evex 0f3a 52 rvm pp=66 w l512 mask zero sae broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxph.evex.1" {
    architecture = "x86-64";
    mnemonic = "vminmaxph";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128", "op3:i8"];
    encoding = "evex 0f3a 52 rvm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxph.evex.2" {
    architecture = "x86-64";
    mnemonic = "vminmaxph";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256", "op3:i8"];
    encoding = "evex 0f3a 52 rvm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxph.evex.3" {
    architecture = "x86-64";
    mnemonic = "vminmaxph";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512", "op3:i8"];
    encoding = "evex 0f3a 52 rvm l512 mask zero sae broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxps.evex.1" {
    architecture = "x86-64";
    mnemonic = "vminmaxps";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm128", "op3:i8"];
    encoding = "evex 0f3a 52 rvm pp=66 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxps.evex.2" {
    architecture = "x86-64";
    mnemonic = "vminmaxps";
    builtin = false;
    operands = ["op0:ymm", "op1:ymm", "op2:ym256", "op3:i8"];
    encoding = "evex 0f3a 52 rvm pp=66 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxps.evex.3" {
    architecture = "x86-64";
    mnemonic = "vminmaxps";
    builtin = false;
    operands = ["op0:zmm", "op1:zmm", "op2:zm512", "op3:i8"];
    encoding = "evex 0f3a 52 rvm pp=66 l512 mask zero sae broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vminmaxsd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vminmaxsd";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm64", "op3:i8"];
    encoding = "evex 0f3a 53 rvm pp=66 w mask zero sae element64 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vminmaxsh.evex.1" {
    architecture = "x86-64";
    mnemonic = "vminmaxsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm16", "op3:i8"];
    encoding = "evex 0f3a 53 rvm mask zero sae element16 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vminmaxss.evex.1" {
    architecture = "x86-64";
    mnemonic = "vminmaxss";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xm32", "op3:i8"];
    encoding = "evex 0f3a 53 rvm pp=66 mask zero sae element32 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vcvtbf162ibs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtbf162ibs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 69 rm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbf162ibs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtbf162ibs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 69 rm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbf162ibs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtbf162ibs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 69 rm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbf162iubs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtbf162iubs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6b rm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbf162iubs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtbf162iubs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 6b rm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtbf162iubs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtbf162iubs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 6b rm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttbf162ibs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttbf162ibs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 68 rm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttbf162ibs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttbf162ibs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 68 rm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttbf162ibs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttbf162ibs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 68 rm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttbf162iubs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttbf162iubs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6a rm pp=f2 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttbf162iubs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttbf162iubs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 6a rm pp=f2 l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttbf162iubs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttbf162iubs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 6a rm pp=f2 l512 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttpd2dqs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2dqs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6d rm w mask zero broadcast64 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvttpd2dqs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2dqs";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 6d rm w l256 mask zero broadcast64 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvttpd2dqs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2dqs";
    builtin = false;
    operands = ["op0:ymm", "op1:zm512"];
    encoding = "evex 5 6d rm w l512 mask zero sae broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttpd2qqs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2qqs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6d rm pp=66 w mask zero broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttpd2qqs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2qqs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 6d rm pp=66 w l256 mask zero broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttpd2qqs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2qqs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 6d rm pp=66 w l512 mask zero sae broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttpd2udqs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2udqs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6c rm w mask zero broadcast64 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvttpd2udqs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2udqs";
    builtin = false;
    operands = ["op0:xmm", "op1:ym256"];
    encoding = "evex 5 6c rm w l256 mask zero broadcast64 tuple=full vector-suffix";
    requires = ["avx10.2"];
}

instruction "vcvttpd2udqs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2udqs";
    builtin = false;
    operands = ["op0:ymm", "op1:zm512"];
    encoding = "evex 5 6c rm w l512 mask zero sae broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttpd2uqqs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2uqqs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6c rm pp=66 w mask zero broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttpd2uqqs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2uqqs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 6c rm pp=66 w l256 mask zero broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttpd2uqqs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttpd2uqqs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 6c rm pp=66 w l512 mask zero sae broadcast64 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtph2ibs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2ibs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 69 rm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtph2ibs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2ibs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 69 rm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtph2ibs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2ibs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 69 rm l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtph2iubs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtph2iubs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6b rm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtph2iubs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtph2iubs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 6b rm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtph2iubs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtph2iubs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 6b rm l512 mask zero rounding broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttph2ibs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttph2ibs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 68 rm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttph2ibs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttph2ibs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 68 rm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttph2ibs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttph2ibs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 68 rm l512 mask zero sae broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttph2iubs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttph2iubs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6a rm mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttph2iubs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttph2iubs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 6a rm l256 mask zero broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttph2iubs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttph2iubs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 6a rm l512 mask zero sae broadcast16 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2dqs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttps2dqs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6d rm mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2dqs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttps2dqs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 6d rm l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2dqs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttps2dqs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 6d rm l512 mask zero sae broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtps2ibs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtps2ibs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 69 rm pp=66 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtps2ibs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtps2ibs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 69 rm pp=66 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtps2ibs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtps2ibs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 69 rm pp=66 l512 mask zero rounding broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtps2iubs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvtps2iubs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6b rm pp=66 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtps2iubs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvtps2iubs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 6b rm pp=66 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvtps2iubs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvtps2iubs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 6b rm pp=66 l512 mask zero rounding broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2ibs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttps2ibs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 68 rm pp=66 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2ibs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttps2ibs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 68 rm pp=66 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2ibs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttps2ibs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 68 rm pp=66 l512 mask zero sae broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2iubs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttps2iubs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6a rm pp=66 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2iubs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttps2iubs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 6a rm pp=66 l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2iubs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttps2iubs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 6a rm pp=66 l512 mask zero sae broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2qqs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttps2qqs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm64"];
    encoding = "evex 5 6d rm pp=66 mask zero broadcast32 tuple=half";
    requires = ["avx10.2"];
}

instruction "vcvttps2qqs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttps2qqs";
    builtin = false;
    operands = ["op0:ymm", "op1:xm128"];
    encoding = "evex 5 6d rm pp=66 l256 mask zero broadcast32 tuple=half";
    requires = ["avx10.2"];
}

instruction "vcvttps2qqs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttps2qqs";
    builtin = false;
    operands = ["op0:zmm", "op1:ym256"];
    encoding = "evex 5 6d rm pp=66 l512 mask zero sae broadcast32 tuple=half";
    requires = ["avx10.2"];
}

instruction "vcvttps2udqs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttps2udqs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm128"];
    encoding = "evex 5 6c rm mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2udqs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttps2udqs";
    builtin = false;
    operands = ["op0:ymm", "op1:ym256"];
    encoding = "evex 5 6c rm l256 mask zero broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2udqs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttps2udqs";
    builtin = false;
    operands = ["op0:zmm", "op1:zm512"];
    encoding = "evex 5 6c rm l512 mask zero sae broadcast32 tuple=full";
    requires = ["avx10.2"];
}

instruction "vcvttps2uqqs.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttps2uqqs";
    builtin = false;
    operands = ["op0:xmm", "op1:xm64"];
    encoding = "evex 5 6c rm pp=66 mask zero broadcast32 tuple=half";
    requires = ["avx10.2"];
}

instruction "vcvttps2uqqs.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttps2uqqs";
    builtin = false;
    operands = ["op0:ymm", "op1:xm128"];
    encoding = "evex 5 6c rm pp=66 l256 mask zero broadcast32 tuple=half";
    requires = ["avx10.2"];
}

instruction "vcvttps2uqqs.evex.3" {
    architecture = "x86-64";
    mnemonic = "vcvttps2uqqs";
    builtin = false;
    operands = ["op0:zmm", "op1:ym256"];
    encoding = "evex 5 6c rm pp=66 l512 mask zero sae broadcast32 tuple=half";
    requires = ["avx10.2"];
}

instruction "vcvttsd2sis.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttsd2sis";
    builtin = false;
    operands = ["op0:gpr32", "op1:xm64"];
    encoding = "evex 5 6d rm pp=f2 sae element64 tuple=scalar size=32";
    requires = ["avx10.2"];
}

instruction "vcvttsd2sis.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttsd2sis";
    builtin = false;
    operands = ["op0:gpr64", "op1:xm64"];
    encoding = "evex 5 6d rm pp=f2 w sae element64 tuple=scalar long-mode size=64";
    requires = ["avx10.2"];
}

instruction "vcvttsd2usis.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttsd2usis";
    builtin = false;
    operands = ["op0:gpr32", "op1:xm64"];
    encoding = "evex 5 6c rm pp=f2 sae element64 tuple=scalar size=32";
    requires = ["avx10.2"];
}

instruction "vcvttsd2usis.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttsd2usis";
    builtin = false;
    operands = ["op0:gpr64", "op1:xm64"];
    encoding = "evex 5 6c rm pp=f2 w sae element64 tuple=scalar long-mode size=64";
    requires = ["avx10.2"];
}

instruction "vcvttss2sis.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttss2sis";
    builtin = false;
    operands = ["op0:gpr32", "op1:xm32"];
    encoding = "evex 5 6d rm pp=f3 sae element32 tuple=scalar size=32";
    requires = ["avx10.2"];
}

instruction "vcvttss2sis.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttss2sis";
    builtin = false;
    operands = ["op0:gpr64", "op1:xm32"];
    encoding = "evex 5 6d rm pp=f3 w sae element32 tuple=scalar long-mode size=64";
    requires = ["avx10.2"];
}

instruction "vcvttss2usis.evex.1" {
    architecture = "x86-64";
    mnemonic = "vcvttss2usis";
    builtin = false;
    operands = ["op0:gpr32", "op1:xm32"];
    encoding = "evex 5 6c rm pp=f3 sae element32 tuple=scalar size=32";
    requires = ["avx10.2"];
}

instruction "vcvttss2usis.evex.2" {
    architecture = "x86-64";
    mnemonic = "vcvttss2usis";
    builtin = false;
    operands = ["op0:gpr64", "op1:xm32"];
    encoding = "evex 5 6c rm pp=f3 w sae element32 tuple=scalar long-mode size=64";
    requires = ["avx10.2"];
}

instruction "vmovd.evex.1" {
    architecture = "x86-64";
    mnemonic = "vmovd";
    builtin = false;
    operands = ["op0:xmm", "op1:xm32"];
    encoding = "evex 0f 7e rm pp=f3 element32 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vmovw.evex.3" {
    architecture = "x86-64";
    mnemonic = "vmovw";
    builtin = false;
    operands = ["op0:xmm", "op1:xm16"];
    encoding = "evex 5 6e rm pp=f3 element16 tuple=scalar";
    requires = ["avx10.2"];
}

instruction "vmovd.evex.store" {
    architecture = "x86-64";
    mnemonic = "vmovd";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm"];
    encoding = "evex 0f d6 mr pp=66 reverse-only";
    requires = ["avx10.2"];
}

instruction "vmovw.evex.store" {
    architecture = "x86-64";
    mnemonic = "vmovw";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm"];
    encoding = "evex 5 7e mr pp=f3 reverse-only";
    requires = ["avx10.2"];
}

instruction "vmovsh.evex.store" {
    architecture = "x86-64";
    mnemonic = "vmovsh";
    builtin = false;
    operands = ["op0:xmm", "op1:xmm", "op2:xmm"];
    encoding = "evex 5 11 mvr pp=f3 mask zero reverse-only";
    requires = ["avx512fp16"];
}
