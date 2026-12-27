# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check that each folded remainder does not rebuild the whole use graph."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


def main(cc):
    gdb = shutil.which("gdb")
    if not gdb:
        return 77
    totals = []
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        commands = root / "count.gdb"
        commands.write_text("""set pagination off
set confirm off
set $visits = 0
rbreak ^cross::mir::UseLists::UseLists[(]
commands
silent
set $visits = $visits+1
continue
end
run
printf "use lists %d\\n", $visits
""")
        for count in (1, 32):
            source = root / "comparisons.x"
            source.write_text(
                "global u32 count(in const u32 *p) { u32 n = 0u32;\n"
                + "".join(f"n += (u32)(p[{i}] % 3u32 == 1u32);\n" for i in range(count))
                + "return n; }\n")
            obj = root / f"count{count}.o"
            run = subprocess.run(
                [gdb, "-nx", "-batch", "-x", str(commands), "--args", cc,
                 "-target", "mips-unknown-elf", "-mprofile=vr4300-o32",
                 "-O1", "-w", "-c", str(source), "-o", str(obj)],
                env={**os.environ, "DEBUGINFOD_URLS": ""}, capture_output=True, text=True)
            visits = re.search(r"use lists (\d+)", run.stdout)
            if not visits or not int(visits[1]):
                return 77
            if not obj.exists():
                print(run.stderr)
                return 1
            totals.append(int(visits[1]))
    print("Use list constructions for one and 32 comparisons", *totals)
    # Other passes can run extra iterations. Even one graph per added
    # comparison is already quadratic.
    return int(totals[1] - totals[0] >= 31)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
