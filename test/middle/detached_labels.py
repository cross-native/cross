# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Labels that no computed jump reaches leave the values in registers."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
target, frame = {
    "x86_64": ("x86_64-linux-gnu", r"\(%rsp\)"),
    "aarch64": ("aarch64-linux-gnu", r"\[sp"),
    "arm": ("armv7-linux-gnueabihf", r"\[(?:sp|r13)"),
    "mips": ("mips-linux-gnu", r"\(\$sp\)"),
    "powerpc": ("powerpc-linux-gnu", r"\(%r1\)"),
}[arch]
text = subprocess.check_output([cc, "-target", target, "-O2", "-S", source, "-o", "-"], text=True)
body = re.search(r"^resolved:\n(.*?)^(?:\.end|\.size)", text, re.M | re.S)[1]
assert not re.search(frame, body), body
