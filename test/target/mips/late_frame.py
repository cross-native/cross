# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import re
import subprocess
import sys

cc, source, output = sys.argv[1:]
output = Path(output)
output.mkdir(parents=True, exist_ok=True)

for cpu in ("r3000", "vr4300", "mips32r2", "mips32r6"):
    for arch in ("mips", "mipsel"):
        obj = output / f"{cpu}-{arch}.o"
        result = subprocess.run(
            [cc, "-c", "-g", "-O2", "-fno-eval-calls", "-funwind-tables",
             f"-target={arch}-unknown-elf", f"-march={cpu}", "-mabi=o32",
             "--print-machine-after=final", source, "-o", obj],
            check=True, capture_output=True, text=True)
        headings = result.stderr.split("# Machine IR after final\n")
        frame = next(text for text in headings if re.match(r"function \S+_aligned_vla\n", text))
        for form in (
            "frame-addresses local", "unwind(cfa-register", "mips.control.and",
            "mips.control.beq", "mips.control.sltiu", "mips.control.break",
            "mips.control.sw", "unwind(restore 31", "delay-slot mips.control.nop",
            "mips.control.muhu" if cpu == "mips32r6" else "mips.control.mfhi",
        ):
            assert form in frame, f"{cpu}/{arch}: missing {form}"
        rows = subprocess.check_output(["llvm-dwarfdump", "--eh-frame", obj], text=True)
        assert "DW_CFA_def_cfa_register:" in rows, f"{cpu}/{arch}: missing CFA anchor"
        assert "DW_CFA_restore: RA_64" in rows, f"{cpu}/{arch}: missing RA restore"
