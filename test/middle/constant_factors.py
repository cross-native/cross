# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Products, shifts, negations and sums that scale one value by constants take one product."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"aarch64": "aarch64-linux-gnu", "x86_64": "x86_64-linux-gnu"}[arch]
without = ("power", "minus", "itself", "nothing")
for level in ("-O2", "-Os"):
    text = subprocess.check_output([cc, "-target", target, level, "-fno-eval-calls", "-S", source, "-o", "-"], text=True)
    for name in re.findall(r"runtime_only\]\] global \w+ (\w+)", source.read_text()):
        if name in ("overflow", "shared", "narrow"):
            continue
        body = re.search(rf"^{name}:\n(.*?)^\.(size|end) {name}\b", text, re.M | re.S)[1]
        work = [op for op in re.findall(r"^\t([a-z]\w*)", body, re.M) if not re.match(r"ret|mov|xchg|xorl", op)]
        products = sum(op in ("imulq", "imull", "mul", "madd", "msub") for op in work)
        # AArch64 forms some products from shifted operands.
        assert products <= (name not in without), body
        assert len(work) <= (0 if name in ("itself", "nothing") else 1 if products or arch == "x86_64" else 3), body
