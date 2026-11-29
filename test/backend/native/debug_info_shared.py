# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Two escaped arrays occupy the same frame bytes over disjoint PC ranges."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, source, directory = sys.argv[1:]
dump = shutil.which("llvm-dwarfdump")
if not dump:
    sys.exit(77)
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
obj = work / "reuse.o"
subprocess.run([cc, "-c", "-g", "-O2", "-mprofile=n64", source, "-o", obj], check=True)
subprocess.run([dump, "--verify", obj], check=True)
info = subprocess.check_output([dump, "--debug-info", obj], text=True)
body = info.split('("escaped")', 1)[1].split("DW_TAG_subprogram", 1)[0]
def ranges(name):
    die = body.split(f'("{name}")', 1)[1].split("\n0x", 1)[0]
    return [(int(lo, 16), int(hi, 16), home) for lo, hi, home in
            re.findall(r"\[(0x[\da-f]+), (0x[\da-f]+)\): (DW_OP_fbreg -?\d+)", die)
            if lo != hi]
a, b = ranges("a"), ranges("b")
assert a and b and {x[2] for x in a} == {x[2] for x in b}
assert all(end <= other_start or other_end <= start
           for start, end, _ in a for other_start, other_end, _ in b)
