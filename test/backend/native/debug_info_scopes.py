# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check name visibility at the four volatile stores."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, arch, directory = sys.argv[1:]
dump = shutil.which("llvm-dwarfdump")
if not dump:
    sys.exit(77)
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
obj = work / "scopes.o"
flags = {"x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
         "aarch64": ["-target", "aarch64-none-elf"], "mips": ["-mprofile=vr4300-o32"]}[arch]
src = Path(__file__).with_suffix(".x")
subprocess.run([cc, "-c", "-g", "-O2", *flags, src, "-o", obj], check=True)
subprocess.run([dump, "--verify", obj], check=True)
info = subprocess.check_output([dump, "--debug-info", obj], text=True)
lines = subprocess.check_output([dump, "--debug-line", obj], text=True)
assert info.count("DW_TAG_typedef") == 2
active = []
names = []
for die in re.split(r"\n0x[0-9a-f]+:", info)[1:]:
    match = re.match(r"( +)(DW_TAG_\w+)", die)
    if not match:
        continue
    depth = len(match[1])
    active = [scope for scope in active if scope[0] < depth]
    if match[2] == "DW_TAG_lexical_block":
        ranges = [(int(a, 16), int(b, 16)) for a, b in re.findall(r"\[(0x[\da-f]+), (0x[\da-f]+)\)", die)]
        if not ranges:
            lo = re.search(r"DW_AT_low_pc\s+\((0x[\da-f]+)", die)
            hi = re.search(r"DW_AT_high_pc\s+\((0x[\da-f]+)", die)
            if lo and hi:
                ranges = [(int(lo[1], 16), int(hi[1], 16))]
        active.append((depth, ranges))
    elif match[2] in ("DW_TAG_typedef", "DW_TAG_variable"):
        name = re.search(r'DW_AT_name\s+\("([^"]+)"\)', die)
        if name and name[1] in ("value", "Count", "LocalCount"):
            names.append((name[1], list(active)))
stores = [i for i,s in enumerate(src.read_text().splitlines(), 1) if s.strip().startswith("seen =")]
for row, count, local_type in zip(stores, (0, 1, 2, 1), (False, False, True, False), strict=True):
    pc = int(re.search(r"^(0x[\da-f]+)\s+" + str(row) + r"\s+", lines, re.M)[1], 16)
    visible = [name for name, parents in names
               if all(any(a <= pc < b for a, b in ranges) for _, ranges in parents)]
    assert visible.count("value") == count and ("LocalCount" in visible) == local_type, (row, visible)
    assert "Count" in visible
