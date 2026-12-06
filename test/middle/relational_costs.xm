# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# A cheap divide makes expansion of the single-subtraction remainder lose.
cpu "short-divide" {
    architecture = "aarch64";
    inherits = "generic";
    instruction "udiv" { latency = 1; }
}
cpu "short-divide" {
    architecture = "x86-64";
    inherits = "x86-64";
    instruction "divl" { latency = 1; }
}
cpu "short-divide" {
    architecture = "mips";
    inherits = "vr4300";
    instruction "divu" { latency = 1; }
}
