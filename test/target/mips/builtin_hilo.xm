# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

instruction "copy.product.low" {
    architecture = "mips";
    operands = ["rd:gpr32"];
    encoding = "000000 00000 00000 rd:5 00000 010010";
    reads = ["lo"];
    writes = ["rd"];
}
