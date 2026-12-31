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
