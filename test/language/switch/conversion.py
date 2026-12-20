# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""The two forms of dispatch are independent of machine jump tables."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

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

# A speed lookup needs reuse in a sampled program. Give either squares
# or an unrelated function the dominant share of the line counts.
with tempfile.TemporaryDirectory() as tmp:
    profile = Path(tmp) / "dispatch.prof"
    for hot in (True, False):
        a, b = (10000, 1) if hot else (1, 10000)
        profile.write_text(f"squares:{3*a}:{a}\n 0: {a}\n 1: {a}\n 2: {a}\n"
                           f"columns:{3*b}:{b}\n 0: {b}\n 1: {b}\n 2: {b}\n")
        asm = subprocess.check_output([cc, *target, "-O2", "-fno-jump-tables",
                                       f"-fprofile-sample-use={profile}",
                                       "-S", source, "-o", "-"], text=True)
        assert (".Lcross.switch.squares." in asm) == hot
