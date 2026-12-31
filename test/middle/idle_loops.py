# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A loop whose results nothing reads goes only when it has no other effect and is certain to end."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target, branch = {
    "x86_64": (["x86_64-linux-gnu"], r"j\w+ "),
    "aarch64": (["aarch64-linux-gnu"], r"(b |b\.|cbn?z|tbn?z)"),
    "arm": (["armv7-linux-gnueabihf"], r"b(eq|ne|cs|cc|lo|hs|mi|pl|hi|ls|ge|lt|gt|le)? "),
    "mips": (["mips-elf", "-mprofile=vr4300-o32"], r"(b\w*|j) "),
    "powerpc": (["powerpc-linux-gnu"], r"b(?!lr)\w* "),
}[arch]
idle = {"counted", "nested", "copied", "threes", "passed", "walked"}
kept = {"summed", "found", "last", "watched", "waited", "endless", "twos", "linked"}


def branches(*flags):
    text = subprocess.check_output([cc, "-target", *target, "-fno-eval-calls", "-fno-merge-function-tails", *flags,
                                    "-S", source, "-o", "-"], text=True).replace("\t", " ")
    return {name: sum(bool(re.match(" " + branch, line)) for line in
                      re.search(rf"^{name}:\n(.*?)^\.(size|end) {name}\b", text, re.M | re.S)[1].splitlines())
            for name in idle | kept}


for level in ("-O1", "-O2", "-Os"):
    found = branches(level)
    assert {name for name in found if not found[name]} == idle, (level, found)
# Where overflow wraps, a signed counter can miss its limit.
found = branches("-O2", "-fwrapv")
assert found["passed"] and not found["counted"] and not found["walked"], found
found = branches("-O2", "-fno-tree-dce")
assert all(found[name] for name in ("counted", "nested", "threes")), found
