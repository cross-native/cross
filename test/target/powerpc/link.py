#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""link.py AS LD WORK SOURCE: assembles SOURCE, links it with ld and, where
installed, with GNU ld, and runs each program under qemu-ppc."""
import shutil
import struct
import subprocess
import sys
from pathlib import Path

assembler, linker, work, source = sys.argv[1], sys.argv[2], Path(sys.argv[3]), sys.argv[4]
work.mkdir(parents=True, exist_ok=True)
# Three branches to the same symbol share one thunk, even with a GOT
# offset in PLTREL24. Exercise the carry into the high half of the address.
far = work / "far.s"
far.write_text(".globl _start\n_start:\n bl other\n bl other\n b other\n")
obj = far.with_suffix(".o")
subprocess.run([assembler, "-target", "powerpc-none-eabi", far, "-o", obj], check=True)
data = bytearray(obj.read_bytes())
shoff = struct.unpack_from(">I", data, 32)[0]
rela = next(struct.unpack_from(">I", data, sh + 16)[0]
            for sh in range(shoff, shoff + 40 * struct.unpack_from(">H", data, 48)[0], 40)
            if struct.unpack_from(">I", data, sh + 4)[0] == 4)
data[rela + 12 + 7] = 18  # R_PPC_PLTREL24
struct.pack_into(">I", data, rela + 12 + 8, 0x8000)
data[rela + 24 + 7] = 23  # R_PPC_LOCAL24PC
obj.write_bytes(data)
layout = work / "far.ld"
layout.write_text("other = 0x90008000; SECTIONS { .text 0x80003100 : { *(.text) } }")
image = work / "far.bin"
subprocess.run([linker, "--oformat=binary", "-T", layout, obj, "-o", image], check=True)
assert image.read_bytes() == bytes.fromhex(
    "48000011 4800000d 48000008 48000014 3d809001 398c8000 7d8903a6 4e800420")

unit = work / "program.o"
subprocess.run([assembler, "-target", "powerpc-unknown-linux-gnu", source, "-o", unit], check=True)
qemu = next(filter(None, map(shutil.which, ("qemu-ppc", "qemu-ppc-static"))), None)
for name, tool in (("cross", linker), ("gnu", shutil.which("powerpc-linux-gnu-ld"))):
    if not tool:
        continue
    program = work / name
    subprocess.run([tool, unit, "-o", program], check=True)
    if not qemu:
        continue
    result = subprocess.run([qemu, "-cpu", "750", program], capture_output=True, text=True, timeout=60)
    if (result.returncode, result.stdout) != (0, "ok\n"):
        sys.exit(f"{name}: status {result.returncode}, output {result.stdout!r} {result.stderr}")
print("linked" if not qemu else "linked and run")
if not qemu:
    print("skipping: qemu-ppc is not installed")
