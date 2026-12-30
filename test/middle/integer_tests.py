# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Integer range proofs leave constants and cancellations leave a single comparison."""
from pathlib import Path
import re
import subprocess
import sys

cc, arch = sys.argv[1:]
target = {"aarch64": "aarch64-linux-gnu", "x86_64": "x86_64-linux-gnu", "arm": "armv7a-linux-gnueabihf",
          "mips": "mips-linux-gnu", "powerpc": "powerpc-linux-gnu"}[arch]
source = Path(__file__).with_suffix(".x")
rows = re.findall(r"^    M\((\w+), (.*), (.*)\)", source.read_text(), re.M)
for flags in (["-O2"], ["-Os", "-fwrapv"]):
    asm = subprocess.check_output([cc, "-target", target, *flags, "-fno-eval-calls",
                                   "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
    for name, _, expected in rows:
        body = re.search(rf"^{name}:\n(.*?)^\.(size|end) {name}\b", asm, re.M | re.S)[1]
        instructions = re.findall(r"^\t([a-z]\w*)", body, re.M)
        if expected in ("0", "1"):
            assert len(instructions) <= (3 if arch in ("mips", "x86_64") else 2), (name, instructions)
        elif arch in ("aarch64", "x86_64"):
            # At -Os an x86 literal can take a push/pop pair. There is
            # no subtraction with an immediate as its first operand.
            pair = arch == "x86_64" and "-Os" in flags and "pushq" in instructions and "popq" in instructions
            assert len(instructions) <= (3 if arch == "aarch64" else 4 + pair), (name, instructions)

if arch == "arm":
    asm = subprocess.check_output([cc, "-target", "thumbv6m-none-eabi", "-O2", "-fno-eval-calls",
                                   "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
    body = re.search(r"^clear_low:\n(.*?)^\.size clear_low\b", asm, re.M | re.S)[1]
    assert re.findall(r"^\t([a-z]\w*)", body, re.M) == ["lsrs", "lsls", "bx"], body
