# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""An interpreter's handler that tests the result of a call goes on to the next handler without a jump in between."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"aarch64": "aarch64-linux-gnu", "x86_64": "x86_64-linux-gnu"}[arch]
jump = {"aarch64": r"b\s", "x86_64": r"jmp\s+[^*\s]"}[arch]
dispatch = {"aarch64": r"br\s", "x86_64": r"jmp\s+\*"}[arch]
text = subprocess.check_output([cc, "-target", target, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"], text=True)
body = re.search(r"^run:\n(.*?)^\s*\.size run\b", text, re.M | re.S)[1]
for name in ("op_a", "op_b", "op_c", "op_d"):
    after = body[re.search(rf"\b{name}\b", body).end():]
    way = after[:re.search(rf"^\t{dispatch}", after, re.M).start()]
    assert not re.search(rf"^\t{jump}", way, re.M), way
