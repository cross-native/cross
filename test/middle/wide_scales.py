# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A pair of words times 2^s (2^k + 1) or 2^s (2^k - 1) takes shifts and one sum where a long product is slow."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
# The target, what multiplies, functions without it, and the most
# instructions of by3.
targets = {
    "arm": [(["-target", "armv4t-none-eabi"], "mul|mla|umull", ("by3", "by5", "by7", "by31", "by65537"), 5),
            (["-target", "thumbv6m-none-eabi"], "muls", ("by3", "by5", "by7", "by10", "by31", "by65537", "from_word"), 9)],
    "mips": [(["-mprofile=ps1"], "multu?", ("by3", "by5", "by7", "by10", "by31", "by65537", "from_word"), 10)],
    "powerpc": [(["-target", "powerpc-unknown-linux-gnu"], "mul\\w+", ("by3", "by5", "by7", "by10", "by31", "by65537"), 5)],
    "riscv": [(["-target", "riscv32-unknown-linux-gnu"], "mul\\w*", ("by3", "by5", "by7", "by31"), 9)],
}[arch]
for flags, product, without, most in targets:
    text = subprocess.check_output([cc, *flags, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"], text=True)
    for name in without:
        body = re.search(rf"^{name}:\n(.*?)^\s*\.(size|end) {name}\b", text, re.M | re.S)[1]
        work = re.findall(r"^\t([a-z][\w.]*)", body, re.M)
        assert not any(re.fullmatch(product, op) for op in work), body
        assert name != "by3" or len(work) <= most, body
    assert re.search(rf"^\t({product})\s", re.search(r"^by100:\n(.*?)^\s*\.(size|end) by100\b", text, re.M | re.S)[1], re.M)
