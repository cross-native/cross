# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""However many leaves no larger than their calls a function uses, none stays a call."""
import re
import subprocess
import sys

cc, arch = sys.argv[1:]
source = """
typedef %s V [[ext_vector_type(%d)]];
static V leaf_sum(V a, V b) { return a + b; }
static V leaf_product(V a, V b) { V r; r = a * b; return r; }
static V leaf_both(V a, V b) { V r = a * b; return r + b; }
static u32 leaf_mix(u32 a, u32 b) { return a - b; }
static u32 counted(u32 x) { return 31 - (u32)$::clz(x); }

// Wrappers leave the budget for a helper whose growth the group pays.
static V longer(V a, V b) {
""" + "    a = a * b; b = b + a;\n" * 10 + """    return b;
}
global void vectors(V *p) {
    V a = p[0], b = p[1];
""" + ("    a = leaf_sum(a, b); b = leaf_product(b, a); a = leaf_both(a, b);\n" * 50 + "    b = longer(b, a);\n") * 3 + """    p[0] = a;
    p[1] = b;
}
global u32 scalars(u32 a, u32 b) {
""" + "    a = leaf_mix(a, b); b = leaf_mix(b, a);\n" * 150 + """    return a;
}
global u32 counts(u32 x) {
""" + "    x += counted(x | 1);\n" * 40 + """    return x;
}
"""


def left(text, function, names):
    body = re.search(rf"^{function}:\n(.*?)(?=^\w+:|\Z)", text, re.M | re.S)[1]
    return len(re.findall(rf"^\s+[a-z]\S*\s.*(?:{names})", body, re.M))


linux = ["-target", {"arm": "armv7-unknown-linux-gnueabihf"}.get(arch, f"{arch}-unknown-linux-gnu")]
floats, halves = ("f32", 4), ("i16", 8)
# Without a type the target has no vector registers, and only the scalars count.
targets = {
    "x86_64": [(linux, floats), (linux, halves)],
    "aarch64": [(linux, floats), (linux, halves)],
    "arm": [([*linux, "-march=cortex-a9", "-mneon"], floats), (["-mprofile=thumbv6m-eabi"], None)],
    "powerpc": [(["-mprofile=wii"], floats)],
    "riscv": [(["-target", f"riscv{bits}-unknown-linux-gnu"], None) for bits in (32, 64)],
    "mips": [(["-mprofile=n64-rsp"], halves), (["-mprofile=psp-allegrex", "-mvfpu", "-ffast-math"], floats), (["-mprofile=n64"], None)],
}[arch]
for flags, vector in targets:
    with open("leaves.x", "w") as unit:
        unit.write(source % (vector or floats))
    for level in ("-O2", "-Os", "-Oz"):
        text = subprocess.run([cc, *flags, level, "-fcheck-machine-writes", "-S", "leaves.x", "-o", "-"],
                              check=True, capture_output=True, text=True).stdout
        assert not left(text, "scalars", "leaf_"), (flags, level)
        # The estimate for the PSP counts every lane. That exceeds the limits
        # for the longer helper, and at -Oz for two operations.
        lanes = "-mvfpu" in flags
        if vector and not (lanes and level == "-Oz"):
            # The growth of the longer helper pays at speed goals.
            names = "leaf_|longer" if level == "-O2" and not lanes else "leaf_"
            assert not left(text, "vectors", names), (flags, vector, level)
        # Without an instruction for it the count is much longer than a call.
        if level == "-Oz" and flags[0] in ("-mprofile=thumbv6m-eabi", "-mprofile=n64"):
            assert left(text, "counts", "counted") > 20, (flags, level)
