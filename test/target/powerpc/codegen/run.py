#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile, link and run the PowerPC programs for one ABI."""

import shutil
import subprocess
import sys
from pathlib import Path

cc, assembler, ld, abi = sys.argv[1:5]
work = Path(sys.argv[5])
work.mkdir(parents=True, exist_ok=True)
root = Path(__file__).parent
target = ["-target", "powerpc-unknown-linux-gnu"]
qemu = shutil.which("qemu-ppc") or shutil.which("qemu-ppc-static")


def run(*args):
    subprocess.run(args, check=True, timeout=60)


run(assembler, *target, root / "start.s", "-o", work / "start.o")
for source in sorted(root.glob("*.x")):
    if source.name == "frames.x":
        # One instruction per call, more than a conditional branch can span.
        text = source.read_text().replace("$::_nop();", "$::_nop();\n" * 8200)
        source = work / source.name
        source.write_text(text)
    for level in ("O0", "Og", "O1", "O2", "O3", "Os", "Oz"):
        program = work / f"{source.stem}-{level}"
        unit = program.with_suffix(".o")
        run(cc, *target, f"-mabi={abi}", f"-{level}", "-fcheck-machine-writes", "-g", "-c", source, "-o", unit)
        run(ld, work / "start.o", unit, "-o", program)
        if qemu:
            status = subprocess.run([qemu, "-cpu", "750", program], timeout=15).returncode
            if status:
                sys.exit(f"{abi} {source.name} -{level}: status {status}")
if not qemu:
    print("skipping: qemu-ppc is not installed")
