# 32-bit PowerPC instructions: the user, virtual environment, and operating
# environment instructions of the 6xx and 7xx families, with the paired
# singles of Gekko, Broadway, and the 750CL. Bit 0 of IBM's numbering is
# the first bit of an encoding. Costs are those of the 750, in cycles.

# Integer arithmetic.

instruction "add" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 100001010 0";
    reads = ["ra", "rb"];
    writes = ["rd"];
}

instruction "add." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 100001010 1";
    reads = ["ra", "rb"];
    writes = ["rd", "cr0"];
    builtin = false;
}

instruction "addo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 100001010 0";
    reads = ["ra", "rb"];
    writes = ["rd", "xer"];
    builtin = false;
}

instruction "addo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 100001010 1";
    reads = ["ra", "rb"];
    writes = ["rd", "xer", "cr0"];
    builtin = false;
}

instruction "addc" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 000001010 0";
    reads = ["ra", "rb"];
    writes = ["rd", "ca"];
}

instruction "addc." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 000001010 1";
    reads = ["ra", "rb"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

instruction "addco" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 000001010 0";
    reads = ["ra", "rb"];
    writes = ["rd", "ca", "xer"];
    builtin = false;
}

instruction "addco." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 000001010 1";
    reads = ["ra", "rb"];
    writes = ["rd", "ca", "xer", "cr0"];
    builtin = false;
}

instruction "adde" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 010001010 0";
    reads = ["ra", "rb", "ca"];
    writes = ["rd", "ca"];
}

instruction "adde." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 010001010 1";
    reads = ["ra", "rb", "ca"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

instruction "addeo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 010001010 0";
    reads = ["ra", "rb", "ca"];
    writes = ["rd", "ca", "xer"];
    builtin = false;
}

instruction "addeo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 010001010 1";
    reads = ["ra", "rb", "ca"];
    writes = ["rd", "ca", "xer", "cr0"];
    builtin = false;
}

instruction "addme" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 0 011101010 0";
    reads = ["ra", "ca"];
    writes = ["rd", "ca"];
}

instruction "addme." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 0 011101010 1";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

instruction "addmeo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 1 011101010 0";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "xer"];
    builtin = false;
}

instruction "addmeo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 1 011101010 1";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "xer", "cr0"];
    builtin = false;
}

instruction "addze" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 0 011001010 0";
    reads = ["ra", "ca"];
    writes = ["rd", "ca"];
}

instruction "addze." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 0 011001010 1";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

instruction "addzeo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 1 011001010 0";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "xer"];
    builtin = false;
}

instruction "addzeo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 1 011001010 1";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "xer", "cr0"];
    builtin = false;
}

instruction "subf" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 000101000 0";
    reads = ["ra", "rb"];
    writes = ["rd"];
}

instruction "subf." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 000101000 1";
    reads = ["ra", "rb"];
    writes = ["rd", "cr0"];
    builtin = false;
}

instruction "subfo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 000101000 0";
    reads = ["ra", "rb"];
    writes = ["rd", "xer"];
    builtin = false;
}

instruction "subfo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 000101000 1";
    reads = ["ra", "rb"];
    writes = ["rd", "xer", "cr0"];
    builtin = false;
}

instruction "subfc" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 000001000 0";
    reads = ["ra", "rb"];
    writes = ["rd", "ca"];
}

instruction "subfc." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 000001000 1";
    reads = ["ra", "rb"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

instruction "subfco" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 000001000 0";
    reads = ["ra", "rb"];
    writes = ["rd", "ca", "xer"];
    builtin = false;
}

instruction "subfco." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 000001000 1";
    reads = ["ra", "rb"];
    writes = ["rd", "ca", "xer", "cr0"];
    builtin = false;
}

instruction "subfe" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 010001000 0";
    reads = ["ra", "rb", "ca"];
    writes = ["rd", "ca"];
}

instruction "subfe." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 010001000 1";
    reads = ["ra", "rb", "ca"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

instruction "subfeo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 010001000 0";
    reads = ["ra", "rb", "ca"];
    writes = ["rd", "ca", "xer"];
    builtin = false;
}

instruction "subfeo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 010001000 1";
    reads = ["ra", "rb", "ca"];
    writes = ["rd", "ca", "xer", "cr0"];
    builtin = false;
}

instruction "subfme" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 0 011101000 0";
    reads = ["ra", "ca"];
    writes = ["rd", "ca"];
}

instruction "subfme." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 0 011101000 1";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

instruction "subfmeo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 1 011101000 0";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "xer"];
    builtin = false;
}

instruction "subfmeo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 1 011101000 1";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "xer", "cr0"];
    builtin = false;
}

instruction "subfze" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 0 011001000 0";
    reads = ["ra", "ca"];
    writes = ["rd", "ca"];
}

instruction "subfze." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 0 011001000 1";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

instruction "subfzeo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 1 011001000 0";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "xer"];
    builtin = false;
}

instruction "subfzeo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 1 011001000 1";
    reads = ["ra", "ca"];
    writes = ["rd", "ca", "xer", "cr0"];
    builtin = false;
}

instruction "neg" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 0 001101000 0";
    reads = ["ra"];
    writes = ["rd"];
}

instruction "neg." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 0 001101000 1";
    reads = ["ra"];
    writes = ["rd", "cr0"];
    builtin = false;
}

instruction "nego" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 1 001101000 0";
    reads = ["ra"];
    writes = ["rd", "xer"];
    builtin = false;
}

instruction "nego." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr"];
    encoding = "011111 rd:5 ra:5 00000 1 001101000 1";
    reads = ["ra"];
    writes = ["rd", "xer", "cr0"];
    builtin = false;
}

instruction "mullw" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 011101011 0";
    reads = ["ra", "rb"];
    writes = ["rd"];
    latency = 3;
    issue = 3;
}

instruction "mullw." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 011101011 1";
    reads = ["ra", "rb"];
    writes = ["rd", "cr0"];
    latency = 3;
    issue = 3;
    builtin = false;
}

instruction "mullwo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 011101011 0";
    reads = ["ra", "rb"];
    writes = ["rd", "xer"];
    latency = 3;
    issue = 3;
    builtin = false;
}

instruction "mullwo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 011101011 1";
    reads = ["ra", "rb"];
    writes = ["rd", "xer", "cr0"];
    latency = 3;
    issue = 3;
    builtin = false;
}

instruction "divw" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 111101011 0";
    reads = ["ra", "rb"];
    writes = ["rd"];
    latency = 19;
    issue = 19;
}

instruction "divw." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 111101011 1";
    reads = ["ra", "rb"];
    writes = ["rd", "cr0"];
    latency = 19;
    issue = 19;
    builtin = false;
}

instruction "divwo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 111101011 0";
    reads = ["ra", "rb"];
    writes = ["rd", "xer"];
    latency = 19;
    issue = 19;
    builtin = false;
}

instruction "divwo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 111101011 1";
    reads = ["ra", "rb"];
    writes = ["rd", "xer", "cr0"];
    latency = 19;
    issue = 19;
    builtin = false;
}

instruction "divwu" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 111001011 0";
    reads = ["ra", "rb"];
    writes = ["rd"];
    latency = 19;
    issue = 19;
}

instruction "divwu." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 111001011 1";
    reads = ["ra", "rb"];
    writes = ["rd", "cr0"];
    latency = 19;
    issue = 19;
    builtin = false;
}

instruction "divwuo" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 111001011 0";
    reads = ["ra", "rb"];
    writes = ["rd", "xer"];
    latency = 19;
    issue = 19;
    builtin = false;
}

instruction "divwuo." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1 111001011 1";
    reads = ["ra", "rb"];
    writes = ["rd", "xer", "cr0"];
    latency = 19;
    issue = 19;
    builtin = false;
}

instruction "mulhw" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 001001011 0";
    reads = ["ra", "rb"];
    writes = ["rd"];
    latency = 3;
    issue = 3;
}

instruction "mulhw." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 001001011 1";
    reads = ["ra", "rb"];
    writes = ["rd", "cr0"];
    latency = 3;
    issue = 3;
    builtin = false;
}

instruction "mulhwu" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 000001011 0";
    reads = ["ra", "rb"];
    writes = ["rd"];
    latency = 3;
    issue = 3;
}

instruction "mulhwu." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0 000001011 1";
    reads = ["ra", "rb"];
    writes = ["rd", "cr0"];
    latency = 3;
    issue = 3;
    builtin = false;
}

instruction "addi" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "value:simm16"];
    encoding = "001110 rd:5 ra:5 value:16";
    reads = ["ra"];
    writes = ["rd"];
}

instruction "addis" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "value:simm16_high"];
    encoding = "001111 rd:5 ra:5 value:16";
    reads = ["ra"];
    writes = ["rd"];
}

instruction "addic" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "value:simm16"];
    encoding = "001100 rd:5 ra:5 value:16";
    reads = ["ra"];
    writes = ["rd", "ca"];
}

instruction "addic." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "value:simm16"];
    encoding = "001101 rd:5 ra:5 value:16";
    reads = ["ra"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

instruction "subfic" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "value:simm16"];
    encoding = "001000 rd:5 ra:5 value:16";
    reads = ["ra"];
    writes = ["rd", "ca"];
}

instruction "mulli" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "value:simm16"];
    encoding = "000111 rd:5 ra:5 value:16";
    reads = ["ra"];
    writes = ["rd"];
    latency = 2;
    issue = 2;
}

# Extended mnemonics of integer arithmetic.

instruction "li" {
    architecture = "powerpc";
    operands = ["rd:gpr", "value:simm16"];
    encoding = "001110 rd:5 00000 value:16";
    writes = ["rd"];
}

instruction "lis" {
    architecture = "powerpc";
    operands = ["rd:gpr", "value:simm16_high"];
    encoding = "001111 rd:5 00000 value:16";
    writes = ["rd"];
}

instruction "la" {
    architecture = "powerpc";
    operands = ["rd:gpr", "address:mem16"];
    encoding = "001110 rd:5 address.base:5 address.offset:16";
    writes = ["rd"];
    builtin = false;
}

instruction "subi" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "value:-32767..32768"];
    encoding = "001110 rd:5 ra:5 -value:16";
    reads = ["ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "subis" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "value:-32767..32768"];
    encoding = "001111 rd:5 ra:5 -value:16";
    reads = ["ra"];
    writes = ["rd"];
    builtin = false;
}

instruction "subic" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "value:-32767..32768"];
    encoding = "001100 rd:5 ra:5 -value:16";
    reads = ["ra"];
    writes = ["rd", "ca"];
    builtin = false;
}

instruction "subic." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "value:-32767..32768"];
    encoding = "001101 rd:5 ra:5 -value:16";
    reads = ["ra"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

instruction "sub" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 rb:5 ra:5 0 000101000 0";
    reads = ["ra", "rb"];
    writes = ["rd"];
}

instruction "sub." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 rb:5 ra:5 0 000101000 1";
    reads = ["ra", "rb"];
    writes = ["rd", "cr0"];
    builtin = false;
}

instruction "subc" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 rb:5 ra:5 0 000001000 0";
    reads = ["ra", "rb"];
    writes = ["rd", "ca"];
}

instruction "subc." {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    encoding = "011111 rd:5 rb:5 ra:5 0 000001000 1";
    reads = ["ra", "rb"];
    writes = ["rd", "ca", "cr0"];
    builtin = false;
}

# Comparison. Without a condition field, cr0.

instruction "cmpwi" {
    architecture = "powerpc";
    operands = ["cr:crf", "ra:gpr", "value:simm16"];
    encoding = "001011 cr:3 00 ra:5 value:16";
    reads = ["ra"];
    writes = ["cr"];
    builtin = false;
}

instruction "cmpwi/cr0" {
    architecture = "powerpc";
    mnemonic = "cmpwi";
    operands = ["ra:gpr", "value:simm16"];
    encoding = "001011 000 00 ra:5 value:16";
    reads = ["ra"];
    writes = ["cr0"];
    builtin = false;
}

instruction "cmplwi" {
    architecture = "powerpc";
    operands = ["cr:crf", "ra:gpr", "value:uimm16"];
    encoding = "001010 cr:3 00 ra:5 value:16";
    reads = ["ra"];
    writes = ["cr"];
    builtin = false;
}

instruction "cmplwi/cr0" {
    architecture = "powerpc";
    mnemonic = "cmplwi";
    operands = ["ra:gpr", "value:uimm16"];
    encoding = "001010 000 00 ra:5 value:16";
    reads = ["ra"];
    writes = ["cr0"];
    builtin = false;
}

instruction "cmpw" {
    architecture = "powerpc";
    operands = ["cr:crf", "ra:gpr", "rb:gpr"];
    encoding = "011111 cr:3 00 ra:5 rb:5 0000000000 0";
    reads = ["ra", "rb"];
    writes = ["cr"];
    builtin = false;
}

instruction "cmpw/cr0" {
    architecture = "powerpc";
    mnemonic = "cmpw";
    operands = ["ra:gpr", "rb:gpr"];
    encoding = "011111 000 00 ra:5 rb:5 0000000000 0";
    reads = ["ra", "rb"];
    writes = ["cr0"];
    builtin = false;
}

instruction "cmplw" {
    architecture = "powerpc";
    operands = ["cr:crf", "ra:gpr", "rb:gpr"];
    encoding = "011111 cr:3 00 ra:5 rb:5 0000100000 0";
    reads = ["ra", "rb"];
    writes = ["cr"];
    builtin = false;
}

instruction "cmplw/cr0" {
    architecture = "powerpc";
    mnemonic = "cmplw";
    operands = ["ra:gpr", "rb:gpr"];
    encoding = "011111 000 00 ra:5 rb:5 0000100000 0";
    reads = ["ra", "rb"];
    writes = ["cr0"];
    builtin = false;
}

# Logic.

instruction "and" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0000011100 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "and." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0000011100 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "andc" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0000111100 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "andc." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0000111100 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "or" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0110111100 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "or." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0110111100 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "orc" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0110011100 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "orc." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0110011100 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "xor" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0100111100 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "xor." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0100111100 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "nand" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0111011100 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "nand." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0111011100 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "nor" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0001111100 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "nor." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0001111100 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "eqv" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0100011100 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "eqv." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0100011100 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "slw" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0000011000 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "slw." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0000011000 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "srw" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 1000011000 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "srw." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 1000011000 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "sraw" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 1100011000 0";
    reads = ["rs", "rb"];
    writes = ["ra", "ca"];
}

instruction "sraw." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 1100011000 1";
    reads = ["rs", "rb"];
    writes = ["ra", "ca", "cr0"];
    builtin = false;
}

instruction "srawi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "shift:0..31"];
    encoding = "011111 rs:5 ra:5 shift:5 1100111000 0";
    reads = ["rs"];
    writes = ["ra", "ca"];
}

instruction "srawi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "shift:0..31"];
    encoding = "011111 rs:5 ra:5 shift:5 1100111000 1";
    reads = ["rs"];
    writes = ["ra", "ca", "cr0"];
    builtin = false;
}

instruction "cntlzw" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr"];
    encoding = "011111 rs:5 ra:5 00000 0000011010 0";
    reads = ["rs"];
    writes = ["ra"];
}

instruction "cntlzw." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr"];
    encoding = "011111 rs:5 ra:5 00000 0000011010 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "extsb" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr"];
    encoding = "011111 rs:5 ra:5 00000 1110111010 0";
    reads = ["rs"];
    writes = ["ra"];
}

instruction "extsb." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr"];
    encoding = "011111 rs:5 ra:5 00000 1110111010 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "extsh" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr"];
    encoding = "011111 rs:5 ra:5 00000 1110011010 0";
    reads = ["rs"];
    writes = ["ra"];
}

instruction "extsh." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr"];
    encoding = "011111 rs:5 ra:5 00000 1110011010 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "ori" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "value:uimm16"];
    encoding = "011000 rs:5 ra:5 value:16";
    reads = ["rs"];
    writes = ["ra"];
}

instruction "oris" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "value:uimm16"];
    encoding = "011001 rs:5 ra:5 value:16";
    reads = ["rs"];
    writes = ["ra"];
}

instruction "xori" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "value:uimm16"];
    encoding = "011010 rs:5 ra:5 value:16";
    reads = ["rs"];
    writes = ["ra"];
}

instruction "xoris" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "value:uimm16"];
    encoding = "011011 rs:5 ra:5 value:16";
    reads = ["rs"];
    writes = ["ra"];
}

instruction "andi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "value:uimm16"];
    encoding = "011100 rs:5 ra:5 value:16";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "andis." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "value:uimm16"];
    encoding = "011101 rs:5 ra:5 value:16";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "nop" {
    architecture = "powerpc";
    encoding = "011000 00000000000000000000000000";
}

instruction "mr" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr"];
    encoding = "011111 rs:5 ra:5 rs:5 0110111100 0";
    reads = ["rs"];
    writes = ["ra"];
}

instruction "mr." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr"];
    encoding = "011111 rs:5 ra:5 rs:5 0110111100 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "not" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr"];
    encoding = "011111 rs:5 ra:5 rs:5 0001111100 0";
    reads = ["rs"];
    writes = ["ra"];
}

instruction "not." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr"];
    encoding = "011111 rs:5 ra:5 rs:5 0001111100 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

# Rotates with masks. MB and ME number bits from the most significant.

instruction "rlwinm" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "shift:0..31", "first:0..31", "last:0..31"];
    encoding = "010101 rs:5 ra:5 shift:5 first:5 last:5 0";
    reads = ["rs"];
    writes = ["ra"];
}

instruction "rlwinm." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "shift:0..31", "first:0..31", "last:0..31"];
    encoding = "010101 rs:5 ra:5 shift:5 first:5 last:5 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "rlwnm" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr", "first:0..31", "last:0..31"];
    encoding = "010111 rs:5 ra:5 rb:5 first:5 last:5 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "rlwnm." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr", "first:0..31", "last:0..31"];
    encoding = "010111 rs:5 ra:5 rb:5 first:5 last:5 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "rlwimi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "shift:0..31", "first:0..31", "last:0..31"];
    encoding = "010100 rs:5 ra:5 shift:5 first:5 last:5 0";
    reads = ["ra", "rs"];
    writes = ["ra"];
}

instruction "rlwimi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "shift:0..31", "first:0..31", "last:0..31"];
    encoding = "010100 rs:5 ra:5 shift:5 first:5 last:5 1";
    reads = ["ra", "rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

# Extended mnemonics of rotates.

instruction "slwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 count:5 00000 31-count:5 0";
    reads = ["rs"];
    writes = ["ra"];
    builtin = false;
}

instruction "slwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 count:5 00000 31-count:5 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "srwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 -count:5 count:5 11111 0";
    reads = ["rs"];
    writes = ["ra"];
    builtin = false;
}

instruction "srwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 -count:5 count:5 11111 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "rotlwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 count:5 00000 11111 0";
    reads = ["rs"];
    writes = ["ra"];
    builtin = false;
}

instruction "rotlwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 count:5 00000 11111 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "rotrwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 -count:5 00000 11111 0";
    reads = ["rs"];
    writes = ["ra"];
    builtin = false;
}

instruction "rotrwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 -count:5 00000 11111 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "clrlwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 00000 count:5 11111 0";
    reads = ["rs"];
    writes = ["ra"];
    builtin = false;
}

instruction "clrlwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 00000 count:5 11111 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "clrrwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 00000 00000 31-count:5 0";
    reads = ["rs"];
    writes = ["ra"];
    builtin = false;
}

instruction "clrrwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "count:0..31"];
    encoding = "010101 rs:5 ra:5 00000 00000 31-count:5 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "clrlslwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "clear:0..31", "count:0..31"];
    encoding = "010101 rs:5 ra:5 count:5 clear-count:5 31-count:5 0";
    reads = ["rs"];
    writes = ["ra"];
    constraints = ["clear-count >= 0"];
    builtin = false;
}

instruction "clrlslwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "clear:0..31", "count:0..31"];
    encoding = "010101 rs:5 ra:5 count:5 clear-count:5 31-count:5 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    constraints = ["clear-count >= 0"];
    builtin = false;
}

instruction "extlwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "size:1..32", "first:0..31"];
    encoding = "010101 rs:5 ra:5 first:5 00000 size-1:5 0";
    reads = ["rs"];
    writes = ["ra"];
    builtin = false;
}

instruction "extlwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "size:1..32", "first:0..31"];
    encoding = "010101 rs:5 ra:5 first:5 00000 size-1:5 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "extrwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "size:1..32", "first:0..31"];
    encoding = "010101 rs:5 ra:5 first+size:5 -size:5 11111 0";
    reads = ["rs"];
    writes = ["ra"];
    constraints = ["first+size <= 31"];
    builtin = false;
}

instruction "extrwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "size:1..32", "first:0..31"];
    encoding = "010101 rs:5 ra:5 first+size:5 -size:5 11111 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    constraints = ["first+size <= 31"];
    builtin = false;
}

instruction "extrwi/low" {
    architecture = "powerpc";
    mnemonic = "extrwi";
    operands = ["ra:gpr", "rs:gpr", "size:1..32", "first:0..31"];
    encoding = "010101 rs:5 ra:5 first+size-32:5 -size:5 11111 0";
    reads = ["rs"];
    writes = ["ra"];
    constraints = ["first+size == 32"];
    builtin = false;
}

instruction "extrwi/low." {
    architecture = "powerpc";
    mnemonic = "extrwi.";
    operands = ["ra:gpr", "rs:gpr", "size:1..32", "first:0..31"];
    encoding = "010101 rs:5 ra:5 first+size-32:5 -size:5 11111 1";
    reads = ["rs"];
    writes = ["ra", "cr0"];
    constraints = ["first+size == 32"];
    builtin = false;
}

instruction "rotlw" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "010111 rs:5 ra:5 rb:5 00000 11111 0";
    reads = ["rs", "rb"];
    writes = ["ra"];
}

instruction "rotlw." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "rb:gpr"];
    encoding = "010111 rs:5 ra:5 rb:5 00000 11111 1";
    reads = ["rs", "rb"];
    writes = ["ra", "cr0"];
    builtin = false;
}

instruction "inslwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "size:1..32", "first:0..31"];
    encoding = "010100 rs:5 ra:5 -first:5 first:5 first+size-1:5 0";
    reads = ["ra", "rs"];
    writes = ["ra"];
    constraints = ["first+size <= 32"];
    builtin = false;
}

instruction "inslwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "size:1..32", "first:0..31"];
    encoding = "010100 rs:5 ra:5 -first:5 first:5 first+size-1:5 1";
    reads = ["ra", "rs"];
    writes = ["ra", "cr0"];
    constraints = ["first+size <= 32"];
    builtin = false;
}

instruction "insrwi" {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "size:1..32", "first:0..31"];
    encoding = "010100 rs:5 ra:5 32-first-size:5 first:5 first+size-1:5 0";
    reads = ["ra", "rs"];
    writes = ["ra"];
    constraints = ["first+size <= 32"];
    builtin = false;
}

instruction "insrwi." {
    architecture = "powerpc";
    operands = ["ra:gpr", "rs:gpr", "size:1..32", "first:0..31"];
    encoding = "010100 rs:5 ra:5 32-first-size:5 first:5 first+size-1:5 1";
    reads = ["ra", "rs"];
    writes = ["ra", "cr0"];
    constraints = ["first+size <= 32"];
    builtin = false;
}

# Integer loads and stores. The update forms write the address back to its base.

instruction "lwz" {
    architecture = "powerpc";
    operands = ["rd:gpr", "address:mem16"];
    encoding = "100000 rd:5 address.base:5 address.offset:16";
    reads = ["memory"];
    writes = ["rd"];
    latency = 2;
}

instruction "lwzu" {
    architecture = "powerpc";
    operands = ["rd:gpr", "address:mem16_update"];
    encoding = "100001 rd:5 address.base:5 address.offset:16";
    reads = ["memory"];
    writes = ["rd", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "lbz" {
    architecture = "powerpc";
    operands = ["rd:gpr", "address:mem16"];
    encoding = "100010 rd:5 address.base:5 address.offset:16";
    reads = ["memory"];
    writes = ["rd"];
    latency = 2;
}

instruction "lbzu" {
    architecture = "powerpc";
    operands = ["rd:gpr", "address:mem16_update"];
    encoding = "100011 rd:5 address.base:5 address.offset:16";
    reads = ["memory"];
    writes = ["rd", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "stw" {
    architecture = "powerpc";
    operands = ["rs:gpr", "address:mem16"];
    encoding = "100100 rs:5 address.base:5 address.offset:16";
    reads = ["rs"];
    writes = ["memory"];
    latency = 2;
}

instruction "stwu" {
    architecture = "powerpc";
    operands = ["rs:gpr", "address:mem16_update"];
    encoding = "100101 rs:5 address.base:5 address.offset:16";
    reads = ["rs"];
    writes = ["memory", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "stb" {
    architecture = "powerpc";
    operands = ["rs:gpr", "address:mem16"];
    encoding = "100110 rs:5 address.base:5 address.offset:16";
    reads = ["rs"];
    writes = ["memory"];
    latency = 2;
}

instruction "stbu" {
    architecture = "powerpc";
    operands = ["rs:gpr", "address:mem16_update"];
    encoding = "100111 rs:5 address.base:5 address.offset:16";
    reads = ["rs"];
    writes = ["memory", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "lhz" {
    architecture = "powerpc";
    operands = ["rd:gpr", "address:mem16"];
    encoding = "101000 rd:5 address.base:5 address.offset:16";
    reads = ["memory"];
    writes = ["rd"];
    latency = 2;
}

instruction "lhzu" {
    architecture = "powerpc";
    operands = ["rd:gpr", "address:mem16_update"];
    encoding = "101001 rd:5 address.base:5 address.offset:16";
    reads = ["memory"];
    writes = ["rd", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "lha" {
    architecture = "powerpc";
    operands = ["rd:gpr", "address:mem16"];
    encoding = "101010 rd:5 address.base:5 address.offset:16";
    reads = ["memory"];
    writes = ["rd"];
    latency = 2;
}

instruction "lhau" {
    architecture = "powerpc";
    operands = ["rd:gpr", "address:mem16_update"];
    encoding = "101011 rd:5 address.base:5 address.offset:16";
    reads = ["memory"];
    writes = ["rd", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "sth" {
    architecture = "powerpc";
    operands = ["rs:gpr", "address:mem16"];
    encoding = "101100 rs:5 address.base:5 address.offset:16";
    reads = ["rs"];
    writes = ["memory"];
    latency = 2;
}

instruction "sthu" {
    architecture = "powerpc";
    operands = ["rs:gpr", "address:mem16_update"];
    encoding = "101101 rs:5 address.base:5 address.offset:16";
    reads = ["rs"];
    writes = ["memory", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "lwzx" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0000010111 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd"];
    latency = 2;
    builtin = false;
}

instruction "lwzux" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0", "rd-ra != 0"];
    encoding = "011111 rd:5 ra:5 rb:5 0000110111 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd", "ra"];
    latency = 2;
    builtin = false;
}

instruction "lbzx" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0001010111 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd"];
    latency = 2;
    builtin = false;
}

instruction "lbzux" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0", "rd-ra != 0"];
    encoding = "011111 rd:5 ra:5 rb:5 0001110111 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd", "ra"];
    latency = 2;
    builtin = false;
}

instruction "stwx" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0010010111 0";
    reads = ["rs", "ra", "rb"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "stwux" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0"];
    encoding = "011111 rs:5 ra:5 rb:5 0010110111 0";
    reads = ["rs", "ra", "rb"];
    writes = ["memory", "ra"];
    latency = 2;
    builtin = false;
}

instruction "stbx" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0011010111 0";
    reads = ["rs", "ra", "rb"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "stbux" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0"];
    encoding = "011111 rs:5 ra:5 rb:5 0011110111 0";
    reads = ["rs", "ra", "rb"];
    writes = ["memory", "ra"];
    latency = 2;
    builtin = false;
}

instruction "lhzx" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0100010111 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd"];
    latency = 2;
    builtin = false;
}

instruction "lhzux" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0", "rd-ra != 0"];
    encoding = "011111 rd:5 ra:5 rb:5 0100110111 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd", "ra"];
    latency = 2;
    builtin = false;
}

instruction "lhax" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0101010111 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd"];
    latency = 2;
    builtin = false;
}

instruction "lhaux" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0", "rd-ra != 0"];
    encoding = "011111 rd:5 ra:5 rb:5 0101110111 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd", "ra"];
    latency = 2;
    builtin = false;
}

instruction "sthx" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0110010111 0";
    reads = ["rs", "ra", "rb"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "sthux" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0"];
    encoding = "011111 rs:5 ra:5 rb:5 0110110111 0";
    reads = ["rs", "ra", "rb"];
    writes = ["memory", "ra"];
    latency = 2;
    builtin = false;
}

instruction "lwbrx" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1000010110 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd"];
    latency = 2;
}

instruction "stwbrx" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 1010010110 0";
    reads = ["rs", "ra", "rb"];
    writes = ["memory"];
    latency = 2;
}

instruction "lhbrx" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 1100010110 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd"];
    latency = 2;
}

instruction "sthbrx" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 1110010110 0";
    reads = ["rs", "ra", "rb"];
    writes = ["memory"];
    latency = 2;
}

# Multiple and string transfers name the first register of a run.

instruction "lmw" {
    architecture = "powerpc";
    operands = ["rd:gpr", "address:mem16"];
    encoding = "101110 rd:5 address.base:5 address.offset:16";
    reads = ["memory"];
    writes = ["rd"];
    latency = 2;
    builtin = false;
}

instruction "stmw" {
    architecture = "powerpc";
    operands = ["rs:gpr", "address:mem16"];
    encoding = "101111 rs:5 address.base:5 address.offset:16";
    reads = ["rs"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "lswi" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "bytes:byte_count"];
    encoding = "011111 rd:5 ra:5 bytes:5 1001010101 0";
    reads = ["ra", "memory"];
    writes = ["rd"];
    latency = 2;
    builtin = false;
}

instruction "stswi" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:base", "bytes:byte_count"];
    encoding = "011111 rs:5 ra:5 bytes:5 1011010101 0";
    reads = ["rs", "ra"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "lswx" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "rb:gpr"];
    constraints = ["rd-ra != 0", "rd-rb != 0"];
    encoding = "011111 rd:5 ra:5 rb:5 1000010101 0";
    reads = ["ra", "rb", "xer", "memory"];
    writes = ["rd"];
    latency = 2;
    builtin = false;
}

instruction "stswx" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 1010010101 0";
    reads = ["rs", "ra", "rb", "xer"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

# Reservations.

instruction "lwarx" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0000010100 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd", "reservation"];
    volatile = true;
    latency = 3;
}

instruction "stwcx." {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0010010110 1";
    reads = ["rs", "ra", "rb", "reservation"];
    writes = ["memory", "cr0", "reservation"];
    volatile = true;
    latency = 8;
    issue = 8;
    builtin = false;
}

# Floating-point loads and stores.

instruction "lfs" {
    architecture = "powerpc";
    operands = ["fd:fpr", "address:mem16"];
    encoding = "110000 fd:5 address.base:5 address.offset:16";
    features = ["hard-float"];
    reads = ["memory"];
    writes = ["fd"];
    latency = 2;
    builtin = false;
}

instruction "lfsu" {
    architecture = "powerpc";
    operands = ["fd:fpr", "address:mem16_update"];
    encoding = "110001 fd:5 address.base:5 address.offset:16";
    features = ["hard-float"];
    reads = ["memory"];
    writes = ["fd", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "lfd" {
    architecture = "powerpc";
    operands = ["fd:fpr", "address:mem16"];
    encoding = "110010 fd:5 address.base:5 address.offset:16";
    features = ["hard-float"];
    reads = ["memory"];
    writes = ["fd"];
    latency = 2;
    builtin = false;
}

instruction "lfdu" {
    architecture = "powerpc";
    operands = ["fd:fpr", "address:mem16_update"];
    encoding = "110011 fd:5 address.base:5 address.offset:16";
    features = ["hard-float"];
    reads = ["memory"];
    writes = ["fd", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "stfs" {
    architecture = "powerpc";
    operands = ["fs:fpr", "address:mem16"];
    encoding = "110100 fs:5 address.base:5 address.offset:16";
    features = ["hard-float"];
    reads = ["fs"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "stfsu" {
    architecture = "powerpc";
    operands = ["fs:fpr", "address:mem16_update"];
    encoding = "110101 fs:5 address.base:5 address.offset:16";
    features = ["hard-float"];
    reads = ["fs"];
    writes = ["memory", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "stfd" {
    architecture = "powerpc";
    operands = ["fs:fpr", "address:mem16"];
    encoding = "110110 fs:5 address.base:5 address.offset:16";
    features = ["hard-float"];
    reads = ["fs"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "stfdu" {
    architecture = "powerpc";
    operands = ["fs:fpr", "address:mem16_update"];
    encoding = "110111 fs:5 address.base:5 address.offset:16";
    features = ["hard-float"];
    reads = ["fs"];
    writes = ["memory", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "lfsx" {
    architecture = "powerpc";
    operands = ["fd:fpr", "ra:base", "rb:gpr"];
    encoding = "011111 fd:5 ra:5 rb:5 1000010111 0";
    features = ["hard-float"];
    reads = ["ra", "rb", "memory"];
    writes = ["fd"];
    latency = 2;
    builtin = false;
}

instruction "lfsux" {
    architecture = "powerpc";
    operands = ["fd:fpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0"];
    encoding = "011111 fd:5 ra:5 rb:5 1000110111 0";
    features = ["hard-float"];
    reads = ["ra", "rb", "memory"];
    writes = ["fd", "ra"];
    latency = 2;
    builtin = false;
}

instruction "lfdx" {
    architecture = "powerpc";
    operands = ["fd:fpr", "ra:base", "rb:gpr"];
    encoding = "011111 fd:5 ra:5 rb:5 1001010111 0";
    features = ["hard-float"];
    reads = ["ra", "rb", "memory"];
    writes = ["fd"];
    latency = 2;
    builtin = false;
}

instruction "lfdux" {
    architecture = "powerpc";
    operands = ["fd:fpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0"];
    encoding = "011111 fd:5 ra:5 rb:5 1001110111 0";
    features = ["hard-float"];
    reads = ["ra", "rb", "memory"];
    writes = ["fd", "ra"];
    latency = 2;
    builtin = false;
}

instruction "stfsx" {
    architecture = "powerpc";
    operands = ["fs:fpr", "ra:base", "rb:gpr"];
    encoding = "011111 fs:5 ra:5 rb:5 1010010111 0";
    features = ["hard-float"];
    reads = ["fs", "ra", "rb"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "stfsux" {
    architecture = "powerpc";
    operands = ["fs:fpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0"];
    encoding = "011111 fs:5 ra:5 rb:5 1010110111 0";
    features = ["hard-float"];
    reads = ["fs", "ra", "rb"];
    writes = ["memory", "ra"];
    latency = 2;
    builtin = false;
}

instruction "stfdx" {
    architecture = "powerpc";
    operands = ["fs:fpr", "ra:base", "rb:gpr"];
    encoding = "011111 fs:5 ra:5 rb:5 1011010111 0";
    features = ["hard-float"];
    reads = ["fs", "ra", "rb"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "stfdux" {
    architecture = "powerpc";
    operands = ["fs:fpr", "ra:gpr", "rb:gpr"];
    constraints = ["ra != 0"];
    encoding = "011111 fs:5 ra:5 rb:5 1011110111 0";
    features = ["hard-float"];
    reads = ["fs", "ra", "rb"];
    writes = ["memory", "ra"];
    latency = 2;
    builtin = false;
}

instruction "stfiwx" {
    architecture = "powerpc";
    operands = ["fs:fpr", "ra:base", "rb:gpr"];
    encoding = "011111 fs:5 ra:5 rb:5 1111010111 0";
    features = ["fp-graphics"];
    reads = ["fs", "ra", "rb"];
    writes = ["memory"];
    latency = 2;
}

# Floating-point arithmetic. The s forms round to single precision.

instruction "fadd" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 00000 10101 0";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "fadd." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 00000 10101 1";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "fadds" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 00000 10101 0";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "fadds." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 00000 10101 1";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "fsub" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 00000 10100 0";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "fsub." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 00000 10100 1";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "fsubs" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 00000 10100 0";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "fsubs." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 00000 10100 1";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "fmul" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr"];
    encoding = "111111 fd:5 fa:5 00000 fc:5 11001 0";
    features = ["hard-float"];
    reads = ["fa", "fc"];
    writes = ["fd"];
    latency = 4;
    issue = 2;
}

instruction "fmul." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr"];
    encoding = "111111 fd:5 fa:5 00000 fc:5 11001 1";
    features = ["hard-float"];
    reads = ["fa", "fc"];
    writes = ["fd", "cr1"];
    latency = 4;
    issue = 2;
    builtin = false;
}

instruction "fmuls" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr"];
    encoding = "111011 fd:5 fa:5 00000 fc:5 11001 0";
    features = ["hard-float"];
    reads = ["fa", "fc"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "fmuls." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr"];
    encoding = "111011 fd:5 fa:5 00000 fc:5 11001 1";
    features = ["hard-float"];
    reads = ["fa", "fc"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "fdiv" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 00000 10010 0";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 31;
    issue = 31;
}

instruction "fdiv." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 00000 10010 1";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 31;
    issue = 31;
    builtin = false;
}

instruction "fdivs" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 00000 10010 0";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 17;
    issue = 17;
}

instruction "fdivs." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 00000 10010 1";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 17;
    issue = 17;
    builtin = false;
}

instruction "fmadd" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 fc:5 11101 0";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 4;
    issue = 2;
}

instruction "fmadd." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 fc:5 11101 1";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 4;
    issue = 2;
    builtin = false;
}

instruction "fmadds" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 fc:5 11101 0";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "fmadds." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 fc:5 11101 1";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "fmsub" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 fc:5 11100 0";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 4;
    issue = 2;
}

instruction "fmsub." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 fc:5 11100 1";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 4;
    issue = 2;
    builtin = false;
}

instruction "fmsubs" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 fc:5 11100 0";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "fmsubs." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 fc:5 11100 1";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "fnmadd" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 fc:5 11111 0";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 4;
    issue = 2;
}

instruction "fnmadd." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 fc:5 11111 1";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 4;
    issue = 2;
    builtin = false;
}

instruction "fnmadds" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 fc:5 11111 0";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "fnmadds." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 fc:5 11111 1";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "fnmsub" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 fc:5 11110 0";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 4;
    issue = 2;
}

instruction "fnmsub." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 fc:5 11110 1";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 4;
    issue = 2;
    builtin = false;
}

instruction "fnmsubs" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 fc:5 11110 0";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "fnmsubs." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111011 fd:5 fa:5 fb:5 fc:5 11110 1";
    features = ["hard-float"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "fres" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111011 fd:5 00000 fb:5 00000 11000 0";
    features = ["fp-graphics"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 4;
    issue = 2;
}

instruction "fres." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111011 fd:5 00000 fb:5 00000 11000 1";
    features = ["fp-graphics"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 4;
    issue = 2;
    builtin = false;
}

instruction "frsqrte" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 00000 11010 0";
    features = ["fp-graphics"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 4;
    issue = 2;
}

instruction "frsqrte." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 00000 11010 1";
    features = ["fp-graphics"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 4;
    issue = 2;
    builtin = false;
}

instruction "fsel" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 fc:5 10111 0";
    features = ["fp-graphics"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "fsel." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fa:fpr", "fc:fpr", "fb:fpr"];
    encoding = "111111 fd:5 fa:5 fb:5 fc:5 10111 1";
    features = ["fp-graphics"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "fmr" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0001001000 0";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "fmr." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0001001000 1";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "fneg" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0000101000 0";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "fneg." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0000101000 1";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "fabs" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0100001000 0";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "fabs." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0100001000 1";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "fnabs" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0010001000 0";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "fnabs." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0010001000 1";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "frsp" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0000001100 0";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "frsp." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0000001100 1";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "fctiw" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0000001110 0";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "fctiw." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0000001110 1";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "fctiwz" {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0000001111 0";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "fctiwz." {
    architecture = "powerpc";
    operands = ["fd:fpr", "fb:fpr"];
    encoding = "111111 fd:5 00000 fb:5 0000001111 1";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "fcmpu" {
    architecture = "powerpc";
    operands = ["cr:crf", "fa:fpr", "fb:fpr"];
    encoding = "111111 cr:3 00 fa:5 fb:5 0000000000 0";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["cr", "fpscr"];
    latency = 3;
    builtin = false;
}

instruction "fcmpo" {
    architecture = "powerpc";
    operands = ["cr:crf", "fa:fpr", "fb:fpr"];
    encoding = "111111 cr:3 00 fa:5 fb:5 0000100000 0";
    features = ["hard-float"];
    reads = ["fa", "fb"];
    writes = ["cr", "fpscr"];
    latency = 3;
    builtin = false;
}

# The floating-point status and control register.

instruction "mffs" {
    architecture = "powerpc";
    operands = ["fd:fpr"];
    encoding = "111111 fd:5 00000 00000 1001000111 0";
    features = ["hard-float"];
    reads = ["fpscr"];
    writes = ["fd"];
    volatile = true;
    latency = 3;
}

instruction "mffs." {
    architecture = "powerpc";
    operands = ["fd:fpr"];
    encoding = "111111 fd:5 00000 00000 1001000111 1";
    features = ["hard-float"];
    reads = ["fpscr"];
    writes = ["fd", "cr1"];
    volatile = true;
    latency = 3;
    builtin = false;
}

instruction "mtfsf" {
    architecture = "powerpc";
    operands = ["fields:uimm8", "fb:fpr"];
    encoding = "111111 0 fields:8 0 fb:5 1011000111 0";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fpscr"];
    volatile = true;
    latency = 3;
    issue = 3;
}

instruction "mtfsf." {
    architecture = "powerpc";
    operands = ["fields:uimm8", "fb:fpr"];
    encoding = "111111 0 fields:8 0 fb:5 1011000111 1";
    features = ["hard-float"];
    reads = ["fb"];
    writes = ["fpscr", "cr1"];
    volatile = true;
    latency = 3;
    issue = 3;
    builtin = false;
}

instruction "mtfsfi" {
    architecture = "powerpc";
    operands = ["field:0..7", "value:uimm4"];
    encoding = "111111 field:3 00 00000 value:4 0 0010000110 0";
    features = ["hard-float"];
    writes = ["fpscr"];
    volatile = true;
    latency = 3;
    issue = 3;
}

instruction "mtfsfi." {
    architecture = "powerpc";
    operands = ["field:0..7", "value:uimm4"];
    encoding = "111111 field:3 00 00000 value:4 0 0010000110 1";
    features = ["hard-float"];
    writes = ["fpscr", "cr1"];
    volatile = true;
    latency = 3;
    issue = 3;
    builtin = false;
}

instruction "mtfsb0" {
    architecture = "powerpc";
    operands = ["bit:0..31"];
    encoding = "111111 bit:5 00000 00000 0001000110 0";
    features = ["hard-float"];
    writes = ["fpscr"];
    volatile = true;
    latency = 3;
    issue = 3;
}

instruction "mtfsb0." {
    architecture = "powerpc";
    operands = ["bit:0..31"];
    encoding = "111111 bit:5 00000 00000 0001000110 1";
    features = ["hard-float"];
    writes = ["fpscr", "cr1"];
    volatile = true;
    latency = 3;
    issue = 3;
    builtin = false;
}

instruction "mtfsb1" {
    architecture = "powerpc";
    operands = ["bit:0..31"];
    encoding = "111111 bit:5 00000 00000 0000100110 0";
    features = ["hard-float"];
    writes = ["fpscr"];
    volatile = true;
    latency = 3;
    issue = 3;
}

instruction "mtfsb1." {
    architecture = "powerpc";
    operands = ["bit:0..31"];
    encoding = "111111 bit:5 00000 00000 0000100110 1";
    features = ["hard-float"];
    writes = ["fpscr", "cr1"];
    volatile = true;
    latency = 3;
    issue = 3;
    builtin = false;
}

instruction "mcrfs" {
    architecture = "powerpc";
    operands = ["cr:crf", "field:0..7"];
    encoding = "111111 cr:3 00 field:3 00 00000 0001000000 0";
    features = ["hard-float"];
    reads = ["fpscr"];
    writes = ["cr", "fpscr"];
    latency = 3;
    builtin = false;
}

# Paired singles: two f32 lanes in one floating-point register.

instruction "ps_add" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 00000 10101 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_add." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 00000 10101 1";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_sub" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 00000 10100 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_sub." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 00000 10100 1";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_mul" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps"];
    encoding = "000100 fd:5 fa:5 00000 fc:5 11001 0";
    features = ["paired"];
    reads = ["fa", "fc"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_mul." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps"];
    encoding = "000100 fd:5 fa:5 00000 fc:5 11001 1";
    features = ["paired"];
    reads = ["fa", "fc"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_muls0" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps"];
    encoding = "000100 fd:5 fa:5 00000 fc:5 01100 0";
    features = ["paired"];
    reads = ["fa", "fc"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_muls0." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps"];
    encoding = "000100 fd:5 fa:5 00000 fc:5 01100 1";
    features = ["paired"];
    reads = ["fa", "fc"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_muls1" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps"];
    encoding = "000100 fd:5 fa:5 00000 fc:5 01101 0";
    features = ["paired"];
    reads = ["fa", "fc"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_muls1." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps"];
    encoding = "000100 fd:5 fa:5 00000 fc:5 01101 1";
    features = ["paired"];
    reads = ["fa", "fc"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_madd" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 11101 0";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_madd." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 11101 1";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_msub" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 11100 0";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_msub." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 11100 1";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_nmadd" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 11111 0";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_nmadd." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 11111 1";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_nmsub" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 11110 0";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_nmsub." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 11110 1";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_madds0" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 01110 0";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_madds0." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 01110 1";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_madds1" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 01111 0";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_madds1." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 01111 1";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_sum0" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 01010 0";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_sum0." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 01010 1";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_sum1" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 01011 0";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_sum1." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 01011 1";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_sel" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 10111 0";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd"];
    latency = 3;
    issue = 1;
}

instruction "ps_sel." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fc:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 fc:5 10111 1";
    features = ["paired"];
    reads = ["fa", "fc", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    issue = 1;
    builtin = false;
}

instruction "ps_div" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 00000 10010 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 17;
    issue = 17;
}

instruction "ps_div." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 00000 10010 1";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 17;
    issue = 17;
    builtin = false;
}

instruction "ps_res" {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 00000 11000 0";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 4;
    issue = 2;
}

instruction "ps_res." {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 00000 11000 1";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 4;
    issue = 2;
    builtin = false;
}

instruction "ps_rsqrte" {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 00000 11010 0";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 4;
    issue = 2;
}

instruction "ps_rsqrte." {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 00000 11010 1";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 4;
    issue = 2;
    builtin = false;
}

instruction "ps_mr" {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 0001001000 0";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "ps_mr." {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 0001001000 1";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "ps_neg" {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 0000101000 0";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "ps_neg." {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 0000101000 1";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "ps_abs" {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 0100001000 0";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "ps_abs." {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 0100001000 1";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "ps_nabs" {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 0010001000 0";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "ps_nabs." {
    architecture = "powerpc";
    operands = ["fd:ps", "fb:ps"];
    encoding = "000100 fd:5 00000 fb:5 0010001000 1";
    features = ["paired"];
    reads = ["fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "ps_merge00" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 1000010000 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "ps_merge00." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 1000010000 1";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "ps_merge01" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 1000110000 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "ps_merge01." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 1000110000 1";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "ps_merge10" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 1001010000 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "ps_merge10." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 1001010000 1";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "ps_merge11" {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 1001110000 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd"];
    latency = 3;
}

instruction "ps_merge11." {
    architecture = "powerpc";
    operands = ["fd:ps", "fa:ps", "fb:ps"];
    encoding = "000100 fd:5 fa:5 fb:5 1001110000 1";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["fd", "cr1"];
    latency = 3;
    builtin = false;
}

instruction "ps_cmpu0" {
    architecture = "powerpc";
    operands = ["cr:crf", "fa:ps", "fb:ps"];
    encoding = "000100 cr:3 00 fa:5 fb:5 0000000000 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["cr", "fpscr"];
    latency = 3;
    builtin = false;
}

instruction "ps_cmpo0" {
    architecture = "powerpc";
    operands = ["cr:crf", "fa:ps", "fb:ps"];
    encoding = "000100 cr:3 00 fa:5 fb:5 0000100000 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["cr", "fpscr"];
    latency = 3;
    builtin = false;
}

instruction "ps_cmpu1" {
    architecture = "powerpc";
    operands = ["cr:crf", "fa:ps", "fb:ps"];
    encoding = "000100 cr:3 00 fa:5 fb:5 0001000000 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["cr", "fpscr"];
    latency = 3;
    builtin = false;
}

instruction "ps_cmpo1" {
    architecture = "powerpc";
    operands = ["cr:crf", "fa:ps", "fb:ps"];
    encoding = "000100 cr:3 00 fa:5 fb:5 0001100000 0";
    features = ["paired"];
    reads = ["fa", "fb"];
    writes = ["cr", "fpscr"];
    latency = 3;
    builtin = false;
}

# Quantized loads and stores. The graphics quantization register holds the memory type and the scale;
# with single 1 they transfer one element.

instruction "psq_l" {
    architecture = "powerpc";
    operands = ["fd:ps", "address:mem12", "single:0..1", "quantizer:0..7"];
    encoding = "111000 fd:5 address.base:5 single:1 quantizer:3 address.offset:12";
    features = ["paired"];
    reads = ["memory", "gqr"];
    writes = ["fd"];
    latency = 3;
    builtin = false;
}

instruction "psq_lu" {
    architecture = "powerpc";
    operands = ["fd:ps", "address:mem12_update", "single:0..1", "quantizer:0..7"];
    encoding = "111001 fd:5 address.base:5 single:1 quantizer:3 address.offset:12";
    features = ["paired"];
    reads = ["memory", "gqr"];
    writes = ["fd", "address.base"];
    latency = 3;
    builtin = false;
}

instruction "psq_st" {
    architecture = "powerpc";
    operands = ["fs:ps", "address:mem12", "single:0..1", "quantizer:0..7"];
    encoding = "111100 fs:5 address.base:5 single:1 quantizer:3 address.offset:12";
    features = ["paired"];
    reads = ["fs", "gqr"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "psq_stu" {
    architecture = "powerpc";
    operands = ["fs:ps", "address:mem12_update", "single:0..1", "quantizer:0..7"];
    encoding = "111101 fs:5 address.base:5 single:1 quantizer:3 address.offset:12";
    features = ["paired"];
    reads = ["fs", "gqr"];
    writes = ["memory", "address.base"];
    latency = 2;
    builtin = false;
}

instruction "psq_lx" {
    architecture = "powerpc";
    operands = ["fd:ps", "ra:base", "rb:gpr", "single:0..1", "quantizer:0..7"];
    encoding = "000100 fd:5 ra:5 rb:5 single:1 quantizer:3 000110 0";
    features = ["paired"];
    reads = ["ra", "rb", "memory", "gqr"];
    writes = ["fd"];
    latency = 3;
    builtin = false;
}

instruction "psq_stx" {
    architecture = "powerpc";
    operands = ["fs:ps", "ra:base", "rb:gpr", "single:0..1", "quantizer:0..7"];
    encoding = "000100 fs:5 ra:5 rb:5 single:1 quantizer:3 000111 0";
    features = ["paired"];
    reads = ["fs", "ra", "rb", "gqr"];
    writes = ["memory"];
    latency = 2;
    builtin = false;
}

instruction "psq_lux" {
    architecture = "powerpc";
    operands = ["fd:ps", "ra:gpr", "rb:gpr", "single:0..1", "quantizer:0..7"];
    encoding = "000100 fd:5 ra:5 rb:5 single:1 quantizer:3 100110 0";
    features = ["paired"];
    reads = ["ra", "rb", "memory", "gqr"];
    writes = ["fd", "ra"];
    latency = 3;
    builtin = false;
}

instruction "psq_stux" {
    architecture = "powerpc";
    operands = ["fs:ps", "ra:gpr", "rb:gpr", "single:0..1", "quantizer:0..7"];
    encoding = "000100 fs:5 ra:5 rb:5 single:1 quantizer:3 100111 0";
    features = ["paired"];
    reads = ["fs", "ra", "rb", "gqr"];
    writes = ["memory", "ra"];
    latency = 2;
    builtin = false;
}

# Branches. The assembler builds the conditional mnemonics, such as beq, bnelr, and bdnz, from bc, bclr, and
# bcctr.

instruction "b" {
    architecture = "powerpc";
    operands = ["target:branch26"];
    encoding = "010010 target[23:0] 0 0";
    control = "jump";
    builtin = false;
}

instruction "ba" {
    architecture = "powerpc";
    operands = ["target:absolute26"];
    encoding = "010010 target[23:0] 1 0";
    control = "jump";
    builtin = false;
}

instruction "bl" {
    architecture = "powerpc";
    operands = ["target:branch26"];
    encoding = "010010 target[23:0] 0 1";
    writes = ["lr"];
    control = "jump";
    builtin = false;
}

instruction "bla" {
    architecture = "powerpc";
    operands = ["target:absolute26"];
    encoding = "010010 target[23:0] 1 1";
    writes = ["lr"];
    control = "jump";
    builtin = false;
}

instruction "bc" {
    architecture = "powerpc";
    operands = ["option:0..31", "bit:crb", "target:branch16"];
    encoding = "010000 option:5 bit:5 target[13:0] 0 0";
    reads = ["cr", "ctr"];
    writes = ["ctr"];
    control = "branch";
    builtin = false;
}

instruction "bca" {
    architecture = "powerpc";
    operands = ["option:0..31", "bit:crb", "target:absolute16"];
    encoding = "010000 option:5 bit:5 target[13:0] 1 0";
    reads = ["cr", "ctr"];
    writes = ["ctr"];
    control = "branch";
    builtin = false;
}

instruction "bcl" {
    architecture = "powerpc";
    operands = ["option:0..31", "bit:crb", "target:branch16"];
    encoding = "010000 option:5 bit:5 target[13:0] 0 1";
    reads = ["cr", "ctr"];
    writes = ["ctr", "lr"];
    control = "branch";
    builtin = false;
}

instruction "bcla" {
    architecture = "powerpc";
    operands = ["option:0..31", "bit:crb", "target:absolute16"];
    encoding = "010000 option:5 bit:5 target[13:0] 1 1";
    reads = ["cr", "ctr"];
    writes = ["ctr", "lr"];
    control = "branch";
    builtin = false;
}

instruction "bclr" {
    architecture = "powerpc";
    operands = ["option:0..31", "bit:crb"];
    encoding = "010011 option:5 bit:5 00000 0000010000 0";
    reads = ["cr", "ctr", "lr"];
    writes = ["ctr"];
    control = "exit";
    builtin = false;
}

instruction "bclrl" {
    architecture = "powerpc";
    operands = ["option:0..31", "bit:crb"];
    encoding = "010011 option:5 bit:5 00000 0000010000 1";
    reads = ["cr", "ctr", "lr"];
    writes = ["ctr", "lr"];
    control = "exit";
    builtin = false;
}

instruction "bcctr" {
    architecture = "powerpc";
    operands = ["option:0..31", "bit:crb"];
    encoding = "010011 option:5 bit:5 00000 1000010000 0";
    reads = ["cr", "ctr"];
    writes = ["ctr"];
    control = "exit";
    builtin = false;
}

instruction "bcctrl" {
    architecture = "powerpc";
    operands = ["option:0..31", "bit:crb"];
    encoding = "010011 option:5 bit:5 00000 1000010000 1";
    reads = ["cr", "ctr"];
    writes = ["ctr", "lr"];
    control = "exit";
    builtin = false;
}

instruction "blr" {
    architecture = "powerpc";
    encoding = "010011 10100 00000 00000 0000010000 0";
    reads = ["lr"];
    control = "exit";
}

instruction "blrl" {
    architecture = "powerpc";
    encoding = "010011 10100 00000 00000 0000010000 1";
    reads = ["lr"];
    writes = ["lr"];
    control = "exit";
}

instruction "bctr" {
    architecture = "powerpc";
    encoding = "010011 10100 00000 00000 1000010000 0";
    reads = ["ctr"];
    control = "exit";
}

instruction "bctrl" {
    architecture = "powerpc";
    encoding = "010011 10100 00000 00000 1000010000 1";
    reads = ["ctr"];
    writes = ["lr"];
    control = "exit";
}

# Condition register logic.

instruction "crand" {
    architecture = "powerpc";
    operands = ["bd:crb", "ba:crb", "bb:crb"];
    encoding = "010011 bd:5 ba:5 bb:5 0100000001 0";
    reads = ["cr"];
    writes = ["cr"];
    builtin = false;
}

instruction "crandc" {
    architecture = "powerpc";
    operands = ["bd:crb", "ba:crb", "bb:crb"];
    encoding = "010011 bd:5 ba:5 bb:5 0010000001 0";
    reads = ["cr"];
    writes = ["cr"];
    builtin = false;
}

instruction "creqv" {
    architecture = "powerpc";
    operands = ["bd:crb", "ba:crb", "bb:crb"];
    encoding = "010011 bd:5 ba:5 bb:5 0100100001 0";
    reads = ["cr"];
    writes = ["cr"];
    builtin = false;
}

instruction "crnand" {
    architecture = "powerpc";
    operands = ["bd:crb", "ba:crb", "bb:crb"];
    encoding = "010011 bd:5 ba:5 bb:5 0011100001 0";
    reads = ["cr"];
    writes = ["cr"];
    builtin = false;
}

instruction "crnor" {
    architecture = "powerpc";
    operands = ["bd:crb", "ba:crb", "bb:crb"];
    encoding = "010011 bd:5 ba:5 bb:5 0000100001 0";
    reads = ["cr"];
    writes = ["cr"];
    builtin = false;
}

instruction "cror" {
    architecture = "powerpc";
    operands = ["bd:crb", "ba:crb", "bb:crb"];
    encoding = "010011 bd:5 ba:5 bb:5 0111000001 0";
    reads = ["cr"];
    writes = ["cr"];
    builtin = false;
}

instruction "crorc" {
    architecture = "powerpc";
    operands = ["bd:crb", "ba:crb", "bb:crb"];
    encoding = "010011 bd:5 ba:5 bb:5 0110100001 0";
    reads = ["cr"];
    writes = ["cr"];
    builtin = false;
}

instruction "crxor" {
    architecture = "powerpc";
    operands = ["bd:crb", "ba:crb", "bb:crb"];
    encoding = "010011 bd:5 ba:5 bb:5 0011000001 0";
    reads = ["cr"];
    writes = ["cr"];
    builtin = false;
}

instruction "crset" {
    architecture = "powerpc";
    operands = ["bd:crb"];
    encoding = "010011 bd:5 bd:5 bd:5 0100100001 0";
    writes = ["cr"];
    builtin = false;
}

instruction "crclr" {
    architecture = "powerpc";
    operands = ["bd:crb"];
    encoding = "010011 bd:5 bd:5 bd:5 0011000001 0";
    writes = ["cr"];
    builtin = false;
}

instruction "crmove" {
    architecture = "powerpc";
    operands = ["bd:crb", "ba:crb"];
    encoding = "010011 bd:5 ba:5 ba:5 0111000001 0";
    reads = ["cr"];
    writes = ["cr"];
    builtin = false;
}

instruction "crnot" {
    architecture = "powerpc";
    operands = ["bd:crb", "ba:crb"];
    encoding = "010011 bd:5 ba:5 ba:5 0000100001 0";
    reads = ["cr"];
    writes = ["cr"];
    builtin = false;
}

instruction "mcrf" {
    architecture = "powerpc";
    operands = ["cd:crf", "cs:crf"];
    encoding = "010011 cd:3 00 cs:3 00 00000 0000000000 0";
    reads = ["cs"];
    writes = ["cd"];
    builtin = false;
}

instruction "mcrxr" {
    architecture = "powerpc";
    operands = ["cr:crf"];
    encoding = "011111 cr:3 00 00000 00000 1000000000 0";
    reads = ["xer", "ca"];
    writes = ["cr", "xer", "ca"];
    builtin = false;
}

instruction "mfcr" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 00000 00000 0000010011 0";
    reads = ["cr"];
    writes = ["rd"];
    builtin = false;
}

instruction "mtcrf" {
    architecture = "powerpc";
    operands = ["fields:uimm8", "rs:gpr"];
    encoding = "011111 rs:5 0 fields:8 0 0010010000 0";
    reads = ["rs"];
    writes = ["cr"];
    builtin = false;
}

instruction "mtcr" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 0 11111111 0 0010010000 0";
    reads = ["rs"];
    writes = ["cr"];
    builtin = false;
}

# Traps and system calls.

instruction "tw" {
    architecture = "powerpc";
    operands = ["condition:0..31", "ra:gpr", "rb:gpr"];
    encoding = "011111 condition:5 ra:5 rb:5 0000000100 0";
    reads = ["ra", "rb"];
    volatile = true;
    latency = 2;
    issue = 2;
}

instruction "twi" {
    architecture = "powerpc";
    operands = ["condition:0..31", "ra:gpr", "value:simm16"];
    encoding = "000011 condition:5 ra:5 value:16";
    reads = ["ra"];
    volatile = true;
    latency = 2;
    issue = 2;
}

instruction "trap" {
    architecture = "powerpc";
    encoding = "011111 11111 00000 00000 0000000100 0";
    control = "trap";
}

instruction "sc" {
    architecture = "powerpc";
    encoding = "010001 000000000000000000000000 1 0";
    reads = ["memory"];
    writes = ["memory", "cr0", "reservation"];
    volatile = true;
    latency = 2;
    builtin = false;
}

instruction "rfi" {
    architecture = "powerpc";
    encoding = "010011 00000 00000 00000 0000110010 0";
    control = "exit";
    privileged = true;
    latency = 2;
}

# Synchronization and caches.

instruction "sync" {
    architecture = "powerpc";
    encoding = "011111 00000 00000 00000 1001010110 0";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
    latency = 3;
}

instruction "eieio" {
    architecture = "powerpc";
    encoding = "011111 00000 00000 00000 1101010110 0";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
    latency = 1;
}

instruction "isync" {
    architecture = "powerpc";
    encoding = "010011 00000 00000 00000 0010010110 0";
    reads = ["memory"];
    writes = ["memory"];
    volatile = true;
    latency = 2;
}

instruction "dcbst" {
    architecture = "powerpc";
    operands = ["ra:base", "rb:gpr"];
    encoding = "011111 00000 ra:5 rb:5 0000110110 0";
    reads = ["ra", "rb", "memory"];
    writes = ["memory"];
    volatile = true;
    latency = 3;
    issue = 5;
}

instruction "dcbf" {
    architecture = "powerpc";
    operands = ["ra:base", "rb:gpr"];
    encoding = "011111 00000 ra:5 rb:5 0001010110 0";
    reads = ["ra", "rb", "memory"];
    writes = ["memory"];
    volatile = true;
    latency = 3;
    issue = 5;
}

instruction "dcbt" {
    architecture = "powerpc";
    operands = ["ra:base", "rb:gpr"];
    encoding = "011111 00000 ra:5 rb:5 0100010110 0";
    reads = ["ra", "rb", "memory"];
    writes = ["memory"];
    volatile = true;
    latency = 2;
    issue = 1;
}

instruction "dcbtst" {
    architecture = "powerpc";
    operands = ["ra:base", "rb:gpr"];
    encoding = "011111 00000 ra:5 rb:5 0011110110 0";
    reads = ["ra", "rb", "memory"];
    writes = ["memory"];
    volatile = true;
    latency = 2;
    issue = 1;
}

instruction "dcbi" {
    architecture = "powerpc";
    operands = ["ra:base", "rb:gpr"];
    encoding = "011111 00000 ra:5 rb:5 0111010110 0";
    reads = ["ra", "rb", "memory"];
    writes = ["memory"];
    privileged = true;
    volatile = true;
    latency = 3;
    issue = 3;
}

instruction "dcbz" {
    architecture = "powerpc";
    operands = ["ra:base", "rb:gpr"];
    encoding = "011111 00000 ra:5 rb:5 1111110110 0";
    reads = ["ra", "rb", "memory"];
    writes = ["memory"];
    volatile = true;
    latency = 3;
    issue = 6;
}

instruction "icbi" {
    architecture = "powerpc";
    operands = ["ra:base", "rb:gpr"];
    encoding = "011111 00000 ra:5 rb:5 1111010110 0";
    reads = ["ra", "rb", "memory"];
    writes = ["memory"];
    volatile = true;
    latency = 3;
    issue = 4;
}

instruction "dcbz_l" {
    architecture = "powerpc";
    operands = ["ra:base", "rb:gpr"];
    encoding = "000100 00000 ra:5 rb:5 1111110110 0";
    features = ["paired"];
    reads = ["ra", "rb"];
    writes = ["memory"];
    volatile = true;
    latency = 3;
    issue = 6;
}

instruction "eciwx" {
    architecture = "powerpc";
    operands = ["rd:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rd:5 ra:5 rb:5 0100110110 0";
    reads = ["ra", "rb", "memory"];
    writes = ["rd"];
    volatile = true;
    latency = 2;
}

instruction "ecowx" {
    architecture = "powerpc";
    operands = ["rs:gpr", "ra:base", "rb:gpr"];
    encoding = "011111 rs:5 ra:5 rb:5 0110110110 0";
    reads = ["rs", "ra", "rb"];
    writes = ["memory"];
    volatile = true;
    latency = 2;
}

instruction "tlbie" {
    architecture = "powerpc";
    operands = ["rb:gpr"];
    encoding = "011111 00000 00000 rb:5 0100110010 0";
    reads = ["rb"];
    writes = ["memory"];
    privileged = true;
    volatile = true;
    latency = 3;
    issue = 4;
}

instruction "tlbsync" {
    architecture = "powerpc";
    encoding = "011111 00000 00000 00000 1000110110 0";
    reads = ["memory"];
    writes = ["memory"];
    privileged = true;
    volatile = true;
}

# Special registers. The field holds the number's low five bits first.

instruction "mfspr" {
    architecture = "powerpc";
    operands = ["rd:gpr", "number:uimm10"];
    encoding = "011111 rd:5 number[4:0] number[9:5] 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    volatile = true;
}

instruction "mtspr" {
    architecture = "powerpc";
    operands = ["number:uimm10", "rs:gpr"];
    encoding = "011111 rs:5 number[4:0] number[9:5] 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    volatile = true;
    latency = 2;
}

instruction "mftb" {
    architecture = "powerpc";
    operands = ["rd:gpr", "number:uimm10=268"];
    encoding = "011111 rd:5 number[4:0] number[9:5] 0101110011 0";
    reads = ["timebase"];
    writes = ["rd"];
    volatile = true;
}

instruction "mftbl" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 01100 01000 0101110011 0";
    reads = ["timebase"];
    writes = ["rd"];
    volatile = true;
}

instruction "mftbu" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 01101 01000 0101110011 0";
    reads = ["timebase"];
    writes = ["rd"];
    volatile = true;
}

instruction "mfxer" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 00001 00000 0101010011 0";
    reads = ["xer", "ca"];
    writes = ["rd"];
}

instruction "mtxer" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 00001 00000 0111010011 0";
    reads = ["rs"];
    writes = ["xer", "ca"];
    latency = 2;
}

instruction "mflr" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 01000 00000 0101010011 0";
    reads = ["lr"];
    writes = ["rd"];
}

instruction "mtlr" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 01000 00000 0111010011 0";
    reads = ["rs"];
    writes = ["lr"];
    latency = 2;
}

instruction "mfctr" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 01001 00000 0101010011 0";
    reads = ["ctr"];
    writes = ["rd"];
}

instruction "mtctr" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 01001 00000 0111010011 0";
    reads = ["rs"];
    writes = ["ctr"];
    latency = 2;
}

instruction "mfdsisr" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 10010 00000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtdsisr" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 10010 00000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfdar" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 10011 00000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtdar" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 10011 00000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfdec" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 10110 00000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtdec" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 10110 00000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfsdr1" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 11001 00000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtsdr1" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 11001 00000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfsrr0" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 11010 00000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtsrr0" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 11010 00000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfsrr1" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 11011 00000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtsrr1" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 11011 00000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfear" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 11010 01000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtear" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 11010 01000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfsprg0" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 10000 01000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtsprg0" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 10000 01000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfsprg1" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 10001 01000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtsprg1" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 10001 01000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfsprg2" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 10010 01000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtsprg2" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 10010 01000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfsprg3" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 10011 01000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtsprg3" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 10011 01000 0111010011 0";
    reads = ["rs"];
    writes = ["spr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mttbl" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 11100 01000 0111010011 0";
    reads = ["rs"];
    writes = ["timebase"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mttbu" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 11101 01000 0111010011 0";
    reads = ["rs"];
    writes = ["timebase"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfpvr" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 11111 01000 0101010011 0";
    reads = ["spr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mfgqr" {
    architecture = "powerpc";
    operands = ["rd:gpr", "index:0..7"];
    encoding = "011111 rd:5 10 index:3 11100 0101010011 0";
    features = ["paired"];
    reads = ["gqr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
    latency = 1;
}

instruction "mtgqr" {
    architecture = "powerpc";
    operands = ["index:0..7", "rs:gpr"];
    encoding = "011111 rs:5 10 index:3 11100 0111010011 0";
    features = ["paired"];
    reads = ["rs"];
    writes = ["gqr"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfmsr" {
    architecture = "powerpc";
    operands = ["rd:gpr"];
    encoding = "011111 rd:5 00000 00000 0001010011 0";
    reads = ["msr"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
}

instruction "mtmsr" {
    architecture = "powerpc";
    operands = ["rs:gpr"];
    encoding = "011111 rs:5 00000 00000 0010010010 0";
    reads = ["rs"];
    writes = ["msr"];
    privileged = true;
    volatile = true;
}

instruction "mfsr" {
    architecture = "powerpc";
    operands = ["rd:gpr", "segment:0..15"];
    encoding = "011111 rd:5 0 segment:4 00000 1001010011 0";
    reads = ["segments"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
    latency = 3;
}

instruction "mtsr" {
    architecture = "powerpc";
    operands = ["segment:0..15", "rs:gpr"];
    encoding = "011111 rs:5 0 segment:4 00000 0011010010 0";
    reads = ["rs"];
    writes = ["segments"];
    privileged = true;
    volatile = true;
    latency = 2;
}

instruction "mfsrin" {
    architecture = "powerpc";
    operands = ["rd:gpr", "rb:gpr"];
    encoding = "011111 rd:5 00000 rb:5 1010010011 0";
    reads = ["rb", "segments"];
    writes = ["rd"];
    privileged = true;
    volatile = true;
    latency = 3;
}

instruction "mtsrin" {
    architecture = "powerpc";
    operands = ["rs:gpr", "rb:gpr"];
    encoding = "011111 rs:5 00000 rb:5 0011110010 0";
    reads = ["rs", "rb"];
    writes = ["segments"];
    privileged = true;
    volatile = true;
    latency = 2;
}
