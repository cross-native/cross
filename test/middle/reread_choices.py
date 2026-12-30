# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A choice between two values that the condition has read needs no branch, although each side reads its value again."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"aarch64": "aarch64-linux-gnu", "arm": "armv7a-linux-gnueabihf", "x86_64": "x86_64-linux-gnu"}[arch]
branch = {"aarch64": r"(b\.\w+|cbn?z|tbn?z)\s", "arm": r"b(eq|ne|lt|le|gt|ge|hi|ls|cc|cs|mi|pl)\s", "x86_64": r"j(?!mp)\w+\s"}[arch]
text = subprocess.check_output([cc, "-target", target, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"], text=True)
for name in ("least", "fourth", "lower", "larger"):
    body = re.search(rf"^{name}:\n(.*?)^\s*\.size {name}\b", text, re.M | re.S)[1]
    assert not re.search(rf"^\t{branch}", body, re.M), body
