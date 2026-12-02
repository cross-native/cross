# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import re
import subprocess
import sys
from pathlib import Path

cc, cxx, abi, arch, directory = sys.argv[1:]
directory = Path(directory)
directory.mkdir(parents=True, exist_ok=True)
fixture = Path(__file__).with_suffix(".x")
args = [cc, "-O2", "-fno-eval-calls", "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi",
        f"-march={arch}", *{"sysv": ["-DTEST_SYSV"], "win64": ["-DTEST_WIN64"], "cross": []}[abi]]
asm = subprocess.check_output([*args, "-S", fixture, "-o", "-"], text=True)

def body(name):
    return asm.split(f"\n{name}:\n", 1)[1].split(f"\n.size {name},", 1)[0]

if abi == "sysv":
    for name in ("pair_left", "pair_right", "pair_signed"):
        assert not re.search(r"\(%r(?:sp|bp)\)", body(name)), body(name)
if arch == "x86-64-v3":
    assert "rorxq" in body("field"), body("field")
assert "rorxq" not in body("filled_field"), body("filled_field")
obj, exe = directory / "pairs.o", directory / "pairs"
subprocess.run([*args, "-c", fixture, "-o", obj], check=True)
if arch == "x86-64-v3" and "bmi2" not in Path("/proc/cpuinfo").read_text().split():
    sys.exit(77)
subprocess.run([cxx, "-std=c++17", fixture.with_suffix(".cpp"), obj, "-o", exe], check=True)
subprocess.run([exe], check=True)
