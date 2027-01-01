# AArch64 instructions: the A64 table that the assembler, the machine
# instruction built-ins ($::_name), cpu entries, and cc --print-costs
# share. Each entry is one form of an instruction; the forms of a mnemonic
# are tried in the order they appear, so a statement takes the first form
# whose operands it has and whose values fit, as GNU as and LLVM MC pick
# their aliases (mov tries movz, movn, then orr). Features name the
# extensions that a form needs; a form without features is in every A64
# CPU. Encodings follow binutils' aarch64-tbl.h and LLVM's AArch64 tables.
# No CPU states costs yet, so every form keeps latency and issue 1.

# Add and subtract: immediate, shifted register, and extended register.

instruction "add/x-immediate" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:xsp", "rn:xsp", "imm:uimm12_lsl12"];
    encoding = "1 0 0 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "add/w-immediate" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:wsp", "rn:wsp", "imm:uimm12_lsl12"];
    encoding = "0 0 0 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "add/x-negative" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:xsp", "rn:xsp", "imm:uimm12_lsl12_neg"];
    encoding = "1 1 0 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "add/w-negative" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:wsp", "rn:wsp", "imm:uimm12_lsl12_neg"];
    encoding = "0 1 0 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "add/x-shifted" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64=0"];
    encoding = "1 0 0 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/w-shifted" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32=0"];
    encoding = "0 0 0 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/x-extended-w" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:xsp", "rn:xsp", "rm:w", "extend:extend64_w"];
    encoding = "1 0 0 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/x-extended-x" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:xsp", "rn:xsp", "rm:x", "extend:extend64_x"];
    encoding = "1 0 0 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/x-sp" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:xsp", "rn:xsp", "rm:x"];
    encoding = "1 0 0 01011 00 1 rm:5 011 000 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/w-extended" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:wsp", "rn:wsp", "rm:w", "extend:extend32"];
    encoding = "0 0 0 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/w-sp" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:wsp", "rn:wsp", "rm:w"];
    encoding = "0 0 0 01011 00 1 rm:5 010 000 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "adds/x-immediate" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:x", "rn:xsp", "imm:uimm12_lsl12"];
    encoding = "1 0 1 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd", "nzcv"];
}

instruction "adds/w-immediate" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:w", "rn:wsp", "imm:uimm12_lsl12"];
    encoding = "0 0 1 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd", "nzcv"];
}

instruction "adds/x-negative" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:x", "rn:xsp", "imm:uimm12_lsl12_neg"];
    encoding = "1 1 1 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd", "nzcv"];
}

instruction "adds/w-negative" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:w", "rn:wsp", "imm:uimm12_lsl12_neg"];
    encoding = "0 1 1 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd", "nzcv"];
}

instruction "adds/x-shifted" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64=0"];
    encoding = "1 0 1 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "adds/w-shifted" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32=0"];
    encoding = "0 0 1 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "adds/x-extended-w" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:x", "rn:xsp", "rm:w", "extend:extend64_w"];
    encoding = "1 0 1 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "adds/x-extended-x" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:x", "rn:xsp", "rm:x", "extend:extend64_x"];
    encoding = "1 0 1 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "adds/x-sp" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:x", "rn:xsp", "rm:x"];
    encoding = "1 0 1 01011 00 1 rm:5 011 000 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "adds/w-extended" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:w", "rn:wsp", "rm:w", "extend:extend32"];
    encoding = "0 0 1 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "adds/w-sp" {
    architecture = "aarch64";
    mnemonic = "adds";
    operands = ["rd:w", "rn:wsp", "rm:w"];
    encoding = "0 0 1 01011 00 1 rm:5 010 000 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "sub/x-immediate" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:xsp", "rn:xsp", "imm:uimm12_lsl12"];
    encoding = "1 1 0 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sub/w-immediate" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:wsp", "rn:wsp", "imm:uimm12_lsl12"];
    encoding = "0 1 0 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sub/x-negative" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:xsp", "rn:xsp", "imm:uimm12_lsl12_neg"];
    encoding = "1 0 0 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sub/w-negative" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:wsp", "rn:wsp", "imm:uimm12_lsl12_neg"];
    encoding = "0 0 0 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sub/x-shifted" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64=0"];
    encoding = "1 1 0 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/w-shifted" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32=0"];
    encoding = "0 1 0 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/x-extended-w" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:xsp", "rn:xsp", "rm:w", "extend:extend64_w"];
    encoding = "1 1 0 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/x-extended-x" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:xsp", "rn:xsp", "rm:x", "extend:extend64_x"];
    encoding = "1 1 0 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/x-sp" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:xsp", "rn:xsp", "rm:x"];
    encoding = "1 1 0 01011 00 1 rm:5 011 000 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/w-extended" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:wsp", "rn:wsp", "rm:w", "extend:extend32"];
    encoding = "0 1 0 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/w-sp" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:wsp", "rn:wsp", "rm:w"];
    encoding = "0 1 0 01011 00 1 rm:5 010 000 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "subs/x-immediate" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:x", "rn:xsp", "imm:uimm12_lsl12"];
    encoding = "1 1 1 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd", "nzcv"];
}

instruction "subs/w-immediate" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:w", "rn:wsp", "imm:uimm12_lsl12"];
    encoding = "0 1 1 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd", "nzcv"];
}

instruction "subs/x-negative" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:x", "rn:xsp", "imm:uimm12_lsl12_neg"];
    encoding = "1 0 1 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd", "nzcv"];
}

instruction "subs/w-negative" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:w", "rn:wsp", "imm:uimm12_lsl12_neg"];
    encoding = "0 0 1 100010 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd", "nzcv"];
}

instruction "subs/x-shifted" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64=0"];
    encoding = "1 1 1 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "subs/w-shifted" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32=0"];
    encoding = "0 1 1 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "subs/x-extended-w" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:x", "rn:xsp", "rm:w", "extend:extend64_w"];
    encoding = "1 1 1 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "subs/x-extended-x" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:x", "rn:xsp", "rm:x", "extend:extend64_x"];
    encoding = "1 1 1 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "subs/x-sp" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:x", "rn:xsp", "rm:x"];
    encoding = "1 1 1 01011 00 1 rm:5 011 000 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "subs/w-extended" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:w", "rn:wsp", "rm:w", "extend:extend32"];
    encoding = "0 1 1 01011 00 1 rm:5 extend:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "subs/w-sp" {
    architecture = "aarch64";
    mnemonic = "subs";
    operands = ["rd:w", "rn:wsp", "rm:w"];
    encoding = "0 1 1 01011 00 1 rm:5 010 000 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "cmp/x-immediate" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:xsp", "imm:uimm12_lsl12"];
    encoding = "1 1 1 100010 imm:13 rn:5 11111";
    reads = ["rn"];
    writes = ["nzcv"];
}

instruction "cmp/x-negative" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:xsp", "imm:uimm12_lsl12_neg"];
    encoding = "1 0 1 100010 imm:13 rn:5 11111";
    reads = ["rn"];
    writes = ["nzcv"];
}

instruction "cmp/w-immediate" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:wsp", "imm:uimm12_lsl12"];
    encoding = "0 1 1 100010 imm:13 rn:5 11111";
    reads = ["rn"];
    writes = ["nzcv"];
}

instruction "cmp/w-negative" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:wsp", "imm:uimm12_lsl12_neg"];
    encoding = "0 0 1 100010 imm:13 rn:5 11111";
    reads = ["rn"];
    writes = ["nzcv"];
}

instruction "cmp/x-shifted" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:x", "rm:x", "shift:shift64=0"];
    encoding = "1 1 1 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmp/w-shifted" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:w", "rm:w", "shift:shift32=0"];
    encoding = "0 1 1 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmp/x-extended-w" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:xsp", "rm:w", "extend:extend64_w"];
    encoding = "1 1 1 01011 00 1 rm:5 extend:6 rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmp/x-extended-x" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:xsp", "rm:x", "extend:extend64_x"];
    encoding = "1 1 1 01011 00 1 rm:5 extend:6 rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmp/x-sp" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:xsp", "rm:x"];
    encoding = "1 1 1 01011 00 1 rm:5 011 000 rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmp/w-extended" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:wsp", "rm:w", "extend:extend32"];
    encoding = "0 1 1 01011 00 1 rm:5 extend:6 rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmp/w-sp" {
    architecture = "aarch64";
    mnemonic = "cmp";
    operands = ["rn:wsp", "rm:w"];
    encoding = "0 1 1 01011 00 1 rm:5 010 000 rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmn/x-immediate" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:xsp", "imm:uimm12_lsl12"];
    encoding = "1 0 1 100010 imm:13 rn:5 11111";
    reads = ["rn"];
    writes = ["nzcv"];
}

instruction "cmn/x-negative" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:xsp", "imm:uimm12_lsl12_neg"];
    encoding = "1 1 1 100010 imm:13 rn:5 11111";
    reads = ["rn"];
    writes = ["nzcv"];
}

instruction "cmn/w-immediate" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:wsp", "imm:uimm12_lsl12"];
    encoding = "0 0 1 100010 imm:13 rn:5 11111";
    reads = ["rn"];
    writes = ["nzcv"];
}

instruction "cmn/w-negative" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:wsp", "imm:uimm12_lsl12_neg"];
    encoding = "0 1 1 100010 imm:13 rn:5 11111";
    reads = ["rn"];
    writes = ["nzcv"];
}

instruction "cmn/x-shifted" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:x", "rm:x", "shift:shift64=0"];
    encoding = "1 0 1 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmn/w-shifted" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:w", "rm:w", "shift:shift32=0"];
    encoding = "0 0 1 01011 shift[7:6] 0 rm:5 shift[5:0] rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmn/x-extended-w" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:xsp", "rm:w", "extend:extend64_w"];
    encoding = "1 0 1 01011 00 1 rm:5 extend:6 rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmn/x-extended-x" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:xsp", "rm:x", "extend:extend64_x"];
    encoding = "1 0 1 01011 00 1 rm:5 extend:6 rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmn/x-sp" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:xsp", "rm:x"];
    encoding = "1 0 1 01011 00 1 rm:5 011 000 rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmn/w-extended" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:wsp", "rm:w", "extend:extend32"];
    encoding = "0 0 1 01011 00 1 rm:5 extend:6 rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "cmn/w-sp" {
    architecture = "aarch64";
    mnemonic = "cmn";
    operands = ["rn:wsp", "rm:w"];
    encoding = "0 0 1 01011 00 1 rm:5 010 000 rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "neg/x" {
    architecture = "aarch64";
    mnemonic = "neg";
    operands = ["rd:x", "rm:x", "shift:shift64=0"];
    encoding = "1 1 0 01011 shift[7:6] 0 rm:5 shift[5:0] 11111 rd:5";
    reads = ["rm"];
    writes = ["rd"];
}

instruction "neg/w" {
    architecture = "aarch64";
    mnemonic = "neg";
    operands = ["rd:w", "rm:w", "shift:shift32=0"];
    encoding = "0 1 0 01011 shift[7:6] 0 rm:5 shift[5:0] 11111 rd:5";
    reads = ["rm"];
    writes = ["rd"];
}

instruction "negs/x" {
    architecture = "aarch64";
    mnemonic = "negs";
    operands = ["rd:x", "rm:x", "shift:shift64=0"];
    encoding = "1 1 1 01011 shift[7:6] 0 rm:5 shift[5:0] 11111 rd:5";
    reads = ["rm"];
    writes = ["rd", "nzcv"];
}

instruction "negs/w" {
    architecture = "aarch64";
    mnemonic = "negs";
    operands = ["rd:w", "rm:w", "shift:shift32=0"];
    encoding = "0 1 1 01011 shift[7:6] 0 rm:5 shift[5:0] 11111 rd:5";
    reads = ["rm"];
    writes = ["rd", "nzcv"];
}

# Add and subtract with carry.

instruction "adc/x" {
    architecture = "aarch64";
    mnemonic = "adc";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 0 0 11010000 rm:5 000000 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "adc/w" {
    architecture = "aarch64";
    mnemonic = "adc";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010000 rm:5 000000 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "adcs/x" {
    architecture = "aarch64";
    mnemonic = "adcs";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 0 1 11010000 rm:5 000000 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd", "nzcv"];
}

instruction "adcs/w" {
    architecture = "aarch64";
    mnemonic = "adcs";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 1 11010000 rm:5 000000 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd", "nzcv"];
}

instruction "sbc/x" {
    architecture = "aarch64";
    mnemonic = "sbc";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 1 0 11010000 rm:5 000000 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "sbc/w" {
    architecture = "aarch64";
    mnemonic = "sbc";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 1 0 11010000 rm:5 000000 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "sbcs/x" {
    architecture = "aarch64";
    mnemonic = "sbcs";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 1 1 11010000 rm:5 000000 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd", "nzcv"];
}

instruction "sbcs/w" {
    architecture = "aarch64";
    mnemonic = "sbcs";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 1 1 11010000 rm:5 000000 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd", "nzcv"];
}

instruction "ngc/x" {
    architecture = "aarch64";
    mnemonic = "ngc";
    operands = ["rd:x", "rm:x"];
    encoding = "1 1 0 11010000 rm:5 000000 11111 rd:5";
    reads = ["rm", "nzcv"];
    writes = ["rd"];
}

instruction "ngc/w" {
    architecture = "aarch64";
    mnemonic = "ngc";
    operands = ["rd:w", "rm:w"];
    encoding = "0 1 0 11010000 rm:5 000000 11111 rd:5";
    reads = ["rm", "nzcv"];
    writes = ["rd"];
}

instruction "ngcs/x" {
    architecture = "aarch64";
    mnemonic = "ngcs";
    operands = ["rd:x", "rm:x"];
    encoding = "1 1 1 11010000 rm:5 000000 11111 rd:5";
    reads = ["rm", "nzcv"];
    writes = ["rd", "nzcv"];
}

instruction "ngcs/w" {
    architecture = "aarch64";
    mnemonic = "ngcs";
    operands = ["rd:w", "rm:w"];
    encoding = "0 1 1 11010000 rm:5 000000 11111 rd:5";
    reads = ["rm", "nzcv"];
    writes = ["rd", "nzcv"];
}

# Logical: immediate and shifted register.

instruction "and/x-immediate" {
    architecture = "aarch64";
    mnemonic = "and";
    operands = ["rd:xsp", "rn:x", "imm:bitmask64"];
    encoding = "1 00 100100 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "and/w-immediate" {
    architecture = "aarch64";
    mnemonic = "and";
    operands = ["rd:wsp", "rn:w", "imm:bitmask32"];
    encoding = "0 00 100100 0 imm:12 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "orr/x-immediate" {
    architecture = "aarch64";
    mnemonic = "orr";
    operands = ["rd:xsp", "rn:x", "imm:bitmask64"];
    encoding = "1 01 100100 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "orr/w-immediate" {
    architecture = "aarch64";
    mnemonic = "orr";
    operands = ["rd:wsp", "rn:w", "imm:bitmask32"];
    encoding = "0 01 100100 0 imm:12 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "eor/x-immediate" {
    architecture = "aarch64";
    mnemonic = "eor";
    operands = ["rd:xsp", "rn:x", "imm:bitmask64"];
    encoding = "1 10 100100 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "eor/w-immediate" {
    architecture = "aarch64";
    mnemonic = "eor";
    operands = ["rd:wsp", "rn:w", "imm:bitmask32"];
    encoding = "0 10 100100 0 imm:12 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ands/x-immediate" {
    architecture = "aarch64";
    mnemonic = "ands";
    operands = ["rd:x", "rn:x", "imm:bitmask64"];
    encoding = "1 11 100100 imm:13 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd", "nzcv"];
}

instruction "ands/w-immediate" {
    architecture = "aarch64";
    mnemonic = "ands";
    operands = ["rd:w", "rn:w", "imm:bitmask32"];
    encoding = "0 11 100100 0 imm:12 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd", "nzcv"];
}

instruction "and/x-shifted" {
    architecture = "aarch64";
    mnemonic = "and";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64_ror=0"];
    encoding = "1 00 01010 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "and/w-shifted" {
    architecture = "aarch64";
    mnemonic = "and";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32_ror=0"];
    encoding = "0 00 01010 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "bic/x-shifted" {
    architecture = "aarch64";
    mnemonic = "bic";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64_ror=0"];
    encoding = "1 00 01010 shift[7:6] 1 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "bic/w-shifted" {
    architecture = "aarch64";
    mnemonic = "bic";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32_ror=0"];
    encoding = "0 00 01010 shift[7:6] 1 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "orr/x-shifted" {
    architecture = "aarch64";
    mnemonic = "orr";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64_ror=0"];
    encoding = "1 01 01010 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "orr/w-shifted" {
    architecture = "aarch64";
    mnemonic = "orr";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32_ror=0"];
    encoding = "0 01 01010 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "orn/x-shifted" {
    architecture = "aarch64";
    mnemonic = "orn";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64_ror=0"];
    encoding = "1 01 01010 shift[7:6] 1 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "orn/w-shifted" {
    architecture = "aarch64";
    mnemonic = "orn";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32_ror=0"];
    encoding = "0 01 01010 shift[7:6] 1 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "eor/x-shifted" {
    architecture = "aarch64";
    mnemonic = "eor";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64_ror=0"];
    encoding = "1 10 01010 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "eor/w-shifted" {
    architecture = "aarch64";
    mnemonic = "eor";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32_ror=0"];
    encoding = "0 10 01010 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "eon/x-shifted" {
    architecture = "aarch64";
    mnemonic = "eon";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64_ror=0"];
    encoding = "1 10 01010 shift[7:6] 1 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "eon/w-shifted" {
    architecture = "aarch64";
    mnemonic = "eon";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32_ror=0"];
    encoding = "0 10 01010 shift[7:6] 1 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "ands/x-shifted" {
    architecture = "aarch64";
    mnemonic = "ands";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64_ror=0"];
    encoding = "1 11 01010 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "ands/w-shifted" {
    architecture = "aarch64";
    mnemonic = "ands";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32_ror=0"];
    encoding = "0 11 01010 shift[7:6] 0 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "bics/x-shifted" {
    architecture = "aarch64";
    mnemonic = "bics";
    operands = ["rd:x", "rn:x", "rm:x", "shift:shift64_ror=0"];
    encoding = "1 11 01010 shift[7:6] 1 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "bics/w-shifted" {
    architecture = "aarch64";
    mnemonic = "bics";
    operands = ["rd:w", "rn:w", "rm:w", "shift:shift32_ror=0"];
    encoding = "0 11 01010 shift[7:6] 1 rm:5 shift[5:0] rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd", "nzcv"];
}

instruction "tst/x-immediate" {
    architecture = "aarch64";
    mnemonic = "tst";
    operands = ["rn:x", "imm:bitmask64"];
    encoding = "1 11 100100 imm:13 rn:5 11111";
    reads = ["rn"];
    writes = ["nzcv"];
}

instruction "tst/w-immediate" {
    architecture = "aarch64";
    mnemonic = "tst";
    operands = ["rn:w", "imm:bitmask32"];
    encoding = "0 11 100100 0 imm:12 rn:5 11111";
    reads = ["rn"];
    writes = ["nzcv"];
}

instruction "tst/x-shifted" {
    architecture = "aarch64";
    mnemonic = "tst";
    operands = ["rn:x", "rm:x", "shift:shift64_ror=0"];
    encoding = "1 11 01010 shift[7:6] 0 rm:5 shift[5:0] rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "tst/w-shifted" {
    architecture = "aarch64";
    mnemonic = "tst";
    operands = ["rn:w", "rm:w", "shift:shift32_ror=0"];
    encoding = "0 11 01010 shift[7:6] 0 rm:5 shift[5:0] rn:5 11111";
    reads = ["rn", "rm"];
    writes = ["nzcv"];
}

instruction "mvn/x" {
    architecture = "aarch64";
    mnemonic = "mvn";
    operands = ["rd:x", "rm:x", "shift:shift64_ror=0"];
    encoding = "1 01 01010 shift[7:6] 1 rm:5 shift[5:0] 11111 rd:5";
    reads = ["rm"];
    writes = ["rd"];
}

instruction "mvn/w" {
    architecture = "aarch64";
    mnemonic = "mvn";
    operands = ["rd:w", "rm:w", "shift:shift32_ror=0"];
    encoding = "0 01 01010 shift[7:6] 1 rm:5 shift[5:0] 11111 rd:5";
    reads = ["rm"];
    writes = ["rd"];
}

# Moves: move wide, and the mov aliases (orr, add #0, movz, movn, orr #imm).

instruction "movn/x" {
    architecture = "aarch64";
    mnemonic = "movn";
    operands = ["rd:x", "imm:movw64"];
    encoding = "1 00 100101 imm:18 rd:5";
    writes = ["rd"];
}

instruction "movn/w" {
    architecture = "aarch64";
    mnemonic = "movn";
    operands = ["rd:w", "imm:movw32"];
    encoding = "0 00 100101 0 imm:17 rd:5";
    writes = ["rd"];
}

instruction "movz/x" {
    architecture = "aarch64";
    mnemonic = "movz";
    operands = ["rd:x", "imm:movw64"];
    encoding = "1 10 100101 imm:18 rd:5";
    writes = ["rd"];
}

instruction "movz/w" {
    architecture = "aarch64";
    mnemonic = "movz";
    operands = ["rd:w", "imm:movw32"];
    encoding = "0 10 100101 0 imm:17 rd:5";
    writes = ["rd"];
}

instruction "movk/x" {
    architecture = "aarch64";
    mnemonic = "movk";
    operands = ["rd:x", "imm:movw64"];
    encoding = "1 11 100101 imm:18 rd:5";
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "movk/w" {
    architecture = "aarch64";
    mnemonic = "movk";
    operands = ["rd:w", "imm:movw32"];
    encoding = "0 11 100101 0 imm:17 rd:5";
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "mov/x" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:x", "rm:x"];
    encoding = "1 01 01010 00 0 rm:5 000000 11111 rd:5";
    reads = ["rm"];
    writes = ["rd"];
}

instruction "mov/w" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:w", "rm:w"];
    encoding = "0 01 01010 00 0 rm:5 000000 11111 rd:5";
    reads = ["rm"];
    writes = ["rd"];
}

instruction "mov/x-sp" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:xsp", "rn:xsp"];
    encoding = "1 0 0 100010 0 000000000000 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "mov/w-sp" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:wsp", "rn:wsp"];
    encoding = "0 0 0 100010 0 000000000000 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "mov/x-wide" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:x", "imm:wide64"];
    encoding = "1 10 100101 imm:18 rd:5";
    writes = ["rd"];
}

instruction "mov/x-inverted" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:x", "imm:wide64_inverted"];
    encoding = "1 00 100101 imm:18 rd:5";
    writes = ["rd"];
}

instruction "mov/x-bitmask" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:xsp", "imm:bitmask64"];
    encoding = "1 01 100100 imm:13 11111 rd:5";
    writes = ["rd"];
}

instruction "mov/w-wide" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:w", "imm:wide32"];
    encoding = "0 10 100101 0 imm:17 rd:5";
    writes = ["rd"];
}

instruction "mov/w-inverted" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:w", "imm:wide32_inverted"];
    encoding = "0 00 100101 0 imm:17 rd:5";
    writes = ["rd"];
}

instruction "mov/w-bitmask" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:wsp", "imm:bitmask32"];
    encoding = "0 01 100100 0 imm:12 11111 rd:5";
    writes = ["rd"];
}

# Bit-field moves, extracts, and their aliases.

instruction "sbfm/x" {
    architecture = "aarch64";
    mnemonic = "sbfm";
    operands = ["rd:x", "rn:x", "immr:0..63", "imms:0..63"];
    encoding = "1 00 100110 1 immr:6 imms:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sbfm/w" {
    architecture = "aarch64";
    mnemonic = "sbfm";
    operands = ["rd:w", "rn:w", "immr:0..31", "imms:0..31"];
    encoding = "0 00 100110 0 0 immr:5 0 imms:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "bfm/x" {
    architecture = "aarch64";
    mnemonic = "bfm";
    operands = ["rd:x", "rn:x", "immr:0..63", "imms:0..63"];
    encoding = "1 01 100110 1 immr:6 imms:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "bfm/w" {
    architecture = "aarch64";
    mnemonic = "bfm";
    operands = ["rd:w", "rn:w", "immr:0..31", "imms:0..31"];
    encoding = "0 01 100110 0 0 immr:5 0 imms:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "ubfm/x" {
    architecture = "aarch64";
    mnemonic = "ubfm";
    operands = ["rd:x", "rn:x", "immr:0..63", "imms:0..63"];
    encoding = "1 10 100110 1 immr:6 imms:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ubfm/w" {
    architecture = "aarch64";
    mnemonic = "ubfm";
    operands = ["rd:w", "rn:w", "immr:0..31", "imms:0..31"];
    encoding = "0 10 100110 0 0 immr:5 0 imms:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "asr/x-immediate" {
    architecture = "aarch64";
    mnemonic = "asr";
    operands = ["rd:x", "rn:x", "shift:0..63"];
    encoding = "1 00 100110 1 shift:6 111111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "lsr/x-immediate" {
    architecture = "aarch64";
    mnemonic = "lsr";
    operands = ["rd:x", "rn:x", "shift:0..63"];
    encoding = "1 10 100110 1 shift:6 111111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "lsl/x-immediate" {
    architecture = "aarch64";
    mnemonic = "lsl";
    operands = ["rd:x", "rn:x", "shift:0..63"];
    encoding = "1 10 100110 1 -shift:6 63-shift:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ror/x-immediate" {
    architecture = "aarch64";
    mnemonic = "ror";
    operands = ["rd:x", "rn:x", "shift:0..63"];
    encoding = "1 00 100111 1 0 rn:5 shift:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "extr/x" {
    architecture = "aarch64";
    mnemonic = "extr";
    operands = ["rd:x", "rn:x", "rm:x", "lsb:0..63"];
    encoding = "1 00 100111 1 0 rm:5 lsb:6 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sbfx/x" {
    architecture = "aarch64";
    mnemonic = "sbfx";
    operands = ["rd:x", "rn:x", "lsb:0..63", "width:1..64"];
    encoding = "1 00 100110 1 lsb:6 lsb+width-1:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    constraints = ["lsb+width <= 64"];
}

instruction "ubfx/x" {
    architecture = "aarch64";
    mnemonic = "ubfx";
    operands = ["rd:x", "rn:x", "lsb:0..63", "width:1..64"];
    encoding = "1 10 100110 1 lsb:6 lsb+width-1:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    constraints = ["lsb+width <= 64"];
}

instruction "bfxil/x" {
    architecture = "aarch64";
    mnemonic = "bfxil";
    operands = ["rd:x", "rn:x", "lsb:0..63", "width:1..64"];
    encoding = "1 01 100110 1 lsb:6 lsb+width-1:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
    constraints = ["lsb+width <= 64"];
}

instruction "sbfiz/x" {
    architecture = "aarch64";
    mnemonic = "sbfiz";
    operands = ["rd:x", "rn:x", "lsb:0..63", "width:1..64"];
    encoding = "1 00 100110 1 -lsb:6 width-1:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    constraints = ["lsb+width <= 64"];
}

instruction "ubfiz/x" {
    architecture = "aarch64";
    mnemonic = "ubfiz";
    operands = ["rd:x", "rn:x", "lsb:0..63", "width:1..64"];
    encoding = "1 10 100110 1 -lsb:6 width-1:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    constraints = ["lsb+width <= 64"];
}

instruction "bfi/x" {
    architecture = "aarch64";
    mnemonic = "bfi";
    operands = ["rd:x", "rn:x", "lsb:0..63", "width:1..64"];
    encoding = "1 01 100110 1 -lsb:6 width-1:6 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
    constraints = ["lsb+width <= 64"];
}

instruction "bfc/x" {
    architecture = "aarch64";
    mnemonic = "bfc";
    operands = ["rd:x", "lsb:0..63", "width:1..64"];
    encoding = "1 01 100110 1 -lsb:6 width-1:6 11111 rd:5";
    writes = ["rd"];
    keeps = ["rd"];
    constraints = ["lsb+width <= 64"];
}

instruction "asr/w-immediate" {
    architecture = "aarch64";
    mnemonic = "asr";
    operands = ["rd:w", "rn:w", "shift:0..31"];
    encoding = "0 00 100110 0 0 shift:5 0 11111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "lsr/w-immediate" {
    architecture = "aarch64";
    mnemonic = "lsr";
    operands = ["rd:w", "rn:w", "shift:0..31"];
    encoding = "0 10 100110 0 0 shift:5 0 11111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "lsl/w-immediate" {
    architecture = "aarch64";
    mnemonic = "lsl";
    operands = ["rd:w", "rn:w", "shift:0..31"];
    encoding = "0 10 100110 0 0 -shift:5 0 31-shift:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ror/w-immediate" {
    architecture = "aarch64";
    mnemonic = "ror";
    operands = ["rd:w", "rn:w", "shift:0..31"];
    encoding = "0 00 100111 0 0 rn:5 0 shift:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "extr/w" {
    architecture = "aarch64";
    mnemonic = "extr";
    operands = ["rd:w", "rn:w", "rm:w", "lsb:0..31"];
    encoding = "0 00 100111 0 0 rm:5 0 lsb:5 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sbfx/w" {
    architecture = "aarch64";
    mnemonic = "sbfx";
    operands = ["rd:w", "rn:w", "lsb:0..31", "width:1..32"];
    encoding = "0 00 100110 0 0 lsb:5 0 lsb+width-1:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    constraints = ["lsb+width <= 32"];
}

instruction "ubfx/w" {
    architecture = "aarch64";
    mnemonic = "ubfx";
    operands = ["rd:w", "rn:w", "lsb:0..31", "width:1..32"];
    encoding = "0 10 100110 0 0 lsb:5 0 lsb+width-1:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    constraints = ["lsb+width <= 32"];
}

instruction "bfxil/w" {
    architecture = "aarch64";
    mnemonic = "bfxil";
    operands = ["rd:w", "rn:w", "lsb:0..31", "width:1..32"];
    encoding = "0 01 100110 0 0 lsb:5 0 lsb+width-1:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
    constraints = ["lsb+width <= 32"];
}

instruction "sbfiz/w" {
    architecture = "aarch64";
    mnemonic = "sbfiz";
    operands = ["rd:w", "rn:w", "lsb:0..31", "width:1..32"];
    encoding = "0 00 100110 0 0 -lsb:5 0 width-1:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    constraints = ["lsb+width <= 32"];
}

instruction "ubfiz/w" {
    architecture = "aarch64";
    mnemonic = "ubfiz";
    operands = ["rd:w", "rn:w", "lsb:0..31", "width:1..32"];
    encoding = "0 10 100110 0 0 -lsb:5 0 width-1:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    constraints = ["lsb+width <= 32"];
}

instruction "bfi/w" {
    architecture = "aarch64";
    mnemonic = "bfi";
    operands = ["rd:w", "rn:w", "lsb:0..31", "width:1..32"];
    encoding = "0 01 100110 0 0 -lsb:5 0 width-1:5 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
    constraints = ["lsb+width <= 32"];
}

instruction "bfc/w" {
    architecture = "aarch64";
    mnemonic = "bfc";
    operands = ["rd:w", "lsb:0..31", "width:1..32"];
    encoding = "0 01 100110 0 0 -lsb:5 0 width-1:5 11111 rd:5";
    writes = ["rd"];
    keeps = ["rd"];
    constraints = ["lsb+width <= 32"];
}

instruction "sxtb/w" {
    architecture = "aarch64";
    mnemonic = "sxtb";
    operands = ["rd:w", "rn:w"];
    encoding = "0 00 100110 0 000000 000111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sxtb/x" {
    architecture = "aarch64";
    mnemonic = "sxtb";
    operands = ["rd:x", "rn:w"];
    encoding = "1 00 100110 1 000000 000111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sxth/w" {
    architecture = "aarch64";
    mnemonic = "sxth";
    operands = ["rd:w", "rn:w"];
    encoding = "0 00 100110 0 000000 001111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sxth/x" {
    architecture = "aarch64";
    mnemonic = "sxth";
    operands = ["rd:x", "rn:w"];
    encoding = "1 00 100110 1 000000 001111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uxtb/w" {
    architecture = "aarch64";
    mnemonic = "uxtb";
    operands = ["rd:w", "rn:w"];
    encoding = "0 10 100110 0 000000 000111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uxtb/x" {
    architecture = "aarch64";
    mnemonic = "uxtb";
    operands = ["rd:x", "rn:w"];
    encoding = "0 10 100110 0 000000 000111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uxth/w" {
    architecture = "aarch64";
    mnemonic = "uxth";
    operands = ["rd:w", "rn:w"];
    encoding = "0 10 100110 0 000000 001111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uxth/x" {
    architecture = "aarch64";
    mnemonic = "uxth";
    operands = ["rd:x", "rn:w"];
    encoding = "0 10 100110 0 000000 001111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sxtw" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:w"];
    encoding = "1 00 100110 1 000000 011111 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

# Multiply, divide, variable shifts, and one-source operations.

instruction "madd/x" {
    architecture = "aarch64";
    mnemonic = "madd";
    operands = ["rd:x", "rn:x", "rm:x", "ra:x"];
    encoding = "1 00 11011 000 rm:5 0 ra:5 rn:5 rd:5";
    reads = ["rn", "rm", "ra"];
    writes = ["rd"];
}

instruction "madd/w" {
    architecture = "aarch64";
    mnemonic = "madd";
    operands = ["rd:w", "rn:w", "rm:w", "ra:w"];
    encoding = "0 00 11011 000 rm:5 0 ra:5 rn:5 rd:5";
    reads = ["rn", "rm", "ra"];
    writes = ["rd"];
}

instruction "msub/x" {
    architecture = "aarch64";
    mnemonic = "msub";
    operands = ["rd:x", "rn:x", "rm:x", "ra:x"];
    encoding = "1 00 11011 000 rm:5 1 ra:5 rn:5 rd:5";
    reads = ["rn", "rm", "ra"];
    writes = ["rd"];
}

instruction "msub/w" {
    architecture = "aarch64";
    mnemonic = "msub";
    operands = ["rd:w", "rn:w", "rm:w", "ra:w"];
    encoding = "0 00 11011 000 rm:5 1 ra:5 rn:5 rd:5";
    reads = ["rn", "rm", "ra"];
    writes = ["rd"];
}

instruction "mul/x" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 00 11011 000 rm:5 0 11111 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mul/w" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 00 11011 000 rm:5 0 11111 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mneg/x" {
    architecture = "aarch64";
    mnemonic = "mneg";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 00 11011 000 rm:5 1 11111 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mneg/w" {
    architecture = "aarch64";
    mnemonic = "mneg";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 00 11011 000 rm:5 1 11111 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smaddl" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:w", "rm:w", "ra:x"];
    encoding = "1 00 11011 001 rm:5 0 ra:5 rn:5 rd:5";
    reads = ["rn", "rm", "ra"];
    writes = ["rd"];
}

instruction "smsubl" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:w", "rm:w", "ra:x"];
    encoding = "1 00 11011 001 rm:5 1 ra:5 rn:5 rd:5";
    reads = ["rn", "rm", "ra"];
    writes = ["rd"];
}

instruction "umaddl" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:w", "rm:w", "ra:x"];
    encoding = "1 00 11011 101 rm:5 0 ra:5 rn:5 rd:5";
    reads = ["rn", "rm", "ra"];
    writes = ["rd"];
}

instruction "umsubl" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:w", "rm:w", "ra:x"];
    encoding = "1 00 11011 101 rm:5 1 ra:5 rn:5 rd:5";
    reads = ["rn", "rm", "ra"];
    writes = ["rd"];
}

instruction "smull" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:w", "rm:w"];
    encoding = "1 00 11011 001 rm:5 0 11111 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smnegl" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:w", "rm:w"];
    encoding = "1 00 11011 001 rm:5 1 11111 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umull" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:w", "rm:w"];
    encoding = "1 00 11011 101 rm:5 0 11111 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umnegl" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:w", "rm:w"];
    encoding = "1 00 11011 101 rm:5 1 11111 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smulh" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 00 11011 010 rm:5 0 11111 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umulh" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 00 11011 110 rm:5 0 11111 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "udiv/x" {
    architecture = "aarch64";
    mnemonic = "udiv";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 0 0 11010110 rm:5 000010 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "udiv/w" {
    architecture = "aarch64";
    mnemonic = "udiv";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 000010 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sdiv/x" {
    architecture = "aarch64";
    mnemonic = "sdiv";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 0 0 11010110 rm:5 000011 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sdiv/w" {
    architecture = "aarch64";
    mnemonic = "sdiv";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 000011 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "lslv/x" {
    architecture = "aarch64";
    mnemonic = "lslv";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 0 0 11010110 rm:5 001000 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "lslv/w" {
    architecture = "aarch64";
    mnemonic = "lslv";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 001000 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "lsrv/x" {
    architecture = "aarch64";
    mnemonic = "lsrv";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 0 0 11010110 rm:5 001001 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "lsrv/w" {
    architecture = "aarch64";
    mnemonic = "lsrv";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 001001 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "asrv/x" {
    architecture = "aarch64";
    mnemonic = "asrv";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 0 0 11010110 rm:5 001010 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "asrv/w" {
    architecture = "aarch64";
    mnemonic = "asrv";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 001010 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "rorv/x" {
    architecture = "aarch64";
    mnemonic = "rorv";
    operands = ["rd:x", "rn:x", "rm:x"];
    encoding = "1 0 0 11010110 rm:5 001011 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "rorv/w" {
    architecture = "aarch64";
    mnemonic = "rorv";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 001011 rn:5 rd:5";
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "lsl/x-register" {
    architecture = "aarch64";
    mnemonic = "lsl";
    alias = "lslv/x";
}

instruction "lsl/w-register" {
    architecture = "aarch64";
    mnemonic = "lsl";
    alias = "lslv/w";
}

instruction "lsr/x-register" {
    architecture = "aarch64";
    mnemonic = "lsr";
    alias = "lsrv/x";
}

instruction "lsr/w-register" {
    architecture = "aarch64";
    mnemonic = "lsr";
    alias = "lsrv/w";
}

instruction "asr/x-register" {
    architecture = "aarch64";
    mnemonic = "asr";
    alias = "asrv/x";
}

instruction "asr/w-register" {
    architecture = "aarch64";
    mnemonic = "asr";
    alias = "asrv/w";
}

instruction "ror/x-register" {
    architecture = "aarch64";
    mnemonic = "ror";
    alias = "rorv/x";
}

instruction "ror/w-register" {
    architecture = "aarch64";
    mnemonic = "ror";
    alias = "rorv/w";
}

instruction "rbit/x" {
    architecture = "aarch64";
    mnemonic = "rbit";
    operands = ["rd:x", "rn:x"];
    encoding = "1 1 0 11010110 00000 000000 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rbit/w" {
    architecture = "aarch64";
    mnemonic = "rbit";
    operands = ["rd:w", "rn:w"];
    encoding = "0 1 0 11010110 00000 000000 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cnt/v8b" {
    architecture = "aarch64";
    mnemonic = "cnt";
    operands = ["rd:v8b", "rn:v8b"];
    encoding = "00001110 00100000 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cnt/v16b" {
    architecture = "aarch64";
    mnemonic = "cnt";
    operands = ["rd:v16b", "rn:v16b"];
    encoding = "01001110 00100000 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rbit/v8b" {
    architecture = "aarch64";
    mnemonic = "rbit";
    operands = ["rd:v8b", "rn:v8b"];
    encoding = "00101110 01100000 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rbit/v16b" {
    architecture = "aarch64";
    mnemonic = "rbit";
    operands = ["rd:v16b", "rn:v16b"];
    encoding = "01101110 01100000 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "clz/v8b" {
    architecture = "aarch64";
    mnemonic = "clz";
    operands = ["rd:v8b", "rn:v8b"];
    encoding = "00101110 00100000 010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "clz/v16b" {
    architecture = "aarch64";
    mnemonic = "clz";
    operands = ["rd:v16b", "rn:v16b"];
    encoding = "01101110 00100000 010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "clz/v4h" {
    architecture = "aarch64";
    mnemonic = "clz";
    operands = ["rd:v4h", "rn:v4h"];
    encoding = "00101110 01100000 010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "clz/v8h" {
    architecture = "aarch64";
    mnemonic = "clz";
    operands = ["rd:v8h", "rn:v8h"];
    encoding = "01101110 01100000 010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "clz/v2s" {
    architecture = "aarch64";
    mnemonic = "clz";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "00101110 10100000 010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "clz/v4s" {
    architecture = "aarch64";
    mnemonic = "clz";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "01101110 10100000 010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev32/v8b" {
    architecture = "aarch64";
    mnemonic = "rev32";
    operands = ["rd:v8b", "rn:v8b"];
    encoding = "00101110 00100000 000010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev32/v16b" {
    architecture = "aarch64";
    mnemonic = "rev32";
    operands = ["rd:v16b", "rn:v16b"];
    encoding = "01101110 00100000 000010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev32/v4h" {
    architecture = "aarch64";
    mnemonic = "rev32";
    operands = ["rd:v4h", "rn:v4h"];
    encoding = "00101110 01100000 000010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev32/v8h" {
    architecture = "aarch64";
    mnemonic = "rev32";
    operands = ["rd:v8h", "rn:v8h"];
    encoding = "01101110 01100000 000010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev16/x" {
    architecture = "aarch64";
    mnemonic = "rev16";
    operands = ["rd:x", "rn:x"];
    encoding = "1 1 0 11010110 00000 000001 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev16/w" {
    architecture = "aarch64";
    mnemonic = "rev16";
    operands = ["rd:w", "rn:w"];
    encoding = "0 1 0 11010110 00000 000001 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev16/v8b" {
    architecture = "aarch64";
    mnemonic = "rev16";
    operands = ["rd:v8b", "rn:v8b"];
    encoding = "00001110 00100000 000110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev16/v16b" {
    architecture = "aarch64";
    mnemonic = "rev16";
    operands = ["rd:v16b", "rn:v16b"];
    encoding = "01001110 00100000 000110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev32/x" {
    architecture = "aarch64";
    mnemonic = "rev32";
    operands = ["rd:x", "rn:x"];
    encoding = "1 1 0 11010110 00000 000010 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "clz/x" {
    architecture = "aarch64";
    mnemonic = "clz";
    operands = ["rd:x", "rn:x"];
    encoding = "1 1 0 11010110 00000 000100 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "clz/w" {
    architecture = "aarch64";
    mnemonic = "clz";
    operands = ["rd:w", "rn:w"];
    encoding = "0 1 0 11010110 00000 000100 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cls/x" {
    architecture = "aarch64";
    mnemonic = "cls";
    operands = ["rd:x", "rn:x"];
    encoding = "1 1 0 11010110 00000 000101 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cls/w" {
    architecture = "aarch64";
    mnemonic = "cls";
    operands = ["rd:w", "rn:w"];
    encoding = "0 1 0 11010110 00000 000101 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev/x" {
    architecture = "aarch64";
    mnemonic = "rev";
    operands = ["rd:x", "rn:x"];
    encoding = "1 1 0 11010110 00000 000011 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev/w" {
    architecture = "aarch64";
    mnemonic = "rev";
    operands = ["rd:w", "rn:w"];
    encoding = "0 1 0 11010110 00000 000010 rn:5 rd:5";
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev64/v8b" {
    architecture = "aarch64";
    mnemonic = "rev64";
    operands = ["rd:v8b", "rn:v8b"];
    encoding = "00001110 00100000 000010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev64/v16b" {
    architecture = "aarch64";
    mnemonic = "rev64";
    operands = ["rd:v16b", "rn:v16b"];
    encoding = "01001110 00100000 000010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev64/v4h" {
    architecture = "aarch64";
    mnemonic = "rev64";
    operands = ["rd:v4h", "rn:v4h"];
    encoding = "00001110 01100000 000010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev64/v8h" {
    architecture = "aarch64";
    mnemonic = "rev64";
    operands = ["rd:v8h", "rn:v8h"];
    encoding = "01001110 01100000 000010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev64/v2s" {
    architecture = "aarch64";
    mnemonic = "rev64";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "00001110 10100000 000010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev64/v4s" {
    architecture = "aarch64";
    mnemonic = "rev64";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "01001110 10100000 000010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rev64" {
    architecture = "aarch64";
    alias = "rev/x";
}

# CRC-32 checksums.

instruction "crc32b" {
    architecture = "aarch64";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 010 0 00 rn:5 rd:5";
    features = ["crc"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "crc32h" {
    architecture = "aarch64";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 010 0 01 rn:5 rd:5";
    features = ["crc"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "crc32w" {
    architecture = "aarch64";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 010 0 10 rn:5 rd:5";
    features = ["crc"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "crc32x" {
    architecture = "aarch64";
    operands = ["rd:w", "rn:w", "rm:x"];
    encoding = "1 0 0 11010110 rm:5 010 0 11 rn:5 rd:5";
    features = ["crc"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "crc32cb" {
    architecture = "aarch64";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 010 1 00 rn:5 rd:5";
    features = ["crc"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "crc32ch" {
    architecture = "aarch64";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 010 1 01 rn:5 rd:5";
    features = ["crc"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "crc32cw" {
    architecture = "aarch64";
    operands = ["rd:w", "rn:w", "rm:w"];
    encoding = "0 0 0 11010110 rm:5 010 1 10 rn:5 rd:5";
    features = ["crc"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "crc32cx" {
    architecture = "aarch64";
    operands = ["rd:w", "rn:w", "rm:x"];
    encoding = "1 0 0 11010110 rm:5 010 1 11 rn:5 rd:5";
    features = ["crc"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

# Conditional select and compare.

instruction "csel/x" {
    architecture = "aarch64";
    mnemonic = "csel";
    operands = ["rd:x", "rn:x", "rm:x", "cond:cond"];
    encoding = "1 0 0 11010100 rm:5 cond:4 0 0 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "csel/w" {
    architecture = "aarch64";
    mnemonic = "csel";
    operands = ["rd:w", "rn:w", "rm:w", "cond:cond"];
    encoding = "0 0 0 11010100 rm:5 cond:4 0 0 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "csinc/x" {
    architecture = "aarch64";
    mnemonic = "csinc";
    operands = ["rd:x", "rn:x", "rm:x", "cond:cond"];
    encoding = "1 0 0 11010100 rm:5 cond:4 0 1 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "csinc/w" {
    architecture = "aarch64";
    mnemonic = "csinc";
    operands = ["rd:w", "rn:w", "rm:w", "cond:cond"];
    encoding = "0 0 0 11010100 rm:5 cond:4 0 1 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "csinv/x" {
    architecture = "aarch64";
    mnemonic = "csinv";
    operands = ["rd:x", "rn:x", "rm:x", "cond:cond"];
    encoding = "1 1 0 11010100 rm:5 cond:4 0 0 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "csinv/w" {
    architecture = "aarch64";
    mnemonic = "csinv";
    operands = ["rd:w", "rn:w", "rm:w", "cond:cond"];
    encoding = "0 1 0 11010100 rm:5 cond:4 0 0 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "csneg/x" {
    architecture = "aarch64";
    mnemonic = "csneg";
    operands = ["rd:x", "rn:x", "rm:x", "cond:cond"];
    encoding = "1 1 0 11010100 rm:5 cond:4 0 1 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "csneg/w" {
    architecture = "aarch64";
    mnemonic = "csneg";
    operands = ["rd:w", "rn:w", "rm:w", "cond:cond"];
    encoding = "0 1 0 11010100 rm:5 cond:4 0 1 rn:5 rd:5";
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "cset/x" {
    architecture = "aarch64";
    mnemonic = "cset";
    operands = ["rd:x", "cond:cond_inverted"];
    encoding = "1 0 0 11010100 11111 cond:4 0 1 11111 rd:5";
    reads = ["nzcv"];
    writes = ["rd"];
}

instruction "cset/w" {
    architecture = "aarch64";
    mnemonic = "cset";
    operands = ["rd:w", "cond:cond_inverted"];
    encoding = "0 0 0 11010100 11111 cond:4 0 1 11111 rd:5";
    reads = ["nzcv"];
    writes = ["rd"];
}

instruction "csetm/x" {
    architecture = "aarch64";
    mnemonic = "csetm";
    operands = ["rd:x", "cond:cond_inverted"];
    encoding = "1 1 0 11010100 11111 cond:4 0 0 11111 rd:5";
    reads = ["nzcv"];
    writes = ["rd"];
}

instruction "csetm/w" {
    architecture = "aarch64";
    mnemonic = "csetm";
    operands = ["rd:w", "cond:cond_inverted"];
    encoding = "0 1 0 11010100 11111 cond:4 0 0 11111 rd:5";
    reads = ["nzcv"];
    writes = ["rd"];
}

instruction "cinc/x" {
    architecture = "aarch64";
    mnemonic = "cinc";
    operands = ["rd:x", "rn:x", "cond:cond_inverted"];
    encoding = "1 0 0 11010100 rn:5 cond:4 0 1 rn:5 rd:5";
    reads = ["rn", "nzcv"];
    writes = ["rd"];
}

instruction "cinc/w" {
    architecture = "aarch64";
    mnemonic = "cinc";
    operands = ["rd:w", "rn:w", "cond:cond_inverted"];
    encoding = "0 0 0 11010100 rn:5 cond:4 0 1 rn:5 rd:5";
    reads = ["rn", "nzcv"];
    writes = ["rd"];
}

instruction "cinv/x" {
    architecture = "aarch64";
    mnemonic = "cinv";
    operands = ["rd:x", "rn:x", "cond:cond_inverted"];
    encoding = "1 1 0 11010100 rn:5 cond:4 0 0 rn:5 rd:5";
    reads = ["rn", "nzcv"];
    writes = ["rd"];
}

instruction "cinv/w" {
    architecture = "aarch64";
    mnemonic = "cinv";
    operands = ["rd:w", "rn:w", "cond:cond_inverted"];
    encoding = "0 1 0 11010100 rn:5 cond:4 0 0 rn:5 rd:5";
    reads = ["rn", "nzcv"];
    writes = ["rd"];
}

instruction "cneg/x" {
    architecture = "aarch64";
    mnemonic = "cneg";
    operands = ["rd:x", "rn:x", "cond:cond_inverted"];
    encoding = "1 1 0 11010100 rn:5 cond:4 0 1 rn:5 rd:5";
    reads = ["rn", "nzcv"];
    writes = ["rd"];
}

instruction "cneg/w" {
    architecture = "aarch64";
    mnemonic = "cneg";
    operands = ["rd:w", "rn:w", "cond:cond_inverted"];
    encoding = "0 1 0 11010100 rn:5 cond:4 0 1 rn:5 rd:5";
    reads = ["rn", "nzcv"];
    writes = ["rd"];
}

instruction "ccmn/x-register" {
    architecture = "aarch64";
    mnemonic = "ccmn";
    operands = ["rn:x", "rm:x", "flags:uimm4", "cond:cond"];
    encoding = "1 0 1 11010010 rm:5 cond:4 0 0 rn:5 0 flags:4";
    reads = ["rn", "rm", "nzcv"];
    writes = ["nzcv"];
}

instruction "ccmn/x-immediate" {
    architecture = "aarch64";
    mnemonic = "ccmn";
    operands = ["rn:x", "imm:uimm5", "flags:uimm4", "cond:cond"];
    encoding = "1 0 1 11010010 imm:5 cond:4 1 0 rn:5 0 flags:4";
    reads = ["rn", "nzcv"];
    writes = ["nzcv"];
}

instruction "ccmn/w-register" {
    architecture = "aarch64";
    mnemonic = "ccmn";
    operands = ["rn:w", "rm:w", "flags:uimm4", "cond:cond"];
    encoding = "0 0 1 11010010 rm:5 cond:4 0 0 rn:5 0 flags:4";
    reads = ["rn", "rm", "nzcv"];
    writes = ["nzcv"];
}

instruction "ccmn/w-immediate" {
    architecture = "aarch64";
    mnemonic = "ccmn";
    operands = ["rn:w", "imm:uimm5", "flags:uimm4", "cond:cond"];
    encoding = "0 0 1 11010010 imm:5 cond:4 1 0 rn:5 0 flags:4";
    reads = ["rn", "nzcv"];
    writes = ["nzcv"];
}

instruction "ccmp/x-register" {
    architecture = "aarch64";
    mnemonic = "ccmp";
    operands = ["rn:x", "rm:x", "flags:uimm4", "cond:cond"];
    encoding = "1 1 1 11010010 rm:5 cond:4 0 0 rn:5 0 flags:4";
    reads = ["rn", "rm", "nzcv"];
    writes = ["nzcv"];
}

instruction "ccmp/x-immediate" {
    architecture = "aarch64";
    mnemonic = "ccmp";
    operands = ["rn:x", "imm:uimm5", "flags:uimm4", "cond:cond"];
    encoding = "1 1 1 11010010 imm:5 cond:4 1 0 rn:5 0 flags:4";
    reads = ["rn", "nzcv"];
    writes = ["nzcv"];
}

instruction "ccmp/w-register" {
    architecture = "aarch64";
    mnemonic = "ccmp";
    operands = ["rn:w", "rm:w", "flags:uimm4", "cond:cond"];
    encoding = "0 1 1 11010010 rm:5 cond:4 0 0 rn:5 0 flags:4";
    reads = ["rn", "rm", "nzcv"];
    writes = ["nzcv"];
}

instruction "ccmp/w-immediate" {
    architecture = "aarch64";
    mnemonic = "ccmp";
    operands = ["rn:w", "imm:uimm5", "flags:uimm4", "cond:cond"];
    encoding = "0 1 1 11010010 imm:5 cond:4 1 0 rn:5 0 flags:4";
    reads = ["rn", "nzcv"];
    writes = ["nzcv"];
}

# PC-relative addresses.

instruction "adr" {
    architecture = "aarch64";
    operands = ["rd:x", "target:adr21"];
    encoding = "0 target[1:0] 10000 target[20:2] rd:5";
    writes = ["rd"];
}

instruction "adrp" {
    architecture = "aarch64";
    operands = ["rd:x", "target:adrp21"];
    encoding = "1 target[1:0] 10000 target[20:2] rd:5";
    writes = ["rd"];
}

# Loads and stores of one register: unsigned scaled offset, unscaled offset,
# pre- and post-index, register offset, and the ldur forms that ldr takes for
# other offsets.

instruction "strb/w-8-scaled" {
    architecture = "aarch64";
    mnemonic = "strb";
    operands = ["rt:w", "address:mem8"];
    encoding = "00 111 0 01 00 address.offset:12 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "strb/w-8-unscaled" {
    architecture = "aarch64";
    mnemonic = "strb";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "00 111 0 00 00 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "strb/w-8-pre" {
    architecture = "aarch64";
    mnemonic = "strb";
    operands = ["rt:w", "address:mem_pre"];
    encoding = "00 111 0 00 00 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "strb/w-8-post" {
    architecture = "aarch64";
    mnemonic = "strb";
    operands = ["rt:w", "address:mem_post"];
    encoding = "00 111 0 00 00 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "strb/w-8-register" {
    architecture = "aarch64";
    mnemonic = "strb";
    operands = ["rt:w", "address:mem8_reg"];
    encoding = "00 111 0 00 00 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "sturb/w-8" {
    architecture = "aarch64";
    mnemonic = "sturb";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "00 111 0 00 00 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldrb/w-8-scaled" {
    architecture = "aarch64";
    mnemonic = "ldrb";
    operands = ["rt:w", "address:mem8"];
    encoding = "00 111 0 01 01 address.offset:12 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrb/w-8-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldrb";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "00 111 0 00 01 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrb/w-8-pre" {
    architecture = "aarch64";
    mnemonic = "ldrb";
    operands = ["rt:w", "address:mem_pre"];
    encoding = "00 111 0 00 01 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrb/w-8-post" {
    architecture = "aarch64";
    mnemonic = "ldrb";
    operands = ["rt:w", "address:mem_post"];
    encoding = "00 111 0 00 01 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrb/w-8-register" {
    architecture = "aarch64";
    mnemonic = "ldrb";
    operands = ["rt:w", "address:mem8_reg"];
    encoding = "00 111 0 00 01 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldurb/w-8" {
    architecture = "aarch64";
    mnemonic = "ldurb";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "00 111 0 00 01 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsb/x-8-scaled" {
    architecture = "aarch64";
    mnemonic = "ldrsb";
    operands = ["rt:x", "address:mem8"];
    encoding = "00 111 0 01 10 address.offset:12 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsb/x-8-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldrsb";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "00 111 0 00 10 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsb/x-8-pre" {
    architecture = "aarch64";
    mnemonic = "ldrsb";
    operands = ["rt:x", "address:mem_pre"];
    encoding = "00 111 0 00 10 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrsb/x-8-post" {
    architecture = "aarch64";
    mnemonic = "ldrsb";
    operands = ["rt:x", "address:mem_post"];
    encoding = "00 111 0 00 10 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrsb/x-8-register" {
    architecture = "aarch64";
    mnemonic = "ldrsb";
    operands = ["rt:x", "address:mem8_reg"];
    encoding = "00 111 0 00 10 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldursb/x-8" {
    architecture = "aarch64";
    mnemonic = "ldursb";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "00 111 0 00 10 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsb/w-8-scaled" {
    architecture = "aarch64";
    mnemonic = "ldrsb";
    operands = ["rt:w", "address:mem8"];
    encoding = "00 111 0 01 11 address.offset:12 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsb/w-8-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldrsb";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "00 111 0 00 11 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsb/w-8-pre" {
    architecture = "aarch64";
    mnemonic = "ldrsb";
    operands = ["rt:w", "address:mem_pre"];
    encoding = "00 111 0 00 11 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrsb/w-8-post" {
    architecture = "aarch64";
    mnemonic = "ldrsb";
    operands = ["rt:w", "address:mem_post"];
    encoding = "00 111 0 00 11 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrsb/w-8-register" {
    architecture = "aarch64";
    mnemonic = "ldrsb";
    operands = ["rt:w", "address:mem8_reg"];
    encoding = "00 111 0 00 11 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldursb/w-8" {
    architecture = "aarch64";
    mnemonic = "ldursb";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "00 111 0 00 11 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "strh/w-16-scaled" {
    architecture = "aarch64";
    mnemonic = "strh";
    operands = ["rt:w", "address:mem16"];
    encoding = "01 111 0 01 00 address.offset:12 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "strh/w-16-unscaled" {
    architecture = "aarch64";
    mnemonic = "strh";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "01 111 0 00 00 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "strh/w-16-pre" {
    architecture = "aarch64";
    mnemonic = "strh";
    operands = ["rt:w", "address:mem_pre"];
    encoding = "01 111 0 00 00 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "strh/w-16-post" {
    architecture = "aarch64";
    mnemonic = "strh";
    operands = ["rt:w", "address:mem_post"];
    encoding = "01 111 0 00 00 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "strh/w-16-register" {
    architecture = "aarch64";
    mnemonic = "strh";
    operands = ["rt:w", "address:mem16_reg"];
    encoding = "01 111 0 00 00 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "sturh/w-16" {
    architecture = "aarch64";
    mnemonic = "sturh";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "01 111 0 00 00 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldrh/w-16-scaled" {
    architecture = "aarch64";
    mnemonic = "ldrh";
    operands = ["rt:w", "address:mem16"];
    encoding = "01 111 0 01 01 address.offset:12 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrh/w-16-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldrh";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "01 111 0 00 01 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrh/w-16-pre" {
    architecture = "aarch64";
    mnemonic = "ldrh";
    operands = ["rt:w", "address:mem_pre"];
    encoding = "01 111 0 00 01 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrh/w-16-post" {
    architecture = "aarch64";
    mnemonic = "ldrh";
    operands = ["rt:w", "address:mem_post"];
    encoding = "01 111 0 00 01 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrh/w-16-register" {
    architecture = "aarch64";
    mnemonic = "ldrh";
    operands = ["rt:w", "address:mem16_reg"];
    encoding = "01 111 0 00 01 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldurh/w-16" {
    architecture = "aarch64";
    mnemonic = "ldurh";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "01 111 0 00 01 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsh/x-16-scaled" {
    architecture = "aarch64";
    mnemonic = "ldrsh";
    operands = ["rt:x", "address:mem16"];
    encoding = "01 111 0 01 10 address.offset:12 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsh/x-16-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldrsh";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "01 111 0 00 10 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsh/x-16-pre" {
    architecture = "aarch64";
    mnemonic = "ldrsh";
    operands = ["rt:x", "address:mem_pre"];
    encoding = "01 111 0 00 10 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrsh/x-16-post" {
    architecture = "aarch64";
    mnemonic = "ldrsh";
    operands = ["rt:x", "address:mem_post"];
    encoding = "01 111 0 00 10 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrsh/x-16-register" {
    architecture = "aarch64";
    mnemonic = "ldrsh";
    operands = ["rt:x", "address:mem16_reg"];
    encoding = "01 111 0 00 10 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldursh/x-16" {
    architecture = "aarch64";
    mnemonic = "ldursh";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "01 111 0 00 10 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsh/w-16-scaled" {
    architecture = "aarch64";
    mnemonic = "ldrsh";
    operands = ["rt:w", "address:mem16"];
    encoding = "01 111 0 01 11 address.offset:12 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsh/w-16-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldrsh";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "01 111 0 00 11 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsh/w-16-pre" {
    architecture = "aarch64";
    mnemonic = "ldrsh";
    operands = ["rt:w", "address:mem_pre"];
    encoding = "01 111 0 00 11 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrsh/w-16-post" {
    architecture = "aarch64";
    mnemonic = "ldrsh";
    operands = ["rt:w", "address:mem_post"];
    encoding = "01 111 0 00 11 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrsh/w-16-register" {
    architecture = "aarch64";
    mnemonic = "ldrsh";
    operands = ["rt:w", "address:mem16_reg"];
    encoding = "01 111 0 00 11 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldursh/w-16" {
    architecture = "aarch64";
    mnemonic = "ldursh";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "01 111 0 00 11 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "str/w-32-scaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:w", "address:mem32"];
    encoding = "10 111 0 01 00 address.offset:12 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/w-32-unscaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "10 111 0 00 00 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/w-32-pre" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:w", "address:mem_pre"];
    encoding = "10 111 0 00 00 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "str/w-32-post" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:w", "address:mem_post"];
    encoding = "10 111 0 00 00 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "str/w-32-register" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:w", "address:mem32_reg"];
    encoding = "10 111 0 00 00 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "stur/w-32" {
    architecture = "aarch64";
    mnemonic = "stur";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "10 111 0 00 00 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldr/w-32-scaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:w", "address:mem32"];
    encoding = "10 111 0 01 01 address.offset:12 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/w-32-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "10 111 0 00 01 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/w-32-pre" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:w", "address:mem_pre"];
    encoding = "10 111 0 00 01 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldr/w-32-post" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:w", "address:mem_post"];
    encoding = "10 111 0 00 01 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldr/w-32-register" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:w", "address:mem32_reg"];
    encoding = "10 111 0 00 01 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldur/w-32" {
    architecture = "aarch64";
    mnemonic = "ldur";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "10 111 0 00 01 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsw/x-32-scaled" {
    architecture = "aarch64";
    mnemonic = "ldrsw";
    operands = ["rt:x", "address:mem32"];
    encoding = "10 111 0 01 10 address.offset:12 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsw/x-32-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldrsw";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "10 111 0 00 10 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsw/x-32-pre" {
    architecture = "aarch64";
    mnemonic = "ldrsw";
    operands = ["rt:x", "address:mem_pre"];
    encoding = "10 111 0 00 10 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrsw/x-32-post" {
    architecture = "aarch64";
    mnemonic = "ldrsw";
    operands = ["rt:x", "address:mem_post"];
    encoding = "10 111 0 00 10 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldrsw/x-32-register" {
    architecture = "aarch64";
    mnemonic = "ldrsw";
    operands = ["rt:x", "address:mem32_reg"];
    encoding = "10 111 0 00 10 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldursw/x-32" {
    architecture = "aarch64";
    mnemonic = "ldursw";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "10 111 0 00 10 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "str/x-64-scaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:x", "address:mem64"];
    encoding = "11 111 0 01 00 address.offset:12 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/x-64-unscaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "11 111 0 00 00 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/x-64-pre" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:x", "address:mem_pre"];
    encoding = "11 111 0 00 00 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "str/x-64-post" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:x", "address:mem_post"];
    encoding = "11 111 0 00 00 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "str/x-64-register" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:x", "address:mem64_reg"];
    encoding = "11 111 0 00 00 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "stur/x-64" {
    architecture = "aarch64";
    mnemonic = "stur";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "11 111 0 00 00 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldr/x-64-scaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:x", "address:mem64"];
    encoding = "11 111 0 01 01 address.offset:12 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/x-64-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "11 111 0 00 01 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/x-64-pre" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:x", "address:mem_pre"];
    encoding = "11 111 0 00 01 0 address.offset:9 11 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldr/x-64-post" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:x", "address:mem_post"];
    encoding = "11 111 0 00 01 0 address.offset:9 01 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
}

instruction "ldr/x-64-register" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:x", "address:mem64_reg"];
    encoding = "11 111 0 00 01 1 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldur/x-64" {
    architecture = "aarch64";
    mnemonic = "ldur";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "11 111 0 00 01 0 address.offset:9 00 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "str/b-8-scaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:b", "address:mem8"];
    encoding = "00 111 1 01 00 address.offset:12 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/b-8-unscaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:b", "address:mem_simm9"];
    encoding = "00 111 1 00 00 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/b-8-pre" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:b", "address:mem_pre"];
    encoding = "00 111 1 00 00 0 address.offset:9 11 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "str/b-8-post" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:b", "address:mem_post"];
    encoding = "00 111 1 00 00 0 address.offset:9 01 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "str/b-8-register" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:b", "address:mem8_reg"];
    encoding = "00 111 1 00 00 1 address.offset:9 10 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "stur/b-8" {
    architecture = "aarch64";
    mnemonic = "stur";
    operands = ["rt:b", "address:mem_simm9"];
    encoding = "00 111 1 00 00 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldr/b-8-scaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:b", "address:mem8"];
    encoding = "00 111 1 01 01 address.offset:12 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/b-8-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:b", "address:mem_simm9"];
    encoding = "00 111 1 00 01 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/b-8-pre" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:b", "address:mem_pre"];
    encoding = "00 111 1 00 01 0 address.offset:9 11 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ldr/b-8-post" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:b", "address:mem_post"];
    encoding = "00 111 1 00 01 0 address.offset:9 01 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ldr/b-8-register" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:b", "address:mem8_reg"];
    encoding = "00 111 1 00 01 1 address.offset:9 10 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldur/b-8" {
    architecture = "aarch64";
    mnemonic = "ldur";
    operands = ["rt:b", "address:mem_simm9"];
    encoding = "00 111 1 00 01 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "str/h-16-scaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:h", "address:mem16"];
    encoding = "01 111 1 01 00 address.offset:12 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/h-16-unscaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:h", "address:mem_simm9"];
    encoding = "01 111 1 00 00 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/h-16-pre" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:h", "address:mem_pre"];
    encoding = "01 111 1 00 00 0 address.offset:9 11 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "str/h-16-post" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:h", "address:mem_post"];
    encoding = "01 111 1 00 00 0 address.offset:9 01 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "str/h-16-register" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:h", "address:mem16_reg"];
    encoding = "01 111 1 00 00 1 address.offset:9 10 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "stur/h-16" {
    architecture = "aarch64";
    mnemonic = "stur";
    operands = ["rt:h", "address:mem_simm9"];
    encoding = "01 111 1 00 00 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldr/h-16-scaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:h", "address:mem16"];
    encoding = "01 111 1 01 01 address.offset:12 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/h-16-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:h", "address:mem_simm9"];
    encoding = "01 111 1 00 01 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/h-16-pre" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:h", "address:mem_pre"];
    encoding = "01 111 1 00 01 0 address.offset:9 11 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ldr/h-16-post" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:h", "address:mem_post"];
    encoding = "01 111 1 00 01 0 address.offset:9 01 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ldr/h-16-register" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:h", "address:mem16_reg"];
    encoding = "01 111 1 00 01 1 address.offset:9 10 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldur/h-16" {
    architecture = "aarch64";
    mnemonic = "ldur";
    operands = ["rt:h", "address:mem_simm9"];
    encoding = "01 111 1 00 01 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "str/s-32-scaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:s", "address:mem32"];
    encoding = "10 111 1 01 00 address.offset:12 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/s-32-unscaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:s", "address:mem_simm9"];
    encoding = "10 111 1 00 00 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/s-32-pre" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:s", "address:mem_pre"];
    encoding = "10 111 1 00 00 0 address.offset:9 11 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "str/s-32-post" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:s", "address:mem_post"];
    encoding = "10 111 1 00 00 0 address.offset:9 01 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "str/s-32-register" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:s", "address:mem32_reg"];
    encoding = "10 111 1 00 00 1 address.offset:9 10 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "stur/s-32" {
    architecture = "aarch64";
    mnemonic = "stur";
    operands = ["rt:s", "address:mem_simm9"];
    encoding = "10 111 1 00 00 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldr/s-32-scaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:s", "address:mem32"];
    encoding = "10 111 1 01 01 address.offset:12 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/s-32-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:s", "address:mem_simm9"];
    encoding = "10 111 1 00 01 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/s-32-pre" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:s", "address:mem_pre"];
    encoding = "10 111 1 00 01 0 address.offset:9 11 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ldr/s-32-post" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:s", "address:mem_post"];
    encoding = "10 111 1 00 01 0 address.offset:9 01 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ldr/s-32-register" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:s", "address:mem32_reg"];
    encoding = "10 111 1 00 01 1 address.offset:9 10 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldur/s-32" {
    architecture = "aarch64";
    mnemonic = "ldur";
    operands = ["rt:s", "address:mem_simm9"];
    encoding = "10 111 1 00 01 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "str/d-64-scaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:d", "address:mem64"];
    encoding = "11 111 1 01 00 address.offset:12 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/d-64-unscaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:d", "address:mem_simm9"];
    encoding = "11 111 1 00 00 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/d-64-pre" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:d", "address:mem_pre"];
    encoding = "11 111 1 00 00 0 address.offset:9 11 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "str/d-64-post" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:d", "address:mem_post"];
    encoding = "11 111 1 00 00 0 address.offset:9 01 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "str/d-64-register" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:d", "address:mem64_reg"];
    encoding = "11 111 1 00 00 1 address.offset:9 10 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "stur/d-64" {
    architecture = "aarch64";
    mnemonic = "stur";
    operands = ["rt:d", "address:mem_simm9"];
    encoding = "11 111 1 00 00 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldr/d-64-scaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:d", "address:mem64"];
    encoding = "11 111 1 01 01 address.offset:12 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/d-64-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:d", "address:mem_simm9"];
    encoding = "11 111 1 00 01 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/d-64-pre" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:d", "address:mem_pre"];
    encoding = "11 111 1 00 01 0 address.offset:9 11 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ldr/d-64-post" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:d", "address:mem_post"];
    encoding = "11 111 1 00 01 0 address.offset:9 01 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ldr/d-64-register" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:d", "address:mem64_reg"];
    encoding = "11 111 1 00 01 1 address.offset:9 10 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldur/d-64" {
    architecture = "aarch64";
    mnemonic = "ldur";
    operands = ["rt:d", "address:mem_simm9"];
    encoding = "11 111 1 00 01 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "str/q-128-scaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:q", "address:mem128"];
    encoding = "00 111 1 01 10 address.offset:12 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/q-128-unscaled" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:q", "address:mem_simm9"];
    encoding = "00 111 1 00 10 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "str/q-128-pre" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:q", "address:mem_pre"];
    encoding = "00 111 1 00 10 0 address.offset:9 11 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "str/q-128-post" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:q", "address:mem_post"];
    encoding = "00 111 1 00 10 0 address.offset:9 01 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "str/q-128-register" {
    architecture = "aarch64";
    mnemonic = "str";
    operands = ["rt:q", "address:mem128_reg"];
    encoding = "00 111 1 00 10 1 address.offset:9 10 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "stur/q-128" {
    architecture = "aarch64";
    mnemonic = "stur";
    operands = ["rt:q", "address:mem_simm9"];
    encoding = "00 111 1 00 10 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldr/q-128-scaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:q", "address:mem128"];
    encoding = "00 111 1 01 11 address.offset:12 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/q-128-unscaled" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:q", "address:mem_simm9"];
    encoding = "00 111 1 00 11 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/q-128-pre" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:q", "address:mem_pre"];
    encoding = "00 111 1 00 11 0 address.offset:9 11 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ldr/q-128-post" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:q", "address:mem_post"];
    encoding = "00 111 1 00 11 0 address.offset:9 01 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ldr/q-128-register" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:q", "address:mem128_reg"];
    encoding = "00 111 1 00 11 1 address.offset:9 10 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldur/q-128" {
    architecture = "aarch64";
    mnemonic = "ldur";
    operands = ["rt:q", "address:mem_simm9"];
    encoding = "00 111 1 00 11 0 address.offset:9 00 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "prfm/scaled" {
    architecture = "aarch64";
    mnemonic = "prfm";
    operands = ["op:prfop", "address:mem64"];
    encoding = "11 111 0 01 10 address.offset:12 address.base:5 op:5";
    reads = ["memory"];
}

instruction "prfm/register" {
    architecture = "aarch64";
    mnemonic = "prfm";
    operands = ["op:prfop", "address:mem64_reg"];
    encoding = "11 111 0 00 10 1 address.offset:9 10 address.base:5 op:5";
    reads = ["memory"];
}

instruction "prfm/literal" {
    architecture = "aarch64";
    mnemonic = "prfm";
    operands = ["op:prfop", "target:literal19"];
    encoding = "11 011 0 00 target:19 op:5";
    reads = ["memory"];
}

instruction "prfm/unscaled" {
    architecture = "aarch64";
    mnemonic = "prfm";
    operands = ["op:prfop", "address:mem_simm9"];
    encoding = "11 111 0 00 10 0 address.offset:9 00 address.base:5 op:5";
    reads = ["memory"];
}

instruction "prfum" {
    architecture = "aarch64";
    operands = ["op:prfop", "address:mem_simm9"];
    encoding = "11 111 0 00 10 0 address.offset:9 00 address.base:5 op:5";
    reads = ["memory"];
}

# Unprivileged loads and stores.

instruction "sttrb/w-00" {
    architecture = "aarch64";
    mnemonic = "sttrb";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "00 111 0 00 00 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldtrb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldtrb";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "00 111 0 00 01 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldtrsb/x-00" {
    architecture = "aarch64";
    mnemonic = "ldtrsb";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "00 111 0 00 10 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldtrsb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldtrsb";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "00 111 0 00 11 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "sttrh/w-01" {
    architecture = "aarch64";
    mnemonic = "sttrh";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "01 111 0 00 00 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldtrh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldtrh";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "01 111 0 00 01 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldtrsh/x-01" {
    architecture = "aarch64";
    mnemonic = "ldtrsh";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "01 111 0 00 10 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldtrsh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldtrsh";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "01 111 0 00 11 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "sttr/w-10" {
    architecture = "aarch64";
    mnemonic = "sttr";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "10 111 0 00 00 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldtr/w-10" {
    architecture = "aarch64";
    mnemonic = "ldtr";
    operands = ["rt:w", "address:mem_simm9"];
    encoding = "10 111 0 00 01 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldtrsw/x-10" {
    architecture = "aarch64";
    mnemonic = "ldtrsw";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "10 111 0 00 10 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "sttr/x-11" {
    architecture = "aarch64";
    mnemonic = "sttr";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "11 111 0 00 00 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ldtr/x-11" {
    architecture = "aarch64";
    mnemonic = "ldtr";
    operands = ["rt:x", "address:mem_simm9"];
    encoding = "11 111 0 00 01 0 address.offset:9 10 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

# Literal loads.

instruction "ldr/w-literal" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:w", "target:literal19"];
    encoding = "00 011 0 00 target:19 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/x-literal" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:x", "target:literal19"];
    encoding = "01 011 0 00 target:19 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldrsw/x-literal" {
    architecture = "aarch64";
    mnemonic = "ldrsw";
    operands = ["rt:x", "target:literal19"];
    encoding = "10 011 0 00 target:19 rt:5";
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/s-literal" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:s", "target:literal19"];
    encoding = "00 011 1 00 target:19 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/d-literal" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:d", "target:literal19"];
    encoding = "01 011 1 00 target:19 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ldr/q-literal" {
    architecture = "aarch64";
    mnemonic = "ldr";
    operands = ["rt:q", "target:literal19"];
    encoding = "10 011 1 00 target:19 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt"];
}

# Load and store pairs: signed scaled offset, pre- and post-index, and non-
# temporal.

instruction "stp/w-32" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:w", "rt2:w", "address:pair32"];
    encoding = "00 101 0 010 0 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory"];
    writes = ["memory"];
}

instruction "stp/w-32-pre" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:w", "rt2:w", "address:pair32_pre"];
    encoding = "00 101 0 011 0 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"], ["rt2", "address"]];
}

instruction "stp/w-32-post" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:w", "rt2:w", "address:pair32_post"];
    encoding = "00 101 0 001 0 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"], ["rt2", "address"]];
}

instruction "stnp/w-32" {
    architecture = "aarch64";
    mnemonic = "stnp";
    operands = ["rt:w", "rt2:w", "address:pair32"];
    encoding = "00 101 0 000 0 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory"];
    writes = ["memory"];
}

instruction "ldp/w-32" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:w", "rt2:w", "address:pair32"];
    encoding = "00 101 0 010 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

instruction "ldp/w-32-pre" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:w", "rt2:w", "address:pair32_pre"];
    encoding = "00 101 0 011 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"], ["rt", "address"], ["rt2", "address"]];
}

instruction "ldp/w-32-post" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:w", "rt2:w", "address:pair32_post"];
    encoding = "00 101 0 001 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"], ["rt", "address"], ["rt2", "address"]];
}

instruction "ldnp/w-32" {
    architecture = "aarch64";
    mnemonic = "ldnp";
    operands = ["rt:w", "rt2:w", "address:pair32"];
    encoding = "00 101 0 000 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

instruction "ldpsw/x-32" {
    architecture = "aarch64";
    mnemonic = "ldpsw";
    operands = ["rt:x", "rt2:x", "address:pair32"];
    encoding = "01 101 0 010 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

instruction "ldpsw/x-32-pre" {
    architecture = "aarch64";
    mnemonic = "ldpsw";
    operands = ["rt:x", "rt2:x", "address:pair32_pre"];
    encoding = "01 101 0 011 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"], ["rt", "address"], ["rt2", "address"]];
}

instruction "ldpsw/x-32-post" {
    architecture = "aarch64";
    mnemonic = "ldpsw";
    operands = ["rt:x", "rt2:x", "address:pair32_post"];
    encoding = "01 101 0 001 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"], ["rt", "address"], ["rt2", "address"]];
}

instruction "stp/x-64" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:x", "rt2:x", "address:pair64"];
    encoding = "10 101 0 010 0 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory"];
    writes = ["memory"];
}

instruction "stp/x-64-pre" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:x", "rt2:x", "address:pair64_pre"];
    encoding = "10 101 0 011 0 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"], ["rt2", "address"]];
}

instruction "stp/x-64-post" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:x", "rt2:x", "address:pair64_post"];
    encoding = "10 101 0 001 0 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory", "address.base"];
    writes = ["memory", "address.base"];
    distinct = [["rt", "address"], ["rt2", "address"]];
}

instruction "stnp/x-64" {
    architecture = "aarch64";
    mnemonic = "stnp";
    operands = ["rt:x", "rt2:x", "address:pair64"];
    encoding = "10 101 0 000 0 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory"];
    writes = ["memory"];
}

instruction "ldp/x-64" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:x", "rt2:x", "address:pair64"];
    encoding = "10 101 0 010 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

instruction "ldp/x-64-pre" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:x", "rt2:x", "address:pair64_pre"];
    encoding = "10 101 0 011 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"], ["rt", "address"], ["rt2", "address"]];
}

instruction "ldp/x-64-post" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:x", "rt2:x", "address:pair64_post"];
    encoding = "10 101 0 001 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"], ["rt", "address"], ["rt2", "address"]];
}

instruction "ldnp/x-64" {
    architecture = "aarch64";
    mnemonic = "ldnp";
    operands = ["rt:x", "rt2:x", "address:pair64"];
    encoding = "10 101 0 000 1 address.offset:7 rt2:5 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

instruction "stp/s-32" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:s", "rt2:s", "address:pair32"];
    encoding = "00 101 1 010 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory"];
    writes = ["memory"];
}

instruction "stp/s-32-pre" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:s", "rt2:s", "address:pair32_pre"];
    encoding = "00 101 1 011 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "stp/s-32-post" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:s", "rt2:s", "address:pair32_post"];
    encoding = "00 101 1 001 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "stnp/s-32" {
    architecture = "aarch64";
    mnemonic = "stnp";
    operands = ["rt:s", "rt2:s", "address:pair32"];
    encoding = "00 101 1 000 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory"];
    writes = ["memory"];
}

instruction "ldp/s-32" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:s", "rt2:s", "address:pair32"];
    encoding = "00 101 1 010 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

instruction "ldp/s-32-pre" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:s", "rt2:s", "address:pair32_pre"];
    encoding = "00 101 1 011 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"]];
}

instruction "ldp/s-32-post" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:s", "rt2:s", "address:pair32_post"];
    encoding = "00 101 1 001 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"]];
}

instruction "ldnp/s-32" {
    architecture = "aarch64";
    mnemonic = "ldnp";
    operands = ["rt:s", "rt2:s", "address:pair32"];
    encoding = "00 101 1 000 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

instruction "stp/d-64" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:d", "rt2:d", "address:pair64"];
    encoding = "01 101 1 010 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory"];
    writes = ["memory"];
}

instruction "stp/d-64-pre" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:d", "rt2:d", "address:pair64_pre"];
    encoding = "01 101 1 011 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "stp/d-64-post" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:d", "rt2:d", "address:pair64_post"];
    encoding = "01 101 1 001 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "stnp/d-64" {
    architecture = "aarch64";
    mnemonic = "stnp";
    operands = ["rt:d", "rt2:d", "address:pair64"];
    encoding = "01 101 1 000 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory"];
    writes = ["memory"];
}

instruction "ldp/d-64" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:d", "rt2:d", "address:pair64"];
    encoding = "01 101 1 010 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

instruction "ldp/d-64-pre" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:d", "rt2:d", "address:pair64_pre"];
    encoding = "01 101 1 011 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"]];
}

instruction "ldp/d-64-post" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:d", "rt2:d", "address:pair64_post"];
    encoding = "01 101 1 001 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"]];
}

instruction "ldnp/d-64" {
    architecture = "aarch64";
    mnemonic = "ldnp";
    operands = ["rt:d", "rt2:d", "address:pair64"];
    encoding = "01 101 1 000 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

instruction "stp/q-128" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:q", "rt2:q", "address:pair128"];
    encoding = "10 101 1 010 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory"];
    writes = ["memory"];
}

instruction "stp/q-128-pre" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:q", "rt2:q", "address:pair128_pre"];
    encoding = "10 101 1 011 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "stp/q-128-post" {
    architecture = "aarch64";
    mnemonic = "stp";
    operands = ["rt:q", "rt2:q", "address:pair128_post"];
    encoding = "10 101 1 001 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "stnp/q-128" {
    architecture = "aarch64";
    mnemonic = "stnp";
    operands = ["rt:q", "rt2:q", "address:pair128"];
    encoding = "10 101 1 000 0 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["rt", "rt2", "memory"];
    writes = ["memory"];
}

instruction "ldp/q-128" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:q", "rt2:q", "address:pair128"];
    encoding = "10 101 1 010 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

instruction "ldp/q-128-pre" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:q", "rt2:q", "address:pair128_pre"];
    encoding = "10 101 1 011 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"]];
}

instruction "ldp/q-128-post" {
    architecture = "aarch64";
    mnemonic = "ldp";
    operands = ["rt:q", "rt2:q", "address:pair128_post"];
    encoding = "10 101 1 001 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory", "address.base"];
    writes = ["rt", "rt2", "address.base"];
    distinct = [["rt", "rt2"]];
}

instruction "ldnp/q-128" {
    architecture = "aarch64";
    mnemonic = "ldnp";
    operands = ["rt:q", "rt2:q", "address:pair128"];
    encoding = "10 101 1 000 1 address.offset:7 rt2:5 address.base:5 rt:5";
    features = ["fp"];
    reads = ["memory"];
    writes = ["rt", "rt2"];
    distinct = [["rt", "rt2"]];
}

# Exclusive and acquire-release loads and stores.

instruction "stxrb/w-00" {
    architecture = "aarch64";
    mnemonic = "stxrb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 001000 0 0 0 rs:5 0 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "address"]];
}

instruction "stlxrb/w-00" {
    architecture = "aarch64";
    mnemonic = "stlxrb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 001000 0 0 0 rs:5 1 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "address"]];
}

instruction "ldxrb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldxrb";
    operands = ["rt:w", "address:mem"];
    encoding = "00 001000 0 1 0 11111 0 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaxrb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldaxrb";
    operands = ["rt:w", "address:mem"];
    encoding = "00 001000 0 1 0 11111 1 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stlrb/w-00" {
    architecture = "aarch64";
    mnemonic = "stlrb";
    operands = ["rt:w", "address:mem"];
    encoding = "00 001000 1 0 0 11111 1 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldarb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldarb";
    operands = ["rt:w", "address:mem"];
    encoding = "00 001000 1 1 0 11111 1 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
    volatile = true;
}

instruction "stxrh/w-01" {
    architecture = "aarch64";
    mnemonic = "stxrh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 001000 0 0 0 rs:5 0 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "address"]];
}

instruction "stlxrh/w-01" {
    architecture = "aarch64";
    mnemonic = "stlxrh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 001000 0 0 0 rs:5 1 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "address"]];
}

instruction "ldxrh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldxrh";
    operands = ["rt:w", "address:mem"];
    encoding = "01 001000 0 1 0 11111 0 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaxrh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldaxrh";
    operands = ["rt:w", "address:mem"];
    encoding = "01 001000 0 1 0 11111 1 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stlrh/w-01" {
    architecture = "aarch64";
    mnemonic = "stlrh";
    operands = ["rt:w", "address:mem"];
    encoding = "01 001000 1 0 0 11111 1 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldarh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldarh";
    operands = ["rt:w", "address:mem"];
    encoding = "01 001000 1 1 0 11111 1 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
    volatile = true;
}

instruction "stxr/w-10" {
    architecture = "aarch64";
    mnemonic = "stxr";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 001000 0 0 0 rs:5 0 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "address"]];
}

instruction "stlxr/w-10" {
    architecture = "aarch64";
    mnemonic = "stlxr";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 001000 0 0 0 rs:5 1 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "address"]];
}

instruction "ldxr/w-10" {
    architecture = "aarch64";
    mnemonic = "ldxr";
    operands = ["rt:w", "address:mem"];
    encoding = "10 001000 0 1 0 11111 0 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaxr/w-10" {
    architecture = "aarch64";
    mnemonic = "ldaxr";
    operands = ["rt:w", "address:mem"];
    encoding = "10 001000 0 1 0 11111 1 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stlr/w-10" {
    architecture = "aarch64";
    mnemonic = "stlr";
    operands = ["rt:w", "address:mem"];
    encoding = "10 001000 1 0 0 11111 1 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldar/w-10" {
    architecture = "aarch64";
    mnemonic = "ldar";
    operands = ["rt:w", "address:mem"];
    encoding = "10 001000 1 1 0 11111 1 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
    volatile = true;
}

instruction "stxr/x-11" {
    architecture = "aarch64";
    mnemonic = "stxr";
    operands = ["rs:w", "rt:x", "address:mem"];
    encoding = "11 001000 0 0 0 rs:5 0 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "address"]];
}

instruction "stlxr/x-11" {
    architecture = "aarch64";
    mnemonic = "stlxr";
    operands = ["rs:w", "rt:x", "address:mem"];
    encoding = "11 001000 0 0 0 rs:5 1 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "address"]];
}

instruction "ldxr/x-11" {
    architecture = "aarch64";
    mnemonic = "ldxr";
    operands = ["rt:x", "address:mem"];
    encoding = "11 001000 0 1 0 11111 0 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaxr/x-11" {
    architecture = "aarch64";
    mnemonic = "ldaxr";
    operands = ["rt:x", "address:mem"];
    encoding = "11 001000 0 1 0 11111 1 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stlr/x-11" {
    architecture = "aarch64";
    mnemonic = "stlr";
    operands = ["rt:x", "address:mem"];
    encoding = "11 001000 1 0 0 11111 1 11111 address.base:5 rt:5";
    reads = ["rt", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldar/x-11" {
    architecture = "aarch64";
    mnemonic = "ldar";
    operands = ["rt:x", "address:mem"];
    encoding = "11 001000 1 1 0 11111 1 11111 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt"];
    volatile = true;
}

instruction "stxp/w" {
    architecture = "aarch64";
    mnemonic = "stxp";
    operands = ["rs:w", "rt:w", "rt2:w", "address:mem"];
    encoding = "10 001000 0 0 1 rs:5 0 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "rt2"], ["rs", "address"]];
}

instruction "stlxp/w" {
    architecture = "aarch64";
    mnemonic = "stlxp";
    operands = ["rs:w", "rt:w", "rt2:w", "address:mem"];
    encoding = "10 001000 0 0 1 rs:5 1 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "rt2"], ["rs", "address"]];
}

instruction "ldxp/w" {
    architecture = "aarch64";
    mnemonic = "ldxp";
    operands = ["rt:w", "rt2:w", "address:mem"];
    encoding = "10 001000 0 1 1 11111 0 rt2:5 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "rt2", "memory"];
    volatile = true;
    distinct = [["rt", "rt2"]];
}

instruction "ldaxp/w" {
    architecture = "aarch64";
    mnemonic = "ldaxp";
    operands = ["rt:w", "rt2:w", "address:mem"];
    encoding = "10 001000 0 1 1 11111 1 rt2:5 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "rt2", "memory"];
    volatile = true;
    distinct = [["rt", "rt2"]];
}

instruction "stxp/x" {
    architecture = "aarch64";
    mnemonic = "stxp";
    operands = ["rs:w", "rt:x", "rt2:x", "address:mem"];
    encoding = "11 001000 0 0 1 rs:5 0 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "rt2"], ["rs", "address"]];
}

instruction "stlxp/x" {
    architecture = "aarch64";
    mnemonic = "stlxp";
    operands = ["rs:w", "rt:x", "rt2:x", "address:mem"];
    encoding = "11 001000 0 0 1 rs:5 1 rt2:5 address.base:5 rt:5";
    reads = ["rt", "rt2", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
    distinct = [["rs", "rt"], ["rs", "rt2"], ["rs", "address"]];
}

instruction "ldxp/x" {
    architecture = "aarch64";
    mnemonic = "ldxp";
    operands = ["rt:x", "rt2:x", "address:mem"];
    encoding = "11 001000 0 1 1 11111 0 rt2:5 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "rt2", "memory"];
    volatile = true;
    distinct = [["rt", "rt2"]];
}

instruction "ldaxp/x" {
    architecture = "aarch64";
    mnemonic = "ldaxp";
    operands = ["rt:x", "rt2:x", "address:mem"];
    encoding = "11 001000 0 1 1 11111 1 rt2:5 address.base:5 rt:5";
    reads = ["memory"];
    writes = ["rt", "rt2", "memory"];
    volatile = true;
    distinct = [["rt", "rt2"]];
}

# Large System Extension atomics: compare and swap, swap, and the atomic
# memory operations with their st aliases.

instruction "casb/w-00" {
    architecture = "aarch64";
    mnemonic = "casb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 001000 1 0 1 rs:5 0 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpb/w-00" {
    architecture = "aarch64";
    mnemonic = "swpb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldaddb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "staddb/w-00" {
    architecture = "aarch64";
    mnemonic = "staddb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 000 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldclrb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldclrb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stclrb/w-00" {
    architecture = "aarch64";
    mnemonic = "stclrb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 001 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldeorb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldeorb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "steorb/w-00" {
    architecture = "aarch64";
    mnemonic = "steorb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 010 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsetb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsetb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsetb/w-00" {
    architecture = "aarch64";
    mnemonic = "stsetb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 011 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsmaxb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsmaxb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsmaxb/w-00" {
    architecture = "aarch64";
    mnemonic = "stsmaxb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 100 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsminb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsminb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsminb/w-00" {
    architecture = "aarch64";
    mnemonic = "stsminb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 101 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldumaxb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldumaxb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stumaxb/w-00" {
    architecture = "aarch64";
    mnemonic = "stumaxb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 110 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "lduminb/w-00" {
    architecture = "aarch64";
    mnemonic = "lduminb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stuminb/w-00" {
    architecture = "aarch64";
    mnemonic = "stuminb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 0 1 rs:5 0 111 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "casab/w-00" {
    architecture = "aarch64";
    mnemonic = "casab";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 001000 1 1 1 rs:5 0 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpab/w-00" {
    architecture = "aarch64";
    mnemonic = "swpab";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 0 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddab/w-00" {
    architecture = "aarch64";
    mnemonic = "ldaddab";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 0 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldclrab/w-00" {
    architecture = "aarch64";
    mnemonic = "ldclrab";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 0 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldeorab/w-00" {
    architecture = "aarch64";
    mnemonic = "ldeorab";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 0 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsetab/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsetab";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 0 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsmaxab/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsmaxab";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 0 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsminab/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsminab";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 0 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldumaxab/w-00" {
    architecture = "aarch64";
    mnemonic = "ldumaxab";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 0 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "lduminab/w-00" {
    architecture = "aarch64";
    mnemonic = "lduminab";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 0 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "caslb/w-00" {
    architecture = "aarch64";
    mnemonic = "caslb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 001000 1 0 1 rs:5 1 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swplb/w-00" {
    architecture = "aarch64";
    mnemonic = "swplb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddlb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldaddlb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "staddlb/w-00" {
    architecture = "aarch64";
    mnemonic = "staddlb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 000 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldclrlb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldclrlb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stclrlb/w-00" {
    architecture = "aarch64";
    mnemonic = "stclrlb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 001 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldeorlb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldeorlb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "steorlb/w-00" {
    architecture = "aarch64";
    mnemonic = "steorlb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 010 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsetlb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsetlb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsetlb/w-00" {
    architecture = "aarch64";
    mnemonic = "stsetlb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 011 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsmaxlb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsmaxlb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsmaxlb/w-00" {
    architecture = "aarch64";
    mnemonic = "stsmaxlb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 100 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsminlb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsminlb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsminlb/w-00" {
    architecture = "aarch64";
    mnemonic = "stsminlb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 101 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldumaxlb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldumaxlb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stumaxlb/w-00" {
    architecture = "aarch64";
    mnemonic = "stumaxlb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 110 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "lduminlb/w-00" {
    architecture = "aarch64";
    mnemonic = "lduminlb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stuminlb/w-00" {
    architecture = "aarch64";
    mnemonic = "stuminlb";
    operands = ["rs:w", "address:mem"];
    encoding = "00 111 0 00 0 1 1 rs:5 0 111 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "casalb/w-00" {
    architecture = "aarch64";
    mnemonic = "casalb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 001000 1 1 1 rs:5 1 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpalb/w-00" {
    architecture = "aarch64";
    mnemonic = "swpalb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 1 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddalb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldaddalb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 1 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldclralb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldclralb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 1 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldeoralb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldeoralb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 1 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsetalb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsetalb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 1 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsmaxalb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsmaxalb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 1 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsminalb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldsminalb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 1 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldumaxalb/w-00" {
    architecture = "aarch64";
    mnemonic = "ldumaxalb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 1 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "lduminalb/w-00" {
    architecture = "aarch64";
    mnemonic = "lduminalb";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "00 111 0 00 1 1 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "cash/w-01" {
    architecture = "aarch64";
    mnemonic = "cash";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 001000 1 0 1 rs:5 0 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swph/w-01" {
    architecture = "aarch64";
    mnemonic = "swph";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldaddh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "staddh/w-01" {
    architecture = "aarch64";
    mnemonic = "staddh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 000 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldclrh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldclrh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stclrh/w-01" {
    architecture = "aarch64";
    mnemonic = "stclrh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 001 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldeorh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldeorh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "steorh/w-01" {
    architecture = "aarch64";
    mnemonic = "steorh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 010 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldseth/w-01" {
    architecture = "aarch64";
    mnemonic = "ldseth";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stseth/w-01" {
    architecture = "aarch64";
    mnemonic = "stseth";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 011 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsmaxh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsmaxh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsmaxh/w-01" {
    architecture = "aarch64";
    mnemonic = "stsmaxh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 100 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsminh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsminh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsminh/w-01" {
    architecture = "aarch64";
    mnemonic = "stsminh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 101 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldumaxh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldumaxh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stumaxh/w-01" {
    architecture = "aarch64";
    mnemonic = "stumaxh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 110 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "lduminh/w-01" {
    architecture = "aarch64";
    mnemonic = "lduminh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stuminh/w-01" {
    architecture = "aarch64";
    mnemonic = "stuminh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 0 1 rs:5 0 111 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "casah/w-01" {
    architecture = "aarch64";
    mnemonic = "casah";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 001000 1 1 1 rs:5 0 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpah/w-01" {
    architecture = "aarch64";
    mnemonic = "swpah";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 0 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddah/w-01" {
    architecture = "aarch64";
    mnemonic = "ldaddah";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 0 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldclrah/w-01" {
    architecture = "aarch64";
    mnemonic = "ldclrah";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 0 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldeorah/w-01" {
    architecture = "aarch64";
    mnemonic = "ldeorah";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 0 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsetah/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsetah";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 0 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsmaxah/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsmaxah";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 0 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsminah/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsminah";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 0 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldumaxah/w-01" {
    architecture = "aarch64";
    mnemonic = "ldumaxah";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 0 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "lduminah/w-01" {
    architecture = "aarch64";
    mnemonic = "lduminah";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 0 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "caslh/w-01" {
    architecture = "aarch64";
    mnemonic = "caslh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 001000 1 0 1 rs:5 1 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swplh/w-01" {
    architecture = "aarch64";
    mnemonic = "swplh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddlh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldaddlh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "staddlh/w-01" {
    architecture = "aarch64";
    mnemonic = "staddlh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 000 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldclrlh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldclrlh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stclrlh/w-01" {
    architecture = "aarch64";
    mnemonic = "stclrlh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 001 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldeorlh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldeorlh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "steorlh/w-01" {
    architecture = "aarch64";
    mnemonic = "steorlh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 010 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsetlh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsetlh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsetlh/w-01" {
    architecture = "aarch64";
    mnemonic = "stsetlh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 011 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsmaxlh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsmaxlh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsmaxlh/w-01" {
    architecture = "aarch64";
    mnemonic = "stsmaxlh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 100 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsminlh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsminlh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsminlh/w-01" {
    architecture = "aarch64";
    mnemonic = "stsminlh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 101 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldumaxlh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldumaxlh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stumaxlh/w-01" {
    architecture = "aarch64";
    mnemonic = "stumaxlh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 110 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "lduminlh/w-01" {
    architecture = "aarch64";
    mnemonic = "lduminlh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stuminlh/w-01" {
    architecture = "aarch64";
    mnemonic = "stuminlh";
    operands = ["rs:w", "address:mem"];
    encoding = "01 111 0 00 0 1 1 rs:5 0 111 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "casalh/w-01" {
    architecture = "aarch64";
    mnemonic = "casalh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 001000 1 1 1 rs:5 1 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpalh/w-01" {
    architecture = "aarch64";
    mnemonic = "swpalh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 1 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddalh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldaddalh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 1 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldclralh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldclralh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 1 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldeoralh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldeoralh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 1 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsetalh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsetalh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 1 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsmaxalh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsmaxalh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 1 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsminalh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldsminalh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 1 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldumaxalh/w-01" {
    architecture = "aarch64";
    mnemonic = "ldumaxalh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 1 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "lduminalh/w-01" {
    architecture = "aarch64";
    mnemonic = "lduminalh";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "01 111 0 00 1 1 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "cas/w-10" {
    architecture = "aarch64";
    mnemonic = "cas";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 001000 1 0 1 rs:5 0 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swp/w-10" {
    architecture = "aarch64";
    mnemonic = "swp";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldadd/w-10" {
    architecture = "aarch64";
    mnemonic = "ldadd";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stadd/w-10" {
    architecture = "aarch64";
    mnemonic = "stadd";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 000 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldclr/w-10" {
    architecture = "aarch64";
    mnemonic = "ldclr";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stclr/w-10" {
    architecture = "aarch64";
    mnemonic = "stclr";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 001 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldeor/w-10" {
    architecture = "aarch64";
    mnemonic = "ldeor";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "steor/w-10" {
    architecture = "aarch64";
    mnemonic = "steor";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 010 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldset/w-10" {
    architecture = "aarch64";
    mnemonic = "ldset";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stset/w-10" {
    architecture = "aarch64";
    mnemonic = "stset";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 011 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsmax/w-10" {
    architecture = "aarch64";
    mnemonic = "ldsmax";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsmax/w-10" {
    architecture = "aarch64";
    mnemonic = "stsmax";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 100 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsmin/w-10" {
    architecture = "aarch64";
    mnemonic = "ldsmin";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsmin/w-10" {
    architecture = "aarch64";
    mnemonic = "stsmin";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 101 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldumax/w-10" {
    architecture = "aarch64";
    mnemonic = "ldumax";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stumax/w-10" {
    architecture = "aarch64";
    mnemonic = "stumax";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 110 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldumin/w-10" {
    architecture = "aarch64";
    mnemonic = "ldumin";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stumin/w-10" {
    architecture = "aarch64";
    mnemonic = "stumin";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 0 1 rs:5 0 111 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "casa/w-10" {
    architecture = "aarch64";
    mnemonic = "casa";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 001000 1 1 1 rs:5 0 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpa/w-10" {
    architecture = "aarch64";
    mnemonic = "swpa";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 0 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldadda/w-10" {
    architecture = "aarch64";
    mnemonic = "ldadda";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 0 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldclra/w-10" {
    architecture = "aarch64";
    mnemonic = "ldclra";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 0 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldeora/w-10" {
    architecture = "aarch64";
    mnemonic = "ldeora";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 0 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldseta/w-10" {
    architecture = "aarch64";
    mnemonic = "ldseta";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 0 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsmaxa/w-10" {
    architecture = "aarch64";
    mnemonic = "ldsmaxa";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 0 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsmina/w-10" {
    architecture = "aarch64";
    mnemonic = "ldsmina";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 0 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldumaxa/w-10" {
    architecture = "aarch64";
    mnemonic = "ldumaxa";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 0 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldumina/w-10" {
    architecture = "aarch64";
    mnemonic = "ldumina";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 0 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "casl/w-10" {
    architecture = "aarch64";
    mnemonic = "casl";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 001000 1 0 1 rs:5 1 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpl/w-10" {
    architecture = "aarch64";
    mnemonic = "swpl";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddl/w-10" {
    architecture = "aarch64";
    mnemonic = "ldaddl";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "staddl/w-10" {
    architecture = "aarch64";
    mnemonic = "staddl";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 000 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldclrl/w-10" {
    architecture = "aarch64";
    mnemonic = "ldclrl";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stclrl/w-10" {
    architecture = "aarch64";
    mnemonic = "stclrl";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 001 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldeorl/w-10" {
    architecture = "aarch64";
    mnemonic = "ldeorl";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "steorl/w-10" {
    architecture = "aarch64";
    mnemonic = "steorl";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 010 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsetl/w-10" {
    architecture = "aarch64";
    mnemonic = "ldsetl";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsetl/w-10" {
    architecture = "aarch64";
    mnemonic = "stsetl";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 011 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsmaxl/w-10" {
    architecture = "aarch64";
    mnemonic = "ldsmaxl";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsmaxl/w-10" {
    architecture = "aarch64";
    mnemonic = "stsmaxl";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 100 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsminl/w-10" {
    architecture = "aarch64";
    mnemonic = "ldsminl";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsminl/w-10" {
    architecture = "aarch64";
    mnemonic = "stsminl";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 101 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldumaxl/w-10" {
    architecture = "aarch64";
    mnemonic = "ldumaxl";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stumaxl/w-10" {
    architecture = "aarch64";
    mnemonic = "stumaxl";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 110 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "lduminl/w-10" {
    architecture = "aarch64";
    mnemonic = "lduminl";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stuminl/w-10" {
    architecture = "aarch64";
    mnemonic = "stuminl";
    operands = ["rs:w", "address:mem"];
    encoding = "10 111 0 00 0 1 1 rs:5 0 111 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "casal/w-10" {
    architecture = "aarch64";
    mnemonic = "casal";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 001000 1 1 1 rs:5 1 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpal/w-10" {
    architecture = "aarch64";
    mnemonic = "swpal";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 1 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddal/w-10" {
    architecture = "aarch64";
    mnemonic = "ldaddal";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 1 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldclral/w-10" {
    architecture = "aarch64";
    mnemonic = "ldclral";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 1 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldeoral/w-10" {
    architecture = "aarch64";
    mnemonic = "ldeoral";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 1 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsetal/w-10" {
    architecture = "aarch64";
    mnemonic = "ldsetal";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 1 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsmaxal/w-10" {
    architecture = "aarch64";
    mnemonic = "ldsmaxal";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 1 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsminal/w-10" {
    architecture = "aarch64";
    mnemonic = "ldsminal";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 1 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldumaxal/w-10" {
    architecture = "aarch64";
    mnemonic = "ldumaxal";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 1 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "lduminal/w-10" {
    architecture = "aarch64";
    mnemonic = "lduminal";
    operands = ["rs:w", "rt:w", "address:mem"];
    encoding = "10 111 0 00 1 1 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "cas/x-11" {
    architecture = "aarch64";
    mnemonic = "cas";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 001000 1 0 1 rs:5 0 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swp/x-11" {
    architecture = "aarch64";
    mnemonic = "swp";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldadd/x-11" {
    architecture = "aarch64";
    mnemonic = "ldadd";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stadd/x-11" {
    architecture = "aarch64";
    mnemonic = "stadd";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 000 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldclr/x-11" {
    architecture = "aarch64";
    mnemonic = "ldclr";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stclr/x-11" {
    architecture = "aarch64";
    mnemonic = "stclr";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 001 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldeor/x-11" {
    architecture = "aarch64";
    mnemonic = "ldeor";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "steor/x-11" {
    architecture = "aarch64";
    mnemonic = "steor";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 010 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldset/x-11" {
    architecture = "aarch64";
    mnemonic = "ldset";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stset/x-11" {
    architecture = "aarch64";
    mnemonic = "stset";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 011 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsmax/x-11" {
    architecture = "aarch64";
    mnemonic = "ldsmax";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsmax/x-11" {
    architecture = "aarch64";
    mnemonic = "stsmax";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 100 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsmin/x-11" {
    architecture = "aarch64";
    mnemonic = "ldsmin";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsmin/x-11" {
    architecture = "aarch64";
    mnemonic = "stsmin";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 101 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldumax/x-11" {
    architecture = "aarch64";
    mnemonic = "ldumax";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stumax/x-11" {
    architecture = "aarch64";
    mnemonic = "stumax";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 110 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldumin/x-11" {
    architecture = "aarch64";
    mnemonic = "ldumin";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stumin/x-11" {
    architecture = "aarch64";
    mnemonic = "stumin";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 0 1 rs:5 0 111 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "casa/x-11" {
    architecture = "aarch64";
    mnemonic = "casa";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 001000 1 1 1 rs:5 0 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpa/x-11" {
    architecture = "aarch64";
    mnemonic = "swpa";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 0 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldadda/x-11" {
    architecture = "aarch64";
    mnemonic = "ldadda";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 0 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldclra/x-11" {
    architecture = "aarch64";
    mnemonic = "ldclra";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 0 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldeora/x-11" {
    architecture = "aarch64";
    mnemonic = "ldeora";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 0 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldseta/x-11" {
    architecture = "aarch64";
    mnemonic = "ldseta";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 0 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsmaxa/x-11" {
    architecture = "aarch64";
    mnemonic = "ldsmaxa";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 0 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsmina/x-11" {
    architecture = "aarch64";
    mnemonic = "ldsmina";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 0 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldumaxa/x-11" {
    architecture = "aarch64";
    mnemonic = "ldumaxa";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 0 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldumina/x-11" {
    architecture = "aarch64";
    mnemonic = "ldumina";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 0 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "casl/x-11" {
    architecture = "aarch64";
    mnemonic = "casl";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 001000 1 0 1 rs:5 1 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpl/x-11" {
    architecture = "aarch64";
    mnemonic = "swpl";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddl/x-11" {
    architecture = "aarch64";
    mnemonic = "ldaddl";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "staddl/x-11" {
    architecture = "aarch64";
    mnemonic = "staddl";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 000 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldclrl/x-11" {
    architecture = "aarch64";
    mnemonic = "ldclrl";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stclrl/x-11" {
    architecture = "aarch64";
    mnemonic = "stclrl";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 001 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldeorl/x-11" {
    architecture = "aarch64";
    mnemonic = "ldeorl";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "steorl/x-11" {
    architecture = "aarch64";
    mnemonic = "steorl";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 010 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsetl/x-11" {
    architecture = "aarch64";
    mnemonic = "ldsetl";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsetl/x-11" {
    architecture = "aarch64";
    mnemonic = "stsetl";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 011 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsmaxl/x-11" {
    architecture = "aarch64";
    mnemonic = "ldsmaxl";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsmaxl/x-11" {
    architecture = "aarch64";
    mnemonic = "stsmaxl";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 100 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldsminl/x-11" {
    architecture = "aarch64";
    mnemonic = "ldsminl";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stsminl/x-11" {
    architecture = "aarch64";
    mnemonic = "stsminl";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 101 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ldumaxl/x-11" {
    architecture = "aarch64";
    mnemonic = "ldumaxl";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stumaxl/x-11" {
    architecture = "aarch64";
    mnemonic = "stumaxl";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 110 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "lduminl/x-11" {
    architecture = "aarch64";
    mnemonic = "lduminl";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "stuminl/x-11" {
    architecture = "aarch64";
    mnemonic = "stuminl";
    operands = ["rs:x", "address:mem"];
    encoding = "11 111 0 00 0 1 1 rs:5 0 111 00 address.base:5 11111";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "casal/x-11" {
    architecture = "aarch64";
    mnemonic = "casal";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 001000 1 1 1 rs:5 1 11111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rt", "memory"];
    writes = ["rs", "memory"];
    volatile = true;
}

instruction "swpal/x-11" {
    architecture = "aarch64";
    mnemonic = "swpal";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 1 1 rs:5 1 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldaddal/x-11" {
    architecture = "aarch64";
    mnemonic = "ldaddal";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 1 1 rs:5 0 000 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldclral/x-11" {
    architecture = "aarch64";
    mnemonic = "ldclral";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 1 1 rs:5 0 001 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldeoral/x-11" {
    architecture = "aarch64";
    mnemonic = "ldeoral";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 1 1 rs:5 0 010 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsetal/x-11" {
    architecture = "aarch64";
    mnemonic = "ldsetal";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 1 1 rs:5 0 011 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsmaxal/x-11" {
    architecture = "aarch64";
    mnemonic = "ldsmaxal";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 1 1 rs:5 0 100 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldsminal/x-11" {
    architecture = "aarch64";
    mnemonic = "ldsminal";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 1 1 rs:5 0 101 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "ldumaxal/x-11" {
    architecture = "aarch64";
    mnemonic = "ldumaxal";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 1 1 rs:5 0 110 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

instruction "lduminal/x-11" {
    architecture = "aarch64";
    mnemonic = "lduminal";
    operands = ["rs:x", "rt:x", "address:mem"];
    encoding = "11 111 0 00 1 1 1 rs:5 0 111 00 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "memory"];
    writes = ["rt", "memory"];
    volatile = true;
}

# Branches.

instruction "b" {
    architecture = "aarch64";
    operands = ["target:branch26"];
    encoding = "000101 target:26";
    control = "jump";
}

instruction "bl" {
    architecture = "aarch64";
    operands = ["target:call26"];
    encoding = "100101 target:26";
    writes = ["x30"];
    control = "jump";
}

instruction "b.eq" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 0000";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.ne" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 0001";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.cs" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 0010";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.cc" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 0011";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.mi" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 0100";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.pl" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 0101";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.vs" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 0110";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.vc" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 0111";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.hi" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 1000";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.ls" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 1001";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.ge" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 1010";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.lt" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 1011";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.gt" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 1100";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.le" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 1101";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.al" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 1110";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.nv" {
    architecture = "aarch64";
    operands = ["target:branch19"];
    encoding = "01010100 target:19 0 1111";
    reads = ["nzcv"];
    control = "branch";
}

instruction "b.hs" {
    architecture = "aarch64";
    alias = "b.cs";
}

instruction "b.lo" {
    architecture = "aarch64";
    alias = "b.cc";
}

instruction "beq" {
    architecture = "aarch64";
    alias = "b.eq";
}

instruction "bne" {
    architecture = "aarch64";
    alias = "b.ne";
}

instruction "bcs" {
    architecture = "aarch64";
    alias = "b.cs";
}

instruction "bcc" {
    architecture = "aarch64";
    alias = "b.cc";
}

instruction "bmi" {
    architecture = "aarch64";
    alias = "b.mi";
}

instruction "bpl" {
    architecture = "aarch64";
    alias = "b.pl";
}

instruction "bvs" {
    architecture = "aarch64";
    alias = "b.vs";
}

instruction "bvc" {
    architecture = "aarch64";
    alias = "b.vc";
}

instruction "bhi" {
    architecture = "aarch64";
    alias = "b.hi";
}

instruction "bls" {
    architecture = "aarch64";
    alias = "b.ls";
}

instruction "bge" {
    architecture = "aarch64";
    alias = "b.ge";
}

instruction "blt" {
    architecture = "aarch64";
    alias = "b.lt";
}

instruction "bgt" {
    architecture = "aarch64";
    alias = "b.gt";
}

instruction "ble" {
    architecture = "aarch64";
    alias = "b.le";
}

instruction "bhs" {
    architecture = "aarch64";
    alias = "b.cs";
}

instruction "blo" {
    architecture = "aarch64";
    alias = "b.cc";
}

instruction "cbz/x" {
    architecture = "aarch64";
    mnemonic = "cbz";
    operands = ["rt:x", "target:branch19"];
    encoding = "1 011010 0 target:19 rt:5";
    reads = ["rt"];
    control = "branch";
    condition = "equal";
}

instruction "cbz/w" {
    architecture = "aarch64";
    mnemonic = "cbz";
    operands = ["rt:w", "target:branch19"];
    encoding = "0 011010 0 target:19 rt:5";
    reads = ["rt"];
    control = "branch";
    condition = "equal";
}

instruction "cbnz/x" {
    architecture = "aarch64";
    mnemonic = "cbnz";
    operands = ["rt:x", "target:branch19"];
    encoding = "1 011010 1 target:19 rt:5";
    reads = ["rt"];
    control = "branch";
    condition = "not-equal";
}

instruction "cbnz/w" {
    architecture = "aarch64";
    mnemonic = "cbnz";
    operands = ["rt:w", "target:branch19"];
    encoding = "0 011010 1 target:19 rt:5";
    reads = ["rt"];
    control = "branch";
    condition = "not-equal";
}

instruction "tbz/x" {
    architecture = "aarch64";
    mnemonic = "tbz";
    operands = ["rt:x", "bit:0..63", "target:branch14"];
    encoding = "bit[5] 011011 0 bit[4:0] target:14 rt:5";
    reads = ["rt"];
    control = "branch";
}

instruction "tbz/w" {
    architecture = "aarch64";
    mnemonic = "tbz";
    operands = ["rt:w", "bit:0..31", "target:branch14"];
    encoding = "0 011011 0 bit:5 target:14 rt:5";
    reads = ["rt"];
    control = "branch";
}

instruction "tbnz/x" {
    architecture = "aarch64";
    mnemonic = "tbnz";
    operands = ["rt:x", "bit:0..63", "target:branch14"];
    encoding = "bit[5] 011011 1 bit[4:0] target:14 rt:5";
    reads = ["rt"];
    control = "branch";
}

instruction "tbnz/w" {
    architecture = "aarch64";
    mnemonic = "tbnz";
    operands = ["rt:w", "bit:0..31", "target:branch14"];
    encoding = "0 011011 1 bit:5 target:14 rt:5";
    reads = ["rt"];
    control = "branch";
}

instruction "br" {
    architecture = "aarch64";
    operands = ["rn:x"];
    encoding = "1101011 0000 11111 000000 rn:5 00000";
    reads = ["rn"];
    control = "exit";
}

instruction "blr" {
    architecture = "aarch64";
    operands = ["rn:x"];
    encoding = "1101011 0001 11111 000000 rn:5 00000";
    reads = ["rn"];
    writes = ["x30"];
    control = "jump";
}

instruction "ret" {
    architecture = "aarch64";
    encoding = "1101011 0010 11111 000000 x30:5 00000";
    control = "exit";
}

instruction "ret/register" {
    architecture = "aarch64";
    mnemonic = "ret";
    operands = ["rn:x"];
    encoding = "1101011 0010 11111 000000 rn:5 00000";
    reads = ["rn"];
    control = "exit";
}

instruction "eret" {
    architecture = "aarch64";
    encoding = "1101011 0100 11111 000000 11111 00000";
    control = "exit";
    privileged = true;
    volatile = true;
}

# Exception generation, hints, barriers, and system registers.

instruction "svc" {
    architecture = "aarch64";
    operands = ["imm:uimm16"];
    encoding = "11010100 000 imm:16 000 01";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "hvc" {
    architecture = "aarch64";
    operands = ["imm:uimm16"];
    encoding = "11010100 000 imm:16 000 10";
    reads = ["memory"];
    writes = ["memory"];
    privileged = true;
    volatile = true;
}

instruction "smc" {
    architecture = "aarch64";
    operands = ["imm:uimm16"];
    encoding = "11010100 000 imm:16 000 11";
    reads = ["memory"];
    writes = ["memory"];
    privileged = true;
    volatile = true;
}

instruction "brk" {
    architecture = "aarch64";
    operands = ["imm:uimm16"];
    encoding = "11010100 001 imm:16 000 00";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "hlt" {
    architecture = "aarch64";
    operands = ["imm:uimm16"];
    encoding = "11010100 010 imm:16 000 00";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "udf" {
    architecture = "aarch64";
    operands = ["imm:uimm16"];
    encoding = "0000000000000000 imm:16";
    control = "trap";
}

instruction "nop" {
    architecture = "aarch64";
    encoding = "11010101000000110010 0000 000 11111";
}

instruction "yield" {
    architecture = "aarch64";
    encoding = "11010101000000110010 0000 001 11111";
    volatile = true;
}

instruction "wfe" {
    architecture = "aarch64";
    encoding = "11010101000000110010 0000 010 11111";
    volatile = true;
}

instruction "wfi" {
    architecture = "aarch64";
    encoding = "11010101000000110010 0000 011 11111";
    volatile = true;
}

instruction "sev" {
    architecture = "aarch64";
    encoding = "11010101000000110010 0000 100 11111";
    volatile = true;
}

instruction "sevl" {
    architecture = "aarch64";
    encoding = "11010101000000110010 0000 101 11111";
    volatile = true;
}

instruction "hint" {
    architecture = "aarch64";
    operands = ["imm:uimm7"];
    encoding = "11010101000000110010 imm:7 11111";
    volatile = true;
}

instruction "clrex" {
    architecture = "aarch64";
    encoding = "11010101000000110011 1111 010 11111";
    volatile = true;
}

instruction "clrex/immediate" {
    architecture = "aarch64";
    mnemonic = "clrex";
    operands = ["imm:uimm4"];
    encoding = "11010101000000110011 imm:4 010 11111";
    volatile = true;
}

instruction "dsb" {
    architecture = "aarch64";
    operands = ["option:barrier"];
    encoding = "11010101000000110011 option:4 100 11111";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "dmb" {
    architecture = "aarch64";
    operands = ["option:barrier"];
    encoding = "11010101000000110011 option:4 101 11111";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "isb" {
    architecture = "aarch64";
    encoding = "11010101000000110011 1111 110 11111";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "isb/option" {
    architecture = "aarch64";
    mnemonic = "isb";
    operands = ["option:barrier"];
    encoding = "11010101000000110011 option:4 110 11111";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "ssbb" {
    architecture = "aarch64";
    encoding = "11010101000000110011 0000 100 11111";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "pssbb" {
    architecture = "aarch64";
    encoding = "11010101000000110011 0100 100 11111";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "sb" {
    architecture = "aarch64";
    encoding = "11010101000000110011 0000 111 11111";
    features = ["sb"];
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
}

instruction "mrs" {
    architecture = "aarch64";
    operands = ["rt:x", "register:sysreg"];
    encoding = "1101010100 1 register:16 rt:5";
    writes = ["rt"];
    volatile = true;
}

instruction "msr" {
    architecture = "aarch64";
    operands = ["register:sysreg", "rt:x"];
    encoding = "1101010100 0 register:16 rt:5";
    reads = ["rt"];
    volatile = true;
}

instruction "msr/pstate" {
    architecture = "aarch64";
    mnemonic = "msr";
    operands = ["field:pstate", "imm:uimm4"];
    encoding = "1101010100 0 00 field[5:3] 0100 imm:4 field[2:0] 11111";
    volatile = true;
}

# Scalar floating point: moves, arithmetic, comparisons, selects, and
# conversions.

instruction "fmov/s" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 0000 00 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmov/s-immediate" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:s", "imm:fp8"];
    encoding = "00011110 00 1 imm:8 100 00000 rd:5";
    features = ["fp"];
    writes = ["rd"];
}

instruction "fmov/d" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 0000 00 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmov/d-immediate" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:d", "imm:fp8"];
    encoding = "00011110 01 1 imm:8 100 00000 rd:5";
    features = ["fp"];
    writes = ["rd"];
}

instruction "fmov/h" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 0000 00 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmov/h-immediate" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:h", "imm:fp8"];
    encoding = "00011110 11 1 imm:8 100 00000 rd:5";
    features = ["fp16"];
    writes = ["rd"];
}

instruction "fmov/w-s" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 00 110 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmov/s-w" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:s", "rn:w"];
    encoding = "0 0011110 00 1 00 111 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmov/x-d" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 00 110 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmov/d-x" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:d", "rn:x"];
    encoding = "1 0011110 01 1 00 111 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmov/w-h" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 00 110 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmov/h-w" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:h", "rn:w"];
    encoding = "0 0011110 11 1 00 111 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmov/x-h" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 00 110 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmov/h-x" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:h", "rn:x"];
    encoding = "1 0011110 11 1 00 111 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fmul/s" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:s", "rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 0000 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/d" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:d", "rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 0000 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/h" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:h", "rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 0000 10 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fdiv/s" {
    architecture = "aarch64";
    mnemonic = "fdiv";
    operands = ["rd:s", "rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 0001 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fdiv/d" {
    architecture = "aarch64";
    mnemonic = "fdiv";
    operands = ["rd:d", "rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 0001 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fdiv/h" {
    architecture = "aarch64";
    mnemonic = "fdiv";
    operands = ["rd:h", "rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 0001 10 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fadd/s" {
    architecture = "aarch64";
    mnemonic = "fadd";
    operands = ["rd:s", "rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 0010 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fadd/d" {
    architecture = "aarch64";
    mnemonic = "fadd";
    operands = ["rd:d", "rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 0010 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fadd/h" {
    architecture = "aarch64";
    mnemonic = "fadd";
    operands = ["rd:h", "rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 0010 10 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsub/s" {
    architecture = "aarch64";
    mnemonic = "fsub";
    operands = ["rd:s", "rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 0011 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsub/d" {
    architecture = "aarch64";
    mnemonic = "fsub";
    operands = ["rd:d", "rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 0011 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsub/h" {
    architecture = "aarch64";
    mnemonic = "fsub";
    operands = ["rd:h", "rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 0011 10 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmax/s" {
    architecture = "aarch64";
    mnemonic = "fmax";
    operands = ["rd:s", "rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 0100 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmax/d" {
    architecture = "aarch64";
    mnemonic = "fmax";
    operands = ["rd:d", "rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 0100 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmax/h" {
    architecture = "aarch64";
    mnemonic = "fmax";
    operands = ["rd:h", "rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 0100 10 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmin/s" {
    architecture = "aarch64";
    mnemonic = "fmin";
    operands = ["rd:s", "rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 0101 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmin/d" {
    architecture = "aarch64";
    mnemonic = "fmin";
    operands = ["rd:d", "rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 0101 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmin/h" {
    architecture = "aarch64";
    mnemonic = "fmin";
    operands = ["rd:h", "rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 0101 10 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmaxnm/s" {
    architecture = "aarch64";
    mnemonic = "fmaxnm";
    operands = ["rd:s", "rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 0110 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmaxnm/d" {
    architecture = "aarch64";
    mnemonic = "fmaxnm";
    operands = ["rd:d", "rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 0110 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmaxnm/h" {
    architecture = "aarch64";
    mnemonic = "fmaxnm";
    operands = ["rd:h", "rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 0110 10 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fminnm/s" {
    architecture = "aarch64";
    mnemonic = "fminnm";
    operands = ["rd:s", "rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 0111 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fminnm/d" {
    architecture = "aarch64";
    mnemonic = "fminnm";
    operands = ["rd:d", "rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 0111 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fminnm/h" {
    architecture = "aarch64";
    mnemonic = "fminnm";
    operands = ["rd:h", "rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 0111 10 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fnmul/s" {
    architecture = "aarch64";
    mnemonic = "fnmul";
    operands = ["rd:s", "rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 1000 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fnmul/d" {
    architecture = "aarch64";
    mnemonic = "fnmul";
    operands = ["rd:d", "rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 1000 10 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fnmul/h" {
    architecture = "aarch64";
    mnemonic = "fnmul";
    operands = ["rd:h", "rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 1000 10 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fabs/s" {
    architecture = "aarch64";
    mnemonic = "fabs";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 000001 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fabs/d" {
    architecture = "aarch64";
    mnemonic = "fabs";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 000001 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fabs/h" {
    architecture = "aarch64";
    mnemonic = "fabs";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 000001 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fneg/s" {
    architecture = "aarch64";
    mnemonic = "fneg";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 000010 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fneg/d" {
    architecture = "aarch64";
    mnemonic = "fneg";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 000010 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fneg/h" {
    architecture = "aarch64";
    mnemonic = "fneg";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 000010 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsqrt/s" {
    architecture = "aarch64";
    mnemonic = "fsqrt";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 000011 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsqrt/d" {
    architecture = "aarch64";
    mnemonic = "fsqrt";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 000011 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsqrt/h" {
    architecture = "aarch64";
    mnemonic = "fsqrt";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 000011 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintn/s" {
    architecture = "aarch64";
    mnemonic = "frintn";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 001000 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintn/d" {
    architecture = "aarch64";
    mnemonic = "frintn";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 001000 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintn/h" {
    architecture = "aarch64";
    mnemonic = "frintn";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 001000 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintp/s" {
    architecture = "aarch64";
    mnemonic = "frintp";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 001001 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintp/d" {
    architecture = "aarch64";
    mnemonic = "frintp";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 001001 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintp/h" {
    architecture = "aarch64";
    mnemonic = "frintp";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 001001 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintm/s" {
    architecture = "aarch64";
    mnemonic = "frintm";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 001010 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintm/d" {
    architecture = "aarch64";
    mnemonic = "frintm";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 001010 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintm/h" {
    architecture = "aarch64";
    mnemonic = "frintm";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 001010 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintz/s" {
    architecture = "aarch64";
    mnemonic = "frintz";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 001011 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintz/d" {
    architecture = "aarch64";
    mnemonic = "frintz";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 001011 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintz/h" {
    architecture = "aarch64";
    mnemonic = "frintz";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 001011 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frinta/s" {
    architecture = "aarch64";
    mnemonic = "frinta";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 001100 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frinta/d" {
    architecture = "aarch64";
    mnemonic = "frinta";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 001100 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frinta/h" {
    architecture = "aarch64";
    mnemonic = "frinta";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 001100 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintx/s" {
    architecture = "aarch64";
    mnemonic = "frintx";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 001110 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintx/d" {
    architecture = "aarch64";
    mnemonic = "frintx";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 001110 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frintx/h" {
    architecture = "aarch64";
    mnemonic = "frintx";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 001110 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frinti/s" {
    architecture = "aarch64";
    mnemonic = "frinti";
    operands = ["rd:s", "rn:s"];
    encoding = "00011110 00 1 001111 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frinti/d" {
    architecture = "aarch64";
    mnemonic = "frinti";
    operands = ["rd:d", "rn:d"];
    encoding = "00011110 01 1 001111 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "frinti/h" {
    architecture = "aarch64";
    mnemonic = "frinti";
    operands = ["rd:h", "rn:h"];
    encoding = "00011110 11 1 001111 10000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvt/s-d" {
    architecture = "aarch64";
    mnemonic = "fcvt";
    operands = ["rd:s", "rn:d"];
    encoding = "00011110 01 1 0001 00 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvt/s-h" {
    architecture = "aarch64";
    mnemonic = "fcvt";
    operands = ["rd:s", "rn:h"];
    encoding = "00011110 11 1 0001 00 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvt/d-s" {
    architecture = "aarch64";
    mnemonic = "fcvt";
    operands = ["rd:d", "rn:s"];
    encoding = "00011110 00 1 0001 01 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvt/d-h" {
    architecture = "aarch64";
    mnemonic = "fcvt";
    operands = ["rd:d", "rn:h"];
    encoding = "00011110 11 1 0001 01 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvt/h-s" {
    architecture = "aarch64";
    mnemonic = "fcvt";
    operands = ["rd:h", "rn:s"];
    encoding = "00011110 00 1 0001 11 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvt/h-d" {
    architecture = "aarch64";
    mnemonic = "fcvt";
    operands = ["rd:h", "rn:d"];
    encoding = "00011110 01 1 0001 11 10000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmadd/s" {
    architecture = "aarch64";
    mnemonic = "fmadd";
    operands = ["rd:s", "rn:s", "rm:s", "ra:s"];
    encoding = "00011111 00 0 rm:5 0 ra:5 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmadd/d" {
    architecture = "aarch64";
    mnemonic = "fmadd";
    operands = ["rd:d", "rn:d", "rm:d", "ra:d"];
    encoding = "00011111 01 0 rm:5 0 ra:5 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmadd/h" {
    architecture = "aarch64";
    mnemonic = "fmadd";
    operands = ["rd:h", "rn:h", "rm:h", "ra:h"];
    encoding = "00011111 11 0 rm:5 0 ra:5 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmsub/s" {
    architecture = "aarch64";
    mnemonic = "fmsub";
    operands = ["rd:s", "rn:s", "rm:s", "ra:s"];
    encoding = "00011111 00 0 rm:5 1 ra:5 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmsub/d" {
    architecture = "aarch64";
    mnemonic = "fmsub";
    operands = ["rd:d", "rn:d", "rm:d", "ra:d"];
    encoding = "00011111 01 0 rm:5 1 ra:5 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmsub/h" {
    architecture = "aarch64";
    mnemonic = "fmsub";
    operands = ["rd:h", "rn:h", "rm:h", "ra:h"];
    encoding = "00011111 11 0 rm:5 1 ra:5 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fnmadd/s" {
    architecture = "aarch64";
    mnemonic = "fnmadd";
    operands = ["rd:s", "rn:s", "rm:s", "ra:s"];
    encoding = "00011111 00 1 rm:5 0 ra:5 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fnmadd/d" {
    architecture = "aarch64";
    mnemonic = "fnmadd";
    operands = ["rd:d", "rn:d", "rm:d", "ra:d"];
    encoding = "00011111 01 1 rm:5 0 ra:5 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fnmadd/h" {
    architecture = "aarch64";
    mnemonic = "fnmadd";
    operands = ["rd:h", "rn:h", "rm:h", "ra:h"];
    encoding = "00011111 11 1 rm:5 0 ra:5 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fnmsub/s" {
    architecture = "aarch64";
    mnemonic = "fnmsub";
    operands = ["rd:s", "rn:s", "rm:s", "ra:s"];
    encoding = "00011111 00 1 rm:5 1 ra:5 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fnmsub/d" {
    architecture = "aarch64";
    mnemonic = "fnmsub";
    operands = ["rd:d", "rn:d", "rm:d", "ra:d"];
    encoding = "00011111 01 1 rm:5 1 ra:5 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fnmsub/h" {
    architecture = "aarch64";
    mnemonic = "fnmsub";
    operands = ["rd:h", "rn:h", "rm:h", "ra:h"];
    encoding = "00011111 11 1 rm:5 1 ra:5 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "ra", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmp/s" {
    architecture = "aarch64";
    mnemonic = "fcmp";
    operands = ["rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 00 1000 rn:5 0 0000";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmp/s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmp";
    operands = ["rn:s", "zero:fzero"];
    encoding = "00011110 00 1 00000 00 1000 rn:5 0 1000";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmp/d" {
    architecture = "aarch64";
    mnemonic = "fcmp";
    operands = ["rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 00 1000 rn:5 0 0000";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmp/d-zero" {
    architecture = "aarch64";
    mnemonic = "fcmp";
    operands = ["rn:d", "zero:fzero"];
    encoding = "00011110 01 1 00000 00 1000 rn:5 0 1000";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmp/h" {
    architecture = "aarch64";
    mnemonic = "fcmp";
    operands = ["rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 00 1000 rn:5 0 0000";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmp/h-zero" {
    architecture = "aarch64";
    mnemonic = "fcmp";
    operands = ["rn:h", "zero:fzero"];
    encoding = "00011110 11 1 00000 00 1000 rn:5 0 1000";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmpe/s" {
    architecture = "aarch64";
    mnemonic = "fcmpe";
    operands = ["rn:s", "rm:s"];
    encoding = "00011110 00 1 rm:5 00 1000 rn:5 1 0000";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmpe/s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmpe";
    operands = ["rn:s", "zero:fzero"];
    encoding = "00011110 00 1 00000 00 1000 rn:5 1 1000";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmpe/d" {
    architecture = "aarch64";
    mnemonic = "fcmpe";
    operands = ["rn:d", "rm:d"];
    encoding = "00011110 01 1 rm:5 00 1000 rn:5 1 0000";
    features = ["fp"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmpe/d-zero" {
    architecture = "aarch64";
    mnemonic = "fcmpe";
    operands = ["rn:d", "zero:fzero"];
    encoding = "00011110 01 1 00000 00 1000 rn:5 1 1000";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmpe/h" {
    architecture = "aarch64";
    mnemonic = "fcmpe";
    operands = ["rn:h", "rm:h"];
    encoding = "00011110 11 1 rm:5 00 1000 rn:5 1 0000";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcmpe/h-zero" {
    architecture = "aarch64";
    mnemonic = "fcmpe";
    operands = ["rn:h", "zero:fzero"];
    encoding = "00011110 11 1 00000 00 1000 rn:5 1 1000";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fccmp/s" {
    architecture = "aarch64";
    mnemonic = "fccmp";
    operands = ["rn:s", "rm:s", "flags:uimm4", "cond:cond"];
    encoding = "00011110 00 1 rm:5 cond:4 01 rn:5 0 flags:4";
    features = ["fp"];
    reads = ["rn", "rm", "nzcv", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fccmp/d" {
    architecture = "aarch64";
    mnemonic = "fccmp";
    operands = ["rn:d", "rm:d", "flags:uimm4", "cond:cond"];
    encoding = "00011110 01 1 rm:5 cond:4 01 rn:5 0 flags:4";
    features = ["fp"];
    reads = ["rn", "rm", "nzcv", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fccmp/h" {
    architecture = "aarch64";
    mnemonic = "fccmp";
    operands = ["rn:h", "rm:h", "flags:uimm4", "cond:cond"];
    encoding = "00011110 11 1 rm:5 cond:4 01 rn:5 0 flags:4";
    features = ["fp16"];
    reads = ["rn", "rm", "nzcv", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fccmpe/s" {
    architecture = "aarch64";
    mnemonic = "fccmpe";
    operands = ["rn:s", "rm:s", "flags:uimm4", "cond:cond"];
    encoding = "00011110 00 1 rm:5 cond:4 01 rn:5 1 flags:4";
    features = ["fp"];
    reads = ["rn", "rm", "nzcv", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fccmpe/d" {
    architecture = "aarch64";
    mnemonic = "fccmpe";
    operands = ["rn:d", "rm:d", "flags:uimm4", "cond:cond"];
    encoding = "00011110 01 1 rm:5 cond:4 01 rn:5 1 flags:4";
    features = ["fp"];
    reads = ["rn", "rm", "nzcv", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fccmpe/h" {
    architecture = "aarch64";
    mnemonic = "fccmpe";
    operands = ["rn:h", "rm:h", "flags:uimm4", "cond:cond"];
    encoding = "00011110 11 1 rm:5 cond:4 01 rn:5 1 flags:4";
    features = ["fp16"];
    reads = ["rn", "rm", "nzcv", "fpcr"];
    writes = ["nzcv", "fpsr"];
}

instruction "fcsel/s" {
    architecture = "aarch64";
    mnemonic = "fcsel";
    operands = ["rd:s", "rn:s", "rm:s", "cond:cond"];
    encoding = "00011110 00 1 rm:5 cond:4 11 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "fcsel/d" {
    architecture = "aarch64";
    mnemonic = "fcsel";
    operands = ["rd:d", "rn:d", "rm:d", "cond:cond"];
    encoding = "00011110 01 1 rm:5 cond:4 11 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "fcsel/h" {
    architecture = "aarch64";
    mnemonic = "fcsel";
    operands = ["rd:h", "rn:h", "rm:h", "cond:cond"];
    encoding = "00011110 11 1 rm:5 cond:4 11 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "nzcv"];
    writes = ["rd"];
}

instruction "fcvtns/w-s" {
    architecture = "aarch64";
    mnemonic = "fcvtns";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 00 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtns/w-d" {
    architecture = "aarch64";
    mnemonic = "fcvtns";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 00 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtns/w-h" {
    architecture = "aarch64";
    mnemonic = "fcvtns";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 00 000 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtns/x-s" {
    architecture = "aarch64";
    mnemonic = "fcvtns";
    operands = ["rd:x", "rn:s"];
    encoding = "1 0011110 00 1 00 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtns/x-d" {
    architecture = "aarch64";
    mnemonic = "fcvtns";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 00 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtns/x-h" {
    architecture = "aarch64";
    mnemonic = "fcvtns";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 00 000 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtnu/w-s" {
    architecture = "aarch64";
    mnemonic = "fcvtnu";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 00 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtnu/w-d" {
    architecture = "aarch64";
    mnemonic = "fcvtnu";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 00 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtnu/w-h" {
    architecture = "aarch64";
    mnemonic = "fcvtnu";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 00 001 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtnu/x-s" {
    architecture = "aarch64";
    mnemonic = "fcvtnu";
    operands = ["rd:x", "rn:s"];
    encoding = "1 0011110 00 1 00 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtnu/x-d" {
    architecture = "aarch64";
    mnemonic = "fcvtnu";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 00 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtnu/x-h" {
    architecture = "aarch64";
    mnemonic = "fcvtnu";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 00 001 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtas/w-s" {
    architecture = "aarch64";
    mnemonic = "fcvtas";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 00 100 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtas/w-d" {
    architecture = "aarch64";
    mnemonic = "fcvtas";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 00 100 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtas/w-h" {
    architecture = "aarch64";
    mnemonic = "fcvtas";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 00 100 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtas/x-s" {
    architecture = "aarch64";
    mnemonic = "fcvtas";
    operands = ["rd:x", "rn:s"];
    encoding = "1 0011110 00 1 00 100 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtas/x-d" {
    architecture = "aarch64";
    mnemonic = "fcvtas";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 00 100 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtas/x-h" {
    architecture = "aarch64";
    mnemonic = "fcvtas";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 00 100 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtau/w-s" {
    architecture = "aarch64";
    mnemonic = "fcvtau";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 00 101 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtau/w-d" {
    architecture = "aarch64";
    mnemonic = "fcvtau";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 00 101 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtau/w-h" {
    architecture = "aarch64";
    mnemonic = "fcvtau";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 00 101 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtau/x-s" {
    architecture = "aarch64";
    mnemonic = "fcvtau";
    operands = ["rd:x", "rn:s"];
    encoding = "1 0011110 00 1 00 101 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtau/x-d" {
    architecture = "aarch64";
    mnemonic = "fcvtau";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 00 101 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtau/x-h" {
    architecture = "aarch64";
    mnemonic = "fcvtau";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 00 101 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtps/w-s" {
    architecture = "aarch64";
    mnemonic = "fcvtps";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 01 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtps/w-d" {
    architecture = "aarch64";
    mnemonic = "fcvtps";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 01 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtps/w-h" {
    architecture = "aarch64";
    mnemonic = "fcvtps";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 01 000 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtps/x-s" {
    architecture = "aarch64";
    mnemonic = "fcvtps";
    operands = ["rd:x", "rn:s"];
    encoding = "1 0011110 00 1 01 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtps/x-d" {
    architecture = "aarch64";
    mnemonic = "fcvtps";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 01 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtps/x-h" {
    architecture = "aarch64";
    mnemonic = "fcvtps";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 01 000 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtpu/w-s" {
    architecture = "aarch64";
    mnemonic = "fcvtpu";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 01 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtpu/w-d" {
    architecture = "aarch64";
    mnemonic = "fcvtpu";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 01 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtpu/w-h" {
    architecture = "aarch64";
    mnemonic = "fcvtpu";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 01 001 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtpu/x-s" {
    architecture = "aarch64";
    mnemonic = "fcvtpu";
    operands = ["rd:x", "rn:s"];
    encoding = "1 0011110 00 1 01 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtpu/x-d" {
    architecture = "aarch64";
    mnemonic = "fcvtpu";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 01 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtpu/x-h" {
    architecture = "aarch64";
    mnemonic = "fcvtpu";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 01 001 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtms/w-s" {
    architecture = "aarch64";
    mnemonic = "fcvtms";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 10 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtms/w-d" {
    architecture = "aarch64";
    mnemonic = "fcvtms";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 10 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtms/w-h" {
    architecture = "aarch64";
    mnemonic = "fcvtms";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 10 000 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtms/x-s" {
    architecture = "aarch64";
    mnemonic = "fcvtms";
    operands = ["rd:x", "rn:s"];
    encoding = "1 0011110 00 1 10 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtms/x-d" {
    architecture = "aarch64";
    mnemonic = "fcvtms";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 10 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtms/x-h" {
    architecture = "aarch64";
    mnemonic = "fcvtms";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 10 000 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtmu/w-s" {
    architecture = "aarch64";
    mnemonic = "fcvtmu";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 10 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtmu/w-d" {
    architecture = "aarch64";
    mnemonic = "fcvtmu";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 10 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtmu/w-h" {
    architecture = "aarch64";
    mnemonic = "fcvtmu";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 10 001 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtmu/x-s" {
    architecture = "aarch64";
    mnemonic = "fcvtmu";
    operands = ["rd:x", "rn:s"];
    encoding = "1 0011110 00 1 10 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtmu/x-d" {
    architecture = "aarch64";
    mnemonic = "fcvtmu";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 10 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtmu/x-h" {
    architecture = "aarch64";
    mnemonic = "fcvtmu";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 10 001 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/w-s" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 11 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/w-d" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 11 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/w-h" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 11 000 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/x-s" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:x", "rn:s"];
    encoding = "1 0011110 00 1 11 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/x-d" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 11 000 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/x-h" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 11 000 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/w-s" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:w", "rn:s"];
    encoding = "0 0011110 00 1 11 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/w-d" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 11 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/w-h" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:w", "rn:h"];
    encoding = "0 0011110 11 1 11 001 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/x-s" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:x", "rn:s"];
    encoding = "1 0011110 00 1 11 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/x-d" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:x", "rn:d"];
    encoding = "1 0011110 01 1 11 001 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/x-h" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:x", "rn:h"];
    encoding = "1 0011110 11 1 11 001 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/s-w" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:s", "rn:w"];
    encoding = "0 0011110 00 1 00 010 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/d-w" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:d", "rn:w"];
    encoding = "0 0011110 01 1 00 010 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/h-w" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:h", "rn:w"];
    encoding = "0 0011110 11 1 00 010 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/s-x" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:s", "rn:x"];
    encoding = "1 0011110 00 1 00 010 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/d-x" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:d", "rn:x"];
    encoding = "1 0011110 01 1 00 010 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/h-x" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:h", "rn:x"];
    encoding = "1 0011110 11 1 00 010 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/s-w" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:s", "rn:w"];
    encoding = "0 0011110 00 1 00 011 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/d-w" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:d", "rn:w"];
    encoding = "0 0011110 01 1 00 011 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/h-w" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:h", "rn:w"];
    encoding = "0 0011110 11 1 00 011 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/s-x" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:s", "rn:x"];
    encoding = "1 0011110 00 1 00 011 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/d-x" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:d", "rn:x"];
    encoding = "1 0011110 01 1 00 011 000000 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/h-x" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:h", "rn:x"];
    encoding = "1 0011110 11 1 00 011 000000 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/w-s-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:w", "rn:s", "fbits:1..32"];
    encoding = "0 0011110 00 0 11 000 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/w-d-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:w", "rn:d", "fbits:1..32"];
    encoding = "0 0011110 01 0 11 000 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/w-h-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:w", "rn:h", "fbits:1..32"];
    encoding = "0 0011110 11 0 11 000 64-fbits:6 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/x-s-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:x", "rn:s", "fbits:1..64"];
    encoding = "1 0011110 00 0 11 000 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/x-d-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:x", "rn:d", "fbits:1..64"];
    encoding = "1 0011110 01 0 11 000 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/x-h-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:x", "rn:h", "fbits:1..64"];
    encoding = "1 0011110 11 0 11 000 64-fbits:6 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/w-s-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:w", "rn:s", "fbits:1..32"];
    encoding = "0 0011110 00 0 11 001 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/w-d-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:w", "rn:d", "fbits:1..32"];
    encoding = "0 0011110 01 0 11 001 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/w-h-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:w", "rn:h", "fbits:1..32"];
    encoding = "0 0011110 11 0 11 001 64-fbits:6 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/x-s-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:x", "rn:s", "fbits:1..64"];
    encoding = "1 0011110 00 0 11 001 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/x-d-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:x", "rn:d", "fbits:1..64"];
    encoding = "1 0011110 01 0 11 001 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/x-h-fixed" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:x", "rn:h", "fbits:1..64"];
    encoding = "1 0011110 11 0 11 001 64-fbits:6 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/s-w-fixed" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:s", "rn:w", "fbits:1..32"];
    encoding = "0 0011110 00 0 00 010 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/d-w-fixed" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:d", "rn:w", "fbits:1..32"];
    encoding = "0 0011110 01 0 00 010 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/h-w-fixed" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:h", "rn:w", "fbits:1..32"];
    encoding = "0 0011110 11 0 00 010 64-fbits:6 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/s-x-fixed" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:s", "rn:x", "fbits:1..64"];
    encoding = "1 0011110 00 0 00 010 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/d-x-fixed" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:d", "rn:x", "fbits:1..64"];
    encoding = "1 0011110 01 0 00 010 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/h-x-fixed" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:h", "rn:x", "fbits:1..64"];
    encoding = "1 0011110 11 0 00 010 64-fbits:6 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/s-w-fixed" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:s", "rn:w", "fbits:1..32"];
    encoding = "0 0011110 00 0 00 011 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/d-w-fixed" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:d", "rn:w", "fbits:1..32"];
    encoding = "0 0011110 01 0 00 011 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/h-w-fixed" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:h", "rn:w", "fbits:1..32"];
    encoding = "0 0011110 11 0 00 011 64-fbits:6 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/s-x-fixed" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:s", "rn:x", "fbits:1..64"];
    encoding = "1 0011110 00 0 00 011 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/d-x-fixed" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:d", "rn:x", "fbits:1..64"];
    encoding = "1 0011110 01 0 00 011 64-fbits:6 rn:5 rd:5";
    features = ["fp"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/h-x-fixed" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:h", "rn:x", "fbits:1..64"];
    encoding = "1 0011110 11 0 00 011 64-fbits:6 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fjcvtzs" {
    architecture = "aarch64";
    operands = ["rd:w", "rn:d"];
    encoding = "0 0011110 01 1 11 110 000000 rn:5 rd:5";
    features = ["jscvt"];
    reads = ["rn"];
    writes = ["rd", "nzcv", "fpsr"];
}

# Advanced SIMD: arithmetic, logic, comparisons, and shifts of vectors by
# arrangement; conversions, narrowing, and widening; copies between lanes
# and registers; reductions; immediates; and loads and stores of one
# register at an element's alignment. The `lane_` operands are lanes such
# as v0.s[1], and the `list_` ones lists of one register such as {v0.4s}.

instruction "add/v8b" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/v16b" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/v4h" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 0 01110 01 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/v8h" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 0 01110 01 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/v2s" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/v4s" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 10 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "add/v2d" {
    architecture = "aarch64";
    mnemonic = "add";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 11 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "urhadd/v8b" {
    architecture = "aarch64";
    mnemonic = "urhadd";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "0 0 1 01110 00 1 rm:5 00010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "urhadd/v16b" {
    architecture = "aarch64";
    mnemonic = "urhadd";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "0 1 1 01110 00 1 rm:5 00010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "urhadd/v4h" {
    architecture = "aarch64";
    mnemonic = "urhadd";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "0 0 1 01110 01 1 rm:5 00010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "urhadd/v8h" {
    architecture = "aarch64";
    mnemonic = "urhadd";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "0 1 1 01110 01 1 rm:5 00010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "urhadd/v2s" {
    architecture = "aarch64";
    mnemonic = "urhadd";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "0 0 1 01110 10 1 rm:5 00010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "urhadd/v4s" {
    architecture = "aarch64";
    mnemonic = "urhadd";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "0 1 1 01110 10 1 rm:5 00010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sabd/v8b" {
    architecture = "aarch64";
    mnemonic = "sabd";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "0 0 0 01110 00 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sabd/v16b" {
    architecture = "aarch64";
    mnemonic = "sabd";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "0 1 0 01110 00 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sabd/v4h" {
    architecture = "aarch64";
    mnemonic = "sabd";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "0 0 0 01110 01 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sabd/v8h" {
    architecture = "aarch64";
    mnemonic = "sabd";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "0 1 0 01110 01 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sabd/v2s" {
    architecture = "aarch64";
    mnemonic = "sabd";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "0 0 0 01110 10 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sabd/v4s" {
    architecture = "aarch64";
    mnemonic = "sabd";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "0 1 0 01110 10 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uabd/v8b" {
    architecture = "aarch64";
    mnemonic = "uabd";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "0 0 1 01110 00 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uabd/v16b" {
    architecture = "aarch64";
    mnemonic = "uabd";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "0 1 1 01110 00 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uabd/v4h" {
    architecture = "aarch64";
    mnemonic = "uabd";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "0 0 1 01110 01 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uabd/v8h" {
    architecture = "aarch64";
    mnemonic = "uabd";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "0 1 1 01110 01 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uabd/v2s" {
    architecture = "aarch64";
    mnemonic = "uabd";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "0 0 1 01110 10 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uabd/v4s" {
    architecture = "aarch64";
    mnemonic = "uabd";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "0 1 1 01110 10 1 rm:5 01110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/v8b" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 00 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/v16b" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 00 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/v4h" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 1 01110 01 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/v8h" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 1 01110 01 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/v2s" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 10 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/v4s" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 10 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sub/v2d" {
    architecture = "aarch64";
    mnemonic = "sub";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 1 01110 11 1 rm:5 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mul/v8b" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 10011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mul/v16b" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 10011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mul/v4h" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 0 01110 01 1 rm:5 10011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mul/v8h" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 0 01110 01 1 rm:5 10011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mul/v2s" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 10011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mul/v4s" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 10 1 rm:5 10011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmeq/v8b" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 00 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmeq/v16b" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 00 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmeq/v4h" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 1 01110 01 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmeq/v8h" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 1 01110 01 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmeq/v2s" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 10 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmeq/v4s" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 10 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmeq/v2d" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 1 01110 11 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmgt/v8b" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmgt/v16b" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmgt/v4h" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 0 01110 01 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmgt/v8h" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 0 01110 01 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmgt/v2s" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmgt/v4s" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 10 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmgt/v2d" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 11 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmge/v8b" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmge/v16b" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmge/v4h" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 0 01110 01 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmge/v8h" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 0 01110 01 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmge/v2s" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmge/v4s" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 10 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmge/v2d" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 11 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhi/v8b" {
    architecture = "aarch64";
    mnemonic = "cmhi";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 00 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhi/v16b" {
    architecture = "aarch64";
    mnemonic = "cmhi";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 00 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhi/v4h" {
    architecture = "aarch64";
    mnemonic = "cmhi";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 1 01110 01 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhi/v8h" {
    architecture = "aarch64";
    mnemonic = "cmhi";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 1 01110 01 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhi/v2s" {
    architecture = "aarch64";
    mnemonic = "cmhi";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 10 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhi/v4s" {
    architecture = "aarch64";
    mnemonic = "cmhi";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 10 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhi/v2d" {
    architecture = "aarch64";
    mnemonic = "cmhi";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 1 01110 11 1 rm:5 00110 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhs/v8b" {
    architecture = "aarch64";
    mnemonic = "cmhs";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 00 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhs/v16b" {
    architecture = "aarch64";
    mnemonic = "cmhs";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 00 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhs/v4h" {
    architecture = "aarch64";
    mnemonic = "cmhs";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 1 01110 01 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhs/v8h" {
    architecture = "aarch64";
    mnemonic = "cmhs";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 1 01110 01 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhs/v2s" {
    architecture = "aarch64";
    mnemonic = "cmhs";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 10 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhs/v4s" {
    architecture = "aarch64";
    mnemonic = "cmhs";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 10 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmhs/v2d" {
    architecture = "aarch64";
    mnemonic = "cmhs";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 1 01110 11 1 rm:5 00111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmtst/v8b" {
    architecture = "aarch64";
    mnemonic = "cmtst";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmtst/v16b" {
    architecture = "aarch64";
    mnemonic = "cmtst";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmtst/v4h" {
    architecture = "aarch64";
    mnemonic = "cmtst";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 0 01110 01 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmtst/v8h" {
    architecture = "aarch64";
    mnemonic = "cmtst";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 0 01110 01 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmtst/v2s" {
    architecture = "aarch64";
    mnemonic = "cmtst";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmtst/v4s" {
    architecture = "aarch64";
    mnemonic = "cmtst";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 10 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "cmtst/v2d" {
    architecture = "aarch64";
    mnemonic = "cmtst";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 11 1 rm:5 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sshl/v8b" {
    architecture = "aarch64";
    mnemonic = "sshl";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sshl/v16b" {
    architecture = "aarch64";
    mnemonic = "sshl";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sshl/v4h" {
    architecture = "aarch64";
    mnemonic = "sshl";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 0 01110 01 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sshl/v8h" {
    architecture = "aarch64";
    mnemonic = "sshl";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 0 01110 01 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sshl/v2s" {
    architecture = "aarch64";
    mnemonic = "sshl";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sshl/v4s" {
    architecture = "aarch64";
    mnemonic = "sshl";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 10 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sshl/v2d" {
    architecture = "aarch64";
    mnemonic = "sshl";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 11 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "ushl/v8b" {
    architecture = "aarch64";
    mnemonic = "ushl";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 00 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "ushl/v16b" {
    architecture = "aarch64";
    mnemonic = "ushl";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 00 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "ushl/v4h" {
    architecture = "aarch64";
    mnemonic = "ushl";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 1 01110 01 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "ushl/v8h" {
    architecture = "aarch64";
    mnemonic = "ushl";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 1 01110 01 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "ushl/v2s" {
    architecture = "aarch64";
    mnemonic = "ushl";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 10 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "ushl/v4s" {
    architecture = "aarch64";
    mnemonic = "ushl";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 10 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "ushl/v2d" {
    architecture = "aarch64";
    mnemonic = "ushl";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 1 01110 11 1 rm:5 01000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "addp/v8b" {
    architecture = "aarch64";
    mnemonic = "addp";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 10111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "addp/v16b" {
    architecture = "aarch64";
    mnemonic = "addp";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 10111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "addp/v4h" {
    architecture = "aarch64";
    mnemonic = "addp";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 0 01110 01 1 rm:5 10111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "addp/v8h" {
    architecture = "aarch64";
    mnemonic = "addp";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 0 01110 01 1 rm:5 10111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "addp/v2s" {
    architecture = "aarch64";
    mnemonic = "addp";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 10111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "addp/v4s" {
    architecture = "aarch64";
    mnemonic = "addp";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 10 1 rm:5 10111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "addp/v2d" {
    architecture = "aarch64";
    mnemonic = "addp";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 11 1 rm:5 10111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umaxp/v8b" {
    architecture = "aarch64";
    mnemonic = "umaxp";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 00 1 rm:5 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umaxp/v16b" {
    architecture = "aarch64";
    mnemonic = "umaxp";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 00 1 rm:5 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umaxp/v4h" {
    architecture = "aarch64";
    mnemonic = "umaxp";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 1 01110 01 1 rm:5 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umaxp/v8h" {
    architecture = "aarch64";
    mnemonic = "umaxp";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 1 01110 01 1 rm:5 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umaxp/v2s" {
    architecture = "aarch64";
    mnemonic = "umaxp";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 10 1 rm:5 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umaxp/v4s" {
    architecture = "aarch64";
    mnemonic = "umaxp";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 10 1 rm:5 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mla/v8b" {
    architecture = "aarch64";
    mnemonic = "mla";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mla/v16b" {
    architecture = "aarch64";
    mnemonic = "mla";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mla/v4h" {
    architecture = "aarch64";
    mnemonic = "mla";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 0 01110 01 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mla/v8h" {
    architecture = "aarch64";
    mnemonic = "mla";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 0 01110 01 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mla/v2s" {
    architecture = "aarch64";
    mnemonic = "mla";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smull/v8h-v8b" {
    architecture = "aarch64";
    mnemonic = "smull";
    operands = ["rd:v8h", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110001 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uaddlp/v8h" {
    architecture = "aarch64";
    mnemonic = "uaddlp";
    operands = ["rd:v8h", "rn:v16b"];
    encoding = "0110111000100000001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uaddlp/v4s" {
    architecture = "aarch64";
    mnemonic = "uaddlp";
    operands = ["rd:v4s", "rn:v8h"];
    encoding = "0110111001100000001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "smull/v4s-v4h" {
    architecture = "aarch64";
    mnemonic = "smull";
    operands = ["rd:v4s", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smull2/v4s-v8h" {
    architecture = "aarch64";
    mnemonic = "smull2";
    operands = ["rd:v4s", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110011 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smull/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "smull";
    operands = ["rd:v2d", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umull/v8h-v8b" {
    architecture = "aarch64";
    mnemonic = "umull";
    operands = ["rd:v8h", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00101110001 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umull/v4s-v4h" {
    architecture = "aarch64";
    mnemonic = "umull";
    operands = ["rd:v4s", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00101110011 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umull/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "umull";
    operands = ["rd:v2d", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00101110101 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smlal/v8h-v8b" {
    architecture = "aarch64";
    mnemonic = "smlal";
    operands = ["rd:v8h", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110001 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlal/v4s-v4h" {
    architecture = "aarch64";
    mnemonic = "smlal";
    operands = ["rd:v4s", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlal/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "smlal";
    operands = ["rd:v2d", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlal/v8h-v8b" {
    architecture = "aarch64";
    mnemonic = "umlal";
    operands = ["rd:v8h", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00101110001 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlal/v4s-v4h" {
    architecture = "aarch64";
    mnemonic = "umlal";
    operands = ["rd:v4s", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00101110011 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlal/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "umlal";
    operands = ["rd:v2d", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00101110101 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlsl/v8h-v8b" {
    architecture = "aarch64";
    mnemonic = "smlsl";
    operands = ["rd:v8h", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110001 rm:5 101000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlsl/v4s-v4h" {
    architecture = "aarch64";
    mnemonic = "smlsl";
    operands = ["rd:v4s", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 101000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlsl/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "smlsl";
    operands = ["rd:v2d", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 101000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlsl/v8h-v8b" {
    architecture = "aarch64";
    mnemonic = "umlsl";
    operands = ["rd:v8h", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00101110001 rm:5 101000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlsl/v4s-v4h" {
    architecture = "aarch64";
    mnemonic = "umlsl";
    operands = ["rd:v4s", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00101110011 rm:5 101000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlsl/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "umlsl";
    operands = ["rd:v2d", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00101110101 rm:5 101000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mla/v4s" {
    architecture = "aarch64";
    mnemonic = "mla";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 10 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mls/v8b" {
    architecture = "aarch64";
    mnemonic = "mls";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 00 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mls/v16b" {
    architecture = "aarch64";
    mnemonic = "mls";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 00 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mls/v4h" {
    architecture = "aarch64";
    mnemonic = "mls";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 1 01110 01 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mls/v8h" {
    architecture = "aarch64";
    mnemonic = "mls";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 1 01110 01 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mls/v2s" {
    architecture = "aarch64";
    mnemonic = "mls";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 10 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mls/v4s" {
    architecture = "aarch64";
    mnemonic = "mls";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 10 1 rm:5 10010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "and/v8b" {
    architecture = "aarch64";
    mnemonic = "and";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "and/v16b" {
    architecture = "aarch64";
    mnemonic = "and";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "bic/v8b" {
    architecture = "aarch64";
    mnemonic = "bic";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 01 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "bic/v16b" {
    architecture = "aarch64";
    mnemonic = "bic";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 01 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "orr/v8b" {
    architecture = "aarch64";
    mnemonic = "orr";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 10 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "orr/v16b" {
    architecture = "aarch64";
    mnemonic = "orr";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 10 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "orn/v8b" {
    architecture = "aarch64";
    mnemonic = "orn";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 11 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "orn/v16b" {
    architecture = "aarch64";
    mnemonic = "orn";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 11 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "eor/v8b" {
    architecture = "aarch64";
    mnemonic = "eor";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 00 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "eor/v16b" {
    architecture = "aarch64";
    mnemonic = "eor";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 00 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "bsl/v8b" {
    architecture = "aarch64";
    mnemonic = "bsl";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 01 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "bsl/v16b" {
    architecture = "aarch64";
    mnemonic = "bsl";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 01 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "bit/v8b" {
    architecture = "aarch64";
    mnemonic = "bit";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 10 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "bit/v16b" {
    architecture = "aarch64";
    mnemonic = "bit";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 10 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "bif/v8b" {
    architecture = "aarch64";
    mnemonic = "bif";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 11 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "bif/v16b" {
    architecture = "aarch64";
    mnemonic = "bif";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 11 1 rm:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mov/v8b" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:v8b", "rn:v8b"];
    encoding = "0 0 0 01110 10 1 rn:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "mov/v16b" {
    architecture = "aarch64";
    mnemonic = "mov";
    operands = ["rd:v16b", "rn:v16b"];
    encoding = "0 1 0 01110 10 1 rn:5 00011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fadd/v2s" {
    architecture = "aarch64";
    mnemonic = "fadd";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 0 0 1 rm:5 11010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fadd/v4s" {
    architecture = "aarch64";
    mnemonic = "fadd";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 0 0 1 rm:5 11010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fadd/v2d" {
    architecture = "aarch64";
    mnemonic = "fadd";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 0 1 1 rm:5 11010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsub/v2s" {
    architecture = "aarch64";
    mnemonic = "fsub";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 1 0 1 rm:5 11010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsub/v4s" {
    architecture = "aarch64";
    mnemonic = "fsub";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 1 0 1 rm:5 11010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsub/v2d" {
    architecture = "aarch64";
    mnemonic = "fsub";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 1 1 1 rm:5 11010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/v2s" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 0 0 1 rm:5 11011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/v4s" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 0 0 1 rm:5 11011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/v2d" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 1 01110 0 1 1 rm:5 11011 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fdiv/v2s" {
    architecture = "aarch64";
    mnemonic = "fdiv";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 0 0 1 rm:5 11111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fdiv/v4s" {
    architecture = "aarch64";
    mnemonic = "fdiv";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 0 0 1 rm:5 11111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fdiv/v2d" {
    architecture = "aarch64";
    mnemonic = "fdiv";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 1 01110 0 1 1 rm:5 11111 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmeq/v2s" {
    architecture = "aarch64";
    mnemonic = "fcmeq";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 0 0 1 rm:5 11100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmeq/v4s" {
    architecture = "aarch64";
    mnemonic = "fcmeq";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 0 0 1 rm:5 11100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmeq/v2d" {
    architecture = "aarch64";
    mnemonic = "fcmeq";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 0 1 1 rm:5 11100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmge/v2s" {
    architecture = "aarch64";
    mnemonic = "fcmge";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 0 0 1 rm:5 11100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmge/v4s" {
    architecture = "aarch64";
    mnemonic = "fcmge";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 0 0 1 rm:5 11100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmge/v2d" {
    architecture = "aarch64";
    mnemonic = "fcmge";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 1 01110 0 1 1 rm:5 11100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmgt/v2s" {
    architecture = "aarch64";
    mnemonic = "fcmgt";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 1 0 1 rm:5 11100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmgt/v4s" {
    architecture = "aarch64";
    mnemonic = "fcmgt";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 1 0 1 rm:5 11100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmgt/v2d" {
    architecture = "aarch64";
    mnemonic = "fcmgt";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 1 01110 1 1 1 rm:5 11100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmla/v2s" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 0 0 1 rm:5 11001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmla/v4s" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 0 0 1 rm:5 11001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmla/v2d" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 0 1 1 rm:5 11001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/v2s" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 1 0 1 rm:5 11001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/v4s" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 1 0 1 rm:5 11001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/v2d" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 1 1 1 rm:5 11001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmaxnm/v2s" {
    architecture = "aarch64";
    mnemonic = "fmaxnm";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 0 0 1 rm:5 11000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmaxnm/v4s" {
    architecture = "aarch64";
    mnemonic = "fmaxnm";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 0 0 1 rm:5 11000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmaxnm/v2d" {
    architecture = "aarch64";
    mnemonic = "fmaxnm";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 0 1 1 rm:5 11000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fminnm/v2s" {
    architecture = "aarch64";
    mnemonic = "fminnm";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 1 0 1 rm:5 11000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fminnm/v4s" {
    architecture = "aarch64";
    mnemonic = "fminnm";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 1 0 1 rm:5 11000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fminnm/v2d" {
    architecture = "aarch64";
    mnemonic = "fminnm";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 0 01110 1 1 1 rm:5 11000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "faddp/v2s" {
    architecture = "aarch64";
    mnemonic = "faddp";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 0 0 1 rm:5 11010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "faddp/v4s" {
    architecture = "aarch64";
    mnemonic = "faddp";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 0 0 1 rm:5 11010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "faddp/v2d" {
    architecture = "aarch64";
    mnemonic = "faddp";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    encoding = "0 1 1 01110 0 1 1 rm:5 11010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "neg/v8b" {
    architecture = "aarch64";
    mnemonic = "neg";
    operands = ["rd:v8b", "rn:v8b"];
    encoding = "0 0 1 01110 00 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "neg/v16b" {
    architecture = "aarch64";
    mnemonic = "neg";
    operands = ["rd:v16b", "rn:v16b"];
    encoding = "0 1 1 01110 00 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "neg/v4h" {
    architecture = "aarch64";
    mnemonic = "neg";
    operands = ["rd:v4h", "rn:v4h"];
    encoding = "0 0 1 01110 01 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "neg/v8h" {
    architecture = "aarch64";
    mnemonic = "neg";
    operands = ["rd:v8h", "rn:v8h"];
    encoding = "0 1 1 01110 01 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "neg/v2s" {
    architecture = "aarch64";
    mnemonic = "neg";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "0 0 1 01110 10 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "neg/v4s" {
    architecture = "aarch64";
    mnemonic = "neg";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "0 1 1 01110 10 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "neg/v2d" {
    architecture = "aarch64";
    mnemonic = "neg";
    operands = ["rd:v2d", "rn:v2d"];
    encoding = "0 1 1 01110 11 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "abs/v8b" {
    architecture = "aarch64";
    mnemonic = "abs";
    operands = ["rd:v8b", "rn:v8b"];
    encoding = "0 0 0 01110 00 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "abs/v16b" {
    architecture = "aarch64";
    mnemonic = "abs";
    operands = ["rd:v16b", "rn:v16b"];
    encoding = "0 1 0 01110 00 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "abs/v4h" {
    architecture = "aarch64";
    mnemonic = "abs";
    operands = ["rd:v4h", "rn:v4h"];
    encoding = "0 0 0 01110 01 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "abs/v8h" {
    architecture = "aarch64";
    mnemonic = "abs";
    operands = ["rd:v8h", "rn:v8h"];
    encoding = "0 1 0 01110 01 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "abs/v2s" {
    architecture = "aarch64";
    mnemonic = "abs";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "0 0 0 01110 10 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "abs/v4s" {
    architecture = "aarch64";
    mnemonic = "abs";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "0 1 0 01110 10 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "abs/v2d" {
    architecture = "aarch64";
    mnemonic = "abs";
    operands = ["rd:v2d", "rn:v2d"];
    encoding = "0 1 0 01110 11 10000 01011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmgt/v8b-zero" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v8b", "rn:v8b", "zero:0..0"];
    encoding = "0 0 0 01110 00 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmgt/v16b-zero" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v16b", "rn:v16b", "zero:0..0"];
    encoding = "0 1 0 01110 00 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmgt/v4h-zero" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v4h", "rn:v4h", "zero:0..0"];
    encoding = "0 0 0 01110 01 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmgt/v8h-zero" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v8h", "rn:v8h", "zero:0..0"];
    encoding = "0 1 0 01110 01 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmgt/v2s-zero" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v2s", "rn:v2s", "zero:0..0"];
    encoding = "0 0 0 01110 10 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmgt/v4s-zero" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v4s", "rn:v4s", "zero:0..0"];
    encoding = "0 1 0 01110 10 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmgt/v2d-zero" {
    architecture = "aarch64";
    mnemonic = "cmgt";
    operands = ["rd:v2d", "rn:v2d", "zero:0..0"];
    encoding = "0 1 0 01110 11 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmeq/v8b-zero" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v8b", "rn:v8b", "zero:0..0"];
    encoding = "0 0 0 01110 00 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmeq/v16b-zero" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v16b", "rn:v16b", "zero:0..0"];
    encoding = "0 1 0 01110 00 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmeq/v4h-zero" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v4h", "rn:v4h", "zero:0..0"];
    encoding = "0 0 0 01110 01 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmeq/v8h-zero" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v8h", "rn:v8h", "zero:0..0"];
    encoding = "0 1 0 01110 01 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmeq/v2s-zero" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v2s", "rn:v2s", "zero:0..0"];
    encoding = "0 0 0 01110 10 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmeq/v4s-zero" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v4s", "rn:v4s", "zero:0..0"];
    encoding = "0 1 0 01110 10 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmeq/v2d-zero" {
    architecture = "aarch64";
    mnemonic = "cmeq";
    operands = ["rd:v2d", "rn:v2d", "zero:0..0"];
    encoding = "0 1 0 01110 11 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmlt/v8b-zero" {
    architecture = "aarch64";
    mnemonic = "cmlt";
    operands = ["rd:v8b", "rn:v8b", "zero:0..0"];
    encoding = "0 0 0 01110 00 10000 01010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmlt/v16b-zero" {
    architecture = "aarch64";
    mnemonic = "cmlt";
    operands = ["rd:v16b", "rn:v16b", "zero:0..0"];
    encoding = "0 1 0 01110 00 10000 01010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmlt/v4h-zero" {
    architecture = "aarch64";
    mnemonic = "cmlt";
    operands = ["rd:v4h", "rn:v4h", "zero:0..0"];
    encoding = "0 0 0 01110 01 10000 01010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmlt/v8h-zero" {
    architecture = "aarch64";
    mnemonic = "cmlt";
    operands = ["rd:v8h", "rn:v8h", "zero:0..0"];
    encoding = "0 1 0 01110 01 10000 01010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmlt/v2s-zero" {
    architecture = "aarch64";
    mnemonic = "cmlt";
    operands = ["rd:v2s", "rn:v2s", "zero:0..0"];
    encoding = "0 0 0 01110 10 10000 01010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmlt/v4s-zero" {
    architecture = "aarch64";
    mnemonic = "cmlt";
    operands = ["rd:v4s", "rn:v4s", "zero:0..0"];
    encoding = "0 1 0 01110 10 10000 01010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmlt/v2d-zero" {
    architecture = "aarch64";
    mnemonic = "cmlt";
    operands = ["rd:v2d", "rn:v2d", "zero:0..0"];
    encoding = "0 1 0 01110 11 10000 01010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmge/v8b-zero" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v8b", "rn:v8b", "zero:0..0"];
    encoding = "0 0 1 01110 00 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmge/v16b-zero" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v16b", "rn:v16b", "zero:0..0"];
    encoding = "0 1 1 01110 00 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmge/v4h-zero" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v4h", "rn:v4h", "zero:0..0"];
    encoding = "0 0 1 01110 01 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmge/v8h-zero" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v8h", "rn:v8h", "zero:0..0"];
    encoding = "0 1 1 01110 01 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmge/v2s-zero" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v2s", "rn:v2s", "zero:0..0"];
    encoding = "0 0 1 01110 10 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmge/v4s-zero" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v4s", "rn:v4s", "zero:0..0"];
    encoding = "0 1 1 01110 10 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmge/v2d-zero" {
    architecture = "aarch64";
    mnemonic = "cmge";
    operands = ["rd:v2d", "rn:v2d", "zero:0..0"];
    encoding = "0 1 1 01110 11 10000 01000 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmle/v8b-zero" {
    architecture = "aarch64";
    mnemonic = "cmle";
    operands = ["rd:v8b", "rn:v8b", "zero:0..0"];
    encoding = "0 0 1 01110 00 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmle/v16b-zero" {
    architecture = "aarch64";
    mnemonic = "cmle";
    operands = ["rd:v16b", "rn:v16b", "zero:0..0"];
    encoding = "0 1 1 01110 00 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmle/v4h-zero" {
    architecture = "aarch64";
    mnemonic = "cmle";
    operands = ["rd:v4h", "rn:v4h", "zero:0..0"];
    encoding = "0 0 1 01110 01 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmle/v8h-zero" {
    architecture = "aarch64";
    mnemonic = "cmle";
    operands = ["rd:v8h", "rn:v8h", "zero:0..0"];
    encoding = "0 1 1 01110 01 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmle/v2s-zero" {
    architecture = "aarch64";
    mnemonic = "cmle";
    operands = ["rd:v2s", "rn:v2s", "zero:0..0"];
    encoding = "0 0 1 01110 10 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmle/v4s-zero" {
    architecture = "aarch64";
    mnemonic = "cmle";
    operands = ["rd:v4s", "rn:v4s", "zero:0..0"];
    encoding = "0 1 1 01110 10 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "cmle/v2d-zero" {
    architecture = "aarch64";
    mnemonic = "cmle";
    operands = ["rd:v2d", "rn:v2d", "zero:0..0"];
    encoding = "0 1 1 01110 11 10000 01001 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "not/v8b" {
    architecture = "aarch64";
    mnemonic = "not";
    operands = ["rd:v8b", "rn:v8b"];
    encoding = "0 0 1 01110 00 10000 00101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "not/v16b" {
    architecture = "aarch64";
    mnemonic = "not";
    operands = ["rd:v16b", "rn:v16b"];
    encoding = "0 1 1 01110 00 10000 00101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "fneg/v2s" {
    architecture = "aarch64";
    mnemonic = "fneg";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "0 0 1 01110 1 0 10000 01111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fneg/v4s" {
    architecture = "aarch64";
    mnemonic = "fneg";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "0 1 1 01110 1 0 10000 01111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fneg/v2d" {
    architecture = "aarch64";
    mnemonic = "fneg";
    operands = ["rd:v2d", "rn:v2d"];
    encoding = "0 1 1 01110 1 1 10000 01111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fabs/v2s" {
    architecture = "aarch64";
    mnemonic = "fabs";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "0 0 0 01110 1 0 10000 01111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fabs/v4s" {
    architecture = "aarch64";
    mnemonic = "fabs";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "0 1 0 01110 1 0 10000 01111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fabs/v2d" {
    architecture = "aarch64";
    mnemonic = "fabs";
    operands = ["rd:v2d", "rn:v2d"];
    encoding = "0 1 0 01110 1 1 10000 01111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsqrt/v2s" {
    architecture = "aarch64";
    mnemonic = "fsqrt";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "0 0 1 01110 1 0 10000 11111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsqrt/v4s" {
    architecture = "aarch64";
    mnemonic = "fsqrt";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "0 1 1 01110 1 0 10000 11111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fsqrt/v2d" {
    architecture = "aarch64";
    mnemonic = "fsqrt";
    operands = ["rd:v2d", "rn:v2d"];
    encoding = "0 1 1 01110 1 1 10000 11111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/v2s" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "0 0 0 01110 0 0 10000 11101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/v4s" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "0 1 0 01110 0 0 10000 11101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "scvtf/v2d" {
    architecture = "aarch64";
    mnemonic = "scvtf";
    operands = ["rd:v2d", "rn:v2d"];
    encoding = "0 1 0 01110 0 1 10000 11101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/v2s" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "0 0 1 01110 0 0 10000 11101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/v4s" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "0 1 1 01110 0 0 10000 11101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ucvtf/v2d" {
    architecture = "aarch64";
    mnemonic = "ucvtf";
    operands = ["rd:v2d", "rn:v2d"];
    encoding = "0 1 1 01110 0 1 10000 11101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/v2s" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "0 0 0 01110 1 0 10000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/v4s" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "0 1 0 01110 1 0 10000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzs/v2d" {
    architecture = "aarch64";
    mnemonic = "fcvtzs";
    operands = ["rd:v2d", "rn:v2d"];
    encoding = "0 1 0 01110 1 1 10000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/v2s" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:v2s", "rn:v2s"];
    encoding = "0 0 1 01110 1 0 10000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/v4s" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:v4s", "rn:v4s"];
    encoding = "0 1 1 01110 1 0 10000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtzu/v2d" {
    architecture = "aarch64";
    mnemonic = "fcvtzu";
    operands = ["rd:v2d", "rn:v2d"];
    encoding = "0 1 1 01110 1 1 10000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmeq/v2s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmeq";
    operands = ["rd:v2s", "rn:v2s", "zero:fzero"];
    encoding = "0 0 0 01110 1 0 10000 01101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmeq/v4s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmeq";
    operands = ["rd:v4s", "rn:v4s", "zero:fzero"];
    encoding = "0 1 0 01110 1 0 10000 01101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmeq/v2d-zero" {
    architecture = "aarch64";
    mnemonic = "fcmeq";
    operands = ["rd:v2d", "rn:v2d", "zero:fzero"];
    encoding = "0 1 0 01110 1 1 10000 01101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmgt/v2s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmgt";
    operands = ["rd:v2s", "rn:v2s", "zero:fzero"];
    encoding = "0 0 0 01110 1 0 10000 01100 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmgt/v4s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmgt";
    operands = ["rd:v4s", "rn:v4s", "zero:fzero"];
    encoding = "0 1 0 01110 1 0 10000 01100 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmgt/v2d-zero" {
    architecture = "aarch64";
    mnemonic = "fcmgt";
    operands = ["rd:v2d", "rn:v2d", "zero:fzero"];
    encoding = "0 1 0 01110 1 1 10000 01100 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmge/v2s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmge";
    operands = ["rd:v2s", "rn:v2s", "zero:fzero"];
    encoding = "0 0 1 01110 1 0 10000 01100 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmge/v4s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmge";
    operands = ["rd:v4s", "rn:v4s", "zero:fzero"];
    encoding = "0 1 1 01110 1 0 10000 01100 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmge/v2d-zero" {
    architecture = "aarch64";
    mnemonic = "fcmge";
    operands = ["rd:v2d", "rn:v2d", "zero:fzero"];
    encoding = "0 1 1 01110 1 1 10000 01100 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmle/v2s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmle";
    operands = ["rd:v2s", "rn:v2s", "zero:fzero"];
    encoding = "0 0 1 01110 1 0 10000 01101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmle/v4s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmle";
    operands = ["rd:v4s", "rn:v4s", "zero:fzero"];
    encoding = "0 1 1 01110 1 0 10000 01101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmle/v2d-zero" {
    architecture = "aarch64";
    mnemonic = "fcmle";
    operands = ["rd:v2d", "rn:v2d", "zero:fzero"];
    encoding = "0 1 1 01110 1 1 10000 01101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmlt/v2s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmlt";
    operands = ["rd:v2s", "rn:v2s", "zero:fzero"];
    encoding = "0 0 0 01110 1 0 10000 01110 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmlt/v4s-zero" {
    architecture = "aarch64";
    mnemonic = "fcmlt";
    operands = ["rd:v4s", "rn:v4s", "zero:fzero"];
    encoding = "0 1 0 01110 1 0 10000 01110 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmlt/v2d-zero" {
    architecture = "aarch64";
    mnemonic = "fcmlt";
    operands = ["rd:v2d", "rn:v2d", "zero:fzero"];
    encoding = "0 1 0 01110 1 1 10000 01110 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtl/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "fcvtl";
    operands = ["rd:v2d", "rn:v2s"];
    encoding = "0 0 0 01110 0 1 10000 10111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtl2/v2d-v4s" {
    architecture = "aarch64";
    mnemonic = "fcvtl2";
    operands = ["rd:v2d", "rn:v4s"];
    encoding = "0 1 0 01110 0 1 10000 10111 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtn/v2s-v2d" {
    architecture = "aarch64";
    mnemonic = "fcvtn";
    operands = ["rd:v2s", "rn:v2d"];
    encoding = "0 0 0 01110 0 1 10000 10110 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcvtn2/v4s-v2d" {
    architecture = "aarch64";
    mnemonic = "fcvtn2";
    operands = ["rd:v4s", "rn:v2d"];
    encoding = "0 1 0 01110 0 1 10000 10110 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
    keeps = ["rd"];
}

instruction "xtn/v8b-v8h" {
    architecture = "aarch64";
    mnemonic = "xtn";
    operands = ["rd:v8b", "rn:v8h"];
    encoding = "0 0 0 01110 00 10000 10010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "xtn/v4h-v4s" {
    architecture = "aarch64";
    mnemonic = "xtn";
    operands = ["rd:v4h", "rn:v4s"];
    encoding = "0 0 0 01110 01 10000 10010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "xtn/v2s-v2d" {
    architecture = "aarch64";
    mnemonic = "xtn";
    operands = ["rd:v2s", "rn:v2d"];
    encoding = "0 0 0 01110 10 10000 10010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "xtn2/v16b-v8h" {
    architecture = "aarch64";
    mnemonic = "xtn2";
    operands = ["rd:v16b", "rn:v8h"];
    encoding = "0 1 0 01110 00 10000 10010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "xtn2/v8h-v4s" {
    architecture = "aarch64";
    mnemonic = "xtn2";
    operands = ["rd:v8h", "rn:v4s"];
    encoding = "0 1 0 01110 01 10000 10010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "xtn2/v4s-v2d" {
    architecture = "aarch64";
    mnemonic = "xtn2";
    operands = ["rd:v4s", "rn:v2d"];
    encoding = "0 1 0 01110 10 10000 10010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "ushll/v8h-v8b" {
    architecture = "aarch64";
    mnemonic = "ushll";
    operands = ["rd:v8h", "rn:v8b", "amount:0..7"];
    builtin = false;
    encoding = "0 0 1 011110 8+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushll/v4s-v4h" {
    architecture = "aarch64";
    mnemonic = "ushll";
    operands = ["rd:v4s", "rn:v4h", "amount:0..15"];
    builtin = false;
    encoding = "0 0 1 011110 16+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushll/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "ushll";
    operands = ["rd:v2d", "rn:v2s", "amount:0..31"];
    builtin = false;
    encoding = "0 0 1 011110 32+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushll2/v8h-v16b" {
    architecture = "aarch64";
    mnemonic = "ushll2";
    operands = ["rd:v8h", "rn:v16b", "amount:0..7"];
    builtin = false;
    encoding = "0 1 1 011110 8+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushll2/v4s-v8h" {
    architecture = "aarch64";
    mnemonic = "ushll2";
    operands = ["rd:v4s", "rn:v8h", "amount:0..15"];
    builtin = false;
    encoding = "0 1 1 011110 16+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushll2/v2d-v4s" {
    architecture = "aarch64";
    mnemonic = "ushll2";
    operands = ["rd:v2d", "rn:v4s", "amount:0..31"];
    builtin = false;
    encoding = "0 1 1 011110 32+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshll/v8h-v8b" {
    architecture = "aarch64";
    mnemonic = "sshll";
    operands = ["rd:v8h", "rn:v8b", "amount:0..7"];
    builtin = false;
    encoding = "0 0 0 011110 8+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshll/v4s-v4h" {
    architecture = "aarch64";
    mnemonic = "sshll";
    operands = ["rd:v4s", "rn:v4h", "amount:0..15"];
    builtin = false;
    encoding = "0 0 0 011110 16+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshll/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "sshll";
    operands = ["rd:v2d", "rn:v2s", "amount:0..31"];
    builtin = false;
    encoding = "0 0 0 011110 32+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshll2/v8h-v16b" {
    architecture = "aarch64";
    mnemonic = "sshll2";
    operands = ["rd:v8h", "rn:v16b", "amount:0..7"];
    builtin = false;
    encoding = "0 1 0 011110 8+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshll2/v4s-v8h" {
    architecture = "aarch64";
    mnemonic = "sshll2";
    operands = ["rd:v4s", "rn:v8h", "amount:0..15"];
    builtin = false;
    encoding = "0 1 0 011110 16+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshll2/v2d-v4s" {
    architecture = "aarch64";
    mnemonic = "sshll2";
    operands = ["rd:v2d", "rn:v4s", "amount:0..31"];
    builtin = false;
    encoding = "0 1 0 011110 32+amount:7 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uxtl/v8h-v8b" {
    architecture = "aarch64";
    mnemonic = "uxtl";
    operands = ["rd:v8h", "rn:v8b"];
    encoding = "0 0 1 011110 0001 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uxtl/v4s-v4h" {
    architecture = "aarch64";
    mnemonic = "uxtl";
    operands = ["rd:v4s", "rn:v4h"];
    encoding = "0 0 1 011110 0010 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uxtl/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "uxtl";
    operands = ["rd:v2d", "rn:v2s"];
    encoding = "0 0 1 011110 0100 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uxtl2/v8h-v16b" {
    architecture = "aarch64";
    mnemonic = "uxtl2";
    operands = ["rd:v8h", "rn:v16b"];
    encoding = "0 1 1 011110 0001 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uxtl2/v4s-v8h" {
    architecture = "aarch64";
    mnemonic = "uxtl2";
    operands = ["rd:v4s", "rn:v8h"];
    encoding = "0 1 1 011110 0010 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uxtl2/v2d-v4s" {
    architecture = "aarch64";
    mnemonic = "uxtl2";
    operands = ["rd:v2d", "rn:v4s"];
    encoding = "0 1 1 011110 0100 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sxtl/v8h-v8b" {
    architecture = "aarch64";
    mnemonic = "sxtl";
    operands = ["rd:v8h", "rn:v8b"];
    encoding = "0 0 0 011110 0001 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sxtl/v4s-v4h" {
    architecture = "aarch64";
    mnemonic = "sxtl";
    operands = ["rd:v4s", "rn:v4h"];
    encoding = "0 0 0 011110 0010 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sxtl/v2d-v2s" {
    architecture = "aarch64";
    mnemonic = "sxtl";
    operands = ["rd:v2d", "rn:v2s"];
    encoding = "0 0 0 011110 0100 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sxtl2/v8h-v16b" {
    architecture = "aarch64";
    mnemonic = "sxtl2";
    operands = ["rd:v8h", "rn:v16b"];
    encoding = "0 1 0 011110 0001 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sxtl2/v4s-v8h" {
    architecture = "aarch64";
    mnemonic = "sxtl2";
    operands = ["rd:v4s", "rn:v8h"];
    encoding = "0 1 0 011110 0010 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sxtl2/v2d-v4s" {
    architecture = "aarch64";
    mnemonic = "sxtl2";
    operands = ["rd:v2d", "rn:v4s"];
    encoding = "0 1 0 011110 0100 000 10100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "shl/v8b" {
    architecture = "aarch64";
    mnemonic = "shl";
    operands = ["rd:v8b", "rn:v8b", "amount:0..7"];
    encoding = "0 0 0 011110 8+amount:7 01010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "shl/v16b" {
    architecture = "aarch64";
    mnemonic = "shl";
    operands = ["rd:v16b", "rn:v16b", "amount:0..7"];
    encoding = "0 1 0 011110 8+amount:7 01010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "shl/v4h" {
    architecture = "aarch64";
    mnemonic = "shl";
    operands = ["rd:v4h", "rn:v4h", "amount:0..15"];
    encoding = "0 0 0 011110 16+amount:7 01010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "shl/v8h" {
    architecture = "aarch64";
    mnemonic = "shl";
    operands = ["rd:v8h", "rn:v8h", "amount:0..15"];
    encoding = "0 1 0 011110 16+amount:7 01010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "shl/v2s" {
    architecture = "aarch64";
    mnemonic = "shl";
    operands = ["rd:v2s", "rn:v2s", "amount:0..31"];
    encoding = "0 0 0 011110 32+amount:7 01010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "shl/v4s" {
    architecture = "aarch64";
    mnemonic = "shl";
    operands = ["rd:v4s", "rn:v4s", "amount:0..31"];
    encoding = "0 1 0 011110 32+amount:7 01010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "shl/v2d" {
    architecture = "aarch64";
    mnemonic = "shl";
    operands = ["rd:v2d", "rn:v2d", "amount:0..63"];
    encoding = "0 1 0 011110 64+amount:7 01010 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshr/v8b" {
    architecture = "aarch64";
    mnemonic = "sshr";
    operands = ["rd:v8b", "rn:v8b", "amount:1..8"];
    encoding = "0 0 0 011110 16-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshr/v16b" {
    architecture = "aarch64";
    mnemonic = "sshr";
    operands = ["rd:v16b", "rn:v16b", "amount:1..8"];
    encoding = "0 1 0 011110 16-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshr/v4h" {
    architecture = "aarch64";
    mnemonic = "sshr";
    operands = ["rd:v4h", "rn:v4h", "amount:1..16"];
    encoding = "0 0 0 011110 32-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshr/v8h" {
    architecture = "aarch64";
    mnemonic = "sshr";
    operands = ["rd:v8h", "rn:v8h", "amount:1..16"];
    encoding = "0 1 0 011110 32-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshr/v2s" {
    architecture = "aarch64";
    mnemonic = "sshr";
    operands = ["rd:v2s", "rn:v2s", "amount:1..32"];
    encoding = "0 0 0 011110 64-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshr/v4s" {
    architecture = "aarch64";
    mnemonic = "sshr";
    operands = ["rd:v4s", "rn:v4s", "amount:1..32"];
    encoding = "0 1 0 011110 64-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sshr/v2d" {
    architecture = "aarch64";
    mnemonic = "sshr";
    operands = ["rd:v2d", "rn:v2d", "amount:1..64"];
    encoding = "0 1 0 011110 128-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushr/v8b" {
    architecture = "aarch64";
    mnemonic = "ushr";
    operands = ["rd:v8b", "rn:v8b", "amount:1..8"];
    encoding = "0 0 1 011110 16-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushr/v16b" {
    architecture = "aarch64";
    mnemonic = "ushr";
    operands = ["rd:v16b", "rn:v16b", "amount:1..8"];
    encoding = "0 1 1 011110 16-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushr/v4h" {
    architecture = "aarch64";
    mnemonic = "ushr";
    operands = ["rd:v4h", "rn:v4h", "amount:1..16"];
    encoding = "0 0 1 011110 32-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushr/v8h" {
    architecture = "aarch64";
    mnemonic = "ushr";
    operands = ["rd:v8h", "rn:v8h", "amount:1..16"];
    encoding = "0 1 1 011110 32-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushr/v2s" {
    architecture = "aarch64";
    mnemonic = "ushr";
    operands = ["rd:v2s", "rn:v2s", "amount:1..32"];
    encoding = "0 0 1 011110 64-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushr/v4s" {
    architecture = "aarch64";
    mnemonic = "ushr";
    operands = ["rd:v4s", "rn:v4s", "amount:1..32"];
    encoding = "0 1 1 011110 64-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ushr/v2d" {
    architecture = "aarch64";
    mnemonic = "ushr";
    operands = ["rd:v2d", "rn:v2d", "amount:1..64"];
    encoding = "0 1 1 011110 128-amount:7 00000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v8b-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v8b", "rn:lane_b"];
    encoding = "0 0 0 01110000 rn[8:5] 1 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v8b-general" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v8b", "rn:w"];
    encoding = "0 0 0 01110000 00001 0 0001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v16b-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v16b", "rn:lane_b"];
    encoding = "0 1 0 01110000 rn[8:5] 1 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v16b-general" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v16b", "rn:w"];
    encoding = "0 1 0 01110000 00001 0 0001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v4h-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v4h", "rn:lane_h"];
    encoding = "0 0 0 01110000 rn[7:5] 10 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v4h-general" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v4h", "rn:w"];
    encoding = "0 0 0 01110000 00010 0 0001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v8h-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v8h", "rn:lane_h"];
    encoding = "0 1 0 01110000 rn[7:5] 10 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v8h-general" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v8h", "rn:w"];
    encoding = "0 1 0 01110000 00010 0 0001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v2s-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v2s", "rn:lane_s"];
    encoding = "0 0 0 01110000 rn[6:5] 100 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v2s-general" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v2s", "rn:w"];
    encoding = "0 0 0 01110000 00100 0 0001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v4s-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v4s", "rn:lane_s"];
    encoding = "0 1 0 01110000 rn[6:5] 100 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v4s-general" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v4s", "rn:w"];
    encoding = "0 1 0 01110000 00100 0 0001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v2d-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v2d", "rn:lane_d"];
    encoding = "0 1 0 01110000 rn[5] 1000 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/v2d-general" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:v2d", "rn:x"];
    encoding = "0 1 0 01110000 01000 0 0001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/b-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:b", "rn:lane_b"];
    encoding = "0 1 0 11110000 rn[8:5] 1 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ins/b-general" {
    architecture = "aarch64";
    mnemonic = "ins";
    operands = ["rd:lane_b", "rn:w"];
    encoding = "0 1 0 01110000 rd[8:5] 1 0 0011 1 rn:5 rd[4:0]";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "ins/b-element" {
    architecture = "aarch64";
    mnemonic = "ins";
    operands = ["rd:lane_b", "rn:lane_b"];
    encoding = "0 1 1 01110000 rd[8:5] 1 0 rn[8:5] 1 rn[4:0] rd[4:0]";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "umov/w-b" {
    architecture = "aarch64";
    mnemonic = "umov";
    operands = ["rd:w", "rn:lane_b"];
    encoding = "0 0 0 01110000 rn[8:5] 1 0 0111 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/h-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:h", "rn:lane_h"];
    encoding = "0 1 0 11110000 rn[7:5] 10 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ins/h-general" {
    architecture = "aarch64";
    mnemonic = "ins";
    operands = ["rd:lane_h", "rn:w"];
    encoding = "0 1 0 01110000 rd[7:5] 10 0 0011 1 rn:5 rd[4:0]";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "ins/h-element" {
    architecture = "aarch64";
    mnemonic = "ins";
    operands = ["rd:lane_h", "rn:lane_h"];
    encoding = "0 1 1 01110000 rd[7:5] 10 0 rn[7:5] 0 1 rn[4:0] rd[4:0]";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "umov/w-h" {
    architecture = "aarch64";
    mnemonic = "umov";
    operands = ["rd:w", "rn:lane_h"];
    encoding = "0 0 0 01110000 rn[7:5] 10 0 0111 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/s-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:s", "rn:lane_s"];
    encoding = "0 1 0 11110000 rn[6:5] 100 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ins/s-general" {
    architecture = "aarch64";
    mnemonic = "ins";
    operands = ["rd:lane_s", "rn:w"];
    encoding = "0 1 0 01110000 rd[6:5] 100 0 0011 1 rn:5 rd[4:0]";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "ins/s-element" {
    architecture = "aarch64";
    mnemonic = "ins";
    operands = ["rd:lane_s", "rn:lane_s"];
    encoding = "0 1 1 01110000 rd[6:5] 100 0 rn[6:5] 00 1 rn[4:0] rd[4:0]";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "umov/w-s" {
    architecture = "aarch64";
    mnemonic = "umov";
    operands = ["rd:w", "rn:lane_s"];
    encoding = "0 0 0 01110000 rn[6:5] 100 0 0111 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "dup/d-element" {
    architecture = "aarch64";
    mnemonic = "dup";
    operands = ["rd:d", "rn:lane_d"];
    encoding = "0 1 0 11110000 rn[5] 1000 0 0000 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "ins/d-general" {
    architecture = "aarch64";
    mnemonic = "ins";
    operands = ["rd:lane_d", "rn:x"];
    encoding = "0 1 0 01110000 rd[5] 1000 0 0011 1 rn:5 rd[4:0]";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "ins/d-element" {
    architecture = "aarch64";
    mnemonic = "ins";
    operands = ["rd:lane_d", "rn:lane_d"];
    encoding = "0 1 1 01110000 rd[5] 1000 0 rn[5] 000 1 rn[4:0] rd[4:0]";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
    keeps = ["rd"];
}

instruction "umov/x-d" {
    architecture = "aarch64";
    mnemonic = "umov";
    operands = ["rd:x", "rn:lane_d"];
    encoding = "0 1 0 01110000 rn[5] 1000 0 0111 1 rn[4:0] rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "addv/b-v8b" {
    architecture = "aarch64";
    mnemonic = "addv";
    operands = ["rd:b", "rn:v8b"];
    encoding = "0 0 0 01110 00 11000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "addv/b-v16b" {
    architecture = "aarch64";
    mnemonic = "addv";
    operands = ["rd:b", "rn:v16b"];
    encoding = "0 1 0 01110 00 11000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "addv/h-v4h" {
    architecture = "aarch64";
    mnemonic = "addv";
    operands = ["rd:h", "rn:v4h"];
    encoding = "0 0 0 01110 01 11000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "addv/h-v8h" {
    architecture = "aarch64";
    mnemonic = "addv";
    operands = ["rd:h", "rn:v8h"];
    encoding = "0 1 0 01110 01 11000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "addv/s-v4s" {
    architecture = "aarch64";
    mnemonic = "addv";
    operands = ["rd:s", "rn:v4s"];
    encoding = "0 1 0 01110 10 11000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "addp/d-v2d" {
    architecture = "aarch64";
    mnemonic = "addp";
    operands = ["rd:d", "rn:v2d"];
    encoding = "0 1 0 11110 11 11000 11011 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "faddp/s-v2s" {
    architecture = "aarch64";
    mnemonic = "faddp";
    operands = ["rd:s", "rn:v2s"];
    encoding = "0 1 1 11110 0 0 11000 01101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "faddp/d-v2d" {
    architecture = "aarch64";
    mnemonic = "faddp";
    operands = ["rd:d", "rn:v2d"];
    encoding = "0 1 1 11110 0 1 11000 01101 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "movi/v8b" {
    architecture = "aarch64";
    mnemonic = "movi";
    operands = ["rd:v8b", "imm:uimm8"];
    encoding = "0 0 0 0111100000 imm[7:5] 1110 0 1 imm[4:0] rd:5";
    features = ["simd"];
    writes = ["rd"];
}

instruction "movi/v16b" {
    architecture = "aarch64";
    mnemonic = "movi";
    operands = ["rd:v16b", "imm:uimm8"];
    encoding = "0 1 0 0111100000 imm[7:5] 1110 0 1 imm[4:0] rd:5";
    features = ["simd"];
    writes = ["rd"];
}

instruction "movi/v4h" {
    architecture = "aarch64";
    mnemonic = "movi";
    operands = ["rd:v4h", "imm:uimm8"];
    encoding = "0 0 0 0111100000 imm[7:5] 1000 0 1 imm[4:0] rd:5";
    features = ["simd"];
    writes = ["rd"];
}

instruction "movi/v8h" {
    architecture = "aarch64";
    mnemonic = "movi";
    operands = ["rd:v8h", "imm:uimm8"];
    encoding = "0 1 0 0111100000 imm[7:5] 1000 0 1 imm[4:0] rd:5";
    features = ["simd"];
    writes = ["rd"];
}

instruction "movi/v2s" {
    architecture = "aarch64";
    mnemonic = "movi";
    operands = ["rd:v2s", "imm:uimm8"];
    encoding = "0 0 0 0111100000 imm[7:5] 0000 0 1 imm[4:0] rd:5";
    features = ["simd"];
    writes = ["rd"];
}

instruction "movi/v4s" {
    architecture = "aarch64";
    mnemonic = "movi";
    operands = ["rd:v4s", "imm:uimm8"];
    encoding = "0 1 0 0111100000 imm[7:5] 0000 0 1 imm[4:0] rd:5";
    features = ["simd"];
    writes = ["rd"];
}

instruction "fmov/v2s-immediate" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:v2s", "imm:fp8"];
    encoding = "0 0 0 0111100000 imm[7:5] 1111 0 1 imm[4:0] rd:5";
    features = ["simd"];
    writes = ["rd"];
}

instruction "fmov/v4s-immediate" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:v4s", "imm:fp8"];
    encoding = "0 1 0 0111100000 imm[7:5] 1111 0 1 imm[4:0] rd:5";
    features = ["simd"];
    writes = ["rd"];
}

instruction "fmov/v2d-immediate" {
    architecture = "aarch64";
    mnemonic = "fmov";
    operands = ["rd:v2d", "imm:fp8"];
    encoding = "0 1 1 0111100000 imm[7:5] 1111 0 1 imm[4:0] rd:5";
    features = ["simd"];
    writes = ["rd"];
}

instruction "ld1/v8b" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8b", "address:mem_base"];
    encoding = "0 0 0011000 1 000000 0111 00 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "st1/v8b" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8b", "address:mem_base"];
    encoding = "0 0 0011000 0 000000 0111 00 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ld1/v16b" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v16b", "address:mem_base"];
    encoding = "0 1 0011000 1 000000 0111 00 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "st1/v16b" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v16b", "address:mem_base"];
    encoding = "0 1 0011000 0 000000 0111 00 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ld1/v4h" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4h", "address:mem_base"];
    encoding = "0 0 0011000 1 000000 0111 01 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "st1/v4h" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4h", "address:mem_base"];
    encoding = "0 0 0011000 0 000000 0111 01 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ld1/v8h" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8h", "address:mem_base"];
    encoding = "0 1 0011000 1 000000 0111 01 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "st1/v8h" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8h", "address:mem_base"];
    encoding = "0 1 0011000 0 000000 0111 01 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ld1/v2s" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2s", "address:mem_base"];
    encoding = "0 0 0011000 1 000000 0111 10 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "st1/v2s" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2s", "address:mem_base"];
    encoding = "0 0 0011000 0 000000 0111 10 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ld1/v4s" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4s", "address:mem_base"];
    encoding = "0 1 0011000 1 000000 0111 10 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "st1/v4s" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4s", "address:mem_base"];
    encoding = "0 1 0011000 0 000000 0111 10 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ld1/v1d" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v1d", "address:mem_base"];
    encoding = "0 0 0011000 1 000000 0111 11 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "st1/v1d" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v1d", "address:mem_base"];
    encoding = "0 0 0011000 0 000000 0111 11 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "ld1/v2d" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2d", "address:mem_base"];
    encoding = "0 1 0011000 1 000000 0111 11 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "st1/v2d" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2d", "address:mem_base"];
    encoding = "0 1 0011000 0 000000 0111 11 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

# Floating multiplies by an element, loads of one element into every lane,
# and stores of one lane.

instruction "fmul/v2s-element" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    encoding = "0 0 0 01111 1 0 rm[5] rm[4:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/v4s-element" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    encoding = "0 1 0 01111 1 0 rm[5] rm[4:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/v2d-element" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:v2d", "rn:v2d", "rm:lane_d"];
    encoding = "0 1 0 01111 1 1 0 rm[4:0] 1001 rm[5] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmla/v2s-element" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    encoding = "0 0 0 01111 1 0 rm[5] rm[4:0] 0001 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmla/v4s-element" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    encoding = "0 1 0 01111 1 0 rm[5] rm[4:0] 0001 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmla/v2d-element" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:v2d", "rn:v2d", "rm:lane_d"];
    encoding = "0 1 0 01111 1 1 0 rm[4:0] 0001 rm[5] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/v2s-element" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    encoding = "0 0 0 01111 1 0 rm[5] rm[4:0] 0101 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/v4s-element" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    encoding = "0 1 0 01111 1 0 rm[5] rm[4:0] 0101 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/v2d-element" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:v2d", "rn:v2d", "rm:lane_d"];
    encoding = "0 1 0 01111 1 1 0 rm[4:0] 0101 rm[5] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "ld1r/v8b" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v8b", "address:mem_base"];
    encoding = "0 0 0011010 1 0 00000 110 0 00 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1r/v16b" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v16b", "address:mem_base"];
    encoding = "0 1 0011010 1 0 00000 110 0 00 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1r/v4h" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v4h", "address:mem_base"];
    encoding = "0 0 0011010 1 0 00000 110 0 01 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1r/v8h" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v8h", "address:mem_base"];
    encoding = "0 1 0011010 1 0 00000 110 0 01 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1r/v2s" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v2s", "address:mem_base"];
    encoding = "0 0 0011010 1 0 00000 110 0 10 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1r/v4s" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v4s", "address:mem_base"];
    encoding = "0 1 0011010 1 0 00000 110 0 10 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1r/v1d" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v1d", "address:mem_base"];
    encoding = "0 0 0011010 1 0 00000 110 0 11 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1r/v2d" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v2d", "address:mem_base"];
    encoding = "0 1 0011010 1 0 00000 110 0 11 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "st1/lane_b" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_lane_b", "address:mem_base"];
    encoding = "0 rt[8] 0011010 0 0 00000 000 rt[7] rt[6:5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/lane_h" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_lane_h", "address:mem_base"];
    encoding = "0 rt[7] 0011010 0 0 00000 010 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/lane_s" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_lane_s", "address:mem_base"];
    encoding = "0 rt[6] 0011010 0 0 00000 100 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/lane_d" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_lane_d", "address:mem_base"];
    encoding = "0 rt[5] 0011010 0 0 00000 100 0 01 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

# Minima and maxima across the lanes of a vector and of pairs of lanes.

instruction "smin/v8b" {
    architecture = "aarch64";
    mnemonic = "smin";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smin/v16b" {
    architecture = "aarch64";
    mnemonic = "smin";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smin/v4h" {
    architecture = "aarch64";
    mnemonic = "smin";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 0 01110 01 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smin/v8h" {
    architecture = "aarch64";
    mnemonic = "smin";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 0 01110 01 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smin/v2s" {
    architecture = "aarch64";
    mnemonic = "smin";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smin/v4s" {
    architecture = "aarch64";
    mnemonic = "smin";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 10 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smax/v8b" {
    architecture = "aarch64";
    mnemonic = "smax";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 0 01110 00 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smax/v16b" {
    architecture = "aarch64";
    mnemonic = "smax";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 0 01110 00 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smax/v4h" {
    architecture = "aarch64";
    mnemonic = "smax";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 0 01110 01 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smax/v8h" {
    architecture = "aarch64";
    mnemonic = "smax";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 0 01110 01 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smax/v2s" {
    architecture = "aarch64";
    mnemonic = "smax";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smax/v4s" {
    architecture = "aarch64";
    mnemonic = "smax";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 0 01110 10 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umin/v8b" {
    architecture = "aarch64";
    mnemonic = "umin";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 00 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umin/v16b" {
    architecture = "aarch64";
    mnemonic = "umin";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 00 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umin/v4h" {
    architecture = "aarch64";
    mnemonic = "umin";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 1 01110 01 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umin/v8h" {
    architecture = "aarch64";
    mnemonic = "umin";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 1 01110 01 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umin/v2s" {
    architecture = "aarch64";
    mnemonic = "umin";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 10 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umin/v4s" {
    architecture = "aarch64";
    mnemonic = "umin";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 10 1 rm:5 01101 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umax/v8b" {
    architecture = "aarch64";
    mnemonic = "umax";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    encoding = "0 0 1 01110 00 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umax/v16b" {
    architecture = "aarch64";
    mnemonic = "umax";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    encoding = "0 1 1 01110 00 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umax/v4h" {
    architecture = "aarch64";
    mnemonic = "umax";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    encoding = "0 0 1 01110 01 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umax/v8h" {
    architecture = "aarch64";
    mnemonic = "umax";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    encoding = "0 1 1 01110 01 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umax/v2s" {
    architecture = "aarch64";
    mnemonic = "umax";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 10 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umax/v4s" {
    architecture = "aarch64";
    mnemonic = "umax";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    encoding = "0 1 1 01110 10 1 rm:5 01100 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uminv/b-v8b" {
    architecture = "aarch64";
    mnemonic = "uminv";
    operands = ["rd:b", "rn:v8b"];
    encoding = "0 0 1 01110 00 11000 1 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uminv/b-v16b" {
    architecture = "aarch64";
    mnemonic = "uminv";
    operands = ["rd:b", "rn:v16b"];
    encoding = "0 1 1 01110 00 11000 1 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uminv/h-v4h" {
    architecture = "aarch64";
    mnemonic = "uminv";
    operands = ["rd:h", "rn:v4h"];
    encoding = "0 0 1 01110 01 11000 1 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uminv/h-v8h" {
    architecture = "aarch64";
    mnemonic = "uminv";
    operands = ["rd:h", "rn:v8h"];
    encoding = "0 1 1 01110 01 11000 1 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uminv/s-v4s" {
    architecture = "aarch64";
    mnemonic = "uminv";
    operands = ["rd:s", "rn:v4s"];
    encoding = "0 1 1 01110 10 11000 1 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "umaxv/b-v8b" {
    architecture = "aarch64";
    mnemonic = "umaxv";
    operands = ["rd:b", "rn:v8b"];
    encoding = "0 0 1 01110 00 11000 0 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "umaxv/b-v16b" {
    architecture = "aarch64";
    mnemonic = "umaxv";
    operands = ["rd:b", "rn:v16b"];
    encoding = "0 1 1 01110 00 11000 0 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "umaxv/h-v4h" {
    architecture = "aarch64";
    mnemonic = "umaxv";
    operands = ["rd:h", "rn:v4h"];
    encoding = "0 0 1 01110 01 11000 0 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "umaxv/h-v8h" {
    architecture = "aarch64";
    mnemonic = "umaxv";
    operands = ["rd:h", "rn:v8h"];
    encoding = "0 1 1 01110 01 11000 0 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "umaxv/s-v4s" {
    architecture = "aarch64";
    mnemonic = "umaxv";
    operands = ["rd:s", "rn:v4s"];
    encoding = "0 1 1 01110 10 11000 0 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sminv/b-v8b" {
    architecture = "aarch64";
    mnemonic = "sminv";
    operands = ["rd:b", "rn:v8b"];
    encoding = "0 0 0 01110 00 11000 1 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sminv/b-v16b" {
    architecture = "aarch64";
    mnemonic = "sminv";
    operands = ["rd:b", "rn:v16b"];
    encoding = "0 1 0 01110 00 11000 1 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sminv/h-v4h" {
    architecture = "aarch64";
    mnemonic = "sminv";
    operands = ["rd:h", "rn:v4h"];
    encoding = "0 0 0 01110 01 11000 1 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sminv/h-v8h" {
    architecture = "aarch64";
    mnemonic = "sminv";
    operands = ["rd:h", "rn:v8h"];
    encoding = "0 1 0 01110 01 11000 1 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "sminv/s-v4s" {
    architecture = "aarch64";
    mnemonic = "sminv";
    operands = ["rd:s", "rn:v4s"];
    encoding = "0 1 0 01110 10 11000 1 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "smaxv/b-v8b" {
    architecture = "aarch64";
    mnemonic = "smaxv";
    operands = ["rd:b", "rn:v8b"];
    encoding = "0 0 0 01110 00 11000 0 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "smaxv/b-v16b" {
    architecture = "aarch64";
    mnemonic = "smaxv";
    operands = ["rd:b", "rn:v16b"];
    encoding = "0 1 0 01110 00 11000 0 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "smaxv/h-v4h" {
    architecture = "aarch64";
    mnemonic = "smaxv";
    operands = ["rd:h", "rn:v4h"];
    encoding = "0 0 0 01110 01 11000 0 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "smaxv/h-v8h" {
    architecture = "aarch64";
    mnemonic = "smaxv";
    operands = ["rd:h", "rn:v8h"];
    encoding = "0 1 0 01110 01 11000 0 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "smaxv/s-v4s" {
    architecture = "aarch64";
    mnemonic = "smaxv";
    operands = ["rd:s", "rn:v4s"];
    encoding = "0 1 0 01110 10 11000 0 1010 10 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "uminp/v2s" {
    architecture = "aarch64";
    mnemonic = "uminp";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 1 01110 10 1 rm:5 1010 1 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sminp/v2s" {
    architecture = "aarch64";
    mnemonic = "sminp";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 1010 1 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smaxp/v2s" {
    architecture = "aarch64";
    mnemonic = "smaxp";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    encoding = "0 0 0 01110 10 1 rm:5 1010 0 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

# Advanced SIMD structure, permute, indexed and saturating forms.

instruction "st1/v8b-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8b", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001100100 address.offset:5 011100 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v16b-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v16b", "address:mem_post_struct16"];
    builtin = false;
    encoding = "01001100100 address.offset:5 011100 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v4h-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4h", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001100100 address.offset:5 011101 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v8h-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8h", "address:mem_post_struct16"];
    builtin = false;
    encoding = "01001100100 address.offset:5 011101 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v2s-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2s", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001100100 address.offset:5 011110 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v4s-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4s", "address:mem_post_struct16"];
    builtin = false;
    encoding = "01001100100 address.offset:5 011110 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v1d-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v1d", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001100100 address.offset:5 011111 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v2d-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2d", "address:mem_post_struct16"];
    builtin = false;
    encoding = "01001100100 address.offset:5 011111 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v8b-2" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8b_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000101000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v8b-2-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8b_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100100 address.offset:5 101000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v16b-2" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v16b_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000101000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v16b-2-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v16b_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100100 address.offset:5 101000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v4h-2" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4h_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000101001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v4h-2-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4h_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100100 address.offset:5 101001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v8h-2" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8h_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000101001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v8h-2-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8h_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100100 address.offset:5 101001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v2s-2" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2s_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000101010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v2s-2-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2s_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100100 address.offset:5 101010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v4s-2" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4s_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000101010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v4s-2-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4s_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100100 address.offset:5 101010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v1d-2" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v1d_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000101011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v1d-2-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v1d_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100100 address.offset:5 101011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v2d-2" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2d_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000101011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v2d-2-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2d_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100100 address.offset:5 101011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v8b-3" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8b_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000011000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v8b-3-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8b_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100100 address.offset:5 011000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v16b-3" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v16b_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000011000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v16b-3-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v16b_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100100 address.offset:5 011000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v4h-3" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4h_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000011001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v4h-3-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4h_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100100 address.offset:5 011001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v8h-3" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8h_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000011001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v8h-3-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8h_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100100 address.offset:5 011001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v2s-3" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2s_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000011010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v2s-3-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2s_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100100 address.offset:5 011010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v4s-3" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4s_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000011010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v4s-3-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4s_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100100 address.offset:5 011010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v1d-3" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v1d_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000011011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v1d-3-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v1d_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100100 address.offset:5 011011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v2d-3" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2d_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000011011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v2d-3-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2d_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100100 address.offset:5 011011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v8b-4" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8b_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000001000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v8b-4-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8b_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100100 address.offset:5 001000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v16b-4" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v16b_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000001000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v16b-4-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v16b_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100100 address.offset:5 001000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v4h-4" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4h_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000001001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v4h-4-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4h_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100100 address.offset:5 001001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v8h-4" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8h_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000001001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v8h-4-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v8h_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100100 address.offset:5 001001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v2s-4" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2s_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000001010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v2s-4-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2s_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100100 address.offset:5 001010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v4s-4" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4s_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000001010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v4s-4-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v4s_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100100 address.offset:5 001010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v1d-4" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v1d_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000001011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v1d-4-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v1d_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100100 address.offset:5 001011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/v2d-4" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2d_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000001011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st1/v2d-4-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_v2d_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100100 address.offset:5 001011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/lane_b-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_lane_b", "address:mem_post_struct1"];
    builtin = false;
    encoding = "0 rt[8] 001101100 address.offset:5 000 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/lane_h-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_lane_h", "address:mem_post_struct2"];
    builtin = false;
    encoding = "0 rt[7] 001101100 address.offset:5 010 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/lane_s-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_lane_s", "address:mem_post_struct4"];
    builtin = false;
    encoding = "0 rt[6] 001101100 address.offset:5 100 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st1/lane_d-post" {
    architecture = "aarch64";
    mnemonic = "st1";
    operands = ["rt:list_lane_d", "address:mem_post_struct8"];
    builtin = false;
    encoding = "0 rt[5] 001101100 address.offset:5 100001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "ld1/v8b-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8b", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001100110 address.offset:5 011100 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v16b-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v16b", "address:mem_post_struct16"];
    builtin = false;
    encoding = "01001100110 address.offset:5 011100 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v4h-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4h", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001100110 address.offset:5 011101 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v8h-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8h", "address:mem_post_struct16"];
    builtin = false;
    encoding = "01001100110 address.offset:5 011101 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v2s-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2s", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001100110 address.offset:5 011110 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v4s-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4s", "address:mem_post_struct16"];
    builtin = false;
    encoding = "01001100110 address.offset:5 011110 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v1d-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v1d", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001100110 address.offset:5 011111 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v2d-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2d", "address:mem_post_struct16"];
    builtin = false;
    encoding = "01001100110 address.offset:5 011111 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v8b-2" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8b_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000101000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v8b-2-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8b_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100110 address.offset:5 101000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v16b-2" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v16b_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000101000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v16b-2-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v16b_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100110 address.offset:5 101000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v4h-2" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4h_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000101001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v4h-2-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4h_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100110 address.offset:5 101001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v8h-2" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8h_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000101001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v8h-2-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8h_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100110 address.offset:5 101001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v2s-2" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2s_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000101010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v2s-2-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2s_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100110 address.offset:5 101010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v4s-2" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4s_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000101010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v4s-2-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4s_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100110 address.offset:5 101010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v1d-2" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v1d_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000101011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v1d-2-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v1d_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100110 address.offset:5 101011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v2d-2" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2d_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000101011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v2d-2-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2d_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100110 address.offset:5 101011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v8b-3" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8b_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000011000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v8b-3-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8b_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100110 address.offset:5 011000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v16b-3" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v16b_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000011000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v16b-3-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v16b_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100110 address.offset:5 011000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v4h-3" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4h_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000011001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v4h-3-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4h_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100110 address.offset:5 011001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v8h-3" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8h_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000011001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v8h-3-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8h_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100110 address.offset:5 011001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v2s-3" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2s_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000011010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v2s-3-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2s_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100110 address.offset:5 011010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v4s-3" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4s_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000011010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v4s-3-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4s_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100110 address.offset:5 011010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v1d-3" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v1d_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000011011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v1d-3-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v1d_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100110 address.offset:5 011011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v2d-3" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2d_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000011011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v2d-3-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2d_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100110 address.offset:5 011011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v8b-4" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8b_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000001000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v8b-4-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8b_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100110 address.offset:5 001000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v16b-4" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v16b_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000001000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v16b-4-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v16b_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100110 address.offset:5 001000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v4h-4" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4h_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000001001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v4h-4-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4h_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100110 address.offset:5 001001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v8h-4" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8h_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000001001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v8h-4-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v8h_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100110 address.offset:5 001001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v2s-4" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2s_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000001010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v2s-4-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2s_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100110 address.offset:5 001010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v4s-4" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4s_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000001010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v4s-4-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v4s_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100110 address.offset:5 001010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v1d-4" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v1d_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000001011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v1d-4-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v1d_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100110 address.offset:5 001011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/v2d-4" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2d_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000001011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld1/v2d-4-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_v2d_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100110 address.offset:5 001011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/lane_b" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_lane_b", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[8] 00110101000000000 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld1/lane_b-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_lane_b", "address:mem_post_struct1"];
    builtin = false;
    encoding = "0 rt[8] 001101110 address.offset:5 000 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/lane_h" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_lane_h", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[7] 00110101000000010 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld1/lane_h-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_lane_h", "address:mem_post_struct2"];
    builtin = false;
    encoding = "0 rt[7] 001101110 address.offset:5 010 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/lane_s" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_lane_s", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[6] 00110101000000100 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld1/lane_s-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_lane_s", "address:mem_post_struct4"];
    builtin = false;
    encoding = "0 rt[6] 001101110 address.offset:5 100 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1/lane_d" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_lane_d", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[5] 00110101000000100001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld1/lane_d-post" {
    architecture = "aarch64";
    mnemonic = "ld1";
    operands = ["rt:list_lane_d", "address:mem_post_struct8"];
    builtin = false;
    encoding = "0 rt[5] 001101110 address.offset:5 100001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1r/v8b-post" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v8b", "address:mem_post_struct1"];
    builtin = false;
    encoding = "00001101110 address.offset:5 110000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1r/v16b-post" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v16b", "address:mem_post_struct1"];
    builtin = false;
    encoding = "01001101110 address.offset:5 110000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1r/v4h-post" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v4h", "address:mem_post_struct2"];
    builtin = false;
    encoding = "00001101110 address.offset:5 110001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1r/v8h-post" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v8h", "address:mem_post_struct2"];
    builtin = false;
    encoding = "01001101110 address.offset:5 110001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1r/v2s-post" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v2s", "address:mem_post_struct4"];
    builtin = false;
    encoding = "00001101110 address.offset:5 110010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1r/v4s-post" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v4s", "address:mem_post_struct4"];
    builtin = false;
    encoding = "01001101110 address.offset:5 110010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1r/v1d-post" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v1d", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001101110 address.offset:5 110011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld1r/v2d-post" {
    architecture = "aarch64";
    mnemonic = "ld1r";
    operands = ["rt:list_v2d", "address:mem_post_struct8"];
    builtin = false;
    encoding = "01001101110 address.offset:5 110011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "st2/v8b" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v8b_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000100000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/v8b-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v8b_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100100 address.offset:5 100000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st2/v16b" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v16b_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000100000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/v16b-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v16b_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100100 address.offset:5 100000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st2/v4h" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v4h_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000100001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/v4h-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v4h_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100100 address.offset:5 100001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st2/v8h" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v8h_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000100001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/v8h-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v8h_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100100 address.offset:5 100001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st2/v2s" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v2s_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000100010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/v2s-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v2s_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100100 address.offset:5 100010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st2/v4s" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v4s_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000100010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/v4s-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v4s_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100100 address.offset:5 100010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st2/v2d" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v2d_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000100011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/v2d-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_v2d_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100100 address.offset:5 100011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st2/lane_b" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_lane_b_2", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[8] 00110100100000000 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/lane_b-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_lane_b_2", "address:mem_post_struct2"];
    builtin = false;
    encoding = "0 rt[8] 001101101 address.offset:5 000 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st2/lane_h" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_lane_h_2", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[7] 00110100100000010 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/lane_h-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_lane_h_2", "address:mem_post_struct4"];
    builtin = false;
    encoding = "0 rt[7] 001101101 address.offset:5 010 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st2/lane_s" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_lane_s_2", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[6] 00110100100000100 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/lane_s-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_lane_s_2", "address:mem_post_struct8"];
    builtin = false;
    encoding = "0 rt[6] 001101101 address.offset:5 100 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st2/lane_d" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_lane_d_2", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[5] 00110100100000100001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st2/lane_d-post" {
    architecture = "aarch64";
    mnemonic = "st2";
    operands = ["rt:list_lane_d_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "0 rt[5] 001101101 address.offset:5 100001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "ld2/v8b" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v8b_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000100000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2/v8b-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v8b_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100110 address.offset:5 100000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2/v16b" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v16b_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000100000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2/v16b-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v16b_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100110 address.offset:5 100000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2/v4h" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v4h_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000100001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2/v4h-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v4h_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100110 address.offset:5 100001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2/v8h" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v8h_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000100001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2/v8h-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v8h_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100110 address.offset:5 100001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2/v2s" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v2s_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000100010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2/v2s-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v2s_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001100110 address.offset:5 100010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2/v4s" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v4s_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000100010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2/v4s-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v4s_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100110 address.offset:5 100010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2/v2d" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v2d_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000100011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2/v2d-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_v2d_2", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001100110 address.offset:5 100011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2/lane_b" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_lane_b_2", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[8] 00110101100000000 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld2/lane_b-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_lane_b_2", "address:mem_post_struct2"];
    builtin = false;
    encoding = "0 rt[8] 001101111 address.offset:5 000 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2/lane_h" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_lane_h_2", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[7] 00110101100000010 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld2/lane_h-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_lane_h_2", "address:mem_post_struct4"];
    builtin = false;
    encoding = "0 rt[7] 001101111 address.offset:5 010 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2/lane_s" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_lane_s_2", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[6] 00110101100000100 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld2/lane_s-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_lane_s_2", "address:mem_post_struct8"];
    builtin = false;
    encoding = "0 rt[6] 001101111 address.offset:5 100 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2/lane_d" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_lane_d_2", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[5] 00110101100000100001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld2/lane_d-post" {
    architecture = "aarch64";
    mnemonic = "ld2";
    operands = ["rt:list_lane_d_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "0 rt[5] 001101111 address.offset:5 100001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2r/v8b" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v8b_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110101100000110000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2r/v8b-post" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v8b_2", "address:mem_post_struct2"];
    builtin = false;
    encoding = "00001101111 address.offset:5 110000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2r/v16b" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v16b_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110101100000110000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2r/v16b-post" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v16b_2", "address:mem_post_struct2"];
    builtin = false;
    encoding = "01001101111 address.offset:5 110000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2r/v4h" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v4h_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110101100000110001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2r/v4h-post" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v4h_2", "address:mem_post_struct4"];
    builtin = false;
    encoding = "00001101111 address.offset:5 110001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2r/v8h" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v8h_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110101100000110001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2r/v8h-post" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v8h_2", "address:mem_post_struct4"];
    builtin = false;
    encoding = "01001101111 address.offset:5 110001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2r/v2s" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v2s_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110101100000110010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2r/v2s-post" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v2s_2", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001101111 address.offset:5 110010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2r/v4s" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v4s_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110101100000110010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2r/v4s-post" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v4s_2", "address:mem_post_struct8"];
    builtin = false;
    encoding = "01001101111 address.offset:5 110010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2r/v1d" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v1d_2", "address:mem_base"];
    builtin = false;
    encoding = "0000110101100000110011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2r/v1d-post" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v1d_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001101111 address.offset:5 110011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld2r/v2d" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v2d_2", "address:mem_base"];
    builtin = false;
    encoding = "0100110101100000110011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld2r/v2d-post" {
    architecture = "aarch64";
    mnemonic = "ld2r";
    operands = ["rt:list_v2d_2", "address:mem_post_struct16"];
    builtin = false;
    encoding = "01001101111 address.offset:5 110011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "st3/v8b" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v8b_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000010000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/v8b-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v8b_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100100 address.offset:5 010000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st3/v16b" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v16b_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000010000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/v16b-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v16b_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100100 address.offset:5 010000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st3/v4h" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v4h_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000010001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/v4h-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v4h_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100100 address.offset:5 010001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st3/v8h" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v8h_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000010001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/v8h-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v8h_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100100 address.offset:5 010001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st3/v2s" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v2s_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000010010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/v2s-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v2s_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100100 address.offset:5 010010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st3/v4s" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v4s_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000010010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/v4s-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v4s_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100100 address.offset:5 010010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st3/v2d" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v2d_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000010011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/v2d-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_v2d_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100100 address.offset:5 010011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st3/lane_b" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_lane_b_3", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[8] 00110100000000001 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/lane_b-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_lane_b_3", "address:mem_post_struct3"];
    builtin = false;
    encoding = "0 rt[8] 001101100 address.offset:5 001 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st3/lane_h" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_lane_h_3", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[7] 00110100000000011 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/lane_h-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_lane_h_3", "address:mem_post_struct6"];
    builtin = false;
    encoding = "0 rt[7] 001101100 address.offset:5 011 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st3/lane_s" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_lane_s_3", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[6] 00110100000000101 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/lane_s-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_lane_s_3", "address:mem_post_struct12"];
    builtin = false;
    encoding = "0 rt[6] 001101100 address.offset:5 101 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st3/lane_d" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_lane_d_3", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[5] 00110100000000101001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st3/lane_d-post" {
    architecture = "aarch64";
    mnemonic = "st3";
    operands = ["rt:list_lane_d_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "0 rt[5] 001101100 address.offset:5 101001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "ld3/v8b" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v8b_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000010000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3/v8b-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v8b_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100110 address.offset:5 010000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3/v16b" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v16b_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000010000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3/v16b-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v16b_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100110 address.offset:5 010000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3/v4h" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v4h_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000010001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3/v4h-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v4h_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100110 address.offset:5 010001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3/v8h" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v8h_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000010001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3/v8h-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v8h_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100110 address.offset:5 010001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3/v2s" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v2s_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000010010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3/v2s-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v2s_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001100110 address.offset:5 010010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3/v4s" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v4s_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000010010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3/v4s-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v4s_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100110 address.offset:5 010010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3/v2d" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v2d_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000010011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3/v2d-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_v2d_3", "address:mem_post_struct48"];
    builtin = false;
    encoding = "01001100110 address.offset:5 010011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3/lane_b" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_lane_b_3", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[8] 00110101000000001 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld3/lane_b-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_lane_b_3", "address:mem_post_struct3"];
    builtin = false;
    encoding = "0 rt[8] 001101110 address.offset:5 001 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3/lane_h" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_lane_h_3", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[7] 00110101000000011 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld3/lane_h-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_lane_h_3", "address:mem_post_struct6"];
    builtin = false;
    encoding = "0 rt[7] 001101110 address.offset:5 011 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3/lane_s" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_lane_s_3", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[6] 00110101000000101 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld3/lane_s-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_lane_s_3", "address:mem_post_struct12"];
    builtin = false;
    encoding = "0 rt[6] 001101110 address.offset:5 101 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3/lane_d" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_lane_d_3", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[5] 00110101000000101001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld3/lane_d-post" {
    architecture = "aarch64";
    mnemonic = "ld3";
    operands = ["rt:list_lane_d_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "0 rt[5] 001101110 address.offset:5 101001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3r/v8b" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v8b_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110101000000111000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3r/v8b-post" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v8b_3", "address:mem_post_struct3"];
    builtin = false;
    encoding = "00001101110 address.offset:5 111000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3r/v16b" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v16b_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110101000000111000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3r/v16b-post" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v16b_3", "address:mem_post_struct3"];
    builtin = false;
    encoding = "01001101110 address.offset:5 111000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3r/v4h" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v4h_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110101000000111001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3r/v4h-post" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v4h_3", "address:mem_post_struct6"];
    builtin = false;
    encoding = "00001101110 address.offset:5 111001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3r/v8h" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v8h_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110101000000111001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3r/v8h-post" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v8h_3", "address:mem_post_struct6"];
    builtin = false;
    encoding = "01001101110 address.offset:5 111001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3r/v2s" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v2s_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110101000000111010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3r/v2s-post" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v2s_3", "address:mem_post_struct12"];
    builtin = false;
    encoding = "00001101110 address.offset:5 111010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3r/v4s" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v4s_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110101000000111010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3r/v4s-post" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v4s_3", "address:mem_post_struct12"];
    builtin = false;
    encoding = "01001101110 address.offset:5 111010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3r/v1d" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v1d_3", "address:mem_base"];
    builtin = false;
    encoding = "0000110101000000111011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3r/v1d-post" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v1d_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "00001101110 address.offset:5 111011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld3r/v2d" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v2d_3", "address:mem_base"];
    builtin = false;
    encoding = "0100110101000000111011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld3r/v2d-post" {
    architecture = "aarch64";
    mnemonic = "ld3r";
    operands = ["rt:list_v2d_3", "address:mem_post_struct24"];
    builtin = false;
    encoding = "01001101110 address.offset:5 111011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "st4/v8b" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v8b_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000000000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/v8b-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v8b_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100100 address.offset:5 000000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st4/v16b" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v16b_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000000000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/v16b-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v16b_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100100 address.offset:5 000000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st4/v4h" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v4h_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000000001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/v4h-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v4h_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100100 address.offset:5 000001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st4/v8h" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v8h_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000000001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/v8h-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v8h_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100100 address.offset:5 000001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st4/v2s" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v2s_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110000000000000010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/v2s-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v2s_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100100 address.offset:5 000010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st4/v4s" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v4s_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000000010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/v4s-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v4s_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100100 address.offset:5 000010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st4/v2d" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v2d_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110000000000000011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/v2d-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_v2d_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100100 address.offset:5 000011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st4/lane_b" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_lane_b_4", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[8] 00110100100000001 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/lane_b-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_lane_b_4", "address:mem_post_struct4"];
    builtin = false;
    encoding = "0 rt[8] 001101101 address.offset:5 001 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st4/lane_h" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_lane_h_4", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[7] 00110100100000011 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/lane_h-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_lane_h_4", "address:mem_post_struct8"];
    builtin = false;
    encoding = "0 rt[7] 001101101 address.offset:5 011 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st4/lane_s" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_lane_s_4", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[6] 00110100100000101 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/lane_s-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_lane_s_4", "address:mem_post_struct16"];
    builtin = false;
    encoding = "0 rt[6] 001101101 address.offset:5 101 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "st4/lane_d" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_lane_d_4", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[5] 00110100100000101001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["memory"];
}

instruction "st4/lane_d-post" {
    architecture = "aarch64";
    mnemonic = "st4";
    operands = ["rt:list_lane_d_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "0 rt[5] 001101101 address.offset:5 101001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["memory", "address.base"];
}

instruction "ld4/v8b" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v8b_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000000000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4/v8b-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v8b_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100110 address.offset:5 000000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4/v16b" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v16b_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000000000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4/v16b-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v16b_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100110 address.offset:5 000000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4/v4h" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v4h_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000000001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4/v4h-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v4h_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100110 address.offset:5 000001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4/v8h" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v8h_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000000001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4/v8h-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v8h_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100110 address.offset:5 000001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4/v2s" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v2s_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110001000000000010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4/v2s-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v2s_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001100110 address.offset:5 000010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4/v4s" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v4s_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000000010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4/v4s-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v4s_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100110 address.offset:5 000010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4/v2d" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v2d_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110001000000000011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4/v2d-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_v2d_4", "address:mem_post_struct64"];
    builtin = false;
    encoding = "01001100110 address.offset:5 000011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4/lane_b" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_lane_b_4", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[8] 00110101100000001 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld4/lane_b-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_lane_b_4", "address:mem_post_struct4"];
    builtin = false;
    encoding = "0 rt[8] 001101111 address.offset:5 001 rt[7] rt[6] rt[5] address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4/lane_h" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_lane_h_4", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[7] 00110101100000011 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld4/lane_h-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_lane_h_4", "address:mem_post_struct8"];
    builtin = false;
    encoding = "0 rt[7] 001101111 address.offset:5 011 rt[6] rt[5] 0 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4/lane_s" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_lane_s_4", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[6] 00110101100000101 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld4/lane_s-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_lane_s_4", "address:mem_post_struct16"];
    builtin = false;
    encoding = "0 rt[6] 001101111 address.offset:5 101 rt[5] 00 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4/lane_d" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_lane_d_4", "address:mem_base"];
    builtin = false;
    encoding = "0 rt[5] 00110101100000101001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory"];
    writes = ["rt"];
}

instruction "ld4/lane_d-post" {
    architecture = "aarch64";
    mnemonic = "ld4";
    operands = ["rt:list_lane_d_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "0 rt[5] 001101111 address.offset:5 101001 address.base:5 rt[4:0]";
    features = ["simd"];
    reads = ["rt", "memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4r/v8b" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v8b_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110101100000111000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4r/v8b-post" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v8b_4", "address:mem_post_struct4"];
    builtin = false;
    encoding = "00001101111 address.offset:5 111000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4r/v16b" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v16b_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110101100000111000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4r/v16b-post" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v16b_4", "address:mem_post_struct4"];
    builtin = false;
    encoding = "01001101111 address.offset:5 111000 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4r/v4h" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v4h_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110101100000111001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4r/v4h-post" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v4h_4", "address:mem_post_struct8"];
    builtin = false;
    encoding = "00001101111 address.offset:5 111001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4r/v8h" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v8h_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110101100000111001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4r/v8h-post" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v8h_4", "address:mem_post_struct8"];
    builtin = false;
    encoding = "01001101111 address.offset:5 111001 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4r/v2s" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v2s_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110101100000111010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4r/v2s-post" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v2s_4", "address:mem_post_struct16"];
    builtin = false;
    encoding = "00001101111 address.offset:5 111010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4r/v4s" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v4s_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110101100000111010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4r/v4s-post" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v4s_4", "address:mem_post_struct16"];
    builtin = false;
    encoding = "01001101111 address.offset:5 111010 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4r/v1d" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v1d_4", "address:mem_base"];
    builtin = false;
    encoding = "0000110101100000111011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4r/v1d-post" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v1d_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "00001101111 address.offset:5 111011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "ld4r/v2d" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v2d_4", "address:mem_base"];
    builtin = false;
    encoding = "0100110101100000111011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory"];
    writes = ["rt"];
}

instruction "ld4r/v2d-post" {
    architecture = "aarch64";
    mnemonic = "ld4r";
    operands = ["rt:list_v2d_4", "address:mem_post_struct32"];
    builtin = false;
    encoding = "01001101111 address.offset:5 111011 address.base:5 rt:5";
    features = ["simd"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
}

instruction "uzp1/v8b" {
    architecture = "aarch64";
    mnemonic = "uzp1";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 000110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp1/v16b" {
    architecture = "aarch64";
    mnemonic = "uzp1";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 000110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp1/v4h" {
    architecture = "aarch64";
    mnemonic = "uzp1";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110010 rm:5 000110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp1/v8h" {
    architecture = "aarch64";
    mnemonic = "uzp1";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110010 rm:5 000110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp1/v2s" {
    architecture = "aarch64";
    mnemonic = "uzp1";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110100 rm:5 000110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp1/v4s" {
    architecture = "aarch64";
    mnemonic = "uzp1";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110100 rm:5 000110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp1/v2d" {
    architecture = "aarch64";
    mnemonic = "uzp1";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01001110110 rm:5 000110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn1/v8b" {
    architecture = "aarch64";
    mnemonic = "trn1";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn1/v16b" {
    architecture = "aarch64";
    mnemonic = "trn1";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn1/v4h" {
    architecture = "aarch64";
    mnemonic = "trn1";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110010 rm:5 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn1/v8h" {
    architecture = "aarch64";
    mnemonic = "trn1";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110010 rm:5 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn1/v2s" {
    architecture = "aarch64";
    mnemonic = "trn1";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110100 rm:5 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn1/v4s" {
    architecture = "aarch64";
    mnemonic = "trn1";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110100 rm:5 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn1/v2d" {
    architecture = "aarch64";
    mnemonic = "trn1";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01001110110 rm:5 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip1/v8b" {
    architecture = "aarch64";
    mnemonic = "zip1";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip1/v16b" {
    architecture = "aarch64";
    mnemonic = "zip1";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip1/v4h" {
    architecture = "aarch64";
    mnemonic = "zip1";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110010 rm:5 001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip1/v8h" {
    architecture = "aarch64";
    mnemonic = "zip1";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110010 rm:5 001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip1/v2s" {
    architecture = "aarch64";
    mnemonic = "zip1";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110100 rm:5 001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip1/v4s" {
    architecture = "aarch64";
    mnemonic = "zip1";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110100 rm:5 001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip1/v2d" {
    architecture = "aarch64";
    mnemonic = "zip1";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01001110110 rm:5 001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp2/v8b" {
    architecture = "aarch64";
    mnemonic = "uzp2";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp2/v16b" {
    architecture = "aarch64";
    mnemonic = "uzp2";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp2/v4h" {
    architecture = "aarch64";
    mnemonic = "uzp2";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110010 rm:5 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp2/v8h" {
    architecture = "aarch64";
    mnemonic = "uzp2";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110010 rm:5 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp2/v2s" {
    architecture = "aarch64";
    mnemonic = "uzp2";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110100 rm:5 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp2/v4s" {
    architecture = "aarch64";
    mnemonic = "uzp2";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110100 rm:5 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uzp2/v2d" {
    architecture = "aarch64";
    mnemonic = "uzp2";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01001110110 rm:5 010110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn2/v8b" {
    architecture = "aarch64";
    mnemonic = "trn2";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn2/v16b" {
    architecture = "aarch64";
    mnemonic = "trn2";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn2/v4h" {
    architecture = "aarch64";
    mnemonic = "trn2";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110010 rm:5 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn2/v8h" {
    architecture = "aarch64";
    mnemonic = "trn2";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110010 rm:5 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn2/v2s" {
    architecture = "aarch64";
    mnemonic = "trn2";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110100 rm:5 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn2/v4s" {
    architecture = "aarch64";
    mnemonic = "trn2";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110100 rm:5 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "trn2/v2d" {
    architecture = "aarch64";
    mnemonic = "trn2";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01001110110 rm:5 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip2/v8b" {
    architecture = "aarch64";
    mnemonic = "zip2";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip2/v16b" {
    architecture = "aarch64";
    mnemonic = "zip2";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip2/v4h" {
    architecture = "aarch64";
    mnemonic = "zip2";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110010 rm:5 011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip2/v8h" {
    architecture = "aarch64";
    mnemonic = "zip2";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110010 rm:5 011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip2/v2s" {
    architecture = "aarch64";
    mnemonic = "zip2";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110100 rm:5 011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip2/v4s" {
    architecture = "aarch64";
    mnemonic = "zip2";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110100 rm:5 011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "zip2/v2d" {
    architecture = "aarch64";
    mnemonic = "zip2";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01001110110 rm:5 011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "ext/v8b" {
    architecture = "aarch64";
    mnemonic = "ext";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b", "index:0..7"];
    builtin = false;
    encoding = "00101110000 rm:5 0 index:4 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "tbl/v8b-1" {
    architecture = "aarch64";
    mnemonic = "tbl";
    operands = ["rd:v8b", "rn:list_v16b", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 000000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "tbx/v8b-1" {
    architecture = "aarch64";
    mnemonic = "tbx";
    operands = ["rd:v8b", "rn:list_v16b", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 000100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "rd"];
    writes = ["rd"];
}

instruction "tbl/v8b-2" {
    architecture = "aarch64";
    mnemonic = "tbl";
    operands = ["rd:v8b", "rn:list_v16b_2", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 001000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "tbx/v8b-2" {
    architecture = "aarch64";
    mnemonic = "tbx";
    operands = ["rd:v8b", "rn:list_v16b_2", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 001100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "rd"];
    writes = ["rd"];
}

instruction "tbl/v8b-3" {
    architecture = "aarch64";
    mnemonic = "tbl";
    operands = ["rd:v8b", "rn:list_v16b_3", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 010000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "tbx/v8b-3" {
    architecture = "aarch64";
    mnemonic = "tbx";
    operands = ["rd:v8b", "rn:list_v16b_3", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 010100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "rd"];
    writes = ["rd"];
}

instruction "tbl/v8b-4" {
    architecture = "aarch64";
    mnemonic = "tbl";
    operands = ["rd:v8b", "rn:list_v16b_4", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 011000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "tbx/v8b-4" {
    architecture = "aarch64";
    mnemonic = "tbx";
    operands = ["rd:v8b", "rn:list_v16b_4", "rm:v8b"];
    builtin = false;
    encoding = "00001110000 rm:5 011100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "rd"];
    writes = ["rd"];
}

instruction "ext/v16b" {
    architecture = "aarch64";
    mnemonic = "ext";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b", "index:0..15"];
    builtin = false;
    encoding = "01101110000 rm:5 0 index:4 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "tbl/v16b-1" {
    architecture = "aarch64";
    mnemonic = "tbl";
    operands = ["rd:v16b", "rn:list_v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 000000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "tbx/v16b-1" {
    architecture = "aarch64";
    mnemonic = "tbx";
    operands = ["rd:v16b", "rn:list_v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 000100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "rd"];
    writes = ["rd"];
}

instruction "tbl/v16b-2" {
    architecture = "aarch64";
    mnemonic = "tbl";
    operands = ["rd:v16b", "rn:list_v16b_2", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 001000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "tbx/v16b-2" {
    architecture = "aarch64";
    mnemonic = "tbx";
    operands = ["rd:v16b", "rn:list_v16b_2", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 001100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "rd"];
    writes = ["rd"];
}

instruction "tbl/v16b-3" {
    architecture = "aarch64";
    mnemonic = "tbl";
    operands = ["rd:v16b", "rn:list_v16b_3", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 010000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "tbx/v16b-3" {
    architecture = "aarch64";
    mnemonic = "tbx";
    operands = ["rd:v16b", "rn:list_v16b_3", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 010100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "rd"];
    writes = ["rd"];
}

instruction "tbl/v16b-4" {
    architecture = "aarch64";
    mnemonic = "tbl";
    operands = ["rd:v16b", "rn:list_v16b_4", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 011000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "tbx/v16b-4" {
    architecture = "aarch64";
    mnemonic = "tbx";
    operands = ["rd:v16b", "rn:list_v16b_4", "rm:v16b"];
    builtin = false;
    encoding = "01001110000 rm:5 011100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "rd"];
    writes = ["rd"];
}

instruction "mul/v4h-element" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111101 rm[5] rm[4] rm[3:0] 1000 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mul/v8h-element" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111101 rm[5] rm[4] rm[3:0] 1000 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mul/v2s-element" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 1000 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mul/v4s-element" {
    architecture = "aarch64";
    mnemonic = "mul";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 1000 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "mla/v4h-element" {
    architecture = "aarch64";
    mnemonic = "mla";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0010111101 rm[5] rm[4] rm[3:0] 0000 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mla/v8h-element" {
    architecture = "aarch64";
    mnemonic = "mla";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0110111101 rm[5] rm[4] rm[3:0] 0000 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mla/v2s-element" {
    architecture = "aarch64";
    mnemonic = "mla";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4:0] 0000 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mla/v4s-element" {
    architecture = "aarch64";
    mnemonic = "mla";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4:0] 0000 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mls/v4h-element" {
    architecture = "aarch64";
    mnemonic = "mls";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0010111101 rm[5] rm[4] rm[3:0] 0100 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mls/v8h-element" {
    architecture = "aarch64";
    mnemonic = "mls";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0110111101 rm[5] rm[4] rm[3:0] 0100 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mls/v2s-element" {
    architecture = "aarch64";
    mnemonic = "mls";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4:0] 0100 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "mls/v4s-element" {
    architecture = "aarch64";
    mnemonic = "mls";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4:0] 0100 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "sqdmulh/v4h-element" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111101 rm[5] rm[4] rm[3:0] 1100 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/v8h-element" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111101 rm[5] rm[4] rm[3:0] 1100 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/v2s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 1100 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 1100 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/h-element" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:h", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0101111101 rm[5] rm[4] rm[3:0] 1100 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:s", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0101111110 rm[5] rm[4:0] 1100 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/v4h-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111101 rm[5] rm[4] rm[3:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/v8h-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111101 rm[5] rm[4] rm[3:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/v2s-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/h-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:h", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0101111101 rm[5] rm[4] rm[3:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/s-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:s", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0101111110 rm[5] rm[4:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/v4h-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0010111101 rm[5] rm[4] rm[3:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/v8h-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0110111101 rm[5] rm[4] rm[3:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/v2s-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/h-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:h", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0111111101 rm[5] rm[4] rm[3:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/s-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:s", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0111111110 rm[5] rm[4:0] 1101 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/v4h-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0010111101 rm[5] rm[4] rm[3:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/v8h-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0110111101 rm[5] rm[4] rm[3:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/v2s-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/h-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:h", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0111111101 rm[5] rm[4] rm[3:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/s-element" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:s", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0111111110 rm[5] rm[4:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "smlal/v4s-element" {
    architecture = "aarch64";
    mnemonic = "smlal";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111101 rm[5] rm[4] rm[3:0] 0010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlal2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "smlal2";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111101 rm[5] rm[4] rm[3:0] 0010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlal/v2d-element" {
    architecture = "aarch64";
    mnemonic = "smlal";
    operands = ["rd:v2d", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 0010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlal2/v2d-element" {
    architecture = "aarch64";
    mnemonic = "smlal2";
    operands = ["rd:v2d", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 0010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "sqdmlal/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlal";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111101 rm[5] rm[4] rm[3:0] 0011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlal2";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111101 rm[5] rm[4] rm[3:0] 0011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal/s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlal";
    operands = ["rd:s", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0101111101 rm[5] rm[4] rm[3:0] 0011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal/v2d-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlal";
    operands = ["rd:v2d", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 0011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal2/v2d-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlal2";
    operands = ["rd:v2d", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 0011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal/d-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlal";
    operands = ["rd:d", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0101111110 rm[5] rm[4:0] 0011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "smlsl/v4s-element" {
    architecture = "aarch64";
    mnemonic = "smlsl";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111101 rm[5] rm[4] rm[3:0] 0110 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlsl2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "smlsl2";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111101 rm[5] rm[4] rm[3:0] 0110 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlsl/v2d-element" {
    architecture = "aarch64";
    mnemonic = "smlsl";
    operands = ["rd:v2d", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 0110 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlsl2/v2d-element" {
    architecture = "aarch64";
    mnemonic = "smlsl2";
    operands = ["rd:v2d", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 0110 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "sqdmlsl/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111101 rm[5] rm[4] rm[3:0] 0111 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl2";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111101 rm[5] rm[4] rm[3:0] 0111 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl/s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl";
    operands = ["rd:s", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0101111101 rm[5] rm[4] rm[3:0] 0111 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl/v2d-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl";
    operands = ["rd:v2d", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 0111 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl2/v2d-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl2";
    operands = ["rd:v2d", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 0111 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl/d-element" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl";
    operands = ["rd:d", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0101111110 rm[5] rm[4:0] 0111 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "smull/v4s-element" {
    architecture = "aarch64";
    mnemonic = "smull";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111101 rm[5] rm[4] rm[3:0] 1010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smull2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "smull2";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111101 rm[5] rm[4] rm[3:0] 1010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smull/v2d-element" {
    architecture = "aarch64";
    mnemonic = "smull";
    operands = ["rd:v2d", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 1010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smull2/v2d-element" {
    architecture = "aarch64";
    mnemonic = "smull2";
    operands = ["rd:v2d", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 1010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sqdmull/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmull";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111101 rm[5] rm[4] rm[3:0] 1011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmull2";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111101 rm[5] rm[4] rm[3:0] 1011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull/s-element" {
    architecture = "aarch64";
    mnemonic = "sqdmull";
    operands = ["rd:s", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0101111101 rm[5] rm[4] rm[3:0] 1011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull/v2d-element" {
    architecture = "aarch64";
    mnemonic = "sqdmull";
    operands = ["rd:v2d", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 1011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull2/v2d-element" {
    architecture = "aarch64";
    mnemonic = "sqdmull2";
    operands = ["rd:v2d", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 1011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull/d-element" {
    architecture = "aarch64";
    mnemonic = "sqdmull";
    operands = ["rd:d", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0101111110 rm[5] rm[4:0] 1011 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "umlal/v4s-element" {
    architecture = "aarch64";
    mnemonic = "umlal";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0010111101 rm[5] rm[4] rm[3:0] 0010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlal2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "umlal2";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0110111101 rm[5] rm[4] rm[3:0] 0010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlal/v2d-element" {
    architecture = "aarch64";
    mnemonic = "umlal";
    operands = ["rd:v2d", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4:0] 0010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlal2/v2d-element" {
    architecture = "aarch64";
    mnemonic = "umlal2";
    operands = ["rd:v2d", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4:0] 0010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlsl/v4s-element" {
    architecture = "aarch64";
    mnemonic = "umlsl";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0010111101 rm[5] rm[4] rm[3:0] 0110 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlsl2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "umlsl2";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0110111101 rm[5] rm[4] rm[3:0] 0110 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlsl/v2d-element" {
    architecture = "aarch64";
    mnemonic = "umlsl";
    operands = ["rd:v2d", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4:0] 0110 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlsl2/v2d-element" {
    architecture = "aarch64";
    mnemonic = "umlsl2";
    operands = ["rd:v2d", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4:0] 0110 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umull/v4s-element" {
    architecture = "aarch64";
    mnemonic = "umull";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0010111101 rm[5] rm[4] rm[3:0] 1010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umull2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "umull2";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0110111101 rm[5] rm[4] rm[3:0] 1010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umull/v2d-element" {
    architecture = "aarch64";
    mnemonic = "umull";
    operands = ["rd:v2d", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4:0] 1010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umull2/v2d-element" {
    architecture = "aarch64";
    mnemonic = "umull2";
    operands = ["rd:v2d", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4:0] 1010 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "fmla/v4h-element" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111100 rm[5] rm[4] rm[3:0] 0001 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmla/v8h-element" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111100 rm[5] rm[4] rm[3:0] 0001 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmla/h-element" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:h", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0101111100 rm[5] rm[4] rm[3:0] 0001 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmla/s-element" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:s", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0101111110 rm[5] rm[4:0] 0001 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmla/d-element" {
    architecture = "aarch64";
    mnemonic = "fmla";
    operands = ["rd:d", "rn:d", "rm:lane_d"];
    builtin = false;
    encoding = "01011111110 rm[4:0] 0001 rm[5] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/v4h-element" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111100 rm[5] rm[4] rm[3:0] 0101 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/v8h-element" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111100 rm[5] rm[4] rm[3:0] 0101 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/h-element" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:h", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0101111100 rm[5] rm[4] rm[3:0] 0101 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/s-element" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:s", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0101111110 rm[5] rm[4:0] 0101 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmls/d-element" {
    architecture = "aarch64";
    mnemonic = "fmls";
    operands = ["rd:d", "rn:d", "rm:lane_d"];
    builtin = false;
    encoding = "01011111110 rm[4:0] 0101 rm[5] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/v4h-element" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111100 rm[5] rm[4] rm[3:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/v8h-element" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111100 rm[5] rm[4] rm[3:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/h-element" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:h", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0101111100 rm[5] rm[4] rm[3:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/s-element" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:s", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0101111110 rm[5] rm[4:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmul/d-element" {
    architecture = "aarch64";
    mnemonic = "fmul";
    operands = ["rd:d", "rn:d", "rm:lane_d"];
    builtin = false;
    encoding = "01011111110 rm[4:0] 1001 rm[5] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmulx/v4h-element" {
    architecture = "aarch64";
    mnemonic = "fmulx";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0010111100 rm[5] rm[4] rm[3:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmulx/v8h-element" {
    architecture = "aarch64";
    mnemonic = "fmulx";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0110111100 rm[5] rm[4] rm[3:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmulx/v2s-element" {
    architecture = "aarch64";
    mnemonic = "fmulx";
    operands = ["rd:v2s", "rn:v2s", "rm:lane_s"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmulx/v4s-element" {
    architecture = "aarch64";
    mnemonic = "fmulx";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmulx/v2d-element" {
    architecture = "aarch64";
    mnemonic = "fmulx";
    operands = ["rd:v2d", "rn:v2d", "rm:lane_d"];
    builtin = false;
    encoding = "01101111110 rm[4:0] 1001 rm[5] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmulx/h-element" {
    architecture = "aarch64";
    mnemonic = "fmulx";
    operands = ["rd:h", "rn:h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0111111100 rm[5] rm[4] rm[3:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["fp16"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmulx/s-element" {
    architecture = "aarch64";
    mnemonic = "fmulx";
    operands = ["rd:s", "rn:s", "rm:lane_s"];
    builtin = false;
    encoding = "0111111110 rm[5] rm[4:0] 1001 rm[6] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmulx/d-element" {
    architecture = "aarch64";
    mnemonic = "fmulx";
    operands = ["rd:d", "rn:d", "rm:lane_d"];
    builtin = false;
    encoding = "01111111110 rm[4:0] 1001 rm[5] 0 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "sdot/v2s-element" {
    architecture = "aarch64";
    mnemonic = "sdot";
    operands = ["rd:v2s", "rn:v8b", "rm:lane_4b"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 1110 rm[6] 0 rn:5 rd:5";
    features = ["dotprod"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "sdot/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sdot";
    operands = ["rd:v4s", "rn:v16b", "rm:lane_4b"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 1110 rm[6] 0 rn:5 rd:5";
    features = ["dotprod"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "udot/v2s-element" {
    architecture = "aarch64";
    mnemonic = "udot";
    operands = ["rd:v2s", "rn:v8b", "rm:lane_4b"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4:0] 1110 rm[6] 0 rn:5 rd:5";
    features = ["dotprod"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "udot/v4s-element" {
    architecture = "aarch64";
    mnemonic = "udot";
    operands = ["rd:v4s", "rn:v16b", "rm:lane_4b"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4:0] 1110 rm[6] 0 rn:5 rd:5";
    features = ["dotprod"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "usdot/v2s-element" {
    architecture = "aarch64";
    mnemonic = "usdot";
    operands = ["rd:v2s", "rn:v8b", "rm:lane_4b"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["i8mm"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "usdot/v4s-element" {
    architecture = "aarch64";
    mnemonic = "usdot";
    operands = ["rd:v4s", "rn:v16b", "rm:lane_4b"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["i8mm"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "sudot/v2s-element" {
    architecture = "aarch64";
    mnemonic = "sudot";
    operands = ["rd:v2s", "rn:v8b", "rm:lane_4b"];
    builtin = false;
    encoding = "0000111100 rm[5] rm[4:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["i8mm"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "sudot/v4s-element" {
    architecture = "aarch64";
    mnemonic = "sudot";
    operands = ["rd:v4s", "rn:v16b", "rm:lane_4b"];
    builtin = false;
    encoding = "0100111100 rm[5] rm[4:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["i8mm"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "bfdot/v2s-element" {
    architecture = "aarch64";
    mnemonic = "bfdot";
    operands = ["rd:v2s", "rn:v4h", "rm:lane_2h"];
    builtin = false;
    encoding = "0000111101 rm[5] rm[4:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["bf16"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "bfdot/v4s-element" {
    architecture = "aarch64";
    mnemonic = "bfdot";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_2h"];
    builtin = false;
    encoding = "0100111101 rm[5] rm[4:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["bf16"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "fmlal/v2s-element" {
    architecture = "aarch64";
    mnemonic = "fmlal";
    operands = ["rd:v2s", "rn:v2h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4] rm[3:0] 0000 rm[6] 0 rn:5 rd:5";
    features = ["fp16fml"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmlal/v4s-element" {
    architecture = "aarch64";
    mnemonic = "fmlal";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4] rm[3:0] 0000 rm[6] 0 rn:5 rd:5";
    features = ["fp16fml"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmlsl/v2s-element" {
    architecture = "aarch64";
    mnemonic = "fmlsl";
    operands = ["rd:v2s", "rn:v2h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111110 rm[5] rm[4] rm[3:0] 0100 rm[6] 0 rn:5 rd:5";
    features = ["fp16fml"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmlsl/v4s-element" {
    architecture = "aarch64";
    mnemonic = "fmlsl";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111110 rm[5] rm[4] rm[3:0] 0100 rm[6] 0 rn:5 rd:5";
    features = ["fp16fml"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmlal2/v2s-element" {
    architecture = "aarch64";
    mnemonic = "fmlal2";
    operands = ["rd:v2s", "rn:v2h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4] rm[3:0] 1000 rm[6] 0 rn:5 rd:5";
    features = ["fp16fml"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmlal2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "fmlal2";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4] rm[3:0] 1000 rm[6] 0 rn:5 rd:5";
    features = ["fp16fml"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmlsl2/v2s-element" {
    architecture = "aarch64";
    mnemonic = "fmlsl2";
    operands = ["rd:v2s", "rn:v2h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0010111110 rm[5] rm[4] rm[3:0] 1100 rm[6] 0 rn:5 rd:5";
    features = ["fp16fml"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fmlsl2/v4s-element" {
    architecture = "aarch64";
    mnemonic = "fmlsl2";
    operands = ["rd:v4s", "rn:v4h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0110111110 rm[5] rm[4] rm[3:0] 1100 rm[6] 0 rn:5 rd:5";
    features = ["fp16fml"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "bfmlalb/v4s-element" {
    architecture = "aarch64";
    mnemonic = "bfmlalb";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0000111111 rm[5] rm[4] rm[3:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["bf16"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "bfmlalt/v4s-element" {
    architecture = "aarch64";
    mnemonic = "bfmlalt";
    operands = ["rd:v4s", "rn:v8h", "rm:lane_h_low"];
    builtin = false;
    encoding = "0100111111 rm[5] rm[4] rm[3:0] 1111 rm[6] 0 rn:5 rd:5";
    features = ["bf16"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "fcmla/v4h-element" {
    architecture = "aarch64";
    mnemonic = "fcmla";
    operands = ["rd:v4h", "rn:v4h", "rm:lane_h2_low", "rotation:rotation90"];
    builtin = false;
    encoding = "0010111101 rm[4] 0 rm[3:0] 0 rotation:2 100 rn:5 rd:5";
    features = ["fcma"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmla/v8h-element" {
    architecture = "aarch64";
    mnemonic = "fcmla";
    operands = ["rd:v8h", "rn:v8h", "rm:lane_h4_low", "rotation:rotation90"];
    builtin = false;
    encoding = "0110111101 rm[4] 0 rm[3:0] 0 rotation:2 1 rm[5] 0 rn:5 rd:5";
    features = ["fcma"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "fcmla/v4s-element" {
    architecture = "aarch64";
    mnemonic = "fcmla";
    operands = ["rd:v4s", "rn:v4s", "rm:lane_s2", "rotation:rotation90"];
    builtin = false;
    encoding = "01101111100 rm[4:0] 0 rotation:2 1 rm[5] 0 rn:5 rd:5";
    features = ["fcma"];
    reads = ["rd", "rn", "rm", "fpcr"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/v8b" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110001 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/v16b" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110001 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/v4h" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/v8h" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110011 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/v2s" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/v4s" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110101 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/v2d" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01001110111 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/b" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:b", "rn:b", "rm:b"];
    builtin = false;
    encoding = "01011110001 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/h" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01011110011 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/s" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01011110101 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqadd/d" {
    architecture = "aarch64";
    mnemonic = "sqadd";
    operands = ["rd:d", "rn:d", "rm:d"];
    builtin = false;
    encoding = "01011110111 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/v8b" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00101110001 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/v16b" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01101110001 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/v4h" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00101110011 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/v8h" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01101110011 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/v2s" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00101110101 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/v4s" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01101110101 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/v2d" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01101110111 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/b" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:b", "rn:b", "rm:b"];
    builtin = false;
    encoding = "01111110001 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/h" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01111110011 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/s" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01111110101 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqadd/d" {
    architecture = "aarch64";
    mnemonic = "uqadd";
    operands = ["rd:d", "rn:d", "rm:d"];
    builtin = false;
    encoding = "01111110111 rm:5 000011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/v8b" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110001 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/v16b" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110001 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/v4h" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/v8h" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110011 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/v2s" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/v4s" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110101 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/v2d" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01001110111 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/b" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:b", "rn:b", "rm:b"];
    builtin = false;
    encoding = "01011110001 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/h" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01011110011 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/s" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01011110101 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqsub/d" {
    architecture = "aarch64";
    mnemonic = "sqsub";
    operands = ["rd:d", "rn:d", "rm:d"];
    builtin = false;
    encoding = "01011110111 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/v8b" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00101110001 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/v16b" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01101110001 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/v4h" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00101110011 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/v8h" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01101110011 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/v2s" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00101110101 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/v4s" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01101110101 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/v2d" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01101110111 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/b" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:b", "rn:b", "rm:b"];
    builtin = false;
    encoding = "01111110001 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/h" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01111110011 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/s" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01111110101 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqsub/d" {
    architecture = "aarch64";
    mnemonic = "uqsub";
    operands = ["rd:d", "rn:d", "rm:d"];
    builtin = false;
    encoding = "01111110111 rm:5 001011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v8b" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110001 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v16b" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110001 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v4h" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v8h" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110011 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v2s" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v4s" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110101 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v2d" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01001110111 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/b" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:b", "rn:b", "rm:b"];
    builtin = false;
    encoding = "01011110001 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/h" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01011110011 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/s" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01011110101 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/d" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:d", "rn:d", "rm:d"];
    builtin = false;
    encoding = "01011110111 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v8b" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00101110001 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v16b" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01101110001 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v4h" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00101110011 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v8h" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01101110011 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v2s" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00101110101 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v4s" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01101110101 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v2d" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01101110111 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/b" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:b", "rn:b", "rm:b"];
    builtin = false;
    encoding = "01111110001 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/h" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01111110011 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/s" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01111110101 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/d" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:d", "rn:d", "rm:d"];
    builtin = false;
    encoding = "01111110111 rm:5 010011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/v8b" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00001110001 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/v16b" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110001 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/v4h" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/v8h" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110011 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/v2s" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/v4s" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110101 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/v2d" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01001110111 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/b" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:b", "rn:b", "rm:b"];
    builtin = false;
    encoding = "01011110001 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/h" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01011110011 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/s" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01011110101 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshl/d" {
    architecture = "aarch64";
    mnemonic = "sqrshl";
    operands = ["rd:d", "rn:d", "rm:d"];
    builtin = false;
    encoding = "01011110111 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/v8b" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:v8b", "rn:v8b", "rm:v8b"];
    builtin = false;
    encoding = "00101110001 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/v16b" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:v16b", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01101110001 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/v4h" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00101110011 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/v8h" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01101110011 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/v2s" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00101110101 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/v4s" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01101110101 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/v2d" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:v2d", "rn:v2d", "rm:v2d"];
    builtin = false;
    encoding = "01101110111 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/b" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:b", "rn:b", "rm:b"];
    builtin = false;
    encoding = "01111110001 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/h" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01111110011 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/s" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01111110101 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshl/d" {
    architecture = "aarch64";
    mnemonic = "uqrshl";
    operands = ["rd:d", "rn:d", "rm:d"];
    builtin = false;
    encoding = "01111110111 rm:5 010111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/v8b" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:v8b", "rn:v8b"];
    builtin = false;
    encoding = "0000111000100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/v16b" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:v16b", "rn:v16b"];
    builtin = false;
    encoding = "0100111000100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/v4h" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:v4h", "rn:v4h"];
    builtin = false;
    encoding = "0000111001100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/v8h" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:v8h", "rn:v8h"];
    builtin = false;
    encoding = "0100111001100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/v2s" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:v2s", "rn:v2s"];
    builtin = false;
    encoding = "0000111010100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/v4s" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:v4s", "rn:v4s"];
    builtin = false;
    encoding = "0100111010100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/v2d" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:v2d", "rn:v2d"];
    builtin = false;
    encoding = "0100111011100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/b" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:b", "rn:b"];
    builtin = false;
    encoding = "0101111000100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/h" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:h", "rn:h"];
    builtin = false;
    encoding = "0101111001100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/s" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:s", "rn:s"];
    builtin = false;
    encoding = "0101111010100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqabs/d" {
    architecture = "aarch64";
    mnemonic = "sqabs";
    operands = ["rd:d", "rn:d"];
    builtin = false;
    encoding = "0101111011100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/v8b" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:v8b", "rn:v8b"];
    builtin = false;
    encoding = "0010111000100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/v16b" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:v16b", "rn:v16b"];
    builtin = false;
    encoding = "0110111000100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/v4h" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:v4h", "rn:v4h"];
    builtin = false;
    encoding = "0010111001100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/v8h" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:v8h", "rn:v8h"];
    builtin = false;
    encoding = "0110111001100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/v2s" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:v2s", "rn:v2s"];
    builtin = false;
    encoding = "0010111010100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/v4s" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:v4s", "rn:v4s"];
    builtin = false;
    encoding = "0110111010100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/v2d" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:v2d", "rn:v2d"];
    builtin = false;
    encoding = "0110111011100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/b" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:b", "rn:b"];
    builtin = false;
    encoding = "0111111000100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/h" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:h", "rn:h"];
    builtin = false;
    encoding = "0111111001100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/s" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:s", "rn:s"];
    builtin = false;
    encoding = "0111111010100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqneg/d" {
    architecture = "aarch64";
    mnemonic = "sqneg";
    operands = ["rd:d", "rn:d"];
    builtin = false;
    encoding = "0111111011100000011110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/v8b" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:v8b", "rn:v8b"];
    builtin = false;
    encoding = "0000111000100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/v16b" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:v16b", "rn:v16b"];
    builtin = false;
    encoding = "0100111000100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/v4h" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:v4h", "rn:v4h"];
    builtin = false;
    encoding = "0000111001100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/v8h" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:v8h", "rn:v8h"];
    builtin = false;
    encoding = "0100111001100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/v2s" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:v2s", "rn:v2s"];
    builtin = false;
    encoding = "0000111010100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/v4s" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:v4s", "rn:v4s"];
    builtin = false;
    encoding = "0100111010100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/v2d" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:v2d", "rn:v2d"];
    builtin = false;
    encoding = "0100111011100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/b" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:b", "rn:b"];
    builtin = false;
    encoding = "0101111000100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/h" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:h", "rn:h"];
    builtin = false;
    encoding = "0101111001100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/s" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:s", "rn:s"];
    builtin = false;
    encoding = "0101111010100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "suqadd/d" {
    architecture = "aarch64";
    mnemonic = "suqadd";
    operands = ["rd:d", "rn:d"];
    builtin = false;
    encoding = "0101111011100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/v8b" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:v8b", "rn:v8b"];
    builtin = false;
    encoding = "0010111000100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/v16b" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:v16b", "rn:v16b"];
    builtin = false;
    encoding = "0110111000100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/v4h" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:v4h", "rn:v4h"];
    builtin = false;
    encoding = "0010111001100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/v8h" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:v8h", "rn:v8h"];
    builtin = false;
    encoding = "0110111001100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/v2s" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:v2s", "rn:v2s"];
    builtin = false;
    encoding = "0010111010100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/v4s" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:v4s", "rn:v4s"];
    builtin = false;
    encoding = "0110111010100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/v2d" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:v2d", "rn:v2d"];
    builtin = false;
    encoding = "0110111011100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/b" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:b", "rn:b"];
    builtin = false;
    encoding = "0111111000100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/h" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:h", "rn:h"];
    builtin = false;
    encoding = "0111111001100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/s" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:s", "rn:s"];
    builtin = false;
    encoding = "0111111010100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "usqadd/d" {
    architecture = "aarch64";
    mnemonic = "usqadd";
    operands = ["rd:d", "rn:d"];
    builtin = false;
    encoding = "0111111011100000001110 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/v4h" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/v8h" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110011 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/v2s" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/v4s" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110101 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/h" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01011110011 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmulh/s" {
    architecture = "aarch64";
    mnemonic = "sqdmulh";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01011110101 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/v4h" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00101110011 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/v8h" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01101110011 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/v2s" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00101110101 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/v4s" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01101110101 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/h" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01111110011 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmulh/s" {
    architecture = "aarch64";
    mnemonic = "sqrdmulh";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01111110101 rm:5 101101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/v4h" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00101110010 rm:5 100001 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/v8h" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01101110010 rm:5 100001 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/v2s" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00101110100 rm:5 100001 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/v4s" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01101110100 rm:5 100001 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/h" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01111110010 rm:5 100001 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlah/s" {
    architecture = "aarch64";
    mnemonic = "sqrdmlah";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01111110100 rm:5 100001 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/v4h" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:v4h", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00101110010 rm:5 100011 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/v8h" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:v8h", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01101110010 rm:5 100011 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/v2s" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:v2s", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00101110100 rm:5 100011 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/v4s" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:v4s", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01101110100 rm:5 100011 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/h" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:h", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01111110010 rm:5 100011 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqrdmlsh/s" {
    architecture = "aarch64";
    mnemonic = "sqrdmlsh";
    operands = ["rd:s", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01111110100 rm:5 100011 rn:5 rd:5";
    features = ["rdma"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal/v4s" {
    architecture = "aarch64";
    mnemonic = "sqdmlal";
    operands = ["rd:v4s", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 100100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal2/v4s" {
    architecture = "aarch64";
    mnemonic = "sqdmlal2";
    operands = ["rd:v4s", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110011 rm:5 100100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal/s" {
    architecture = "aarch64";
    mnemonic = "sqdmlal";
    operands = ["rd:s", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01011110011 rm:5 100100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal/v2d" {
    architecture = "aarch64";
    mnemonic = "sqdmlal";
    operands = ["rd:v2d", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 100100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal2/v2d" {
    architecture = "aarch64";
    mnemonic = "sqdmlal2";
    operands = ["rd:v2d", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110101 rm:5 100100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlal/d" {
    architecture = "aarch64";
    mnemonic = "sqdmlal";
    operands = ["rd:d", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01011110101 rm:5 100100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl/v4s" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl";
    operands = ["rd:v4s", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 101100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl2/v4s" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl2";
    operands = ["rd:v4s", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110011 rm:5 101100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl/s" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl";
    operands = ["rd:s", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01011110011 rm:5 101100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl/v2d" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl";
    operands = ["rd:v2d", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 101100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl2/v2d" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl2";
    operands = ["rd:v2d", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110101 rm:5 101100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmlsl/d" {
    architecture = "aarch64";
    mnemonic = "sqdmlsl";
    operands = ["rd:d", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01011110101 rm:5 101100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull/v4s" {
    architecture = "aarch64";
    mnemonic = "sqdmull";
    operands = ["rd:v4s", "rn:v4h", "rm:v4h"];
    builtin = false;
    encoding = "00001110011 rm:5 110100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull2/v4s" {
    architecture = "aarch64";
    mnemonic = "sqdmull2";
    operands = ["rd:v4s", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110011 rm:5 110100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull/s" {
    architecture = "aarch64";
    mnemonic = "sqdmull";
    operands = ["rd:s", "rn:h", "rm:h"];
    builtin = false;
    encoding = "01011110011 rm:5 110100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull/v2d" {
    architecture = "aarch64";
    mnemonic = "sqdmull";
    operands = ["rd:v2d", "rn:v2s", "rm:v2s"];
    builtin = false;
    encoding = "00001110101 rm:5 110100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull2/v2d" {
    architecture = "aarch64";
    mnemonic = "sqdmull2";
    operands = ["rd:v2d", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110101 rm:5 110100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqdmull/d" {
    architecture = "aarch64";
    mnemonic = "sqdmull";
    operands = ["rd:d", "rn:s", "rm:s"];
    builtin = false;
    encoding = "01011110101 rm:5 110100 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v8b-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v8b", "rn:v8b", "amount:0..7"];
    builtin = false;
    encoding = "000011110 8+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v16b-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v16b", "rn:v16b", "amount:0..7"];
    builtin = false;
    encoding = "010011110 8+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v4h-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v4h", "rn:v4h", "amount:0..15"];
    builtin = false;
    encoding = "000011110 16+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v8h-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v8h", "rn:v8h", "amount:0..15"];
    builtin = false;
    encoding = "010011110 16+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v2s-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v2s", "rn:v2s", "amount:0..31"];
    builtin = false;
    encoding = "000011110 32+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v4s-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v4s", "rn:v4s", "amount:0..31"];
    builtin = false;
    encoding = "010011110 32+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/v2d-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:v2d", "rn:v2d", "amount:0..63"];
    builtin = false;
    encoding = "010011110 64+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/b-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:b", "rn:b", "amount:0..7"];
    builtin = false;
    encoding = "010111110 8+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/h-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:h", "rn:h", "amount:0..15"];
    builtin = false;
    encoding = "010111110 16+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/s-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:s", "rn:s", "amount:0..31"];
    builtin = false;
    encoding = "010111110 32+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshl/d-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshl";
    operands = ["rd:d", "rn:d", "amount:0..63"];
    builtin = false;
    encoding = "010111110 64+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v8b-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v8b", "rn:v8b", "amount:0..7"];
    builtin = false;
    encoding = "001011110 8+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v16b-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v16b", "rn:v16b", "amount:0..7"];
    builtin = false;
    encoding = "011011110 8+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v4h-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v4h", "rn:v4h", "amount:0..15"];
    builtin = false;
    encoding = "001011110 16+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v8h-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v8h", "rn:v8h", "amount:0..15"];
    builtin = false;
    encoding = "011011110 16+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v2s-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v2s", "rn:v2s", "amount:0..31"];
    builtin = false;
    encoding = "001011110 32+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v4s-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v4s", "rn:v4s", "amount:0..31"];
    builtin = false;
    encoding = "011011110 32+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/v2d-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:v2d", "rn:v2d", "amount:0..63"];
    builtin = false;
    encoding = "011011110 64+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/b-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:b", "rn:b", "amount:0..7"];
    builtin = false;
    encoding = "011111110 8+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/h-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:h", "rn:h", "amount:0..15"];
    builtin = false;
    encoding = "011111110 16+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/s-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:s", "rn:s", "amount:0..31"];
    builtin = false;
    encoding = "011111110 32+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshl/d-immediate" {
    architecture = "aarch64";
    mnemonic = "uqshl";
    operands = ["rd:d", "rn:d", "amount:0..63"];
    builtin = false;
    encoding = "011111110 64+amount:7 011101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/v8b-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:v8b", "rn:v8b", "amount:0..7"];
    builtin = false;
    encoding = "001011110 8+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/v16b-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:v16b", "rn:v16b", "amount:0..7"];
    builtin = false;
    encoding = "011011110 8+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/v4h-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:v4h", "rn:v4h", "amount:0..15"];
    builtin = false;
    encoding = "001011110 16+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/v8h-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:v8h", "rn:v8h", "amount:0..15"];
    builtin = false;
    encoding = "011011110 16+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/v2s-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:v2s", "rn:v2s", "amount:0..31"];
    builtin = false;
    encoding = "001011110 32+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/v4s-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:v4s", "rn:v4s", "amount:0..31"];
    builtin = false;
    encoding = "011011110 32+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/v2d-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:v2d", "rn:v2d", "amount:0..63"];
    builtin = false;
    encoding = "011011110 64+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/b-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:b", "rn:b", "amount:0..7"];
    builtin = false;
    encoding = "011111110 8+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/h-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:h", "rn:h", "amount:0..15"];
    builtin = false;
    encoding = "011111110 16+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/s-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:s", "rn:s", "amount:0..31"];
    builtin = false;
    encoding = "011111110 32+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshlu/d-immediate" {
    architecture = "aarch64";
    mnemonic = "sqshlu";
    operands = ["rd:d", "rn:d", "amount:0..63"];
    builtin = false;
    encoding = "011111110 64+amount:7 011001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtn/v8b" {
    architecture = "aarch64";
    mnemonic = "sqxtn";
    operands = ["rd:v8b", "rn:v8h"];
    builtin = false;
    encoding = "0000111000100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtn2/v16b" {
    architecture = "aarch64";
    mnemonic = "sqxtn2";
    operands = ["rd:v16b", "rn:v8h"];
    builtin = false;
    encoding = "0100111000100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtn/b" {
    architecture = "aarch64";
    mnemonic = "sqxtn";
    operands = ["rd:b", "rn:h"];
    builtin = false;
    encoding = "0101111000100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtn/v4h" {
    architecture = "aarch64";
    mnemonic = "sqxtn";
    operands = ["rd:v4h", "rn:v4s"];
    builtin = false;
    encoding = "0000111001100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtn2/v8h" {
    architecture = "aarch64";
    mnemonic = "sqxtn2";
    operands = ["rd:v8h", "rn:v4s"];
    builtin = false;
    encoding = "0100111001100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtn/h" {
    architecture = "aarch64";
    mnemonic = "sqxtn";
    operands = ["rd:h", "rn:s"];
    builtin = false;
    encoding = "0101111001100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtn/v2s" {
    architecture = "aarch64";
    mnemonic = "sqxtn";
    operands = ["rd:v2s", "rn:v2d"];
    builtin = false;
    encoding = "0000111010100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtn2/v4s" {
    architecture = "aarch64";
    mnemonic = "sqxtn2";
    operands = ["rd:v4s", "rn:v2d"];
    builtin = false;
    encoding = "0100111010100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtn/s" {
    architecture = "aarch64";
    mnemonic = "sqxtn";
    operands = ["rd:s", "rn:d"];
    builtin = false;
    encoding = "0101111010100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqxtn/v8b" {
    architecture = "aarch64";
    mnemonic = "uqxtn";
    operands = ["rd:v8b", "rn:v8h"];
    builtin = false;
    encoding = "0010111000100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqxtn2/v16b" {
    architecture = "aarch64";
    mnemonic = "uqxtn2";
    operands = ["rd:v16b", "rn:v8h"];
    builtin = false;
    encoding = "0110111000100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqxtn/b" {
    architecture = "aarch64";
    mnemonic = "uqxtn";
    operands = ["rd:b", "rn:h"];
    builtin = false;
    encoding = "0111111000100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqxtn/v4h" {
    architecture = "aarch64";
    mnemonic = "uqxtn";
    operands = ["rd:v4h", "rn:v4s"];
    builtin = false;
    encoding = "0010111001100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqxtn2/v8h" {
    architecture = "aarch64";
    mnemonic = "uqxtn2";
    operands = ["rd:v8h", "rn:v4s"];
    builtin = false;
    encoding = "0110111001100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqxtn/h" {
    architecture = "aarch64";
    mnemonic = "uqxtn";
    operands = ["rd:h", "rn:s"];
    builtin = false;
    encoding = "0111111001100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqxtn/v2s" {
    architecture = "aarch64";
    mnemonic = "uqxtn";
    operands = ["rd:v2s", "rn:v2d"];
    builtin = false;
    encoding = "0010111010100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqxtn2/v4s" {
    architecture = "aarch64";
    mnemonic = "uqxtn2";
    operands = ["rd:v4s", "rn:v2d"];
    builtin = false;
    encoding = "0110111010100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqxtn/s" {
    architecture = "aarch64";
    mnemonic = "uqxtn";
    operands = ["rd:s", "rn:d"];
    builtin = false;
    encoding = "0111111010100001010010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtun/v8b" {
    architecture = "aarch64";
    mnemonic = "sqxtun";
    operands = ["rd:v8b", "rn:v8h"];
    builtin = false;
    encoding = "0010111000100001001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtun2/v16b" {
    architecture = "aarch64";
    mnemonic = "sqxtun2";
    operands = ["rd:v16b", "rn:v8h"];
    builtin = false;
    encoding = "0110111000100001001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtun/b" {
    architecture = "aarch64";
    mnemonic = "sqxtun";
    operands = ["rd:b", "rn:h"];
    builtin = false;
    encoding = "0111111000100001001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtun/v4h" {
    architecture = "aarch64";
    mnemonic = "sqxtun";
    operands = ["rd:v4h", "rn:v4s"];
    builtin = false;
    encoding = "0010111001100001001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtun2/v8h" {
    architecture = "aarch64";
    mnemonic = "sqxtun2";
    operands = ["rd:v8h", "rn:v4s"];
    builtin = false;
    encoding = "0110111001100001001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtun/h" {
    architecture = "aarch64";
    mnemonic = "sqxtun";
    operands = ["rd:h", "rn:s"];
    builtin = false;
    encoding = "0111111001100001001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtun/v2s" {
    architecture = "aarch64";
    mnemonic = "sqxtun";
    operands = ["rd:v2s", "rn:v2d"];
    builtin = false;
    encoding = "0010111010100001001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtun2/v4s" {
    architecture = "aarch64";
    mnemonic = "sqxtun2";
    operands = ["rd:v4s", "rn:v2d"];
    builtin = false;
    encoding = "0110111010100001001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqxtun/s" {
    architecture = "aarch64";
    mnemonic = "sqxtun";
    operands = ["rd:s", "rn:d"];
    builtin = false;
    encoding = "0111111010100001001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrn/v8b" {
    architecture = "aarch64";
    mnemonic = "sqshrn";
    operands = ["rd:v8b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "000011110 16-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrn2/v16b" {
    architecture = "aarch64";
    mnemonic = "sqshrn2";
    operands = ["rd:v16b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "010011110 16-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrn/b" {
    architecture = "aarch64";
    mnemonic = "sqshrn";
    operands = ["rd:b", "rn:h", "amount:1..8"];
    builtin = false;
    encoding = "010111110 16-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrn/v4h" {
    architecture = "aarch64";
    mnemonic = "sqshrn";
    operands = ["rd:v4h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "000011110 32-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrn2/v8h" {
    architecture = "aarch64";
    mnemonic = "sqshrn2";
    operands = ["rd:v8h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "010011110 32-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrn/h" {
    architecture = "aarch64";
    mnemonic = "sqshrn";
    operands = ["rd:h", "rn:s", "amount:1..16"];
    builtin = false;
    encoding = "010111110 32-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrn/v2s" {
    architecture = "aarch64";
    mnemonic = "sqshrn";
    operands = ["rd:v2s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "000011110 64-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrn2/v4s" {
    architecture = "aarch64";
    mnemonic = "sqshrn2";
    operands = ["rd:v4s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "010011110 64-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrn/s" {
    architecture = "aarch64";
    mnemonic = "sqshrn";
    operands = ["rd:s", "rn:d", "amount:1..32"];
    builtin = false;
    encoding = "010111110 64-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrn/v8b" {
    architecture = "aarch64";
    mnemonic = "sqrshrn";
    operands = ["rd:v8b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "000011110 16-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrn2/v16b" {
    architecture = "aarch64";
    mnemonic = "sqrshrn2";
    operands = ["rd:v16b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "010011110 16-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrn/b" {
    architecture = "aarch64";
    mnemonic = "sqrshrn";
    operands = ["rd:b", "rn:h", "amount:1..8"];
    builtin = false;
    encoding = "010111110 16-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrn/v4h" {
    architecture = "aarch64";
    mnemonic = "sqrshrn";
    operands = ["rd:v4h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "000011110 32-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrn2/v8h" {
    architecture = "aarch64";
    mnemonic = "sqrshrn2";
    operands = ["rd:v8h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "010011110 32-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrn/h" {
    architecture = "aarch64";
    mnemonic = "sqrshrn";
    operands = ["rd:h", "rn:s", "amount:1..16"];
    builtin = false;
    encoding = "010111110 32-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrn/v2s" {
    architecture = "aarch64";
    mnemonic = "sqrshrn";
    operands = ["rd:v2s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "000011110 64-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrn2/v4s" {
    architecture = "aarch64";
    mnemonic = "sqrshrn2";
    operands = ["rd:v4s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "010011110 64-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrn/s" {
    architecture = "aarch64";
    mnemonic = "sqrshrn";
    operands = ["rd:s", "rn:d", "amount:1..32"];
    builtin = false;
    encoding = "010111110 64-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshrn/v8b" {
    architecture = "aarch64";
    mnemonic = "uqshrn";
    operands = ["rd:v8b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "001011110 16-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshrn2/v16b" {
    architecture = "aarch64";
    mnemonic = "uqshrn2";
    operands = ["rd:v16b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "011011110 16-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshrn/b" {
    architecture = "aarch64";
    mnemonic = "uqshrn";
    operands = ["rd:b", "rn:h", "amount:1..8"];
    builtin = false;
    encoding = "011111110 16-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshrn/v4h" {
    architecture = "aarch64";
    mnemonic = "uqshrn";
    operands = ["rd:v4h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "001011110 32-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshrn2/v8h" {
    architecture = "aarch64";
    mnemonic = "uqshrn2";
    operands = ["rd:v8h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "011011110 32-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshrn/h" {
    architecture = "aarch64";
    mnemonic = "uqshrn";
    operands = ["rd:h", "rn:s", "amount:1..16"];
    builtin = false;
    encoding = "011111110 32-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshrn/v2s" {
    architecture = "aarch64";
    mnemonic = "uqshrn";
    operands = ["rd:v2s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "001011110 64-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshrn2/v4s" {
    architecture = "aarch64";
    mnemonic = "uqshrn2";
    operands = ["rd:v4s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "011011110 64-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqshrn/s" {
    architecture = "aarch64";
    mnemonic = "uqshrn";
    operands = ["rd:s", "rn:d", "amount:1..32"];
    builtin = false;
    encoding = "011111110 64-amount:7 100101 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshrn/v8b" {
    architecture = "aarch64";
    mnemonic = "uqrshrn";
    operands = ["rd:v8b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "001011110 16-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshrn2/v16b" {
    architecture = "aarch64";
    mnemonic = "uqrshrn2";
    operands = ["rd:v16b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "011011110 16-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshrn/b" {
    architecture = "aarch64";
    mnemonic = "uqrshrn";
    operands = ["rd:b", "rn:h", "amount:1..8"];
    builtin = false;
    encoding = "011111110 16-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshrn/v4h" {
    architecture = "aarch64";
    mnemonic = "uqrshrn";
    operands = ["rd:v4h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "001011110 32-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshrn2/v8h" {
    architecture = "aarch64";
    mnemonic = "uqrshrn2";
    operands = ["rd:v8h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "011011110 32-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshrn/h" {
    architecture = "aarch64";
    mnemonic = "uqrshrn";
    operands = ["rd:h", "rn:s", "amount:1..16"];
    builtin = false;
    encoding = "011111110 32-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshrn/v2s" {
    architecture = "aarch64";
    mnemonic = "uqrshrn";
    operands = ["rd:v2s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "001011110 64-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshrn2/v4s" {
    architecture = "aarch64";
    mnemonic = "uqrshrn2";
    operands = ["rd:v4s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "011011110 64-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "uqrshrn/s" {
    architecture = "aarch64";
    mnemonic = "uqrshrn";
    operands = ["rd:s", "rn:d", "amount:1..32"];
    builtin = false;
    encoding = "011111110 64-amount:7 100111 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrun/v8b" {
    architecture = "aarch64";
    mnemonic = "sqshrun";
    operands = ["rd:v8b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "001011110 16-amount:7 100001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrun2/v16b" {
    architecture = "aarch64";
    mnemonic = "sqshrun2";
    operands = ["rd:v16b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "011011110 16-amount:7 100001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrun/b" {
    architecture = "aarch64";
    mnemonic = "sqshrun";
    operands = ["rd:b", "rn:h", "amount:1..8"];
    builtin = false;
    encoding = "011111110 16-amount:7 100001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrun/v4h" {
    architecture = "aarch64";
    mnemonic = "sqshrun";
    operands = ["rd:v4h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "001011110 32-amount:7 100001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrun2/v8h" {
    architecture = "aarch64";
    mnemonic = "sqshrun2";
    operands = ["rd:v8h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "011011110 32-amount:7 100001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrun/h" {
    architecture = "aarch64";
    mnemonic = "sqshrun";
    operands = ["rd:h", "rn:s", "amount:1..16"];
    builtin = false;
    encoding = "011111110 32-amount:7 100001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrun/v2s" {
    architecture = "aarch64";
    mnemonic = "sqshrun";
    operands = ["rd:v2s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "001011110 64-amount:7 100001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrun2/v4s" {
    architecture = "aarch64";
    mnemonic = "sqshrun2";
    operands = ["rd:v4s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "011011110 64-amount:7 100001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqshrun/s" {
    architecture = "aarch64";
    mnemonic = "sqshrun";
    operands = ["rd:s", "rn:d", "amount:1..32"];
    builtin = false;
    encoding = "011111110 64-amount:7 100001 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrun/v8b" {
    architecture = "aarch64";
    mnemonic = "sqrshrun";
    operands = ["rd:v8b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "001011110 16-amount:7 100011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrun2/v16b" {
    architecture = "aarch64";
    mnemonic = "sqrshrun2";
    operands = ["rd:v16b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "011011110 16-amount:7 100011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrun/b" {
    architecture = "aarch64";
    mnemonic = "sqrshrun";
    operands = ["rd:b", "rn:h", "amount:1..8"];
    builtin = false;
    encoding = "011111110 16-amount:7 100011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrun/v4h" {
    architecture = "aarch64";
    mnemonic = "sqrshrun";
    operands = ["rd:v4h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "001011110 32-amount:7 100011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrun2/v8h" {
    architecture = "aarch64";
    mnemonic = "sqrshrun2";
    operands = ["rd:v8h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "011011110 32-amount:7 100011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrun/h" {
    architecture = "aarch64";
    mnemonic = "sqrshrun";
    operands = ["rd:h", "rn:s", "amount:1..16"];
    builtin = false;
    encoding = "011111110 32-amount:7 100011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrun/v2s" {
    architecture = "aarch64";
    mnemonic = "sqrshrun";
    operands = ["rd:v2s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "001011110 64-amount:7 100011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrun2/v4s" {
    architecture = "aarch64";
    mnemonic = "sqrshrun2";
    operands = ["rd:v4s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "011011110 64-amount:7 100011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd", "fpsr"];
}

instruction "sqrshrun/s" {
    architecture = "aarch64";
    mnemonic = "sqrshrun";
    operands = ["rd:s", "rn:d", "amount:1..32"];
    builtin = false;
    encoding = "011111110 64-amount:7 100011 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd", "fpsr"];
}

# System instructions, named hints, pointer authentication and CASP.

instruction "sys/implicit" {
    architecture = "aarch64";
    mnemonic = "sys";
    operands = ["op1:uimm3", "cn:sys_cr", "cm:sys_cr", "op2:uimm3"];
    encoding = "1101010100001 op1:3 cn:4 cm:4 op2:3 11111";
    volatile = true;
    builtin = false;
}

instruction "sys/register" {
    architecture = "aarch64";
    mnemonic = "sys";
    operands = ["op1:uimm3", "cn:sys_cr", "cm:sys_cr", "op2:uimm3", "rt:x"];
    encoding = "1101010100001 op1:3 cn:4 cm:4 op2:3 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "sysl" {
    architecture = "aarch64";
    operands = ["rt:x", "op1:uimm3", "cn:sys_cr", "cm:sys_cr", "op2:uimm3"];
    encoding = "1101010100101 op1:3 cn:4 cm:4 op2:3 rt:5";
    writes = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/zva" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_zva", "rt:x"];
    encoding = "110101010000101101110100001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/gva" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_gva", "rt:x"];
    encoding = "110101010000101101110100011 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/gzva" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_gzva", "rt:x"];
    encoding = "110101010000101101110100100 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/ivac" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_ivac", "rt:x"];
    encoding = "110101010000100001110110001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/igvac" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_igvac", "rt:x"];
    encoding = "110101010000100001110110011 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/igsw" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_igsw", "rt:x"];
    encoding = "110101010000100001110110100 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/isw" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_isw", "rt:x"];
    encoding = "110101010000100001110110010 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/igdvac" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_igdvac", "rt:x"];
    encoding = "110101010000100001110110101 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/igdsw" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_igdsw", "rt:x"];
    encoding = "110101010000100001110110110 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cvac" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cvac", "rt:x"];
    encoding = "110101010000101101111010001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cgvac" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cgvac", "rt:x"];
    encoding = "110101010000101101111010011 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cgdvac" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cgdvac", "rt:x"];
    encoding = "110101010000101101111010101 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/csw" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_csw", "rt:x"];
    encoding = "110101010000100001111010010 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cgsw" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cgsw", "rt:x"];
    encoding = "110101010000100001111010100 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cgdsw" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cgdsw", "rt:x"];
    encoding = "110101010000100001111010110 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cvau" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cvau", "rt:x"];
    encoding = "110101010000101101111011001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cvap" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cvap", "rt:x"];
    encoding = "110101010000101101111100001 rt:5";
    features = ["armv8.2-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cgvap" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cgvap", "rt:x"];
    encoding = "110101010000101101111100011 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cgdvap" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cgdvap", "rt:x"];
    encoding = "110101010000101101111100101 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cvadp" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cvadp", "rt:x"];
    encoding = "110101010000101101111101001 rt:5";
    features = ["armv8.5-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cgvadp" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cgvadp", "rt:x"];
    encoding = "110101010000101101111101011 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cgdvadp" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cgdvadp", "rt:x"];
    encoding = "110101010000101101111101101 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/civac" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_civac", "rt:x"];
    encoding = "110101010000101101111110001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cigvac" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cigvac", "rt:x"];
    encoding = "110101010000101101111110011 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cigdvac" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cigdvac", "rt:x"];
    encoding = "110101010000101101111110101 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cisw" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cisw", "rt:x"];
    encoding = "110101010000100001111110010 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cigsw" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cigsw", "rt:x"];
    encoding = "110101010000100001111110100 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cigdsw" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cigdsw", "rt:x"];
    encoding = "110101010000100001111110110 rt:5";
    features = ["memtag"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cipae" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cipae", "rt:x"];
    encoding = "110101010000110001111110000 rt:5";
    features = ["armv8.7-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cigdpae" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cigdpae", "rt:x"];
    encoding = "110101010000110001111110111 rt:5";
    features = ["armv8.7-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cipapa" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cipapa", "rt:x"];
    encoding = "110101010000111001111110001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "dc/cigdpapa" {
    architecture = "aarch64";
    mnemonic = "dc";
    operands = ["op:kw_cigdpapa", "rt:x"];
    encoding = "110101010000111001111110101 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "ic/ialluis" {
    architecture = "aarch64";
    mnemonic = "ic";
    operands = ["op:kw_ialluis"];
    encoding = "11010101000010000111000100011111";
    volatile = true;
    builtin = false;
}

instruction "ic/iallu" {
    architecture = "aarch64";
    mnemonic = "ic";
    operands = ["op:kw_iallu"];
    encoding = "11010101000010000111010100011111";
    volatile = true;
    builtin = false;
}

instruction "ic/ivau" {
    architecture = "aarch64";
    mnemonic = "ic";
    operands = ["op:kw_ivau", "rt:x"];
    encoding = "110101010000101101110101001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s1e1r" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s1e1r", "rt:x"];
    encoding = "110101010000100001111000000 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s1e1w" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s1e1w", "rt:x"];
    encoding = "110101010000100001111000001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s1e0r" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s1e0r", "rt:x"];
    encoding = "110101010000100001111000010 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s1e0w" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s1e0w", "rt:x"];
    encoding = "110101010000100001111000011 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s12e1r" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s12e1r", "rt:x"];
    encoding = "110101010000110001111000100 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s12e1w" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s12e1w", "rt:x"];
    encoding = "110101010000110001111000101 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s12e0r" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s12e0r", "rt:x"];
    encoding = "110101010000110001111000110 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s12e0w" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s12e0w", "rt:x"];
    encoding = "110101010000110001111000111 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s1e2r" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s1e2r", "rt:x"];
    encoding = "110101010000110001111000000 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s1e2w" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s1e2w", "rt:x"];
    encoding = "110101010000110001111000001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s1e3r" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s1e3r", "rt:x"];
    encoding = "110101010000111001111000000 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s1e3w" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s1e3w", "rt:x"];
    encoding = "110101010000111001111000001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s1e1rp" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s1e1rp", "rt:x"];
    encoding = "110101010000100001111001000 rt:5";
    features = ["armv8.2-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "at/s1e1wp" {
    architecture = "aarch64";
    mnemonic = "at";
    operands = ["op:kw_s1e1wp", "rt:x"];
    encoding = "110101010000100001111001001 rt:5";
    features = ["armv8.2-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rpaos" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rpaos", "rt:x"];
    encoding = "110101010000111010000100011 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rpalos" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rpalos", "rt:x"];
    encoding = "110101010000111010000100111 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/paallos" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_paallos"];
    encoding = "11010101000011101000000110011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/paall" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_paall"];
    encoding = "11010101000011101000011110011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalle1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalle1is"];
    encoding = "11010101000010001000001100011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalle1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalle1isnxs"];
    encoding = "11010101000010001001001100011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalls12e1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalls12e1is"];
    encoding = "11010101000011001000001111011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalls12e1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalls12e1isnxs"];
    encoding = "11010101000011001001001111011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle2is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle2is"];
    encoding = "11010101000011001000001100011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle2isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle2isnxs"];
    encoding = "11010101000011001001001100011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle1is"];
    encoding = "11010101000011001000001110011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle1isnxs"];
    encoding = "11010101000011001001001110011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae1is", "rt:x"];
    encoding = "110101010000100010000011001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae1isnxs", "rt:x"];
    encoding = "110101010000100010010011001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaae1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaae1is", "rt:x"];
    encoding = "110101010000100010000011011 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaae1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaae1isnxs", "rt:x"];
    encoding = "110101010000100010010011011 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2e1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2e1is", "rt:x"];
    encoding = "110101010000110010000000001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2e1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2e1isnxs", "rt:x"];
    encoding = "110101010000110010010000001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2le1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2le1is", "rt:x"];
    encoding = "110101010000110010000000101 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2le1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2le1isnxs", "rt:x"];
    encoding = "110101010000110010010000101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale1is", "rt:x"];
    encoding = "110101010000100010000011101 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale1isnxs", "rt:x"];
    encoding = "110101010000100010010011101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaale1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaale1is", "rt:x"];
    encoding = "110101010000100010000011111 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaale1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaale1isnxs", "rt:x"];
    encoding = "110101010000100010010011111 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae2is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae2is", "rt:x"];
    encoding = "110101010000110010000011001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae2isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae2isnxs", "rt:x"];
    encoding = "110101010000110010010011001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale2is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale2is", "rt:x"];
    encoding = "110101010000110010000011101 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale2isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale2isnxs", "rt:x"];
    encoding = "110101010000110010010011101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalle1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalle1"];
    encoding = "11010101000010001000011100011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalle1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalle1nxs"];
    encoding = "11010101000010001001011100011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalls12e1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalls12e1"];
    encoding = "11010101000011001000011111011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalls12e1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalls12e1nxs"];
    encoding = "11010101000011001001011111011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle2" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle2"];
    encoding = "11010101000011001000011100011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle2nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle2nxs"];
    encoding = "11010101000011001001011100011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle1"];
    encoding = "11010101000011001000011110011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle1nxs"];
    encoding = "11010101000011001001011110011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle3" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle3"];
    encoding = "11010101000011101000011100011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle3nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle3nxs"];
    encoding = "11010101000011101001011100011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle3is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle3is"];
    encoding = "11010101000011101000001100011111";
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle3isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle3isnxs"];
    encoding = "11010101000011101001001100011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae1", "rt:x"];
    encoding = "110101010000100010000111001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae1nxs", "rt:x"];
    encoding = "110101010000100010010111001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/aside1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_aside1", "rt:x"];
    encoding = "110101010000100010000111010 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/aside1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_aside1nxs", "rt:x"];
    encoding = "110101010000100010010111010 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaae1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaae1", "rt:x"];
    encoding = "110101010000100010000111011 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaae1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaae1nxs", "rt:x"];
    encoding = "110101010000100010010111011 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/aside1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_aside1is", "rt:x"];
    encoding = "110101010000100010000011010 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/aside1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_aside1isnxs", "rt:x"];
    encoding = "110101010000100010010011010 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2e1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2e1", "rt:x"];
    encoding = "110101010000110010000100001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2e1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2e1nxs", "rt:x"];
    encoding = "110101010000110010010100001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2le1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2le1", "rt:x"];
    encoding = "110101010000110010000100101 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2le1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2le1nxs", "rt:x"];
    encoding = "110101010000110010010100101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae2" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae2", "rt:x"];
    encoding = "110101010000110010000111001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae2nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae2nxs", "rt:x"];
    encoding = "110101010000110010010111001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae3" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae3", "rt:x"];
    encoding = "110101010000111010000111001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae3nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae3nxs", "rt:x"];
    encoding = "110101010000111010010111001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae3is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae3is", "rt:x"];
    encoding = "110101010000111010000011001 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae3isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae3isnxs", "rt:x"];
    encoding = "110101010000111010010011001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale3is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale3is", "rt:x"];
    encoding = "110101010000111010000011101 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale3isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale3isnxs", "rt:x"];
    encoding = "110101010000111010010011101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale1", "rt:x"];
    encoding = "110101010000100010000111101 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale1nxs", "rt:x"];
    encoding = "110101010000100010010111101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale2" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale2", "rt:x"];
    encoding = "110101010000110010000111101 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale2nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale2nxs", "rt:x"];
    encoding = "110101010000110010010111101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale3" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale3", "rt:x"];
    encoding = "110101010000111010000111101 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale3nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale3nxs", "rt:x"];
    encoding = "110101010000111010010111101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaale1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaale1", "rt:x"];
    encoding = "110101010000100010000111111 rt:5";
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaale1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaale1nxs", "rt:x"];
    encoding = "110101010000100010010111111 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalle1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalle1os"];
    encoding = "11010101000010001000000100011111";
    features = ["armv8.4-a"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalle1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalle1osnxs"];
    encoding = "11010101000010001001000100011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalls12e1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalls12e1os"];
    encoding = "11010101000011001000000111011111";
    features = ["armv8.4-a"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmalls12e1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmalls12e1osnxs"];
    encoding = "11010101000011001001000111011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle2os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle2os"];
    encoding = "11010101000011001000000100011111";
    features = ["armv8.4-a"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle2osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle2osnxs"];
    encoding = "11010101000011001001000100011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle1os"];
    encoding = "11010101000011001000000110011111";
    features = ["armv8.4-a"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle1osnxs"];
    encoding = "11010101000011001001000110011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmallws2e1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmallws2e1is"];
    encoding = "11010101000011001000001001011111";
    features = ["armv8.4-a"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmallws2e1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmallws2e1isnxs"];
    encoding = "11010101000011001001001001011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmallws2e1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmallws2e1os"];
    encoding = "11010101000011001000010101011111";
    features = ["armv8.4-a"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmallws2e1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmallws2e1osnxs"];
    encoding = "11010101000011001001010101011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae1os", "rt:x"];
    encoding = "110101010000100010000001001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae1osnxs", "rt:x"];
    encoding = "110101010000100010010001001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaae1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaae1os", "rt:x"];
    encoding = "110101010000100010000001011 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaae1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaae1osnxs", "rt:x"];
    encoding = "110101010000100010010001011 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale1os", "rt:x"];
    encoding = "110101010000100010000001101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale1osnxs", "rt:x"];
    encoding = "110101010000100010010001101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaale1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaale1os", "rt:x"];
    encoding = "110101010000100010000001111 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vaale1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vaale1osnxs", "rt:x"];
    encoding = "110101010000100010010001111 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2e1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2e1os", "rt:x"];
    encoding = "110101010000110010000100000 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2e1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2e1osnxs", "rt:x"];
    encoding = "110101010000110010010100000 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2le1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2le1os", "rt:x"];
    encoding = "110101010000110010000100100 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ipas2le1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ipas2le1osnxs", "rt:x"];
    encoding = "110101010000110010010100100 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae2os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae2os", "rt:x"];
    encoding = "110101010000110010000001001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae2osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae2osnxs", "rt:x"];
    encoding = "110101010000110010010001001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale2os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale2os", "rt:x"];
    encoding = "110101010000110010000001101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale2osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale2osnxs", "rt:x"];
    encoding = "110101010000110010010001101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae1is", "rt:x"];
    encoding = "110101010000100010000010001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae1isnxs", "rt:x"];
    encoding = "110101010000100010010010001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaae1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaae1is", "rt:x"];
    encoding = "110101010000100010000010011 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaae1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaae1isnxs", "rt:x"];
    encoding = "110101010000100010010010011 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale1is", "rt:x"];
    encoding = "110101010000100010000010101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale1isnxs", "rt:x"];
    encoding = "110101010000100010010010101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaale1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaale1is", "rt:x"];
    encoding = "110101010000100010000010111 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaale1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaale1isnxs", "rt:x"];
    encoding = "110101010000100010010010111 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae1os", "rt:x"];
    encoding = "110101010000100010000101001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae1osnxs", "rt:x"];
    encoding = "110101010000100010010101001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaae1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaae1os", "rt:x"];
    encoding = "110101010000100010000101011 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaae1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaae1osnxs", "rt:x"];
    encoding = "110101010000100010010101011 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale1os", "rt:x"];
    encoding = "110101010000100010000101101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale1osnxs", "rt:x"];
    encoding = "110101010000100010010101101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaale1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaale1os", "rt:x"];
    encoding = "110101010000100010000101111 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaale1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaale1osnxs", "rt:x"];
    encoding = "110101010000100010010101111 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2e1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2e1is", "rt:x"];
    encoding = "110101010000110010000000010 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2e1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2e1isnxs", "rt:x"];
    encoding = "110101010000110010010000010 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2le1is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2le1is", "rt:x"];
    encoding = "110101010000110010000000110 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2le1isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2le1isnxs", "rt:x"];
    encoding = "110101010000110010010000110 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2e1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2e1os", "rt:x"];
    encoding = "110101010000110010000100011 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2e1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2e1osnxs", "rt:x"];
    encoding = "110101010000110010010100011 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2le1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2le1os", "rt:x"];
    encoding = "110101010000110010000100111 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2le1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2le1osnxs", "rt:x"];
    encoding = "110101010000110010010100111 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae2is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae2is", "rt:x"];
    encoding = "110101010000110010000010001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae2isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae2isnxs", "rt:x"];
    encoding = "110101010000110010010010001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale2is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale2is", "rt:x"];
    encoding = "110101010000110010000010101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale2isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale2isnxs", "rt:x"];
    encoding = "110101010000110010010010101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae2os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae2os", "rt:x"];
    encoding = "110101010000110010000101001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae2osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae2osnxs", "rt:x"];
    encoding = "110101010000110010010101001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale2os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale2os", "rt:x"];
    encoding = "110101010000110010000101101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale2osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale2osnxs", "rt:x"];
    encoding = "110101010000110010010101101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle3os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle3os"];
    encoding = "11010101000011101000000100011111";
    features = ["armv8.4-a"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/alle3osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_alle3osnxs"];
    encoding = "11010101000011101001000100011111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmallws2e1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmallws2e1"];
    encoding = "11010101000011001000011001111111";
    features = ["armv8.4-a"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vmallws2e1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vmallws2e1nxs"];
    encoding = "11010101000011001001011001111111";
    features = ["xs"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/aside1os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_aside1os", "rt:x"];
    encoding = "110101010000100010000001010 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/aside1osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_aside1osnxs", "rt:x"];
    encoding = "110101010000100010010001010 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae3os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae3os", "rt:x"];
    encoding = "110101010000111010000001001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vae3osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vae3osnxs", "rt:x"];
    encoding = "110101010000111010010001001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale3os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale3os", "rt:x"];
    encoding = "110101010000111010000001101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/vale3osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_vale3osnxs", "rt:x"];
    encoding = "110101010000111010010001101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae1", "rt:x"];
    encoding = "110101010000100010000110001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae1nxs", "rt:x"];
    encoding = "110101010000100010010110001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaae1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaae1", "rt:x"];
    encoding = "110101010000100010000110011 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaae1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaae1nxs", "rt:x"];
    encoding = "110101010000100010010110011 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale1", "rt:x"];
    encoding = "110101010000100010000110101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale1nxs", "rt:x"];
    encoding = "110101010000100010010110101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaale1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaale1", "rt:x"];
    encoding = "110101010000100010000110111 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvaale1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvaale1nxs", "rt:x"];
    encoding = "110101010000100010010110111 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2e1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2e1", "rt:x"];
    encoding = "110101010000110010000100010 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2e1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2e1nxs", "rt:x"];
    encoding = "110101010000110010010100010 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2le1" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2le1", "rt:x"];
    encoding = "110101010000110010000100110 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/ripas2le1nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_ripas2le1nxs", "rt:x"];
    encoding = "110101010000110010010100110 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae2" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae2", "rt:x"];
    encoding = "110101010000110010000110001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae2nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae2nxs", "rt:x"];
    encoding = "110101010000110010010110001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale2" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale2", "rt:x"];
    encoding = "110101010000110010000110101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale2nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale2nxs", "rt:x"];
    encoding = "110101010000110010010110101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae3" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae3", "rt:x"];
    encoding = "110101010000111010000110001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae3nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae3nxs", "rt:x"];
    encoding = "110101010000111010010110001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale3" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale3", "rt:x"];
    encoding = "110101010000111010000110101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale3nxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale3nxs", "rt:x"];
    encoding = "110101010000111010010110101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae3is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae3is", "rt:x"];
    encoding = "110101010000111010000010001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae3isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae3isnxs", "rt:x"];
    encoding = "110101010000111010010010001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale3is" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale3is", "rt:x"];
    encoding = "110101010000111010000010101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale3isnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale3isnxs", "rt:x"];
    encoding = "110101010000111010010010101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae3os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae3os", "rt:x"];
    encoding = "110101010000111010000101001 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvae3osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvae3osnxs", "rt:x"];
    encoding = "110101010000111010010101001 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale3os" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale3os", "rt:x"];
    encoding = "110101010000111010000101101 rt:5";
    features = ["armv8.4-a"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "tlbi/rvale3osnxs" {
    architecture = "aarch64";
    mnemonic = "tlbi";
    operands = ["op:kw_rvale3osnxs", "rt:x"];
    encoding = "110101010000111010010101101 rt:5";
    features = ["xs"];
    reads = ["rt"];
    volatile = true;
    builtin = false;
}

instruction "bti" {
    architecture = "aarch64";
    encoding = "11010101000000110010010000011111";
    volatile = true;
    builtin = false;
}

instruction "bti/r" {
    architecture = "aarch64";
    mnemonic = "bti";
    operands = ["arg:kw_r"];
    encoding = "11010101000000110010010000011111";
    volatile = true;
    builtin = false;
}

instruction "bti/c" {
    architecture = "aarch64";
    mnemonic = "bti";
    operands = ["arg:kw_c"];
    encoding = "11010101000000110010010001011111";
    volatile = true;
    builtin = false;
}

instruction "bti/j" {
    architecture = "aarch64";
    mnemonic = "bti";
    operands = ["arg:kw_j"];
    encoding = "11010101000000110010010010011111";
    volatile = true;
    builtin = false;
}

instruction "bti/jc" {
    architecture = "aarch64";
    mnemonic = "bti";
    operands = ["arg:kw_jc"];
    encoding = "11010101000000110010010011011111";
    volatile = true;
    builtin = false;
}

instruction "dgh" {
    architecture = "aarch64";
    encoding = "11010101000000110010000011011111";
    volatile = true;
    builtin = false;
}

instruction "esb" {
    architecture = "aarch64";
    encoding = "11010101000000110010001000011111";
    volatile = true;
    builtin = false;
}

instruction "psb/csync" {
    architecture = "aarch64";
    mnemonic = "psb";
    operands = ["arg:kw_csync"];
    encoding = "11010101000000110010001000111111";
    volatile = true;
    builtin = false;
}

instruction "tsb/csync" {
    architecture = "aarch64";
    mnemonic = "tsb";
    operands = ["arg:kw_csync"];
    encoding = "11010101000000110010001001011111";
    volatile = true;
    builtin = false;
}

instruction "gcsb/dsync" {
    architecture = "aarch64";
    mnemonic = "gcsb";
    operands = ["arg:kw_dsync"];
    encoding = "11010101000000110010001001111111";
    volatile = true;
    builtin = false;
}

instruction "csdb" {
    architecture = "aarch64";
    encoding = "11010101000000110010001010011111";
    volatile = true;
    builtin = false;
}

instruction "clearbhb" {
    architecture = "aarch64";
    encoding = "11010101000000110010001011011111";
    volatile = true;
    builtin = false;
}

instruction "clrbhb" {
    architecture = "aarch64";
    encoding = "11010101000000110010001011011111";
    volatile = true;
    builtin = false;
}

instruction "stshh/keep" {
    architecture = "aarch64";
    mnemonic = "stshh";
    operands = ["arg:kw_keep"];
    encoding = "11010101000000110010011000011111";
    volatile = true;
    builtin = false;
}

instruction "stshh/strm" {
    architecture = "aarch64";
    mnemonic = "stshh";
    operands = ["arg:kw_strm"];
    encoding = "11010101000000110010011000111111";
    volatile = true;
    builtin = false;
}

instruction "shuh/ph" {
    architecture = "aarch64";
    mnemonic = "shuh";
    operands = ["arg:kw_ph"];
    encoding = "11010101000000110010011001111111";
    volatile = true;
    builtin = false;
}

instruction "shuh" {
    architecture = "aarch64";
    encoding = "11010101000000110010011001011111";
    volatile = true;
    builtin = false;
}

instruction "stcph" {
    architecture = "aarch64";
    encoding = "11010101000000110010011010011111";
    volatile = true;
    builtin = false;
}

instruction "chkfeat" {
    architecture = "aarch64";
    operands = ["$x16"];
    encoding = "11010101000000110010010100011111";
    reads = ["x16"];
    writes = ["x16"];
    volatile = true;
    builtin = false;
}

instruction "xpaclri" {
    architecture = "aarch64";
    encoding = "11010101000000110010000011111111";
    reads = ["x30"];
    writes = ["x30"];
    volatile = true;
    builtin = false;
}

instruction "pacia1716" {
    architecture = "aarch64";
    encoding = "11010101000000110010000100011111";
    reads = ["x17", "x16"];
    writes = ["x17"];
    volatile = true;
    builtin = false;
}

instruction "pacib1716" {
    architecture = "aarch64";
    encoding = "11010101000000110010000101011111";
    reads = ["x17", "x16"];
    writes = ["x17"];
    volatile = true;
    builtin = false;
}

instruction "autia1716" {
    architecture = "aarch64";
    encoding = "11010101000000110010000110011111";
    reads = ["x17", "x16"];
    writes = ["x17"];
    volatile = true;
    builtin = false;
}

instruction "autib1716" {
    architecture = "aarch64";
    encoding = "11010101000000110010000111011111";
    reads = ["x17", "x16"];
    writes = ["x17"];
    volatile = true;
    builtin = false;
}

instruction "paciaz" {
    architecture = "aarch64";
    encoding = "11010101000000110010001100011111";
    reads = ["x30"];
    writes = ["x30"];
    volatile = true;
    builtin = false;
}

instruction "paciasp" {
    architecture = "aarch64";
    encoding = "11010101000000110010001100111111";
    reads = ["x30", "sp"];
    writes = ["x30"];
    volatile = true;
    builtin = false;
}

instruction "pacibz" {
    architecture = "aarch64";
    encoding = "11010101000000110010001101011111";
    reads = ["x30"];
    writes = ["x30"];
    volatile = true;
    builtin = false;
}

instruction "pacibsp" {
    architecture = "aarch64";
    encoding = "11010101000000110010001101111111";
    reads = ["x30", "sp"];
    writes = ["x30"];
    volatile = true;
    builtin = false;
}

instruction "autiaz" {
    architecture = "aarch64";
    encoding = "11010101000000110010001110011111";
    reads = ["x30"];
    writes = ["x30"];
    volatile = true;
    builtin = false;
}

instruction "autiasp" {
    architecture = "aarch64";
    encoding = "11010101000000110010001110111111";
    reads = ["x30", "sp"];
    writes = ["x30"];
    volatile = true;
    builtin = false;
}

instruction "autibz" {
    architecture = "aarch64";
    encoding = "11010101000000110010001111011111";
    reads = ["x30"];
    writes = ["x30"];
    volatile = true;
    builtin = false;
}

instruction "autibsp" {
    architecture = "aarch64";
    encoding = "11010101000000110010001111111111";
    reads = ["x30", "sp"];
    writes = ["x30"];
    volatile = true;
    builtin = false;
}

instruction "pacia" {
    architecture = "aarch64";
    operands = ["rd:x", "modifier:xsp"];
    encoding = "1101101011000001000000 modifier:5 rd:5";
    features = ["pauth"];
    reads = ["rd", "modifier"];
    writes = ["rd"];
    builtin = false;
}

instruction "paciza" {
    architecture = "aarch64";
    operands = ["rd:x"];
    encoding = "110110101100000100100011111 rd:5";
    features = ["pauth"];
    reads = ["rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "pacib" {
    architecture = "aarch64";
    operands = ["rd:x", "modifier:xsp"];
    encoding = "1101101011000001000001 modifier:5 rd:5";
    features = ["pauth"];
    reads = ["rd", "modifier"];
    writes = ["rd"];
    builtin = false;
}

instruction "pacizb" {
    architecture = "aarch64";
    operands = ["rd:x"];
    encoding = "110110101100000100100111111 rd:5";
    features = ["pauth"];
    reads = ["rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "pacda" {
    architecture = "aarch64";
    operands = ["rd:x", "modifier:xsp"];
    encoding = "1101101011000001000010 modifier:5 rd:5";
    features = ["pauth"];
    reads = ["rd", "modifier"];
    writes = ["rd"];
    builtin = false;
}

instruction "pacdza" {
    architecture = "aarch64";
    operands = ["rd:x"];
    encoding = "110110101100000100101011111 rd:5";
    features = ["pauth"];
    reads = ["rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "pacdb" {
    architecture = "aarch64";
    operands = ["rd:x", "modifier:xsp"];
    encoding = "1101101011000001000011 modifier:5 rd:5";
    features = ["pauth"];
    reads = ["rd", "modifier"];
    writes = ["rd"];
    builtin = false;
}

instruction "pacdzb" {
    architecture = "aarch64";
    operands = ["rd:x"];
    encoding = "110110101100000100101111111 rd:5";
    features = ["pauth"];
    reads = ["rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "autia" {
    architecture = "aarch64";
    operands = ["rd:x", "modifier:xsp"];
    encoding = "1101101011000001000100 modifier:5 rd:5";
    features = ["pauth"];
    reads = ["rd", "modifier"];
    writes = ["rd"];
    builtin = false;
}

instruction "autiza" {
    architecture = "aarch64";
    operands = ["rd:x"];
    encoding = "110110101100000100110011111 rd:5";
    features = ["pauth"];
    reads = ["rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "autib" {
    architecture = "aarch64";
    operands = ["rd:x", "modifier:xsp"];
    encoding = "1101101011000001000101 modifier:5 rd:5";
    features = ["pauth"];
    reads = ["rd", "modifier"];
    writes = ["rd"];
    builtin = false;
}

instruction "autizb" {
    architecture = "aarch64";
    operands = ["rd:x"];
    encoding = "110110101100000100110111111 rd:5";
    features = ["pauth"];
    reads = ["rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "autda" {
    architecture = "aarch64";
    operands = ["rd:x", "modifier:xsp"];
    encoding = "1101101011000001000110 modifier:5 rd:5";
    features = ["pauth"];
    reads = ["rd", "modifier"];
    writes = ["rd"];
    builtin = false;
}

instruction "autdza" {
    architecture = "aarch64";
    operands = ["rd:x"];
    encoding = "110110101100000100111011111 rd:5";
    features = ["pauth"];
    reads = ["rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "autdb" {
    architecture = "aarch64";
    operands = ["rd:x", "modifier:xsp"];
    encoding = "1101101011000001000111 modifier:5 rd:5";
    features = ["pauth"];
    reads = ["rd", "modifier"];
    writes = ["rd"];
    builtin = false;
}

instruction "autdzb" {
    architecture = "aarch64";
    operands = ["rd:x"];
    encoding = "110110101100000100111111111 rd:5";
    features = ["pauth"];
    reads = ["rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "xpaci" {
    architecture = "aarch64";
    operands = ["rd:x"];
    encoding = "110110101100000101000011111 rd:5";
    features = ["pauth"];
    reads = ["rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "xpacd" {
    architecture = "aarch64";
    operands = ["rd:x"];
    encoding = "110110101100000101000111111 rd:5";
    features = ["pauth"];
    reads = ["rd"];
    writes = ["rd"];
    builtin = false;
}

instruction "pacga" {
    architecture = "aarch64";
    operands = ["rd:x", "rn:x", "modifier:xsp"];
    encoding = "10011010110 modifier:5 001100 rn:5 rd:5";
    features = ["pauth"];
    reads = ["rn", "modifier"];
    writes = ["rd"];
    builtin = false;
}

instruction "braa" {
    architecture = "aarch64";
    operands = ["rn:x", "modifier:xsp"];
    encoding = "1101011100011111000010 rn:5 modifier:5";
    features = ["pauth"];
    reads = ["rn", "modifier"];
    control = "exit";
    builtin = false;
}

instruction "braaz" {
    architecture = "aarch64";
    operands = ["rn:x"];
    encoding = "1101011000011111000010 rn:5 11111";
    features = ["pauth"];
    reads = ["rn"];
    control = "exit";
    builtin = false;
}

instruction "brab" {
    architecture = "aarch64";
    operands = ["rn:x", "modifier:xsp"];
    encoding = "1101011100011111000011 rn:5 modifier:5";
    features = ["pauth"];
    reads = ["rn", "modifier"];
    control = "exit";
    builtin = false;
}

instruction "brabz" {
    architecture = "aarch64";
    operands = ["rn:x"];
    encoding = "1101011000011111000011 rn:5 11111";
    features = ["pauth"];
    reads = ["rn"];
    control = "exit";
    builtin = false;
}

instruction "blraa" {
    architecture = "aarch64";
    operands = ["rn:x", "modifier:xsp"];
    encoding = "1101011100111111000010 rn:5 modifier:5";
    features = ["pauth"];
    reads = ["rn", "modifier"];
    writes = ["x30"];
    control = "jump";
    builtin = false;
}

instruction "blraaz" {
    architecture = "aarch64";
    operands = ["rn:x"];
    encoding = "1101011000111111000010 rn:5 11111";
    features = ["pauth"];
    reads = ["rn"];
    writes = ["x30"];
    control = "jump";
    builtin = false;
}

instruction "blrab" {
    architecture = "aarch64";
    operands = ["rn:x", "modifier:xsp"];
    encoding = "1101011100111111000011 rn:5 modifier:5";
    features = ["pauth"];
    reads = ["rn", "modifier"];
    writes = ["x30"];
    control = "jump";
    builtin = false;
}

instruction "blrabz" {
    architecture = "aarch64";
    operands = ["rn:x"];
    encoding = "1101011000111111000011 rn:5 11111";
    features = ["pauth"];
    reads = ["rn"];
    writes = ["x30"];
    control = "jump";
    builtin = false;
}

instruction "retaa" {
    architecture = "aarch64";
    encoding = "11010110010111110000101111111111";
    features = ["pauth"];
    reads = ["x30", "sp"];
    control = "exit";
    builtin = false;
}

instruction "retab" {
    architecture = "aarch64";
    encoding = "11010110010111110000111111111111";
    features = ["pauth"];
    reads = ["x30", "sp"];
    control = "exit";
    builtin = false;
}

instruction "eretaa" {
    architecture = "aarch64";
    encoding = "11010110100111110000101111111111";
    features = ["pauth"];
    reads = ["sp"];
    control = "exit";
    builtin = false;
}

instruction "eretab" {
    architecture = "aarch64";
    encoding = "11010110100111110000111111111111";
    features = ["pauth"];
    reads = ["sp"];
    control = "exit";
    builtin = false;
}

instruction "ldraa/offset" {
    architecture = "aarch64";
    mnemonic = "ldraa";
    operands = ["rt:x", "address:mem_auth"];
    encoding = "111110000 address.offset[9] 1 address.offset[8:0] 01 address.base:5 rt:5";
    features = ["pauth"];
    reads = ["memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldraa/pre" {
    architecture = "aarch64";
    mnemonic = "ldraa";
    operands = ["rt:x", "address:mem_auth_pre"];
    encoding = "111110000 address.offset[9] 1 address.offset[8:0] 11 address.base:5 rt:5";
    features = ["pauth"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
    builtin = false;
}

instruction "ldrab/offset" {
    architecture = "aarch64";
    mnemonic = "ldrab";
    operands = ["rt:x", "address:mem_auth"];
    encoding = "111110001 address.offset[9] 1 address.offset[8:0] 01 address.base:5 rt:5";
    features = ["pauth"];
    reads = ["memory"];
    writes = ["rt"];
    builtin = false;
}

instruction "ldrab/pre" {
    architecture = "aarch64";
    mnemonic = "ldrab";
    operands = ["rt:x", "address:mem_auth_pre"];
    encoding = "111110001 address.offset[9] 1 address.offset[8:0] 11 address.base:5 rt:5";
    features = ["pauth"];
    reads = ["memory", "address.base"];
    writes = ["rt", "address.base"];
    distinct = [["rt", "address"]];
    builtin = false;
}

instruction "casp/w" {
    architecture = "aarch64";
    mnemonic = "casp";
    operands = ["rs:w_pair_even", "rs2:w_pair_next", "rt:w_pair_even", "rt2:w_pair_next", "address:mem"];
    encoding = "00001000001 rs:5 011111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rs2", "rt", "rt2", "memory"];
    writes = ["rs", "rs2", "memory"];
    volatile = true;
    builtin = false;
}

instruction "casp/x" {
    architecture = "aarch64";
    mnemonic = "casp";
    operands = ["rs:x_pair_even", "rs2:x_pair_next", "rt:x_pair_even", "rt2:x_pair_next", "address:mem"];
    encoding = "01001000001 rs:5 011111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rs2", "rt", "rt2", "memory"];
    writes = ["rs", "rs2", "memory"];
    volatile = true;
    builtin = false;
}

instruction "caspa/w" {
    architecture = "aarch64";
    mnemonic = "caspa";
    operands = ["rs:w_pair_even", "rs2:w_pair_next", "rt:w_pair_even", "rt2:w_pair_next", "address:mem"];
    encoding = "00001000011 rs:5 011111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rs2", "rt", "rt2", "memory"];
    writes = ["rs", "rs2", "memory"];
    volatile = true;
    builtin = false;
}

instruction "caspa/x" {
    architecture = "aarch64";
    mnemonic = "caspa";
    operands = ["rs:x_pair_even", "rs2:x_pair_next", "rt:x_pair_even", "rt2:x_pair_next", "address:mem"];
    encoding = "01001000011 rs:5 011111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rs2", "rt", "rt2", "memory"];
    writes = ["rs", "rs2", "memory"];
    volatile = true;
    builtin = false;
}

instruction "caspl/w" {
    architecture = "aarch64";
    mnemonic = "caspl";
    operands = ["rs:w_pair_even", "rs2:w_pair_next", "rt:w_pair_even", "rt2:w_pair_next", "address:mem"];
    encoding = "00001000001 rs:5 111111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rs2", "rt", "rt2", "memory"];
    writes = ["rs", "rs2", "memory"];
    volatile = true;
    builtin = false;
}

instruction "caspl/x" {
    architecture = "aarch64";
    mnemonic = "caspl";
    operands = ["rs:x_pair_even", "rs2:x_pair_next", "rt:x_pair_even", "rt2:x_pair_next", "address:mem"];
    encoding = "01001000001 rs:5 111111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rs2", "rt", "rt2", "memory"];
    writes = ["rs", "rs2", "memory"];
    volatile = true;
    builtin = false;
}

instruction "caspal/w" {
    architecture = "aarch64";
    mnemonic = "caspal";
    operands = ["rs:w_pair_even", "rs2:w_pair_next", "rt:w_pair_even", "rt2:w_pair_next", "address:mem"];
    encoding = "00001000011 rs:5 111111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rs2", "rt", "rt2", "memory"];
    writes = ["rs", "rs2", "memory"];
    volatile = true;
    builtin = false;
}

instruction "caspal/x" {
    architecture = "aarch64";
    mnemonic = "caspal";
    operands = ["rs:x_pair_even", "rs2:x_pair_next", "rt:x_pair_even", "rt2:x_pair_next", "address:mem"];
    encoding = "01001000011 rs:5 111111 address.base:5 rt:5";
    features = ["lse"];
    reads = ["rs", "rs2", "rt", "rt2", "memory"];
    writes = ["rs", "rs2", "memory"];
    volatile = true;
    builtin = false;
}

instruction "saddlp/v8h" {
    architecture = "aarch64";
    mnemonic = "saddlp";
    operands = ["rd:v8h", "rn:v16b"];
    builtin = false;
    encoding = "01001110 00 100000 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "saddlp/v4s" {
    architecture = "aarch64";
    mnemonic = "saddlp";
    operands = ["rd:v4s", "rn:v8h"];
    builtin = false;
    encoding = "01001110 01 100000 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "saddlp/v2d" {
    architecture = "aarch64";
    mnemonic = "saddlp";
    operands = ["rd:v2d", "rn:v4s"];
    builtin = false;
    encoding = "01001110 10 100000 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "smull2/v8h" {
    architecture = "aarch64";
    mnemonic = "smull2";
    operands = ["rd:v8h", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110 001 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "smull2/v2d" {
    architecture = "aarch64";
    mnemonic = "smull2";
    operands = ["rd:v2d", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110 101 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "sadalp/v8h" {
    architecture = "aarch64";
    mnemonic = "sadalp";
    operands = ["rd:v8h", "rn:v16b"];
    builtin = false;
    encoding = "01001110 00 100000 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "sadalp/v4s" {
    architecture = "aarch64";
    mnemonic = "sadalp";
    operands = ["rd:v4s", "rn:v8h"];
    builtin = false;
    encoding = "01001110 01 100000 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "sadalp/v2d" {
    architecture = "aarch64";
    mnemonic = "sadalp";
    operands = ["rd:v2d", "rn:v4s"];
    builtin = false;
    encoding = "01001110 10 100000 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "smlal2/v8h" {
    architecture = "aarch64";
    mnemonic = "smlal2";
    operands = ["rd:v8h", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01001110 001 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlal2/v4s" {
    architecture = "aarch64";
    mnemonic = "smlal2";
    operands = ["rd:v4s", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01001110 011 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "smlal2/v2d" {
    architecture = "aarch64";
    mnemonic = "smlal2";
    operands = ["rd:v2d", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01001110 101 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "uaddlp/v2d" {
    architecture = "aarch64";
    mnemonic = "uaddlp";
    operands = ["rd:v2d", "rn:v4s"];
    builtin = false;
    encoding = "01101110 10 100000 001010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "umull2/v8h" {
    architecture = "aarch64";
    mnemonic = "umull2";
    operands = ["rd:v8h", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01101110 001 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umull2/v4s" {
    architecture = "aarch64";
    mnemonic = "umull2";
    operands = ["rd:v4s", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01101110 011 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "umull2/v2d" {
    architecture = "aarch64";
    mnemonic = "umull2";
    operands = ["rd:v2d", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01101110 101 rm:5 110000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn", "rm"];
    writes = ["rd"];
}

instruction "uadalp/v8h" {
    architecture = "aarch64";
    mnemonic = "uadalp";
    operands = ["rd:v8h", "rn:v16b"];
    builtin = false;
    encoding = "01101110 00 100000 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "uadalp/v4s" {
    architecture = "aarch64";
    mnemonic = "uadalp";
    operands = ["rd:v4s", "rn:v8h"];
    builtin = false;
    encoding = "01101110 01 100000 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "uadalp/v2d" {
    architecture = "aarch64";
    mnemonic = "uadalp";
    operands = ["rd:v2d", "rn:v4s"];
    builtin = false;
    encoding = "01101110 10 100000 011010 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "umlal2/v8h" {
    architecture = "aarch64";
    mnemonic = "umlal2";
    operands = ["rd:v8h", "rn:v16b", "rm:v16b"];
    builtin = false;
    encoding = "01101110 001 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlal2/v4s" {
    architecture = "aarch64";
    mnemonic = "umlal2";
    operands = ["rd:v4s", "rn:v8h", "rm:v8h"];
    builtin = false;
    encoding = "01101110 011 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "umlal2/v2d" {
    architecture = "aarch64";
    mnemonic = "umlal2";
    operands = ["rd:v2d", "rn:v4s", "rm:v4s"];
    builtin = false;
    encoding = "01101110 101 rm:5 100000 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn", "rm"];
    writes = ["rd"];
}

instruction "shrn/v8b" {
    architecture = "aarch64";
    mnemonic = "shrn";
    operands = ["rd:v8b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "0 0 0 011110 16-amount:7 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "shrn/v4h" {
    architecture = "aarch64";
    mnemonic = "shrn";
    operands = ["rd:v4h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "0 0 0 011110 32-amount:7 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "shrn/v2s" {
    architecture = "aarch64";
    mnemonic = "shrn";
    operands = ["rd:v2s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "0 0 0 011110 64-amount:7 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rshrn/v8b" {
    architecture = "aarch64";
    mnemonic = "rshrn";
    operands = ["rd:v8b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "0 0 0 011110 16-amount:7 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rshrn/v4h" {
    architecture = "aarch64";
    mnemonic = "rshrn";
    operands = ["rd:v4h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "0 0 0 011110 32-amount:7 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "rshrn/v2s" {
    architecture = "aarch64";
    mnemonic = "rshrn";
    operands = ["rd:v2s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "0 0 0 011110 64-amount:7 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rn"];
    writes = ["rd"];
}

instruction "shrn2/v16b" {
    architecture = "aarch64";
    mnemonic = "shrn2";
    operands = ["rd:v16b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "0 1 0 011110 16-amount:7 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "shrn2/v8h" {
    architecture = "aarch64";
    mnemonic = "shrn2";
    operands = ["rd:v8h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "0 1 0 011110 32-amount:7 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "shrn2/v4s" {
    architecture = "aarch64";
    mnemonic = "shrn2";
    operands = ["rd:v4s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "0 1 0 011110 64-amount:7 10000 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "rshrn2/v16b" {
    architecture = "aarch64";
    mnemonic = "rshrn2";
    operands = ["rd:v16b", "rn:v8h", "amount:1..8"];
    builtin = false;
    encoding = "0 1 0 011110 16-amount:7 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "rshrn2/v8h" {
    architecture = "aarch64";
    mnemonic = "rshrn2";
    operands = ["rd:v8h", "rn:v4s", "amount:1..16"];
    builtin = false;
    encoding = "0 1 0 011110 32-amount:7 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}

instruction "rshrn2/v4s" {
    architecture = "aarch64";
    mnemonic = "rshrn2";
    operands = ["rd:v4s", "rn:v2d", "amount:1..32"];
    builtin = false;
    encoding = "0 1 0 011110 64-amount:7 10001 1 rn:5 rd:5";
    features = ["simd"];
    reads = ["rd", "rn"];
    writes = ["rd"];
}
