# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A store through a variable subscript of an array member leaves the record's other members known."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-mprofile=vr4300-o32"],
}
# Loads that name no stack slot: on x86-64 any operand in memory that is not the last one.
LOAD = {
    "x86_64": r"^\t(?!lea)\w+\t[^\n]*\((?!%rsp)%[^)]*\), %|^\t(?!lea)\w+\t\w[\w.+]*\(%rip\), %|^\t(?!lea)\w+\t__cross\w+[^\n,]*, %",
    "aarch64": r"^\tldr[bh]? (?![^\n]*\[sp)",
    "mips": r"^\tl(?:[wdhb]u?|[wd]c1)\t(?![^\n]*\(\$sp\))",
}


def loads(*flags):
    """The loads of each function, by source name."""
    text = subprocess.check_output([cc, "-S", "-O2", "-fno-eval-calls", *FLAGS[arch], *flags, source, "-o", "-"],
                                   text=True)
    bodies = re.findall(r"^(?:__cross_static_\d+_)?((?:once|twice)_\w+):\n(.*?)^\.size", text, re.M | re.S)
    return {name: len(re.findall(LOAD[arch], body, re.M)) for name, body in bodies}


found = loads()
assert len(found) == 18, found
assert all(count == 1 for name, count in found.items() if name.startswith("once_")), found
assert all(count == 2 for name, count in found.items() if name.startswith("twice_")), found
loose = loads("-fno-strict-aliasing")
assert loose["once_first"] == loose["once_object"] == 2, loose
