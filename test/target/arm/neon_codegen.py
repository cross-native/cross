# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check integer and floating vector legality in both states."""

from pathlib import Path
import re
import subprocess
import sys

cc, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(parents=True, exist_ok=True)
src = work / "vectors.x"
src.write_text("""
typedef u32 W [[vector_size(16)]];
typedef u8 B [[vector_size(8)]];
typedef f32 F [[vector_size(16)]];
typedef f64 D [[vector_size(16)]];
global W add_words(W a, W b) { return a + b; }
global B add_bytes(B a, B b) { return a + b; }
global F product(F a, F b) { return a * b; }
global D doubles(D a, D b) { return a * b; }
global W divide(W a, W b) { return a / b; }
global W update(W v, u32 x, u32 n) { v[n] = x; v[3] += x; return v; }
""")
for mode in ("-marm", "-mthumb"):
    for flags in ([], ["-mneon"], ["-mneon", "-ffast-math"]):
        asm = work / ("vectors" + mode + "".join(flags) + ".s")
        subprocess.run([cc, "-target", "arm-linux-gnueabihf", "-mabi=aapcs_vfp", mode, "-O2",
                        "-fcheck-machine-writes", *flags, "-S", src, "-o", asm], check=True)
        text = asm.read_text()
        for pattern, expected in [
            (r"vadd\.i32\s+q", bool(flags)), (r"vadd\.i8\s+d", bool(flags)),
            (r"vmul\.f32\s+[qd]", "-ffast-math" in flags), (r"vmul\.f64\s+q", False),
        ]:
            assert bool(re.search(pattern, text)) == expected, (mode, flags, pattern, text)
