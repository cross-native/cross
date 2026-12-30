# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Bits that pass through a type of the other register bank take no moves there and back."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"aarch64": ["aarch64-linux-gnu"], "arm": ["armv7a-linux-gnueabihf"], "mips": ["mips-elf", "-mprofile=vr4300-o32"],
          "x86_64": ["x86_64-linux-gnu", "-mabi=sysv_abi"]}[arch]
move = {"aarch64": r"fmov [sdwx]\d+, [sdwx]\d+", "arm": r"vmov\S* [sdr]\d+,", "mips": r"d?m[ft]c1\s", "x86_64": r"mov[dq]\s+%(xmm\d+, %[er]|[er]\w+, %xmm)"}[arch]
text = subprocess.check_output([cc, "-target", *target, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"], text=True)
for name, count in (("whole", 0), ("number", 2), ("same", 0)):
    body = re.search(rf"^{name}:\n(.*?)^\s*\.(?:size|end) {name}\b", text, re.M | re.S)[1]
    assert len(re.findall(rf"^\t{move}", body, re.M)) <= count, body
