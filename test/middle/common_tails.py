# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""At size goals paths that end alike share the store or the call."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
TARGET = {"x86_64": "x86_64-unknown-linux-gnu", "aarch64": "aarch64-unknown-linux-gnu", "arm": "armv7-none-eabi",
          "mips": "mips-unknown-linux-gnu", "powerpc": "powerpc-unknown-linux-gnu"}[arch]
CALL = {"x86_64": r"\tcall", "aarch64": r"\tbl ", "arm": r"\tbl ", "mips": r"\tjal", "powerpc": r"\tbl "}[arch]
STORE = {"x86_64": r"\t(?:mov|add)l\t[%$]\w+, \w*\(%r(?!sp)", "aarch64": r"\tst[rp] .*\[x", "arm": r"\tstr\S* \w+, ?\[r(?!13)",
         "mips": r"\tsw\t\$\w+,\w+\(\$(?!sp)", "powerpc": r"\tstw %r\d+, ?\w+\(%r(?!1\))"}[arch]


def bodies(*flags):
    text = subprocess.check_output([cc, "-target", TARGET, "-S", "-fno-crossjumping", *flags, source, "-o", "-"], text=True)
    text = re.sub(r"^\t\.word\s\S+\s*# ", "\t", text, flags=re.M)
    return {name: re.search(rf"^{name}:\n(.*?)^(?:\.end|\.size)", text, re.M | re.S)[1] for name in ("finish", "calls")}


for level in ("-Os", "-Oz"):
    code, apart = bodies(level), bodies(level, "-fno-tree-tail-merge")
    assert len(re.findall(CALL, code["calls"])) == 1, (level, code["calls"])
    assert len(re.findall(CALL, apart["calls"])) == 4, (level, apart["calls"])
    # One store of the mode, and those of the word and of the count. AArch64
    # pairs the first and the last.
    assert len(re.findall(STORE, code["finish"])) == (2 if arch == "aarch64" else 3), (level, code["finish"])
    assert len(re.findall(STORE, apart["finish"])) == 7, (level, apart["finish"])
