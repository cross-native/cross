# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A record copied for its fields moves field by field, never through the frame."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-mprofile=vr4300-o32"],
    "powerpc": ["-target", "powerpc-unknown-linux-gnu"],
}
FRAME = {"x86_64": r"%[re][sb]p\b", "aarch64": r"\bsp\b", "mips": r"\$(sp|29)\b", "powerpc": r"\(1\)|\br?1, ?-"}


def framed(*flags):
    """The functions that touch the stack."""
    text = subprocess.check_output([cc, "-S", "-O2", *FLAGS[arch], *flags, source, "-o", "-"], text=True)
    found, name = set(), None
    for line in text.splitlines():
        if label := re.match(r"([a-z]\w*):", line):
            name = label[1]
        elif re.match(r"\t[a-z]", line) and re.search(FRAME[arch], line):
            found.add(name)
    return found


KEPT = {"multiply_fields", "dot_fields", "edit_fields", "element_fields", "carried_fields", "change_parameter"}
if arch != "powerpc":  # Its unaligned floats reach the floating registers through the frame.
    KEPT.add("loose_fields")
if arch in {"x86_64", "aarch64"}:
    KEPT.update(("exchange_fields", "read_lanes"))
assert not KEPT & framed(), framed()
assert KEPT & framed("-fno-tree-sra")
