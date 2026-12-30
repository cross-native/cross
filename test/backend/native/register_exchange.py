# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A value that lives everywhere leaves its register to the short ones that it keeps out."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
# The function with one value too many, and the frame accesses that it may keep.
targets = {"x86_64": [("fourteen", 40, "x86_64-linux-gnu")],
           "arm": [("twelve", 52, "armv7-linux-gnueabihf"), ("twelve", 52, "armv5te-linux-gnueabi"),
                   ("twelve", 72, "armv7-linux-gnueabihf", "-mthumb")]}[arch]
for name, limit, target, *options in targets:
    for level in ("-O2", "-Os"):
        text = subprocess.check_output([cc, "-target", target, *options, level, "-S", source, "-o", "-"], text=True)
        body = re.search(rf"^{name}:\n(.*?)^\s*\.size {name}\b", text, re.M | re.S)[1]
        accesses = len(re.findall(r"\(%rsp\)|\[(?:sp|r13)\b", body))
        assert accesses <= limit, (target, options, level, accesses)
