# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

instruction "pair.sum" {
    architecture = "mips";
    operands = ["rd:gpr32", "rs:gpr32", "rt:gpr32"];
    encoding = "000000 rs:5 rt:5 rd:5 00000 100001";
    reads = ["rs", "rt"];
    writes = ["rd"];
    distinct = [["rd", "rs", "rt"]];
    constraints = ["rt < 16"];
}

instruction "ordered.branch" {
    architecture = "mips";
    operands = ["cc:fcc", "target:branch"];
    encoding = "010001 01000 cc:3 01 target:16";
    features = ["mips32r2"];
    excludes = ["mips32r6", "mips64r6"];
    reads = ["fcsr"];
    hazards = ["condition-read"];
    control = "branch";
    condition = "fcc-true";
    delay_slot = true;
}
