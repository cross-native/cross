# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A constant argument goes to the stack without a register."""
import re
import subprocess
import sys

cc, source, _ = sys.argv[1:]


def body(abi, *flags):
    text = subprocess.check_output([cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi, "-S", *flags, source, "-o", "-"], text=True)
    return re.search(r"^constants:\n(.*?)^\.size", text, re.M | re.S)[1]


for abi, on_stack in (("sysv_abi", 6), ("ms_abi", 8)):
    code = body(abi, "-O2")
    # Both calls; one passes a value and one a constant of more than 32 bits.
    stored = re.findall(r"^\tmov[bwlq]\t\$-?\d+, \d*\(%rsp\)$", code, re.M)
    assert len(stored) == 2 * on_stack - 2, (abi, code)
    apart = body(abi, "-O2", "-fno-machine-combine")
    assert not re.search(r"^\tmov[bwlq]\t\$-?\d+, \d*\(%rsp\)$", apart, re.M), (abi, apart)
    assert len(re.findall(r"^\tpush", code, re.M)) < len(re.findall(r"^\tpush", apart, re.M)) or abi == "sysv_abi", (abi, code)
