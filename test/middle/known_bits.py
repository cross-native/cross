# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of bits that every way to them fixes need no code."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"aarch64": ["aarch64-linux-gnu"], "mips": ["mips-elf", "-mprofile=vr4300-o32"], "x86_64": ["x86_64-linux-gnu"]}[arch]
branch = {"aarch64": r"(b\.\w+|cbn?z|tbn?z)\s", "mips": r"b(eq|ne|lez|gtz|ltz|gez)l?\s", "x86_64": r"j(?!mp)\w+\s"}[arch]
text = subprocess.check_output([cc, "-target", *target, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"], text=True)
for name, count in (("masked", 1), ("routed", 2)):
    body = re.search(rf"^{name}:\n(.*?)^\s*\.(?:size|end) {name}\b", text, re.M | re.S)[1]
    assert len(re.findall(rf"^\t{branch}", body, re.M)) == count, body
