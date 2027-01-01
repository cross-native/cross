# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the compiler, assembler and linker with both address models."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, assembler, ld, bits, _ = sys.argv[1:]
qemu = shutil.which("qemu-riscv" + bits) or shutil.which("qemu-riscv" + bits + "-static")
root = Path(__file__).resolve().parent


def run(*cmd):
    return subprocess.run(cmd, check=True, capture_output=False, timeout=45)


for model, system in (("medlow", "elf"), ("medany", "linux-gnu")):
    target = ["-target", f"riscv{bits}-unknown-{system}", f"-march=rv{bits}imac"]
    for source, entry in ((root / "word.x", "test_main"), (root / "../../language/switch/tables.x", "test_entry")):
        Path("start.s").write_text(f".text\n.globl _start\n_start:\n call {entry}\n li a7,93\n ecall\n")
        run(assembler, *target, "start.s", "-o", "start.o")
        for level in ("O0", "O1", "O2", "O3", "Os", "Oz"):
            opts = [*target, "-" + level, "-mcmodel=" + model, "-fcheck-machine-writes", "-g"]
            run(cc, *opts, "-c", source, "-o", "test.o")
            run(ld, "-e", "_start", "start.o", "test.o", "-o", "test")
            if qemu:
                run(qemu, "./test")
            if level == "O2":
                run(cc, *opts, "-S", source, "-o", "test.s")
                text = Path("test.s").read_text()
                if entry == "test_main":
                    assert ("%hi(" if model == "medlow" else "%pcrel_lo(") in text
                else:
                    assert ".table." in text
                assert ".cfi_startproc" in text and ".loc " in text
if not qemu:
    print("missing qemu-riscv" + bits)
    sys.exit(77)
