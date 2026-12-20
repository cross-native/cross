# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import re
import subprocess
import sys


for target in ("x86_64-unknown-linux-gnu", "aarch64-none-elf",
               "mips-unknown-elf", "mipsel-unknown-elf"):
    if not target.startswith(sys.argv[3]):
        continue
    cpu = ["-march=vr4300", "-mabi=o32"] if target.startswith("mips") else []
    # Use a range long enough to resist ordinary peeling at both levels.
    for level in ("-O2", "-O3"):
        ir = subprocess.check_output(
            [sys.argv[1], "-target", target, *cpu, level, "-emit-llvm", sys.argv[2], "-o", "-"],
            text=True)
        fill = ir.split('@"fill_bytes"(', 1)[1].split("\n}", 1)[0]
        observed = ir.split('@"observed_bytes"(', 1)[1].split("\n}", 1)[0]
        assert "br i1 " not in fill and "call " not in fill and "store " in fill, (target, level, fill)
        assert "br i1 " in observed and "store volatile " in observed, (target, level, observed)
    for option in ("-ftree-loop-distribute-patterns", "-fno-tree-loop-distribute-patterns"):
        flags = ["-target", target, *cpu, "-O2", option, "-fno-peel-loops",
                 "-fno-tree-loop-vectorize", "-fno-unroll-loops"]
        ir = subprocess.check_output(
            [sys.argv[1], *flags, "-emit-llvm", sys.argv[2], "-o", "-"], text=True)
        bodies = dict(re.findall(r'^define +void @"(\w+)"\([^\n]*\{\n(.*?)^\}', ir, re.M | re.S))
        for name in ("fill_bytes", "fill_halves", "fill_words", "fill_longs",
                     "large_range", "observed", "sequence", "strided", "records"):
            body = bodies[name]
            filled = name.startswith("fill_") and not option.startswith("-fno-")
            if ("br i1 " in body) == filled or "call " in body or "store " not in body:
                raise AssertionError((flags, name, body))
        assert "store volatile " in bodies["observed"]
        assert "store " not in bodies["no_trips"]
