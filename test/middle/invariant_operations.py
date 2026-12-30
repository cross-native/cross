# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""No operation stays in a loop that does not change its operands."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target, stays = {
    "x86_64": (["x86_64-linux-gnu"], r"\t(?:i?div|cvt|divss|maxss|cmov)"),
    "aarch64": (["aarch64-linux-gnu"], r"\t(?:[us]div|[us]cvtf|fcvtz|fdiv|fmax|csel|cset)"),
    "mips": (["mipsel-linux-gnu", "-march=mips32r2"], r"\t(?:divu?|div\.s|cvt|trunc|c\.\w+|mov[nz])"),
    "powerpc": (["powerpc-linux-gnu"], r"\t(?:divwu?|fdivs|fctiwz|fcmpu)"),
    "arm": (["armv7-linux-gnueabihf", "-midiv"], r"\t(?:[us]div|vdiv|vcvt|vcmpe?)"),
}[arch]
products = {"x86_64": r"\tv?mulss", "aarch64": r"\tfmul", "mips": r"\tmul\.s", "powerpc": r"\tfmuls", "arm": r"\tvmul"}[arch]


def loops(name, *options):
    text = subprocess.check_output([cc, "-target", *options, "-O2", "-fno-eval-calls", "-fno-tree-loop-vectorize",
                                    "-fno-unroll-loops", "-S", source, "-o", "-"], text=True)
    lines = re.search(rf"^{name}:\n(.*?)^\s*\.size {name}\b", text, re.M | re.S)[1].splitlines()
    labels = {line.strip()[:-1]: at for at, line in enumerate(lines) if line.strip().endswith(":")}
    # Every branch back closes a loop.
    found = ["\n".join(lines[labels[label]:at + 1]) for at, line in enumerate(lines)
             for label in re.findall(r"\.L[\w.$]+", line) if labels.get(label, at) < at and "\t" in line]
    assert found, (name, lines)
    return found


for name in ("quotient", "remainder", "choice", "product", "ratio", "converted", "truncated", "larger"):
    for body in loops(name, *target):
        assert not re.search(stays, body), (name, body)
        assert name != "product" or len(re.findall(products, body)) == 1, (name, body)
# A routine call does not leave a loop, but the operation did before.
if arch == "arm":
    for body in loops("product", "thumbv6m-none-eabi"):
        assert len(re.findall(r"\tblx? ", body)) == 1, body
