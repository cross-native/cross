# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A returned call result dies early only at the first of four sites."""
import subprocess
import sys

cc, source, arch = sys.argv[1:]
target = arch + ("-unknown-linux-gnu" if arch == "x86_64" else "-none-elf")


def decisions(level, *flags):
    args = [cc, "-target", target, level, "-fno-eval-calls", *flags,
            "--print-inlining", "-S", source, "-o", "-"]
    result = subprocess.run(args, text=True, capture_output=True, check=True)
    calls = [line.split("\t") for line in result.stderr.splitlines()
             if line.startswith("inline-call\tcollect\t")]
    return [row[6] for row in sorted(calls, key=lambda r: int(r[3]))
            if row[2].endswith("_record")]


for level in ("-O2", "-O3"):
    assert decisions(level) == ["taken"] + ["outside-loop"] * 3
    assert decisions(level, "-fno-inline") == ["disabled"] * 4
    assert "taken" not in decisions(level, "-finline-group-growth=0")
    for control in ("-finline-growth-outside-loops=8", "-finline-callee-growth=14",
                    "-finline-limit=36", "-fno-tree-copy-prop"):
        assert decisions(level, control) == ["outside-loop"] * 4, (level, control)
for level in ("-Os", "-Oz"):
    assert "taken" not in decisions(level)
