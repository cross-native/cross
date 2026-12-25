# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""One subtraction serves the unsigned test and the signed index after it."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-target", "mips64-unknown-linux-gnu"],
}
SUBTRACT = {
    "x86_64": r"^\t(?:sub|dec)\w*\t|^\tleaq\t-1\(",
    "aarch64": r"^\tsubs? ",
    "mips": r"^\td?subu\t|^\td?addiu\t\$\w+,\$(?!sp)\w+,-",
}


def counts(*flags):
    text = subprocess.check_output([cc, "-S", "-fno-eval-calls", *FLAGS[arch], *flags, source, "-o", "-"], text=True)
    found = re.findall(r"^(\w+):\n(.*?)^\s*\.(?:size|end)\b", text, re.M | re.S)
    return {name: (len(re.findall(SUBTRACT[arch], body, re.M)), body) for name, body in found}


for level in ("-O2", "-O3"):
    code = counts(level)
    assert code["checked"][0] == 1, (level, code["checked"])
    assert code["unsigned_first"][0] == 1, (level, code["unsigned_first"])
code = counts("-O2", "-fno-tree-fre")
assert code["checked"][0] == 2, code["checked"]
if arch == "x86_64":
    # Without -fwrapv a signed difference serves only signed uses.
    assert counts("-O2")["signed_first"][0] == 2
    assert counts("-O2", "-fwrapv")["signed_first"][0] == 1
