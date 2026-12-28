# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A private function computes no result that no call reads."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-mprofile=vr4300-o32"],
}


def multiplies(*flags):
    """The functions with a multiplication, by source name."""
    # Keep the callers of unread and read_once separate for result liveness.
    text = subprocess.check_output([cc, "-S", "-O2", "-fno-eval-calls", "-fno-merge-functions",
                                    *FLAGS[arch], *flags, source, "-o", "-"], text=True)
    found = set()
    name = None
    for line in text.splitlines():
        if label := re.match(r"(?:__cross_static_\d+_)?([a-z]\w*):", line):
            name = label[1]
        elif re.match(r"\tv?[fi]?mult?[a-z.]*\s", line):
            found.add(name)
    return found


assert not {"unread", "unread_paths"} & multiplies(), multiplies()
assert "read_once" in multiplies()
for flags in (["-fno-ipa-ra"], ["-fno-private-abi"]):
    assert {"unread", "unread_paths", "read_once"} <= multiplies(*flags), (flags, multiplies(*flags))
