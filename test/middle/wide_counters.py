# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A 32-bit counter that indexes memory is kept at pointer width: no pass of the loop extends it, and the loop keeps its test at the end."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
assert arch == "x86_64"
source = Path(__file__).with_suffix(".x")
text = subprocess.check_output([cc, "-target", "x86_64-linux-gnu", "-O2", "-fno-eval-calls", "-fno-unroll-loops",
                                "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
for name in ("plain", "shifted", "strided", "backward", "numbered", "far"):
    body = re.search(rf"^{name}:\n(.*?)^\.size {name}\b", text, re.M | re.S)[1]
    loop = re.search(r"^(\S+):\n((?:(?!\S+:\n).*\n)*?)\s+j\w+\s+\1$", body, re.M)
    assert loop, (name, body)
    assert "movslq" not in loop[2] and "jmp" not in body, (name, body)
body = re.search(r"^find:\n(.*?)^\.size find\b", text, re.M | re.S)[1]
assert "movslq" not in body.split(".p2align")[1], body
