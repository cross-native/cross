# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A path through a loop moves only the values it uses, also with more values in the loop than registers."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
targets = {"riscv": [["riscv32-linux-gnu"], ["riscv64-linux-gnu"]],
           "aarch64": [["aarch64-linux-gnu"]], "arm": [["armv7a-linux-gnueabihf"], ["armv5te-linux-gnueabi"], ["thumbv6m-none-eabi"]],
           "mips": [["mips-elf", "-mprofile=vr4300-o32"], ["mips-linux-gnu"], ["mips-elf", "-mprofile=n64"]],
           "powerpc": [["powerpc-linux-gnu"]], "x86_64": [["x86_64-linux-gnu"]]}[arch]
# A frame access, or a move to or from a register of another class.
home = re.compile(r"\((\$sp|\$29|1|x2|%rsp)\)|\[(sp|r13|x29|r11)|\tm[ft]c1\t")
for target in targets:
    for level in ("-O2", "-Os"):
        text = subprocess.check_output([cc, "-target", *target, level, "-fno-eval-calls", "-S", source, "-o", "-"], text=True)
        body = re.search(r"^run:\n(.*?)^\s*\.size run\b", text, re.M | re.S)[1]
        # Thirty paths with three operands and a result, and each value's way in and out.
        moves = len(home.findall(body))
        assert moves < 240, (target, level, moves)
