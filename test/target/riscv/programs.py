# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile and run a native matrix case or the shared standalone corpus."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import shutil
import subprocess
import sys

cc, assembler, ld, bits, abi, flags, *cases, arch = sys.argv[1:]
tests = Path(__file__).resolve().parents[2]
sys.dont_write_bytecode = True
sys.path.insert(0, str(tests / "backend/native"))
from program_corpus import programs

qemu = shutil.which("qemu-riscv" + bits) or shutil.which("qemu-riscv" + bits + "-static")
if not qemu:
    print(f"missing qemu-riscv{bits}")
    sys.exit(77)
target = ["-target", f"riscv{bits}-unknown-linux-gnu", f"-march=rv{bits}imac", "-mabi=" + abi]
entry = "test_entry" if cases else "test_main"
Path("start.s").write_text(f".text\n.globl _start\n_start:\n call {entry}\n li a7,93\n ecall\n")
subprocess.run([assembler, *target, "start.s", "-o", "start.o"], check=True)


def check(source):
    name = source.relative_to(tests).with_suffix("")
    image = Path.cwd() / "-".join(name.parts)
    obj = image.with_suffix(".o")
    for cmd in ([cc, *target, *flags.split(), "-c", source, "-o", obj],
                [ld, "-e", "_start", "start.o", obj, "-o", image], [qemu, image]):
        try:
            result = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=90)
        except subprocess.TimeoutExpired:
            return f"{name} timed out in {Path(cmd[0]).name}"
        if result.returncode:
            return f"{name} {Path(cmd[0]).name} status {result.returncode} {result.stderr[:300]}"
    return None


sources = [Path(path) for path in cases] or programs(tests)
with ThreadPoolExecutor(3) as pool:
    failures = [failure for failure in pool.map(check, sources) if failure]
print(f"{len(sources)} programs, {len(failures)} failed", *failures, sep="\n")
sys.exit(bool(failures))
