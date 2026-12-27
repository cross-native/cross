# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Calls that pay for their own replacement leave room for later growth."""

from collections import Counter
from pathlib import Path
import subprocess
import sys

cc, target, path = sys.argv[1:]
source = Path(path)
vr4300 = target.startswith("mips")
abi = ["-mprofile=vr4300-o32"] if vr4300 else ["-target", target]

# A four-float record travels in four pieces on AArch64 and two on the
# other two interfaces. Match the price of the call and all three records,
# then add one operation. Either run alone can exhaust the O2 budget.
wide = target.startswith("aarch64")
repeat = 32 if wide else 60
lane = "a.{0} * b.{0} + a.{0}" + (" + b.{0} + a.{0}" if wide else "")
xyz = ", ".join(lane.format(field) for field in "xyz")
calls = "\n".join(f"    a = {name}(a, b);" for name in ("equal", "larger") for _ in range(repeat))
scalar_calls = "    a = scalar(a, b);\n" * 100
source.write_text(f"""
struct W {{ f32 x, y, z, w; }};
static inline struct W equal(struct W a, struct W b) {{
    return (struct W){{{xyz}, a.w * b.w}};
}}
static inline struct W larger(struct W a, struct W b) {{
    return (struct W){{{xyz}, a.w * b.w + a.w}};
}}
global struct W apply(struct W a, struct W b) {{
{calls}
    return a;
}}
static inline f32 scalar(f32 a, f32 b) {{ return (a * b + b) * b + b; }}
global f32 control(f32 a, f32 b) {{
{scalar_calls}
    return a;
}}
""")


def check(free, *flags):
    result = subprocess.run(
        [cc, *abi, "-O2", *flags, "-fno-eval-calls", "-fcheck-machine-writes", "--print-inlining",
         "-S", source, "-o", source.with_suffix(".s")],
        check=True, capture_output=True, text=True,
    )
    decisions = Counter()
    for line in result.stderr.splitlines():
        row = line.split("\t")
        if row[0] != "inline-call" or row[6] not in ("taken", "expansion"):
            continue
        callee = row[2].rsplit("_", 1)[-1]
        assert int(row[8]) - int(row[9]) == {"equal": 0, "larger": 4, "scalar": 0}[callee], row
        decisions[callee, row[6]] += 1
    assert decisions["scalar", "expansion"] > 0, decisions
    if free:
        assert decisions["equal", "taken"] == repeat, decisions
        assert 0 < decisions["larger", "taken"] < repeat, decisions
    else:
        assert decisions["equal", "expansion"] > 0, decisions
        assert decisions["larger", "taken"] == 0, decisions
    assert decisions["larger", "expansion"] > 0, decisions


check(not vr4300)
if not vr4300:
    check(False, "-finline-limit=48")
    check(False, "-fno-tree-slp-vectorize")
