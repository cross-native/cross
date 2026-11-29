# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the actual property segment payload, including after a partial link."""
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys

arch, ld, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
mc = shutil.which("llvm-mc")
if not mc:
    sys.exit(77)
arm = arch == "aarch64"
feature = 0xc0000000 if arm else 0xc0000002
needed = 0xb0008000 if arm else 0xc0008002
entry = "mov x0,#0\nmov x8,#93\nsvc #0" if arm else "xor %edi,%edi\nmov $60,%eax\nsyscall"
def run(*args):
    subprocess.run(args, check=True, cwd=out, timeout=20)

def assemble(name, body, flags, needs):
    if flags:
        body += f'''
.section .note.gnu.property,"a",%note
.balign 8
.long 4,32,5
.asciz "GNU"
.long {needed},4,{needs},0
.long {feature},4,{flags},0
'''
    (out / (name + ".s")).write_text(body)
    run(mc, "-triple=" + arch, "-filetype=obj", name + ".s", "-o", name + ".o")

def check(name, flags, needs):
    data = (out / name).read_bytes()
    off = struct.unpack_from("<Q", data, 32)[0]
    count = struct.unpack_from("<H", data, 56)[0]
    headers = [struct.unpack_from("<II6Q", data, off + i * 56) for i in range(count)]
    ph, = [h for h in headers if h[0] == 0x6474e553]
    assert ph[1] == 4 and ph[5] == ph[6] and ph[7] == 8
    desc = data[ph[2]:ph[2]+ph[5]]
    assert desc[:16] == struct.pack("<III4s", 4, len(desc)-16, 5, b"GNU\0")
    props = [(tag, val) for tag, size, val, pad in struct.iter_unpack("<IIII", desc[16:]) if size == 4 and pad == 0]
    assert props == sorted(([(feature, flags)] if flags else []) + [(needed, needs)]), props

assemble("main", ".text\n.globl _start\n_start:\n" + entry + "\n", 3, 1)
assemble("extra", ".text\nnop\n", 1, 4)
assemble("bare", ".text\nnop\n", 0, 0)
run(ld, "-r", "extra.o", "main.o", "-o", "part.o")
for files, flags in [(["main.o", "extra.o"], 1), (["part.o"], 1), (["bare.o", "part.o"], 0)]:
    run(ld, "--gc-sections", *files, "-o", "result")
    check("result", flags, 5)
    if arm and shutil.which("qemu-aarch64"):
        run("qemu-aarch64", "./result")
    elif arch == platform.machine() and sys.platform.startswith("linux"):
        run("./result")

if arm:
    # The range-extension BR must land on BTI before entering an unmarked
    # function. The destination-side pad serves both callers.
    assemble("near", ".text\n.globl _start\n_start:\nbl distant\nb distant\n", 1, 1)
    assemble("far", '.section .far,"ax"\n.globl distant\n.type distant,%function\ndistant:\n' + entry + "\n", 1, 1)
    for distance in ("0x20000000", "0x200000000"):
        run(ld, "-Ttext=0x401000", "--section-start=.far=" + distance,
            "near.o", "far.o", "-o", "veneer")
        assert b"__distant_bti_veneer\0" in (out / "veneer").read_bytes()
        if shutil.which("qemu-aarch64"):
            run("qemu-aarch64", "./veneer")
