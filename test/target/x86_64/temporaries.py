# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Withhold expansion temporaries while transporting arguments in three ABIs."""
from pathlib import Path
import subprocess
import sys

cc, cxx, path = sys.argv[1:]
out = Path(path)
out.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
groups = [(r,) for r in "r8 r9 r10 r11 r12 r13 r14 r15 rbx rsi rdi xmm0 xmm1 xmm2 xmm3 xmm4".split()]
groups += [("r8", "r9", "r10", "r11"), ("xmm0", "xmm1", "xmm2", "xmm3", "xmm4")]
for level in ("-O0", "-Og", "-O1", "-O2", "-O3", "-Os", "-Oz"):
    for group in groups:
        obj = out / "program.o"
        exe = out / "program"
        flags = ["-ffixed-" + reg for reg in group]
        subprocess.run([cc, "-target", "x86_64-unknown-linux-gnu", level, "-fcheck-machine-writes",
                        *flags, "-c", source, "-o", obj], check=True)
        subprocess.run([cxx, "-no-pie", obj, "-o", exe], check=True)
        result = subprocess.run([exe], timeout=10)
        assert result.returncode == 0, (level, flags, result.returncode)
