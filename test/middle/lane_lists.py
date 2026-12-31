# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A vector that a list builds lane by lane takes one shuffle, one load, or the lanes that are not in place yet, and on x86-64 interleaved pairs
rather than a rotation around every insert."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"aarch64": ["aarch64-linux-gnu"], "x86_64": ["x86_64-linux-gnu"], "x86_64_v3": ["x86_64-linux-gnu", "-march=x86-64-v3"]}
# The most instructions of each function, its return included.
limits = {
    "aarch64": dict(swizzle=2, weave=2, four=4, words=6, two=2, pairs=3, ahead=2, behind=4, indexed=5, point=3, marked=2, spread=5),
    "x86_64": dict(swizzle=2, weave=3, four=5, words=9, two=3, pairs=3, ahead=2, behind=3, indexed=3, point=6, marked=4, spread=5),
    "x86_64_v3": dict(swizzle=2, weave=2, four=4, words=7, two=3, pairs=3, ahead=2, behind=3, indexed=3, point=4, marked=4, spread=5)}
for name in ("x86_64", "x86_64_v3") if arch == "x86_64" else (arch,):
    text = subprocess.check_output([cc, "-target", *target[name], "-O2", "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
    for function, limit in limits[name].items():
        body = re.search(rf"^{function}:\n(.*?)^\.(size|end) {function}\b", text, re.M | re.S)[1]
        code = [line for line in body.splitlines() if re.match(r"\t[a-z]", line)]
        assert len(code) <= limit, f"{name} {function}: {len(code)} instructions, not {limit}\n{body}"
    # The write in between can change what the later lanes read.
    body = re.search(r"^written:\n(.*?)^\.(size|end) written\b", text, re.M | re.S)[1]
    assert not re.search(r"^\t(v?movdqu|v?movups|ldr q)", body, re.M), body
