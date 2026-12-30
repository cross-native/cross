# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A shift confined to one word needs no runtime choice of words."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
targets = {
    "arm": ["-target", "armv7-linux-gnueabihf"],
    "mips": ["-target", "mips-linux-gnu", "-march=mips32r2"],
    "powerpc": ["-target", "powerpc-linux-gnu"],
}

assembly = subprocess.check_output([cc, *targets[arch], "-O2", "-fno-eval-calls",
                                    "-S", source, "-o", "-"], text=True)
bodies = dict(re.findall(r"^([a-z]\w*):\n(.*?)^(?:\.end|\.size)", assembly, re.M | re.S))

# Include the return and any moves at the argument and result boundaries.
for name, limit in (("first_word", 9), ("second_word", 6), ("masked_word", 6), ("checked_word", 14)):
    words = re.findall(r"^\t[a-z]\w*", bodies[name], re.M)
    assert len(words) <= limit, (name, len(words))

# The upper word contributes just one byte to the shifted product.
swap, limit = {"arm": ("rev", 1), "mips": ("wsbh", 1), "powerpc": ("rlwimi", 2)}[arch]
assert len(re.findall(r"^\t" + swap + r"\b", bodies["swapped_scale"], re.M)) <= limit

# A MIPS branch can test the differences without setting two booleans.
if arch == "mips":
    for name in ("equal_fields", "different_fields"):
        assert not re.search(r"^\tslti?u\b", bodies[name], re.M), name
