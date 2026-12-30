# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A cast to a narrow type disappears if a later mask clears what it would clear, whatever the types of the integers around it."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"aarch64": ["aarch64-linux-gnu"], "arm": ["armv7a-linux-gnueabihf"], "mips": ["mips-elf", "-mprofile=vr4300-o32"],
          "powerpc": ["powerpc-linux-gnu"], "x86_64": ["x86_64-linux-gnu"]}[arch]
mask = {"aarch64": r"(and|uxt[bh]|sxt[bh])\b", "arm": r"(and|bfc|uxt[bh]|sxt[bh])\b", "mips": r"andi\b", "powerpc": r"(rlwinm [^,]+,[^,]+,0,|andi\.|exts[bh] )",
        "x86_64": r"(and[lq]|movz[bw]l|movs[bw]l)\b"}[arch]
text = subprocess.check_output([cc, "-target", *target, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"], text=True)
for name in ("other_sign", "half", "negative", "widened", "cut"):
    body = re.search(rf"^{name}:\n(.*?)^\.(size|end) {name}\b", text, re.M | re.S)[1]
    assert len(re.findall(rf"^\t{mask}", body, re.M)) == 1, body
