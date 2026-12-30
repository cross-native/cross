# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A local whose address serves only its fields is read and written from the stack pointer, without a register for its address."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
targets, address, local = {
    "arm": ([["armv7-linux-gnueabihf"], ["armv7-linux-gnueabihf", "-mthumb"], ["armv5te-none-eabi"]],
            r"(mov|adds?|addw) r(?!13)\d+, ?r13\b", r"\[r13"),
    "powerpc": ([["powerpc-linux-gnu"]], r"(addi|mr) %r(?!1,)\d+,%r1\b", r"\(%r1\)"),
}[arch]

for target in targets:
    for level in ("-O2", "-Os"):
        text = subprocess.check_output([cc, "-target", *target, level, "-fno-eval-calls", "-fcheck-machine-writes",
                                        "-S", source, "-o", "-"], text=True).replace("\t", " ")
        code = {name: re.search(rf"^{name}:\n(.*?)^\.size {name}\b", text, re.M | re.S)[1].splitlines()
                for name in ("gather", "distant")}
        for name, lines in code.items():
            taken = [line for line in lines if re.match(" " + address, line)]
            assert not taken or name == "distant" and arch == "arm", (target, level, name, taken)
        assert sum(bool(re.search(local, line)) for line in code["gather"]) == 9, (target, level, code["gather"])
