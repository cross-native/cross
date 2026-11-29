# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the inline decisions, the reported byte boundary and the ELF sizes."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, target, output = sys.argv[1:]
source = Path(__file__).with_name("inline_group_growth.x")
flags = ["-target", target, "-O2", "-fno-eval-calls", "-fno-inline-functions-called-once",
         "-finline-growth-outside-loops=1000", "-fprofile-sample-use=" + str(source.with_suffix(".prof"))]


def compile(mode, budget, report=True):
    command = [cc, mode, *flags, "-finline-group-growth=" + str(budget)]
    if report:
        command.append("--print-inlining")
    result = subprocess.run([*command, source, "-o", output], check=True, capture_output=True)
    assert not result.stdout
    return Path(output).read_bytes(), [line.split("\t") for line in result.stderr.decode().splitlines()]


obj, floor = compile("-c", 0)
plain, quiet = compile("-c", 0, False)
assert not quiet and plain == obj
_, assembly_report = compile("-S", 0)
assert assembly_report == floor
calls = [row for row in floor if row[0] == "inline-call"]
chosen, = [r for r in calls if r[1:3] == ["later", "expand"]]
assert int(chosen[3]) == 15 and int(chosen[4]) > 0 and int(chosen[5]) > 0
assert chosen[6:8] == ["budget", "hot"], chosen
assert len([r for r in calls if r[1:3] == ["earlier", "expand"]]) == 1
assert all(r[2] != "required_expand" for r in calls)
budget = int(chosen[4])
obj, report = compile("-c", budget)
chosen, = [r for r in report if r[1:3] == ["later", "expand"]]
assert chosen[6] == "taken"
rows = {r[1]: (int(r[2]), int(r[3])) for r in report if r[0] == "inline-function"}
assert "expand" in rows and all(size > 0 for estimate, size in rows.values())
reader = shutil.which("llvm-readelf") or shutil.which("readelf")
if reader:
    symbols = subprocess.check_output([reader, "-sW", output], text=True)
    sizes = {v[7]: int(v[2], 0) for line in symbols.splitlines() if len(v := line.split()) >= 8
             and v[3] == "FUNC" and v[6] != "UND"}
    assert {n: size for n, (_, size) in rows.items()} == sizes

invalid = subprocess.run([cc, "-E", "--print-inlining", source], capture_output=True)
assert invalid.returncode and b"--print-inlining requires -S or -c" in invalid.stderr
