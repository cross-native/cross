# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the concrete variable locations of nested and repeated inline calls."""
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
source = Path(__file__).with_suffix(".x")
obj = work / "inline.o"
flags = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O0"],
    "aarch64": ["-target", "aarch64-none-elf", "-O2"],
    "mips": ["-mprofile=vr4300-o32", "-O2"],
}
subprocess.run([cc, "-c", "-g", "-fno-eval-calls", *flags[arch], source, "-o", obj], check=True)
subprocess.run([dump, "--verify", obj], check=True)
info = subprocess.check_output([dump, "--debug-info", obj], text=True)
assert info.count("DW_TAG_inlined_subroutine") == 4

for name, tag in [("base", "formal_parameter"), ("shifted", "variable"),
                  ("value", "formal_parameter"), ("adjusted", "variable")]:
    pattern = rf'DW_TAG_{tag}\n\s+DW_AT_abstract_origin\s+\(0x[0-9a-f]+ "{name}"\)\n\s+DW_AT_location'
    assert len(re.findall(pattern, info)) == (3 if name == "value" or name == "adjusted" else 2), (arch, name)

# All three concrete instances refer to the same function declaration.
instances = re.split(r"\n0x[0-9a-f]+:", info)[1:]
origins = {tag: [] for tag in ("DW_TAG_subprogram", "DW_TAG_inlined_subroutine")}
for die in instances:
    tag = die.strip().splitlines()[0]
    origin = re.search(r'DW_AT_abstract_origin\s+\((0x[0-9a-f]+) "[^"]*leaf"\)', die)
    if origin and tag in origins:
        origins[tag].append(origin[1])
bodies, copies = origins.values()
assert len(bodies) == 1 and copies == bodies * 2, (arch, origins)
