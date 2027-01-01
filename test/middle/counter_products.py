# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A matrix column with a runtime pitch advances by adds, including the unrolled lanes."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
target = {
    "aarch64": ["aarch64-linux-gnu"],
    "x86_64": ["x86_64-linux-gnu"],
    "mips": ["mips-elf", "-mprofile=vr4300-o32"],
    "powerpc": ["powerpc-linux-gnu"],
}[arch]
source = Path(__file__).with_suffix(".x")
for unroll in (False, True):
    flags = [] if unroll else ["-fno-unroll-loops"]
    text = subprocess.check_output([cc, "-target", *target, "-O2", "-fno-eval-calls", *flags,
                                    "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
    body = re.search(r"^column:\n(.*?)^\.(size|end) column\b", text, re.M | re.S)[1]
    # A scalar remainder may compute its starting column index once.
    assert len(re.findall(r"^\s+(?:i?mul\w*|madd\w*)\s", body, re.M)) <= int(unroll), body
    # A 24-byte record cannot use a power-of-two scale. The callee
    # changes the base pointer on each iteration, so only carry the offset.
    if arch in ("aarch64", "x86_64", "mips"):
        walk = re.search(r"^walk:\n(.*?)^\.(size|end) walk\b", text, re.M | re.S)[1]
        assert not re.search(r"^\s+(?:i?mul\w*|[us]?madd\w*)\s", walk, re.M), walk
        assert re.search(r"^\s+add\w*\s+.*\b24\b", walk, re.M), walk

    if not unroll:
        # The step can be computed once per row. Only inspect the
        # innermost loop, which folds the offsets with XOR.
        grid = re.search(r"^grid:\n(.*?)^\.(size|end) grid\b", text, re.M | re.S)[1]
        def inner(body, pattern):
            labels, loops = {}, []
            lines = body.splitlines()
            for pos, line in enumerate(lines):
                if line.endswith(":"):
                    labels[line[:-1]] = pos
                back = re.match(r"\s+(?:j|b|cb)[.\w]+\s+.*?(\.[\w.$]+)$", line)
                if back and back[1] in labels:
                    part = lines[labels[back[1]]:pos]
                    if any(re.match(pattern, item) for item in part):
                        loops.append(part)
            assert loops, body
            return sum(bool(re.match(r"\s+(?:i?mul\w*|[us]?madd\w*|mflo)\s", item))
                       for item in min(loops, key=len))

        assert inner(grid, r"\s+(?:xor|eor)") == 0, grid
        if arch == "x86_64":
            biased = re.search(r"^biased:\n(.*?)^\.size biased\b", text, re.M | re.S)[1]
            assert inner(biased, r"\s+xor") == 0, biased
            plane = re.search(r"^plane:\n(.*?)^\.size plane\b", text, re.M | re.S)[1]
            assert inner(plane, r"\s+imull") == 1, plane
