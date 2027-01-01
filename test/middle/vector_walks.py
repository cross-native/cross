# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Walking pointers and falling counters do not keep a loop scalar."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
flags, vector = {
    "x86_64": (["-target", "x86_64-unknown-linux-gnu"], r"%xmm\d+, \S*\("),
    "aarch64": (["-target", "aarch64-none-elf"], r"\t(?:str [dq]\d+|stp q\d+|st\d \{v)"),
    "mips": (["-mprofile=vr4300-o32"], None),
    "powerpc": (["-target", "powerpc-unknown-linux-gnu"], None),
}[arch]
names = re.findall(r"global void (\w+)\(", open(source).read())
assert len(names) == 8
for options in ((), ("-fno-tree-loop-vectorize",)):
    text = subprocess.check_output([cc, *flags, "-O2", *options, "-S", source, "-o", "-"], text=True)
    for name in names:
        body = re.search(rf"^{name}:\n(.*?)^\.(?:end|size) {name}\b", text, re.M | re.S)[1]
        if vector:
            assert bool(re.search(vector, body)) == (not options), (name, options, body)
