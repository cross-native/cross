# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Count expensive MIR analyses as the number of candidate expressions grows."""

import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


def comparisons(count):
    return ("global u32 count(in const u32 *p) { u32 n = 0u32;\n"
            + "".join(f"n += (u32)(p[{i}] % 3u32 == 1u32);\n" for i in range(count))
            + "return n; }\n")


def stores(count):
    return (f"global u32 cells[{count}];\n"
            "global void sum(in u32 count) { for (u32 i = 0; i < count; ++i) {\n"
            + "".join(f"cells[{i}] += i;\n" for i in range(count))
            + "} }\n")


def guards(count):
    return ("global u32 choose(in const u32 *p, in u32 index, in u32 x) {\n"
            + "".join(f"if (p[{i}] < {i + 1}u32) return {i}u32;\n" for i in range(7))
            + "switch (index) {\n"
            + "".join(f"""case {i}:
    if (x < {i + 7}u32) {{
        if (p[7] < {i + 8}u32) return {i + 11}u32;
        return {i + 30}u32;
    }}
    return {i + 60}u32;
""" for i in range(count))
            + "default: return 0u32; } }\n")


def debug_value(_):
    return "global u32 plus(in u32 n) { u32 x = n + 1u32; return x; }\n"


def main(cc, kind):
    gdb = shutil.which("gdb")
    if not gdb:
        return 77
    if kind == "debug":
        source_text, sizes, symbol = debug_value, (0, 1), "^cross::mir::count_debug_copies"
        flags = ["-target", "x86_64-unknown-linux-gnu", "-g", "-O0"]
    elif kind == "guards":
        source_text, sizes, symbol = guards, (1, 4), "RangeContext::assume_order"
        flags = ["-target", "powerpc-unknown-linux-gnu", "-O0", "-fthread-jumps"]
    elif kind == "stores":
        source_text, sizes, symbol = stores, (32, 64), "loop_pressure"
        flags = ["-target", "mips-unknown-linux-gnu", "-march=mips32r2", "-mabi=32", "-O2"]
    else:
        source_text, sizes, symbol = comparisons, (1, 32), "^cross::mir::UseLists::UseLists"
        flags = ["-target", "mips-unknown-elf", "-mprofile=vr4300-o32", "-O1"]
    totals = []
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        commands = root / "count.gdb"
        commands.write_text(f"""set pagination off
set confirm off
set $visits = 0
rbreak {symbol}[(]
commands
silent
set $visits = $visits+1
continue
end
run
printf "visits %d\\n", $visits
""")
        for count in sizes:
            if kind == "debug" and count:
                flags.append("-ftree-pre")
            source = root / "case.x"
            source.write_text(source_text(count))
            obj = root / f"count{count}.o"
            run = subprocess.run(
                [gdb, "-nx", "-batch", "-x", str(commands), "--args", cc,
                 *flags, "-w", "-c", str(source), "-o", str(obj)],
                env={**os.environ, "DEBUGINFOD_URLS": ""}, capture_output=True, text=True)
            visits = re.search(r"visits (\d+)", run.stdout)
            if not visits or not int(visits[1]):
                return 77
            if not obj.exists():
                print(run.stderr)
                return 1
            totals.append(int(visits[1]))
    print(symbol, sizes, totals)
    # The added PRE pass cannot change the straight-line function. It
    # should reuse the previous pass's count of debug value copies.
    if kind == "debug":
        return int(totals[1] > totals[0])
    # The three extra arms share seven guards. Replaying the whole
    # window of eight facts six times per arm costs 144 visits.
    if kind == "guards":
        return int(totals[1] - totals[0] >= 3 * 6 * 8)
    # With 32 live accumulators the loop is already beyond the register
    # budget. Additional rejected candidates should share the estimate.
    if kind == "stores":
        return int(totals[1] - totals[0] >= 32)
    # Other passes can run extra iterations. Even one graph per added
    # comparison is already quadratic.
    return int(totals[1] - totals[0] >= 31)


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
