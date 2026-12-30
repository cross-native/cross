# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Each file's signed loads fit its GOT, but their union exceeds 64 KiB."""
from pathlib import Path
import shutil
import subprocess
import sys

clang, ld, arch = sys.argv[1:]
readelf = shutil.which("readelf") or shutil.which("llvm-readelf")
if not readelf or not shutil.which(clang):
    sys.exit(77)


def assemble(name, text):
    Path(name + ".s").write_text(".abicalls\n.set noreorder\n" + text)
    subprocess.run([clang, "--target=" + target, "-fPIC", "-c", name + ".s", "-o", name + ".o"], check=True)


def setup(label):
    if wide:
        return f"""lui $8,%hi(%neg(%gp_rel({label})))
daddu $8,$8,$25
daddiu $8,$8,%lo(%neg(%gp_rel({label})))
"""
    return "lui $8,%hi(_gp_disp)\naddiu $8,$8,%lo(_gp_disp)\naddu $8,$8,$25\n"


for cpu in ("mips", "mipsel", "mips64", "mips64el"):
    runner = shutil.which("qemu-" + cpu)
    wide = "64" in cpu
    target = cpu + "-linux-gnu" + ("abi64" if wide else "")
    load = "ld" if wide else "lw"
    kind = "got_disp" if wide else "got"
    count = 4200 if wide else 8400
    for name in ("left", "right"):
        labels = [f"{name}_{i}" for i in range(count)]
        data = "".join(f".globl {label}\n{label}: .word {i}\n" for i, label in enumerate(labels))
        code = "".join(f"{load} $9,%{kind}({label})($8)\n" for label in labels)
        assemble(name, f".data\n{data}.text\n.globl {name}\n{name}:\n" + setup(name)
                 + code + "lw $2,0($9)\njr $31\nnop\n")
    # Supply t9 to the first procedure even when the kernel enters directly.
    assemble("start", """.text
.globl _start
_start:
bal here
nop
here:
""" + setup("here").replace("$25", "$31") + f"""
move $16,$8
{load} $25,%call16(left)($16)
move $gp,$16
jalr $25
nop
move $17,$2
{load} $25,%call16(right)($16)
move $gp,$16
jalr $25
nop
addiu $4,$2,{-count + 1}
addiu $17,$17,{-count + 1}
or $4,$4,$17
sltu $4,$0,$4
li $2,{5058 if wide else 4001}
syscall
""")
    subprocess.run([ld, "-e", "_start", "start.o", "left.o", "right.o", "-o", "image"], check=True)
    if runner:
        subprocess.run([runner, "./image"], check=True, timeout=10)
    subprocess.run([ld, "-shared", "left.o", "right.o", "-o", "liblarge.so"], check=True)
    records = subprocess.check_output([readelf, "-Wr", "liblarge.so"], text=True)
    assert records.count("R_MIPS_REL32") >= count
    # Local entries outside the primary GOT also need explicit rebasing.
    subprocess.run([ld, "-pie", "-e", "_start", "start.o", "left.o", "right.o",
                    "-o", "local"], check=True)
    records = subprocess.check_output([readelf, "-Wr", "local"], text=True)
    assert records.count("R_MIPS_REL32") >= count
    # Exercise the same calls through the loader when the target libc is installed.
    subprocess.run([ld, "-pie", "-e", "_start", "start.o", "liblarge.so",
                    "-rpath", ".", "-o", "dynamic"], check=True)
    root = Path("/usr") / target
    loader = "lib64/ld.so.1" if wide else "lib/ld.so.1"
    assert "/" + loader in subprocess.check_output([readelf, "-l", "dynamic"], text=True)
    if runner and (root / loader).is_file():
        subprocess.run([runner, "-L", root, "./dynamic"], check=True, timeout=10)
