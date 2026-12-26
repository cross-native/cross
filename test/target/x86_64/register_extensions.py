#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import re
import subprocess
import sys

cc, cxx, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
driver = out / "driver.cpp"
driver.write_text('extern "C" int test_entry();\nint main() { return test_entry(); }\n')
for level in ("O2", "O3", "Os", "Oz"):
    asm = out / f"{level}.s"
    subprocess.run([cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi",
                    "-" + level, "-fno-eval-calls", "-S", source, "-o", asm], check=True)
    program = asm.read_text()
    for name, mnemonic in (("scan_bytes", "movzbl"), ("scan_words", "movzwl"),
                           ("rotate_mask", "movzwl")):
        body = program.split(f"\n{name}:\n", 1)[1].split(f".size {name},", 1)[0]
        if re.search(rf"^\s*{mnemonic}\s+%", body, re.M):
            raise RuntimeError(f"{name} at {level} re-extends a register after the loaded test")
    binary = out / level
    subprocess.run([cxx, driver, asm, "-o", binary], check=True)
    subprocess.run([binary], check=True)
