# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A bound that is known to be small and positive needs no test and one or two touches; every other bound that no array can have stops the program."""
import platform
import re
import shutil
import subprocess
import sys
from pathlib import Path

cc, assembler, linker, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target, extra, stop, limit, entry = {
    "x86_64": ("x86_64-linux-gnu", ["-mabi=sysv_abi"], r"ud2", 24, "call test_bound\nmovl %eax, %edi\nmovl $60, %eax\nsyscall"),
    "aarch64": ("aarch64-linux-gnu", [], r"brk", 24, "bl test_bound\nmov x8, #93\nsvc #0"),
    "arm": ("armv7-linux-gnueabihf", [], r"\.inst 0xe7f", 21, "bl test_bound\nmov r7, #1\nsvc #0"),
    "powerpc": ("powerpc-linux-gnu", ["-mabi=sysv_ppc"], r"t(?:rap|w)\b", 37, "stwu %r1, -16(%r1)\nbl test_bound\nli %r0, 1\nsc"),
    "mips": ("mips-linux-gnu", ["-march=mips32r2", "-mabi=o32", "-mno-abicalls"], r"break|teq", 26,
             "jal test_bound\nnop\nmove $a0, $v0\nli $v0, 4001\nsyscall"),
}[arch]
flags = ["-target", target, *extra, "-fno-eval-calls", "-fcheck-machine-writes"]

for level in ("-O2", "-Os"):
    text = subprocess.check_output([cc, *flags, level, "-S", source, "-o", "-"], text=True)
    for name in ("few_cells", "few_bytes"):
        code = re.search(rf"^{name}:\n(.*?)^\.(?:size|end) {name}\b", text, re.M | re.S)[1]
        assert not re.search(rf"^\t(?:{stop})", code, re.M), (level, name, code)
        # The array ends with the function, whose return takes the whole
        # frame down: nothing keeps the old stack pointer.
        words = re.findall(r"^\t[a-z][\w.]*", code, re.M)
        assert level != "-O2" or len(words) <= limit, (name, len(words))

emulator = {"powerpc": "qemu-ppc"}.get(arch, "qemu-" + arch)
qemu = [] if arch == "x86_64" else [shutil.which(emulator) or shutil.which(emulator + "-static")]
if qemu == [None] or (not qemu and (platform.system(), platform.machine()) != ("Linux", "x86_64")):
    sys.exit(77)
Path("entry.s").write_text(".text\n.globl _start\n_start:\n" + entry + "\n")
subprocess.run([assembler, "-target", target, "entry.s", "-o", "entry.o"], check=True)
for level in ("-O0", "-O2"):
    for bound in range(8):
        subprocess.run([cc, *flags, level, f"-DBOUND={bound}", "-c", source, "-o", "unit.o"], check=True)
        subprocess.run([linker, "-e", "_start", "entry.o", "unit.o", "-o", "program"], check=True)
        status = subprocess.run([*qemu, "./program"], timeout=60, capture_output=True).returncode
        assert status == 0 if bound == 0 else status in (-4, -5), (level, bound, status)
