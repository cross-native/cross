# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""A tied unary operation can require a copy of a still-live input."""
from pathlib import Path
import re
import subprocess
import sys

compiler, source = sys.argv[1:]
for target, abi, cpu in (("mips", "o32", "mips32r6"), ("mips64", "n64", "mips64r6")):
    assembly = subprocess.check_output(
        [compiler, "-S", "-Og", "-target", target + "-unknown-elf", "-mabi=" + abi,
         "-march=" + cpu, "-ffp-contract=off", source, "-o", "-"], text=True)
    assert re.search(r"\tmove\t(\$\w+),\$\w+\n\tnot\t\1\n", assembly), Path(source).name
    chain = re.search(r"\tmove\t(\$\w+),\$\w+\n\tmove\t(\$\w+),\1\n\tnot\t\2\n", assembly)
    assert chain is None, chain.group()

# LWL defines the partial value in v0. Its coalesced staging copy for LWR
# must preserve the source variable at the latter's instruction boundary.
for profile in ("vr4300-o32", "vr4300-x64"):
    assembly = subprocess.check_output(
        [compiler, "-S", "-O2", "-g", "-mprofile=" + profile, Path(source).with_name("instruction_builtins.x"),
         "-o", "-"], text=True)
    body = assembly.split(".ent unaligned_word\n", 1)[1].split(".end unaligned_word", 1)[0]
    before, after = body.split("\tlwr\t", 1)
    start = re.findall(r"^(\.Lcross\.debug\.[^:]+):", before, re.M)[-1]
    end = re.search(r"^(\.Lcross\.debug\.[^:]+):", after, re.M)[1]
    location = (rf"\.(?:4|8)byte {re.escape(start)}\n\s*\.uleb128 {re.escape(end)}-{re.escape(start)}\n"
                r"\s*\.uleb128 1\n\s*\.byte 82\b")
    assert re.search(location, assembly), (profile, start, end)
