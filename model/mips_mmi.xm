# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# EE Core Instruction Set Manual, multimedia instructions and 7.2.
# EE Core User’s Manual, logical routing (1-2) and timing (2.12).

# MMI0

instruction "paddw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psubw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00001 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pcgtw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00010 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pmaxw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00011 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "paddh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 00100 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psubh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 00101 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pcgth" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 00110 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pmaxh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 00111 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "paddb" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128b", "rs:gpr128b", "rt:gpr128b"];
    encoding = "011100 rs:5 rt:5 rd:5 01000 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psubb" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128b", "rs:gpr128b", "rt:gpr128b"];
    encoding = "011100 rs:5 rt:5 rd:5 01001 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pcgtb" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128b", "rs:gpr128b", "rt:gpr128b"];
    encoding = "011100 rs:5 rt:5 rd:5 01010 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "paddsw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 10000 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psubsw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 10001 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pextlw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 10010 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "ppacw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128d", "rt:gpr128d"];
    encoding = "011100 rs:5 rt:5 rd:5 10011 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "paddsh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 10100 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psubsh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 10101 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pextlh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 10110 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "ppach" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 10111 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "paddsb" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128b", "rs:gpr128b", "rt:gpr128b"];
    encoding = "011100 rs:5 rt:5 rd:5 11000 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psubsb" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128b", "rs:gpr128b", "rt:gpr128b"];
    encoding = "011100 rs:5 rt:5 rd:5 11001 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pextlb" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128b", "rt:gpr128b"];
    encoding = "011100 rs:5 rt:5 rd:5 11010 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "ppacb" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128b", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 11011 001000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pext5" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rt:gpr128w"];
    encoding = "011100 00000 rt:5 rd:5 11110 001000";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "ppac5" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rt:gpr128w"];
    encoding = "011100 00000 rt:5 rd:5 11111 001000";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

# MMI1

instruction "pabsw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rt:gpr128w"];
    encoding = "011100 00000 rt:5 rd:5 00001 101000";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pceqw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00010 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pminw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00011 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "padsbh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 00100 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pabsh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rt:gpr128h"];
    encoding = "011100 00000 rt:5 rd:5 00101 101000";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pceqh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 00110 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pminh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 00111 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pceqb" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128b", "rs:gpr128b", "rt:gpr128b"];
    encoding = "011100 rs:5 rt:5 rd:5 01010 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "padduw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 10000 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psubuw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 10001 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pextuw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 10010 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "padduh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 10100 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psubuh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 10101 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pextuh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 10110 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "paddub" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128b", "rs:gpr128b", "rt:gpr128b"];
    encoding = "011100 rs:5 rt:5 rd:5 11000 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psubub" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128b", "rs:gpr128b", "rt:gpr128b"];
    encoding = "011100 rs:5 rt:5 rd:5 11001 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pextub" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128b", "rt:gpr128b"];
    encoding = "011100 rs:5 rt:5 rd:5 11010 101000";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "qfsrv" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128", "rs:gpr128", "rt:gpr128"];
    encoding = "011100 rs:5 rt:5 rd:5 11011 101000";
    reads = ["rs", "rt", "sa"];
    writes = ["rd"];
    hazards = ["pipe0"];
    hazard_writes = ["sa-read@5"];
    volatile = true;
}

# MMI2

instruction "pmaddw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 001001";
    reads = ["rs", "rt", "hi", "lo", "hi1", "lo1"];
    writes = ["rd", "hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 4;
    issue = 2;
}

instruction "psllvw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rt:gpr128w", "rs:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00010 001001";
    reads = ["rt", "rs"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psrlvw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rt:gpr128w", "rs:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00011 001001";
    reads = ["rt", "rs"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pmsubw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00100 001001";
    reads = ["rs", "rt", "hi", "lo", "hi1", "lo1"];
    writes = ["rd", "hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 4;
    issue = 2;
}

instruction "pmfhi" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128"];
    encoding = "011100 00000 00000 rd:5 01000 001001";
    reads = ["hi", "hi1"];
    writes = ["rd"];
    hazards = ["pipe0"];
    volatile = true;
}

instruction "pmflo" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128"];
    encoding = "011100 00000 00000 rd:5 01001 001001";
    reads = ["lo", "lo1"];
    writes = ["rd"];
    hazards = ["pipe0"];
    volatile = true;
}

instruction "pinth" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 01010 001001";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pmultw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 01100 001001";
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 4;
    issue = 2;
}

instruction "pdivw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 00000 01101 001001";
    reads = ["rs", "rt"];
    writes = ["hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 37;
    issue = 37;
}

instruction "pcpyld" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rs:gpr128d", "rt:gpr128d"];
    encoding = "011100 rs:5 rt:5 rd:5 01110 001001";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pmaddh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 10000 001001";
    reads = ["rs", "rt", "hi", "lo", "hi1", "lo1"];
    writes = ["rd", "hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 4;
    issue = 2;
}

instruction "phmadh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 10001 001001";
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 4;
    issue = 2;
}

instruction "pand" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128", "rs:gpr128", "rt:gpr128"];
    encoding = "011100 rs:5 rt:5 rd:5 10010 001001";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pxor" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128", "rs:gpr128", "rt:gpr128"];
    encoding = "011100 rs:5 rt:5 rd:5 10011 001001";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pmsubh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 10100 001001";
    reads = ["rs", "rt", "hi", "lo", "hi1", "lo1"];
    writes = ["rd", "hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 4;
    issue = 2;
}

instruction "phmsbh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 10101 001001";
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 4;
    issue = 2;
}

instruction "pexeh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rt:gpr128h"];
    encoding = "011100 00000 rt:5 rd:5 11010 001001";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "prevh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rt:gpr128h"];
    encoding = "011100 00000 rt:5 rd:5 11011 001001";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pmulth" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 11100 001001";
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 4;
    issue = 2;
}

instruction "pdivbw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rs:gpr128w", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 00000 11101 001001";
    reads = ["rs", "rt"];
    writes = ["hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 37;
    issue = 37;
}

instruction "pexew" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rt:gpr128w"];
    encoding = "011100 00000 rt:5 rd:5 11110 001001";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "prot3w" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rt:gpr128w"];
    encoding = "011100 00000 rt:5 rd:5 11111 001001";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

# MMI3

instruction "pmadduw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00000 101001";
    reads = ["rs", "rt", "hi", "lo", "hi1", "lo1"];
    writes = ["rd", "hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 4;
    issue = 2;
}

instruction "psravw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rt:gpr128w", "rs:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 00011 101001";
    reads = ["rt", "rs"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pmthi" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rs:gpr128"];
    encoding = "011100 rs:5 00000 00000 01000 101001";
    reads = ["rs"];
    writes = ["hi", "hi1"];
    hazards = ["pipe0"];
    volatile = true;
}

instruction "pmtlo" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rs:gpr128"];
    encoding = "011100 rs:5 00000 00000 01001 101001";
    reads = ["rs"];
    writes = ["lo", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
}

instruction "pinteh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rs:gpr128h", "rt:gpr128h"];
    encoding = "011100 rs:5 rt:5 rd:5 01010 101001";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pmultuw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 rd:5 01100 101001";
    reads = ["rs", "rt"];
    writes = ["rd", "hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 4;
    issue = 2;
}

instruction "pdivuw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rs:gpr128w", "rt:gpr128w"];
    encoding = "011100 rs:5 rt:5 00000 01101 101001";
    reads = ["rs", "rt"];
    writes = ["hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
    latency = 37;
    issue = 37;
}

instruction "pcpyud" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128d", "rs:gpr128d", "rt:gpr128d"];
    encoding = "011100 rs:5 rt:5 rd:5 01110 101001";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "por" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128", "rs:gpr128", "rt:gpr128"];
    encoding = "011100 rs:5 rt:5 rd:5 10010 101001";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pnor" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128", "rs:gpr128", "rt:gpr128"];
    encoding = "011100 rs:5 rt:5 rd:5 10011 101001";
    reads = ["rs", "rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pexch" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rt:gpr128h"];
    encoding = "011100 00000 rt:5 rd:5 11010 101001";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pcpyh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rt:gpr128h"];
    encoding = "011100 00000 rt:5 rd:5 11011 101001";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "pexcw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rt:gpr128w"];
    encoding = "011100 00000 rt:5 rd:5 11110 101001";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

# Accumulator transfers and immediate shifts

instruction "pmfhl.lw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w"];
    encoding = "011100 00000 00000 rd:5 00000 110000";
    reads = ["hi", "lo", "hi1", "lo1"];
    writes = ["rd"];
    hazards = ["pipe0"];
    volatile = true;
}

instruction "pmfhl.uw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w"];
    encoding = "011100 00000 00000 rd:5 00001 110000";
    reads = ["hi", "lo", "hi1", "lo1"];
    writes = ["rd"];
    hazards = ["pipe0"];
    volatile = true;
}

instruction "pmfhl.slw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w"];
    encoding = "011100 00000 00000 rd:5 00010 110000";
    reads = ["hi", "lo", "hi1", "lo1"];
    writes = ["rd"];
    hazards = ["pipe0"];
    volatile = true;
}

instruction "pmfhl.lh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h"];
    encoding = "011100 00000 00000 rd:5 00011 110000";
    reads = ["hi", "lo", "hi1", "lo1"];
    writes = ["rd"];
    hazards = ["pipe0"];
    volatile = true;
}

instruction "pmfhl.sh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h"];
    encoding = "011100 00000 00000 rd:5 00100 110000";
    reads = ["hi", "lo", "hi1", "lo1"];
    writes = ["rd"];
    hazards = ["pipe0"];
    volatile = true;
}

instruction "pmthl.lw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rs:gpr128w"];
    encoding = "011100 rs:5 00000 00000 00000 110001";
    reads = ["rs", "hi", "lo", "hi1", "lo1"];
    writes = ["hi", "lo", "hi1", "lo1"];
    hazards = ["pipe0"];
    volatile = true;
}

instruction "psllh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rt:gpr128h", "count:uimm5"];
    encoding = "011100 00000 rt:5 rd:5 count:5 110100";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psllw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rt:gpr128w", "count:uimm5"];
    encoding = "011100 00000 rt:5 rd:5 count:5 111100";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psrlh" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rt:gpr128h", "count:uimm5"];
    encoding = "011100 00000 rt:5 rd:5 count:5 110110";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psrlw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rt:gpr128w", "count:uimm5"];
    encoding = "011100 00000 rt:5 rd:5 count:5 111110";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psrah" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128h", "rt:gpr128h", "count:uimm5"];
    encoding = "011100 00000 rt:5 rd:5 count:5 110111";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

instruction "psraw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr128w", "rt:gpr128w", "count:uimm5"];
    encoding = "011100 00000 rt:5 rd:5 count:5 111111";
    reads = ["rt"];
    writes = ["rd"];
    hazards = ["pipe0"];
}

# Shift amount. A read prevents a new count for three instructions.
# Restoring a saved count also waits for previous writes.

instruction "mfsa" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr64"];
    encoding = "000000 00000 00000 rd:5 00000 101000";
    reads = ["sa"];
    writes = ["rd"];
    hazards = ["pipe0"];
    hazard_writes = ["sa-read@5"];
    volatile = true;
}

instruction "mtsa" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rs:gpr64"];
    encoding = "000000 rs:5 00000 00000 00000 101001";
    reads = ["rs"];
    writes = ["sa"];
    hazards = ["pipe0"];
    hazard_uses = ["sa-read@1", "sa-write@1"];
    hazard_writes = ["sa-write@5"];
    volatile = true;
}

instruction "mtsab" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rs:gpr32", "imm:simm16"];
    encoding = "000001 rs:5 11000 imm:16";
    reads = ["rs"];
    writes = ["sa"];
    hazards = ["pipe0"];
    hazard_uses = ["sa-read@1"];
    hazard_writes = ["sa-write@5"];
    volatile = true;
}

instruction "mtsah" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rs:gpr32", "imm:simm16"];
    encoding = "000001 rs:5 11001 imm:16";
    reads = ["rs"];
    writes = ["sa"];
    hazards = ["pipe0"];
    hazard_uses = ["sa-read@1"];
    hazard_writes = ["sa-write@5"];
    volatile = true;
}

# Leading sign bits and memory transfers

instruction "plzcw" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rd:gpr64", "rs:gpr64"];
    encoding = "011100 rs:5 00000 rd:5 00000 000100";
    reads = ["rs"];
    writes = ["rd"];
    hazards = ["pipe1"];
}

instruction "lq" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rt:gpr128", "address:mem128"];
    encoding = "011110 address.base:5 rt:5 address.offset:16";
    reads = ["memory"];
    writes = ["rt"];
    hazards = ["pipe1", "load"];
}

instruction "sq" {
    architecture = "mips";
    features = ["mmi"];
    operands = ["rt:gpr128", "address:mem128"];
    encoding = "011111 address.base:5 rt:5 address.offset:16";
    reads = ["rt"];
    writes = ["memory"];
    hazards = ["pipe1"];
}
