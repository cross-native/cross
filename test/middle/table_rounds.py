# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A loop's test takes no expressions from both sides that lack registers there."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
TARGET, FRAME = {
    "aarch64": ("aarch64-unknown-linux-gnu", r"\[(?:sp|x29)"),
    "arm": ("armv7-none-eabi", r"\[r13"),
}[arch]
# All sixteen bytes before the test took 45 and 55 accesses on ARM.
LIMITS = {"aarch64": {"-O2": 4, "-Os": 2}, "arm": {"-O2": 16, "-Os": 32}}[arch]
for level, limit in LIMITS.items():
    text = subprocess.check_output([cc, "-target", TARGET, level, "-S", source, "-o", "-"], text=True)
    body = text.split("\nrounds:\n")[1].split("\n.size")[0]
    count = len(re.findall(FRAME, body))
    assert count <= limit, (level, count, body)
