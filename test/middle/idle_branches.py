# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A branch whose ends meet without doing anything goes with its condition, also one that another such branch led to."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target, branch, access = {
    "x86_64": (["x86_64-linux-gnu"], r"j(?!mp)\w+ ", r".*level"),
    "aarch64": (["aarch64-linux-gnu"], r"(b\.|cbn?z|tbn?z)", r"ldr w"),
    "arm": (["armv7-linux-gnueabihf"], r"b(eq|ne|cs|cc|lo|hs|mi|pl|hi|ls|ge|lt|gt|le) ", r"ldr r\d+, ?\[r(?!13)"),
    "mips": (["mips-elf", "-mprofile=vr4300-o32"], r"b(?! )\w+ ", r"lw .*level"),
    "powerpc": (["powerpc-linux-gnu"], r"b(?!lr)\w+ ", r"lwz .*level"),
}[arch]
for level in ("-O2", "-Os"):
    text = subprocess.check_output([cc, "-target", *target, level, "-fno-eval-calls", "-S", source, "-o", "-"],
                                   text=True).replace("\t", " ")
    code = {name: re.search(rf"^{name}:\n(.*?)^\.(size|end) {name}\b", text, re.M | re.S)[1].splitlines()
            for name in ("either", "nested", "filled", "watched", "chosen", "waited")}
    count = lambda name, pattern: sum(bool(re.match(" " + pattern, line)) for line in code[name])
    for name in ("either", "nested", "watched"):
        assert count(name, branch) == 0, (level, name, code[name])
    assert count("filled", branch) <= 2, (level, code["filled"])
    assert count("watched", access) == 1, (level, code["watched"])
    assert count("waited", branch) >= 1, (level, code["waited"])
