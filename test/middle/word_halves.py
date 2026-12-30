# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""The upper word selects the signedness of the shared multiplication."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
for target, flags, cases in [
    ("mips64", ["-march=mips64r2", "-mabi=64"], {"both": "dmultu", "signed_both": "dmult"}),
    ("mips", ["-march=mips32r2", "-mabi=o32"], {"small": "multu"}),
]:
    asm = subprocess.check_output([cc, "-target", target + "-linux-gnu", *flags, "-O2",
                                   "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
    for name, op in cases.items():
        body = asm.split("\n" + name + ":\n")[1].split(".end")[0]
        assert re.findall(r"\bd?mul(?:tu?)?\b", body) == [op], name
        assert body.count("mfhi") == body.count("mflo") == 1, name
