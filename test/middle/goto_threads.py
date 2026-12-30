# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A path that knows a check's answer skips it, also in an interpreter whose handlers jump to each other."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
targets = {"aarch64": [["aarch64-linux-gnu"]], "arm": [["armv7a-linux-gnueabihf"], ["thumbv6m-none-eabi"]], "mips": [["mips-elf", "-mprofile=vr4300-o32"]],
           "powerpc": [["powerpc-linux-gnu"]], "x86_64": [["x86_64-linux-gnu"]]}[arch]
zero = {"aarch64": r"mov[z]? w\d+, (#0|wzr)$", "arm": r"movs? r\d+,#0$", "mips": r"(li|move)\s\$\w+,(0|\$zero)$", "powerpc": r"li r?\d+,0$",
        "x86_64": r"xorl\s(%\w+), \1$"}[arch]
for target in targets:
    text = subprocess.check_output([cc, "-target", *target, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"], text=True)
    body = re.search(r"^run:\n(.*?)^\s*\.size run\b", text, re.M | re.S)[1]
    assert not re.search(rf"^\t{zero}", body, re.M), body
