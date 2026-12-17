# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Exercise destructive dword ties with live inputs and conditional edges."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, directory, abi = sys.argv[1:]
out = Path(directory)
out.mkdir(exist_ok=True)
source = Path(__file__).with_suffix(".x")
runner = source.parents[2] / "support/native_entry.cpp"
pressure = ["-ffixed-" + r for r in ("r15", "r14", "r13", "r12", "rbx", "rbp", "rdi", "rsi")]


def check(level, flags, constrained):
    cmd = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi, "-fcheck-machine-writes",
           *(["-DTEST_WIN64"] if abi == "ms_abi" else []), level, *flags,
           *(pressure if constrained else []), source]
    asm = subprocess.check_output([*cmd, "-S", "-o", "-"], text=True)

    def body(name):
        return asm.split("\n" + name + ":\n")[1].split("\n.size " + name + ",")[0]

    if constrained and level == "-O2" and "-fno-cprop-registers" not in flags:
        # Pressure can cause the wide index to be colored before the mask.
        code = body("combine")
        mask = re.search(r"\tandl\s+\$23, (%\w+)", code)
        assert mask, code
        if not flags:
            assert not re.search(r"\tmovl\s+%\w+, " + mask[1] + r"\n$", code[:mask.start()]), code
        else:
            assert re.match(r"\n\tmovl\s+" + mask[1] + ",", code[mask.end():]), code

    obj, exe = out / "check.o", out / "check"
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", "-DCROSS_ENTRY=check_edges", runner, obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)


for constrained in (False, True):
    for level in ("-O0", "-O2", "-Os"):
        check(level, [], constrained)
    for flag in ("-fno-peephole2", "-fno-cprop-registers"):
        check("-O2", [flag], constrained)
