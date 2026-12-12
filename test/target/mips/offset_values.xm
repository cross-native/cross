# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Packed argument placement with an eight-byte stack boundary. The top
# eight floating registers survive calls, including a pair used as singles.
abi "packed_preserved" {
    inherits = "x32";
    stack_alignment = 8;
    call_clobbers = [
        "at", "ra", "v0", "v1", "a0", "a1", "a2", "a3",
        "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7", "t8", "t9",
        "hi", "lo", "gp", "k0", "k1", "memory",
        "f0", "f1", "f2", "f3", "f4", "f5", "f6", "f7", "f8", "f9",
        "f10", "f11", "f12", "f13", "f14", "f15", "f16", "f17", "f18",
        "f19", "f20", "f21", "f22", "f23"
    ];
}
