# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# VU User's Manual, chapters 5 and 6 and table 7.4. The mask has X
# in bit 3. A masked write merges with the old VF or ACC. Each bank
# is one resource for raw operations, including dynamic control access.

# EE transfers and branches

instruction "bc2f/vu0" {
    architecture = "mips";
    mnemonic = "bc2f";
    features = ["vu0"];
    operands = ["target:branch"];
    encoding = "010010 01000 000 00 target:16";
    reads = ["vu-condition"];
    control = "branch";
    condition = "fcc-false";
    delay_slot = true;
}

instruction "bc2t/vu0" {
    architecture = "mips";
    mnemonic = "bc2t";
    features = ["vu0"];
    operands = ["target:branch"];
    encoding = "010010 01000 000 01 target:16";
    reads = ["vu-condition"];
    control = "branch";
    condition = "fcc-true";
    delay_slot = true;
}

instruction "bc2fl/vu0" {
    architecture = "mips";
    mnemonic = "bc2fl";
    features = ["vu0"];
    operands = ["target:branch"];
    encoding = "010010 01000 000 10 target:16";
    reads = ["vu-condition"];
    control = "branch";
    condition = "fcc-false";
    delay_slot = true;
    likely = true;
}

instruction "bc2tl/vu0" {
    architecture = "mips";
    mnemonic = "bc2tl";
    features = ["vu0"];
    operands = ["target:branch"];
    encoding = "010010 01000 000 11 target:16";
    reads = ["vu-condition"];
    control = "branch";
    condition = "fcc-true";
    delay_slot = true;
    likely = true;
}

instruction "qmfc2" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["rt:gpr128", "fs:vf"];
    encoding = "010010 00001 rt:5 fs:5 0000000000 0";
    reads = ["vu-vf"];
    writes = ["rt"];
    volatile = true;
}

instruction "qmfc2.ni" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["rt:gpr128", "fs:vf"];
    encoding = "010010 00001 rt:5 fs:5 0000000000 0";
    reads = ["vu-vf"];
    writes = ["rt"];
    volatile = true;
}

instruction "qmfc2.i" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["rt:gpr128", "fs:vf"];
    encoding = "010010 00001 rt:5 fs:5 0000000000 1";
    reads = ["vu-vf", "vu-running"];
    writes = ["rt"];
    volatile = true;
}

instruction "qmtc2" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["rt:gpr128", "fs:vf"];
    encoding = "010010 00101 rt:5 fs:5 0000000000 0";
    reads = ["rt"];
    writes = ["vu-vf"];
    volatile = true;
}

instruction "qmtc2.ni" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["rt:gpr128", "fs:vf"];
    encoding = "010010 00101 rt:5 fs:5 0000000000 0";
    reads = ["rt"];
    writes = ["vu-vf"];
    volatile = true;
}

instruction "qmtc2.i" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["rt:gpr128", "fs:vf"];
    encoding = "010010 00101 rt:5 fs:5 0000000000 1";
    reads = ["rt", "vu-running"];
    writes = ["vu-vf"];
    volatile = true;
}

instruction "cfc2/vu0" {
    architecture = "mips";
    mnemonic = "cfc2";
    features = ["vu0"];
    operands = ["rt:gpr32", "fs:vic"];
    encoding = "010010 00010 rt:5 fs:5 0000000000 0";
    reads = ["vu-vi", "vu-status", "vu-mac", "vu-clip", "vu-r", "vu-i", "vu-q", "vu-condition"];
    writes = ["rt"];
    volatile = true;
}

instruction "cfc2.ni" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["rt:gpr32", "fs:vic"];
    encoding = "010010 00010 rt:5 fs:5 0000000000 0";
    reads = ["vu-vi", "vu-status", "vu-mac", "vu-clip", "vu-r", "vu-i", "vu-q", "vu-condition"];
    writes = ["rt"];
    volatile = true;
}

instruction "cfc2.i" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["rt:gpr32", "fs:vic"];
    encoding = "010010 00010 rt:5 fs:5 0000000000 1";
    reads = ["vu-vi", "vu-status", "vu-mac", "vu-clip", "vu-r", "vu-i", "vu-q", "vu-condition", "vu-running"];
    writes = ["rt"];
    volatile = true;
}

instruction "ctc2/vu0" {
    architecture = "mips";
    mnemonic = "ctc2";
    features = ["vu0"];
    operands = ["rt:gpr32", "fs:vic"];
    encoding = "010010 00110 rt:5 fs:5 0000000000 0";
    reads = ["rt"];
    writes = ["vu-vi", "vu-status", "vu-mac", "vu-clip", "vu-r", "vu-i", "vu-q", "vu-condition"];
    volatile = true;
}

instruction "ctc2.ni" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["rt:gpr32", "fs:vic"];
    encoding = "010010 00110 rt:5 fs:5 0000000000 0";
    reads = ["rt"];
    writes = ["vu-vi", "vu-status", "vu-mac", "vu-clip", "vu-r", "vu-i", "vu-q", "vu-condition"];
    volatile = true;
}

instruction "ctc2.i" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["rt:gpr32", "fs:vic"];
    encoding = "010010 00110 rt:5 fs:5 0000000000 1";
    reads = ["rt", "vu-running"];
    writes = ["vu-vi", "vu-status", "vu-mac", "vu-clip", "vu-r", "vu-i", "vu-q", "vu-condition"];
    volatile = true;
}

instruction "lqc2" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["ft:vf", "address:mem128"];
    encoding = "110110 address.base:5 ft:5 address.offset:16";
    reads = ["memory"];
    writes = ["vu-vf"];
    volatile = true;
}

instruction "sqc2" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["ft:vf", "address:mem128"];
    encoding = "111110 address.base:5 ft:5 address.offset:16";
    reads = ["vu-vf"];
    writes = ["memory"];
    volatile = true;
}

# Arithmetic and broadcasts

instruction "vadd" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 101000";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddx" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 000000";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddy" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 000001";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 000010";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 000011";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddi" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 100010";
    reads = ["vu-vf", "vu-i", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddq" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 100000";
    reads = ["vu-vf", "vu-q", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vadda" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 01010 111100";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddax" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00000 111100";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vadday" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00000 111101";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddaz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00000 111110";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddaw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00000 111111";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddai" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 01000 111110";
    reads = ["vu-vf", "vu-acc", "vu-i", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vaddaq" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 01000 111100";
    reads = ["vu-vf", "vu-acc", "vu-q", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsub" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 101100";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubx" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 000100";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsuby" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 000101";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 000110";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 000111";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubi" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 100110";
    reads = ["vu-vf", "vu-i", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubq" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 100100";
    reads = ["vu-vf", "vu-q", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsuba" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 01011 111100";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubax" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00001 111100";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubay" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00001 111101";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubaz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00001 111110";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubaw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00001 111111";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubai" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 01001 111110";
    reads = ["vu-vf", "vu-acc", "vu-i", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vsubaq" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 01001 111100";
    reads = ["vu-vf", "vu-acc", "vu-q", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmul" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 101010";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmulx" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 011000";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmuly" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 011001";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmulz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 011010";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmulw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 011011";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmuli" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 011110";
    reads = ["vu-vf", "vu-i", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmulq" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 011100";
    reads = ["vu-vf", "vu-q", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmula" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 01010 111110";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmulax" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00110 111100";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmulay" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00110 111101";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmulaz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00110 111110";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmulaw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00110 111111";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmulai" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 00111 111110";
    reads = ["vu-vf", "vu-acc", "vu-i", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmulaq" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 00111 111100";
    reads = ["vu-vf", "vu-acc", "vu-q", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmadd" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 101001";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddx" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 001000";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddy" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 001001";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 001010";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 001011";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddi" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 100011";
    reads = ["vu-vf", "vu-acc", "vu-i", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddq" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 100001";
    reads = ["vu-vf", "vu-acc", "vu-q", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmadda" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 01010 111101";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddax" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00010 111100";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmadday" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00010 111101";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddaz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00010 111110";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddaw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00010 111111";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddai" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 01000 111111";
    reads = ["vu-vf", "vu-acc", "vu-i", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmaddaq" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 01000 111101";
    reads = ["vu-vf", "vu-acc", "vu-q", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsub" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 101101";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubx" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 001100";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsuby" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 001101";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 001110";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 001111";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubi" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 100111";
    reads = ["vu-vf", "vu-acc", "vu-i", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubq" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 100101";
    reads = ["vu-vf", "vu-acc", "vu-q", "vu-status"];
    writes = ["vu-vf", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsuba" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 01011 111101";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubax" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00011 111100";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubay" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00011 111101";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubaz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00011 111110";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubaw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00011 111111";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubai" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 01001 111111";
    reads = ["vu-vf", "vu-acc", "vu-i", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmsubaq" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 01001 111101";
    reads = ["vu-vf", "vu-acc", "vu-q", "vu-status"];
    writes = ["vu-acc", "vu-mac", "vu-status"];
    volatile = true;
    latency = 4;
}

instruction "vmax" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 101011";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vmaxx" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 010000";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vmaxy" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 010001";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vmaxz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 010010";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vmaxw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 010011";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vmaxi" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 011101";
    reads = ["vu-vf", "vu-i"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vmini" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 101111";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vminix" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 010100";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vminiy" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 010101";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vminiz" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 010110";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vminiw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 fd:5 010111";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vminii" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fd:vf", "fs:vf"];
    encoding = "010010 1 dest:4 00000 fs:5 fd:5 011111";
    reads = ["vu-vf", "vu-i"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vopmula" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["fs:vf", "ft:vf"];
    encoding = "010010 1 1110 ft:5 fs:5 01011 111110";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-acc", "vu-status", "vu-mac"];
    volatile = true;
    latency = 4;
}

instruction "vopmsub" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["fd:vf", "fs:vf", "ft:vf"];
    encoding = "010010 1 1110 ft:5 fs:5 fd:5 101110";
    reads = ["vu-vf", "vu-acc", "vu-status"];
    writes = ["vu-vf", "vu-status", "vu-mac"];
    volatile = true;
    latency = 4;
}

instruction "vclipw" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["fs:vf", "ft:vf"];
    encoding = "010010 1 1110 ft:5 fs:5 00111 111111";
    reads = ["vu-vf", "vu-clip"];
    writes = ["vu-clip"];
    volatile = true;
    latency = 4;
}

# Scalar results and synchronization

instruction "vdiv" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["fs:vf", "s:vlane", "ft:vf", "t:vlane"];
    encoding = "010010 1 t:2 s:2 ft:5 fs:5 01110111100";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-q", "vu-status"];
    volatile = true;
    latency = 7;
    issue = 7;
}

instruction "vrsqrt" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["fs:vf", "s:vlane", "ft:vf", "t:vlane"];
    encoding = "010010 1 t:2 s:2 ft:5 fs:5 01110111110";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-q", "vu-status"];
    volatile = true;
    latency = 13;
    issue = 13;
}

instruction "vsqrt" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["ft:vf", "t:vlane"];
    encoding = "010010 1 t:2 01 ft:5 00000 01110 111101";
    reads = ["vu-vf", "vu-status"];
    writes = ["vu-q", "vu-status"];
    volatile = true;
    latency = 7;
    issue = 7;
}

instruction "vwaitq" {
    architecture = "mips";
    features = ["vu0"];
    operands = [];
    encoding = "010010 1 0000 00000 00000 01110 111111";
    reads = ["vu-q"];
    writes = ["vu-q"];
    volatile = true;
}

instruction "vnop/vu0" {
    architecture = "mips";
    mnemonic = "vnop";
    features = ["vu0"];
    operands = [];
    encoding = "010010 1 0000 00000 00000 01011 111111";
    volatile = true;
}

# Moves and conversions

instruction "vabs" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00111111101";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vmove" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 01100111100";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vmr32" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 01100111101";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vitof0" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00100111100";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vitof4" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00100111101";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vitof12" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00100111110";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vitof15" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00100111111";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vftoi0" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00101111100";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vftoi4" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00101111101";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vftoi12" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00101111110";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vftoi15" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "fs:vf"];
    encoding = "010010 1 dest:4 ft:5 fs:5 00101111111";
    reads = ["vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vmfir" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "is:vi"];
    encoding = "010010 1 dest:4 ft:5 is:5 01111 111101";
    reads = ["vu-vi", "vu-vf"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vmtir" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["it:vi", "fs:vf", "s:vlane"];
    encoding = "010010 1 00 s:2 it:5 fs:5 01111 111100";
    reads = ["vu-vf"];
    writes = ["vu-vi"];
    volatile = true;
}

# Integer operations and VU data memory

instruction "viadd" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["id:vi", "is:vi", "it:vi"];
    encoding = "010010 1 0000 it:5 is:5 id:5 110000";
    reads = ["vu-vi"];
    writes = ["vu-vi"];
    volatile = true;
}

instruction "visub" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["id:vi", "is:vi", "it:vi"];
    encoding = "010010 1 0000 it:5 is:5 id:5 110001";
    reads = ["vu-vi"];
    writes = ["vu-vi"];
    volatile = true;
}

instruction "viand" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["id:vi", "is:vi", "it:vi"];
    encoding = "010010 1 0000 it:5 is:5 id:5 110100";
    reads = ["vu-vi"];
    writes = ["vu-vi"];
    volatile = true;
}

instruction "vior" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["id:vi", "is:vi", "it:vi"];
    encoding = "010010 1 0000 it:5 is:5 id:5 110101";
    reads = ["vu-vi"];
    writes = ["vu-vi"];
    volatile = true;
}

instruction "viaddi" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["it:vi", "is:vi", "imm:simm5"];
    encoding = "010010 1 0000 it:5 is:5 imm:5 110010";
    reads = ["vu-vi"];
    writes = ["vu-vi"];
    volatile = true;
}

instruction "vlqi" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "is:vi"];
    encoding = "010010 1 dest:4 ft:5 is:5 01101 111100";
    reads = ["vu-vf", "vu-vi", "vu-memory"];
    writes = ["vu-vi", "vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vsqi" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "it:vi"];
    encoding = "010010 1 dest:4 it:5 fs:5 01101 111101";
    reads = ["vu-vf", "vu-vi"];
    writes = ["vu-vi", "vu-memory"];
    volatile = true;
    latency = 4;
}

instruction "vlqd" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf", "is:vi"];
    encoding = "010010 1 dest:4 ft:5 is:5 01101 111110";
    reads = ["vu-vf", "vu-vi", "vu-memory"];
    writes = ["vu-vi", "vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vsqd" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "fs:vf", "it:vi"];
    encoding = "010010 1 dest:4 it:5 fs:5 01101 111111";
    reads = ["vu-vf", "vu-vi"];
    writes = ["vu-vi", "vu-memory"];
    volatile = true;
    latency = 4;
}

instruction "vilwr.x" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["it:vi", "is:vi"];
    encoding = "010010 1 1000 it:5 is:5 01111 111110";
    reads = ["vu-vi", "vu-memory"];
    writes = ["vu-vi"];
    volatile = true;
    latency = 4;
}

instruction "vilwr.y" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["it:vi", "is:vi"];
    encoding = "010010 1 0100 it:5 is:5 01111 111110";
    reads = ["vu-vi", "vu-memory"];
    writes = ["vu-vi"];
    volatile = true;
    latency = 4;
}

instruction "vilwr.z" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["it:vi", "is:vi"];
    encoding = "010010 1 0010 it:5 is:5 01111 111110";
    reads = ["vu-vi", "vu-memory"];
    writes = ["vu-vi"];
    volatile = true;
    latency = 4;
}

instruction "vilwr.w" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["it:vi", "is:vi"];
    encoding = "010010 1 0001 it:5 is:5 01111 111110";
    reads = ["vu-vi", "vu-memory"];
    writes = ["vu-vi"];
    volatile = true;
    latency = 4;
}

instruction "viswr.x" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["it:vi", "is:vi"];
    encoding = "010010 1 1000 it:5 is:5 01111 111111";
    reads = ["vu-vi"];
    writes = ["vu-memory"];
    volatile = true;
    latency = 4;
}

instruction "viswr.y" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["it:vi", "is:vi"];
    encoding = "010010 1 0100 it:5 is:5 01111 111111";
    reads = ["vu-vi"];
    writes = ["vu-memory"];
    volatile = true;
    latency = 4;
}

instruction "viswr.z" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["it:vi", "is:vi"];
    encoding = "010010 1 0010 it:5 is:5 01111 111111";
    reads = ["vu-vi"];
    writes = ["vu-memory"];
    volatile = true;
    latency = 4;
}

instruction "viswr.w" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["it:vi", "is:vi"];
    encoding = "010010 1 0001 it:5 is:5 01111 111111";
    reads = ["vu-vi"];
    writes = ["vu-memory"];
    volatile = true;
    latency = 4;
}

# Random numbers

instruction "vrnext" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 00000 10000 111100";
    reads = ["vu-vf", "vu-r"];
    writes = ["vu-vf", "vu-r"];
    volatile = true;
    latency = 4;
}

instruction "vrget" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["dest:vudest", "ft:vf"];
    encoding = "010010 1 dest:4 ft:5 00000 10000 111101";
    reads = ["vu-vf", "vu-r"];
    writes = ["vu-vf"];
    volatile = true;
    latency = 4;
}

instruction "vrinit" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["fs:vf", "s:vlane"];
    encoding = "010010 1 00 s:2 00000 fs:5 10000 111110";
    reads = ["vu-vf"];
    writes = ["vu-r"];
    volatile = true;
}

instruction "vrxor" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["fs:vf", "s:vlane"];
    encoding = "010010 1 00 s:2 00000 fs:5 10000 111111";
    reads = ["vu-vf", "vu-r"];
    writes = ["vu-r"];
    volatile = true;
}

# Macro-mode entry to an existing microprogram

instruction "vcallms" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["address:uimm15"];
    encoding = "010010 1 0000 address:15 111000";
    reads = ["vu-vi", "vu-status", "vu-mac", "vu-clip", "vu-r", "vu-i", "vu-q", "vu-condition", "vu-vf", "vu-acc", "vu-running", "vu-memory"];
    writes = ["vu-vi", "vu-status", "vu-mac", "vu-clip", "vu-r", "vu-i", "vu-q", "vu-condition", "vu-vf", "vu-acc", "vu-running", "vu-memory"];
    volatile = true;
}

instruction "vcallmsr" {
    architecture = "mips";
    features = ["vu0"];
    operands = ["msar:27..27"];
    encoding = "010010 1 0000 00000 msar:5 00000 111001";
    reads = ["vu-vi", "vu-status", "vu-mac", "vu-clip", "vu-r", "vu-i", "vu-q", "vu-condition", "vu-vf", "vu-acc", "vu-running", "vu-memory"];
    writes = ["vu-vi", "vu-status", "vu-mac", "vu-clip", "vu-r", "vu-i", "vu-q", "vu-condition", "vu-vf", "vu-acc", "vu-running", "vu-memory"];
    volatile = true;
}
