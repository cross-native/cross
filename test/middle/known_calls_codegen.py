# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Calls through pointers with a known target are direct, and only those."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-mprofile=vr4300-o32"],
}
INDIRECT = {
    "x86_64": r"\t(?:call|jmp)q?\t\*",
    "aarch64": r"\tbl?r\s",
    "mips": r"\t(?:jalr\t|jr\t(?!\$ra|\$31))",
}


def indirect_calls(*flags):
    text = subprocess.check_output([cc, "-S", *FLAGS[arch], *flags, source, "-o", "-"], text=True)
    found = {}
    name = None
    for line in text.splitlines():
        if label := re.match(r"([A-Za-z_][\w$.]*):", line):
            name = label[1]
        elif re.match(INDIRECT[arch], line):
            found[name] = found.get(name, 0) + 1
    return found


unknown = {"unknown_arms", "unknown_index", "unknown_volatile"}
for level in ("-O1", "-O2", "-O3", "-Os", "-Oz"):
    found = {name for name in indirect_calls(level) if not name.endswith("_walk")}
    # Below -O2 the call that a null field guards stays, although unreachable,
    # and the size levels keep one helper for both records.
    assert found - {"through_local_record" if level == "-O1" else ""} == unknown, (level, found)
# Without constant propagation or without optimization the source decides.
for flags in (["-O0"], ["-O2", "-fno-tree-ccp"]):
    found = indirect_calls(*flags)
    assert len(set(found) - unknown) >= 8, (flags, found)
