#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""link.py AS LD WORK SOURCE: assembles SOURCE, links it with ld and, where
installed, with GNU ld, and runs each program under qemu-ppc."""
import shutil
import subprocess
import sys
from pathlib import Path

assembler, linker, work, source = sys.argv[1], sys.argv[2], Path(sys.argv[3]), sys.argv[4]
work.mkdir(parents=True, exist_ok=True)
unit = work / "program.o"
subprocess.run([assembler, "-target", "powerpc-unknown-linux-gnu", source, "-o", unit], check=True)
qemu = next(filter(None, map(shutil.which, ("qemu-ppc", "qemu-ppc-static"))), None)
for name, tool in (("cross", linker), ("gnu", shutil.which("powerpc-linux-gnu-ld"))):
    if not tool:
        continue
    program = work / name
    subprocess.run([tool, unit, "-o", program], check=True)
    if not qemu:
        continue
    result = subprocess.run([qemu, "-cpu", "750", program], capture_output=True, text=True, timeout=60)
    if (result.returncode, result.stdout) != (0, "ok\n"):
        sys.exit(f"{name}: status {result.returncode}, output {result.stdout!r} {result.stderr}")
print("linked" if not qemu else "linked and run")
if not qemu:
    print("skipping: qemu-ppc is not installed")
