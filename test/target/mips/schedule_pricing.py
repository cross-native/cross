# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Count complete frame walks in a schedule comparison, independent of host load."""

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
    source = Path(__file__).parent / "optimization/codegen.x"
    # The allocator compares a scheduled function with its fallback.
    # Between the two calls there should be one frame walk for the
    # whole function, regardless of how many blocks it has.
    script = """set pagination off
set confirm off
set $plans = 0
set $walks = 0
rbreak ^cross::mips::detail::MachineLowerer::block_costs[(]
commands
silent
set $plans = $plans+1
if $plans == 2
    printf "schedule frame walks %d\\n", $walks
    quit
end
continue
end
rbreak ^cross::mips::detail::MachineLowerer::frame_accesses[(]
commands
silent
if $plans == 1
    set $walks = $walks+1
end
continue
end
run
"""
    with tempfile.TemporaryDirectory() as directory:
        commands = Path(directory) / "count.gdb"
        commands.write_text(script)
        run = subprocess.run([gdb, "-nx", "-batch", "-x", str(commands), "--args", cc,
                              "-target", "mipsel-unknown-linux-gnu", "-march=mips32r2",
                              "-mabi=32", "-O2", "-fno-tree-ccp", "-w", "-c", str(source),
                              "-o", os.devnull], capture_output=True, text=True,
                             env={**os.environ, "DEBUGINFOD_URLS": ""})
    count = re.search(r"schedule frame walks (\d+)", run.stdout)
    if not count or not int(count[1]):
        # Debugging may be restricted, or symbols inlined or stripped.
        print("Cannot observe both scheduling cost routines")
        return 77
    print(count[0])
    return int(int(count[1]) > 1)


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
