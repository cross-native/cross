# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The part of an index that a loop does not change joins the base in front of it: no pass of the loop adds it."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
# The target, and the most instructions of a pass of each loop.
target, limits = {
    "x86_64": (["x86_64-linux-gnu"], {"same": 6, "narrow": 6, "table": 6, "back": 6, "spread": 9, "records": 9, "joined": 10}),
    "aarch64": (["aarch64-linux-gnu"], {"same": 7, "narrow": 7, "table": 6, "back": 6, "spread": 11, "records": 9, "joined": 8}),
    "arm": (["armv7-linux-gnueabihf"], {"same": 7, "narrow": 7, "table": 7, "back": 7, "spread": 11, "records": 9, "joined": 7}),
    "mips": (["mips-elf", "-mprofile=vr4300-o32"], {"table": 9, "back": 9, "spread": 11, "records": 12, "distant": 38, "walk": 5, "joined": 10}),
    "powerpc": (["powerpc-linux-gnu"], {"table": 8, "back": 8, "spread": 11, "records": 9, "joined": 9}),
}[arch]


def loop_length(lines):
    """The instructions of the only loop: a label up to the farthest conditional branch back to it."""
    places, code, most = {}, 0, 0
    for line in lines:
        if label := re.match(r"(\S+):", line):
            places[label[1]] = code
        elif re.match(r"\s+[a-z]", line):
            code += 1
            back = re.match(r"\s+(b\.?\w+|j\w+|cbn?z)\s+(?:.*[ ,])?([.\w]+)$", line.split("//")[0].rstrip())
            if back and back[2] in places:
                most = max(most, code - places[back[2]] + (arch == "mips"))
    return most


def check(target, limits):
    text = subprocess.check_output([cc, "-target", *target, "-O2", "-fno-eval-calls", "-fno-unroll-loops",
                                    "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
    for name, limit in limits.items():
        body = re.search(rf"^{name}:\n(.*?)^\.(size|end) {name}\b", text, re.M | re.S)[1]
        found = loop_length(body.splitlines())
        assert found and found <= limit, (name, found, body)


check(target, limits)
if arch == "arm":
    check(["thumbv6m-none-eabi"], {"walk": 4})
if arch == "mips":
    check(["mips-unknown-linux-gnu", "-march=mips32r2"], {"walk": 6})
