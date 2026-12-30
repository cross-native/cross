# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A single-bit scale needs no product. A constant turn fits the pair transport."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
targets = {
    "arm": ["-target", "armv7-linux-gnueabihf", "-mabi=aapcs_vfp"],
    "mips": ["-target", "mips-linux-gnu", "-march=mips32r2", "-mabi=o32"],
    "powerpc": ["-target", "powerpc-linux-gnu", "-mabi=sysv_ppc"],
}


def compile_with(*flags):
    run = subprocess.run([cc, *targets[arch], "-O2", "-fno-eval-calls", "--print-inlining",
                          *flags, "-S", source, "-o", "-"], capture_output=True, text=True, check=True)
    calls = [line.split("\t")[6] for line in run.stderr.splitlines()
             if line.startswith("inline-call\tcascade\t") and "_turn\t" in line]
    return dict(re.findall(r"^([a-z]\w*):\n(.*?)^(?:\.end|\.size)", run.stdout, re.M | re.S)), calls


bodies, decisions = compile_with()
for name in ("scale", "scale_top", "signed_scale"):
    assert not re.search(r"\b[us]?mul\w*\b", bodies[name]), name
assert decisions and set(decisions) == {"taken"}, set(decisions)
_, disabled = compile_with("-fno-inline")
assert disabled and "taken" not in disabled, set(disabled)
