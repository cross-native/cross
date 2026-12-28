# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The pieces of a record move between memory and the registers of a call without a stop in the frame."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-mprofile=n64", "-mabi=x32"],
    "powerpc": ["-target", "powerpc-unknown-linux-gnu"],
}
# Accesses of the frame other than saves of a general or the link register.
FRAME = {
    "x86_64": r"\tmov\w+\t.*\(%rsp\)",
    "aarch64": r"\t(?:ld|st)\w+ [sdq]\d.*\[sp",
    "mips": r"\t[ls][wd]c1\t.*\(\$sp\)",
    "powerpc": r"\t(?:lf|stf)\w+ .*\(%?r?1\)",
}


def matching(pattern, *flags):
    """The functions with a line that matches."""
    text = subprocess.check_output([cc, "-S", "-O2", *FLAGS[arch], *flags, source, "-o", "-"], text=True)
    found, name = set(), None
    for line in text.splitlines():
        if label := re.match(r"([a-z_]\w*):", line):
            name = label[1]
        elif re.search(pattern, line):
            found.add(name)
    return found


def framed(*flags):
    return matching(FRAME[arch], *flags)


KEPT = {"memory_quad", "memory_vector", "pass_on", "same", "second", "keep"}
assert not KEPT & framed(), framed()
assert KEPT & framed("-fno-tree-sra")

# A result in the same registers leaves through a jump.
if arch != "mips":
    jumps = matching(r"\t(?:jmp\t|b )_*scale(?:@PLT)?$")
    assert {"pass_on", "pass_twice"} <= jumps, jumps

# A later borrow cannot reach the next producer. Without capture
# summaries the compiler must keep the temporary across that loop.
if arch in {"x86_64", "aarch64"}:
    assert "borrowed_result" not in framed()
    assert "borrowed_result" in framed("-fno-ipa-modref")
