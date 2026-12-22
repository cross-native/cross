#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile, link and run the PowerPC programs for one ABI."""

import re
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
for cpu, tune in (("espresso", "750"), ("broadway", "espresso")):
    for level in ("O0", "O2"):
        text = subprocess.check_output([cc, *target, f"-mabi={abi}", f"-march={cpu}", f"-mtune={tune}",
                                        f"-{level}", "-fcheck-machine-writes", "-S", root / "atomics.x",
                                        "-o", "-"], text=True)
        words = [line.strip() for line in text.splitlines()]
        stores = [n for n, word in enumerate(words) if word.startswith("stwcx.")]
        assert stores and text.count("dcbst ") == (len(stores) if cpu == "espresso" else 0)
        if cpu == "espresso":
            for n in stores:
                assert words[n - 1] == "dcbst " + words[n].split(",", 1)[1], words[n - 1:n + 1]

text = subprocess.check_output([cc, *target, f"-mabi={abi}", "-O2", "-S", root / "memory.x", "-o", "-"], text=True)
bodies = {name: body for name, body in re.findall(r"^(\w+):\n(.*?)^\.size \1\b", text, re.M | re.S)}
for name, used in {"load_word": "lwbrx", "half_at": "lhbrx", "store_at": "stwbrx", "store_half": "sthbrx",
                   "length_of": "lwbrx", "set_length": "stwbrx", "store_real": "stwbrx", "ports": "lwbrx",
                   "sum_halves": "lhau", "clamp": "lwzu", "pairs": "lwzu"}.items():
    assert re.search(rf"\t{used} ", bodies[name]), (name, used, bodies[name])
# The bytes of a value with two readers are exchanged in registers.
assert "brx" not in bodies["both"] and "cmplw" not in bodies["clamp"], (bodies["both"], bodies["clamp"])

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
