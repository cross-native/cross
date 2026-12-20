# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""The two forms of dispatch are independent of machine jump tables."""
from pathlib import Path
import re
import subprocess
import sys

cc, arch = sys.argv[1:]
target = {"x86_64": ["-target", "x86_64-unknown-linux-gnu"],
          "aarch64": ["-target", "aarch64-none-elf"],
          "mips": ["-mprofile=n64"]}[arch]
test = {"x86_64": "btq", "aarch64": "lsrv", "mips": "dsrlv"}[arch]
source = Path(__file__).with_suffix(".x")
for level in ("-O2", "-Oz"):
    cascades = {}
    for values in (True, False):
        for bits in (True, False):
            options = [level, "-fno-jump-tables"]
            if not values:
                options.append("-fno-tree-switch-conversion")
            if not bits:
                options.append("-fno-bit-tests")
            asm = subprocess.check_output([cc, *target, *options, "-S", source, "-o", "-"], text=True)
            assert ".jump.table." not in asm
            assert (".Lcross.switch.squares." in asm) == values, asm
            body = asm.split("\ndistinct:\n")[1].split("\n.size")[0]
            pattern = "btq|shrq" if arch == "x86_64" and level == "-Oz" else test
            assert bool(re.search(r"\s(?:" + pattern + r")\s", body)) == bits, body
            # Threading the first switch should still be possible.
            cascades[values, bits] = asm.split("\ncascade:\n")[1].split("\n.size")[0]
    for bits in (True, False):
        assert cascades[True, bits] == cascades[False, bits]
