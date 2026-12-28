# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Boot the SysTick program from the manual."""
from pathlib import Path
import shutil
import struct
import subprocess
import sys

cc, assembler, linker, arch, board, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
manual = (Path(__file__).resolve().parents[3] / "doc/targets.md").read_text()
example = manual.split("### Cortex-M startup\n")[1].split("### ")[0]
for name, code in zip(("blink.x", "host.s", "flash.ld"), example.split("```text\n")[1:], strict=True):
    (out / name).write_text(code.split("```")[0])


def run(*args):
    return subprocess.run(args, cwd=out, capture_output=True, timeout=15, check=True)


triple = arch + "-none-eabi"
run(cc, "-target", triple, "-O2", "-fcheck-machine-writes", "-c", "blink.x", "-o", "blink.o")
run(assembler, "-target", triple, "host.s", "-o", "host.o")
run(linker, "--fatal-warnings", "-T", "flash.ld", "blink.o", "host.o", "-o", "app=flash.bin")
vectors = struct.unpack_from("<16I", (out / "flash.bin").read_bytes())
assert vectors[0] == 0x20004000 and vectors[1] & vectors[15] & 1 and not any(vectors[2:15])
if not shutil.which("qemu-system-arm"):
    raise SystemExit(77)
p = run("qemu-system-arm", "-M", board, "-nographic", "-semihosting", "-kernel", "flash.bin")
assert b"SysTick OK\n" in p.stdout + p.stderr
