# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check byte-index reassociation and static table loads under pressure."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, directory, abi = sys.argv[1:]
out = Path(directory)
out.mkdir(exist_ok=True)
source = Path(__file__).with_suffix(".x")
runner = source.parents[2] / "support/native_entry.cpp"
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi, "-fcheck-machine-writes"]
pressure = ["-ffixed-" + r for r in ("rbx", "r12", "r13", "r14", "r15", "rbp", "rdi", "rsi")]


def check(level, flags, reuse, symbolic):
    obj, exe = out / "check.o", out / "check"
    cmd = [*args, level, *flags, source]
    result = subprocess.run([*cmd, "--print-machine-after=fold-indexed-addresses",
                             "-S", "-o", "-"], text=True, capture_output=True, check=True)
    body = result.stdout.split("\nrotate:\n")[1].split("\n.size rotate,")[0]
    direct = re.search(r"\tmovl\s+\w+_(?:entries|bonus)\(,%\w+,4\),", body)
    assert bool(direct) == symbolic, body
    if reuse is not None:
        ir = result.stderr.split("function inspect\n")[1].split("function check_indices\n")[0]
        # Only the wide sum may use the same base as the final load.
        bases = re.findall(r":i8 = x86.indexed.load (%\d+):i64,", ir)
        assert len(bases) == 3 and bases[1] != bases[2] and (bases[0] == bases[2]) == reuse, ir
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=check_indices", runner, obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)


for level in ("-O1", "-O2", "-O3", "-Os", "-Oz"):
    speed = level in ("-O1", "-O2", "-O3")
    # Size goals keep the symbol at its use as an indexed displacement.
    symbolic = level != "-O1"
    check(level, [], speed, symbolic)
    check(level, pressure, speed, symbolic)
check("-O1", [*pressure, "-ffold-memory-operands"], True, True)
for flag in ("-fPIC", "-fPIE", "-mcmodel=large", "-mcmodel=medium",
             "-fno-fold-memory-operands", "-fno-combine-addresses"):
    check("-O2", [*pressure, flag], None, False)
