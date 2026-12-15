# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Exercise fixed-address and position-independent ELF jump tables."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output = sys.argv[1:]
tests = Path(__file__).resolve().parents[2]
directory = Path(output)
directory.mkdir(exist_ok=True)
for flags in ([], ["-fpie"], ["-fpic"], ["-fno-fold-memory-operands"], ["-fno-jump-tables"]):
    cmd = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-O2",
           "-fcheck-machine-writes", *flags, tests / "language/switch/tables.x"]
    asm = subprocess.check_output([*cmd, "-S", "-o", "-"], text=True)
    absolute = re.search(r"jmp\s+\*\.\S+\.jump\.table\.\d+\(,%\w+,8\)", asm)
    if not flags:
        assert absolute and re.search(r"\.p2align 3\n.*jump\.table\.\d+:\n\s*\.quad ", asm), asm
    elif "-fno-jump-tables" in flags:
        assert "jump.table" not in asm
    else:
        assert not absolute and re.search(r"\.long .*[-].*jump\.table", asm), asm
    obj, exe = directory / "test.o", directory / "test"
    subprocess.run([*cmd, "-c", "-o", obj], check=True)
    link = "-pie" if "-fpie" in flags or "-fpic" in flags else "-no-pie"
    subprocess.run([cxx, link, "-DCROSS_ENTRY=test_entry", tests / "support/native_entry.cpp",
                    obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
