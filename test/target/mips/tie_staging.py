# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""A tied unary operation can require a copy of a still-live input."""
from pathlib import Path
import re
import subprocess
import sys

compiler, source = sys.argv[1:]
for target, abi, cpu in (("mips", "o32", "mips32r6"), ("mips64", "n64", "mips64r6")):
    assembly = subprocess.check_output(
        [compiler, "-S", "-Og", "-target", target + "-unknown-elf", "-mabi=" + abi,
         "-march=" + cpu, "-ffp-contract=off", source, "-o", "-"], text=True)
    assert re.search(r"\tmove\t(\$\w+),\$\w+\n\tnot\t\1\n", assembly), Path(source).name
    chain = re.search(r"\tmove\t(\$\w+),\$\w+\n\tmove\t(\$\w+),\1\n\tnot\t\2\n", assembly)
    assert chain is None, chain.group()
