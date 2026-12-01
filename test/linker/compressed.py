# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Relocations in compressed input use offsets in the uncompressed section."""
from pathlib import Path
import platform
import shutil
import subprocess
import sys

arch, ld, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
mc, copy = shutil.which("llvm-mc"), shutil.which("llvm-objcopy")
if not mc or not copy:
    sys.exit(77)

def run(*args):
    subprocess.run(args, cwd=out, check=True, timeout=30, capture_output=True)

arm = arch == "aarch64"
entry = "mov x0,#0\nmov x8,#93\nsvc #0" if arm else "xor %edi,%edi\nmov $60,%eax\nsyscall"
(out / "input.s").write_text(".text\n.globl _start\n_start:\n" + entry + '''
.section .debug_info,"",%progbits
.balign 32
.rept 600
.ascii "debug record"
.quad _start+4
.endr
''')
run(mc, "-triple=" + arch, "-filetype=obj", "input.s", "-o", "input.o")
run(copy, "--compress-debug-sections=zlib", "input.o", "compressed.o")
assert (out / "compressed.o").stat().st_size < (out / "input.o").stat().st_size
for options in ([], ["-r"]):
    for obj in ("input", "compressed"):
        run(ld, *options, obj + ".o", "-o", obj + ".elf")
        run(copy, "--dump-section=.debug_info=" + obj + ".debug", obj + ".elf")
    assert (out / "input.debug").read_bytes() == (out / "compressed.debug").read_bytes()
    if not options:
        if arm and shutil.which("qemu-aarch64"):
            run("qemu-aarch64", "./compressed.elf")
        elif sys.platform.startswith("linux") and arch == platform.machine():
            run("./compressed.elf")

# Change the compression header only, keeping the same payload and size.
run(copy, "--dump-section=.debug_info=stream", "compressed.o")
data = bytearray((out / "stream").read_bytes())
for name, expected in [("checksum", b"invalid zlib"), ("algorithm", b"unknown ELF compression type")]:
    damaged = data.copy()
    if name == "algorithm":
        damaged[0] = 3
    else:
        damaged[-1] ^= 1
    obj = (out / "compressed.o").read_bytes()
    assert obj.count(data) == 1
    (out / "bad.o").write_bytes(obj.replace(data, damaged))
    result = subprocess.run([ld, "bad.o", "-o", "bad.elf"], cwd=out, capture_output=True)
    assert result.returncode and expected in result.stderr, result.stderr
