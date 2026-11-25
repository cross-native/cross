# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import re
import subprocess
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
asm = subprocess.check_output([
    sys.argv[1], "-O2", "-mprofile=n64", f"-fprofile-sample-use={here / 'arms.prof'}",
    "-S", str(here / "arms.x"), "-o", "-",
], text=True)


def body(name):
    return asm.split(f"\n{name}:\n", 1)[1].split(f"\n.end {name}", 1)[0]


stamp = body("stamp")
if not re.search(r"\tjr\t\$ra\n\taddiu\t\$v0,\$a0,8", stamp):
    sys.exit(f"expected the pointer advance in the return slot\n{stamp}")
if len(re.findall(r"\tsw\t[^\n]+,4\(\$a0\)", stamp)) != 2:
    sys.exit(f"expected both store arms to write the second field\n{stamp}")

lookup = body("lookup_cell")
slot = re.search(r"\tbnel\t[^\n]+,(\S+)\n\tlw\t(\$\w+),0\(", lookup)
if not slot:
    sys.exit(f"expected a guarded load in the taken slot\n{lookup}")
target = lookup.split(f"\n{slot[1]}:\n", 1)[1]
start = re.match(r"(?:[^\t\n]+:\n)*\tlw\t(\$\w+),\d+\([^\n]+\n\tmultu?\t([^\n]+)", target)
if not start or start[1] == slot[2] or slot[2] not in start[2].split(","):
    sys.exit(f"expected an independent load before the multiply consumes the slot load\n{lookup}")

score = body("bucket_score")
if not re.search(r"\tlw\t[^\n]+\n\tbeq\t[^\n]+\n\taddiu\t[^\n]+,3\n", score):
    sys.exit(f"expected the branch to leave the loaded index ready for the successor\n{score}")
