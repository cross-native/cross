# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""One borrow connects the words of a 64-bit negation."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
# Thumb-1 has no reverse subtraction for the high word.
targets = {
    "arm": {"armv7-none-eabi": 2, "thumbv7m-none-eabi": 2, "thumbv6m-none-eabi": 4},
    "powerpc": {"powerpc-linux-gnu": 2},
}[arch]

for target, limit in targets.items():
    assembly = subprocess.check_output([cc, "-target", target, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"],
                                       text=True)
    bodies = dict(re.findall(r"^([a-z]\w*):\n(.*?)^(?:\.end|\.size)", assembly, re.M | re.S))
    code = re.findall(r"^\t[a-z]\w*.*", bodies["negated"], re.M)
    assert len(code) == limit + 1, (target, code)
