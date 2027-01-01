# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Pass arguments both ways through a freestanding Mach-O executable."""
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode = True
from objects import run

cc, linker = sys.argv[1:3]
here = Path(__file__).resolve().parent
if not all(shutil.which(tool) for tool in ("clang", "ld64.lld", "qemu-aarch64")):
    sys.exit(77)

clang = ["clang", "-O2", "-ffreestanding", "-fno-stack-protector", "-c"]
run(*clang, "-target", "aarch64-linux-gnu", here.parents[2] / "support/macho_arm64.c", "-o", "load.o")
run(linker, "-e", "_start", "load.o", "-o", "load")
run(*clang, "-target", "arm64-apple-macos11", here / "abi.c", "-o", "caller.o")
for level in ("-O0", "-O2", "-Os"):
    run(cc, "-target", "arm64-apple-macos11", "-mabi=apple", "-fcheck-machine-writes",
        level, "-g", "-funwind-tables", "-c", here / "abi.x", "-o", "cross.o")
    if shutil.which("llvm-dwarfdump"):
        run("llvm-dwarfdump", "--verify", "cross.o")
    run("ld64.lld", "-arch", "arm64", "-platform_version", "macos", "11.0", "11.0",
        "-e", "_main", "-o", "program", "caller.o", "cross.o")
    out = subprocess.check_output(["qemu-aarch64", "./load", "./program"], timeout=30)
    assert out == b"ok\n", out

# Coalesce two weak definitions with a jump table in the function's atom.
for unit in ("first", "second"):
    src = here.parents[2] / "backend/native" / f"generic_instance_{unit}.x"
    run(cc, "-target", "aarch64-apple-darwin", "-O2", "-c", src, "-o", unit + ".o")
run("ld64.lld", "-arch", "arm64", "-platform_version", "macos", "11.0", "11.0",
    "-e", "_generic_instance_entry", "-o", "generic", "first.o", "second.o")
status = subprocess.run(["qemu-aarch64", "./load", "./generic"], timeout=30).returncode
assert status == 15, status
