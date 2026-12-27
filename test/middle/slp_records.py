# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check both the packed path and its independent optimization control."""
import os
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
flags = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
    "aarch64": ["-target", "aarch64-linux-gnu", "-mabi=aapcs64"],
    "mips": ["-mprofile=vr4300-o32"],
    "powerpc": ["-mprofile=gamecube"],
}


def compile_with(*extra):
    return subprocess.check_output(
        [cc, *flags[arch], "-O2", "-fcheck-machine-writes", "-ffp-contract=off",
         *extra, "-S", source, "-o", "-"], env=dict(os.environ, CROSS_VERIFY_MIR="1"), text=True)


def body(asm, name):
    return re.split(r"^\w+:", asm.split("\n" + name + ":")[1], maxsplit=1, flags=re.M)[0]


on = compile_with()
off = compile_with("-fno-tree-slp-vectorize")
if arch == "x86_64":
    assert "mulps" in body(on, "product") and "mulps" not in body(off, "product")
    assert "mulps" in body(compile_with("-fno-tree-loop-vectorize"), "product")
    assert "addps" not in body(on, "ordered")
elif arch == "aarch64":
    assert re.search(r"fmul\s+v\d+\.4s", body(on, "product"))
elif arch == "powerpc":
    assert "ps_mul" in body(on, "product")
else:
    assert on == off
