# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""large_objects.py CC ARCH: neither the assembly text nor the object file grows with the zeros of an object or with its alignment."""
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"x86_64": ["-target", "x86_64-unknown-linux-gnu"], "aarch64": ["-target", "aarch64-linux-gnu"], "arm": ["-target", "armv7a-linux-gnueabihf"],
          "mips": ["-mprofile=vr4300-o32"], "powerpc": ["-target", "powerpc-unknown-linux-gnu"]}[arch]
text, obj = Path("large.s"), Path("large.o")
subprocess.run([cc, *target, "-O2", "-S", source, "-o", text], check=True)
lines = text.read_text().splitlines()
assert len(lines) < 1000, len(lines)
assert sum(line.startswith("\t.zero") for line in lines) >= 3
subprocess.run([cc, *target, "-O2", "-c", source, "-o", obj], check=True)
# Two images of a megabyte, and nothing for the buffer and the alignment.
size = obj.stat().st_size
assert 2 << 20 < size < (2 << 20) + 65536, size
