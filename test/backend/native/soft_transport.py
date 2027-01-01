# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the software floating-point ABI from both sides of a C call."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, clang, arch = sys.argv[1:]
here = Path(__file__).resolve().parent
linker = shutil.which("ld.lld")
if not linker or not shutil.which(clang):
    sys.exit(77)

targets = {
    "riscv": [("riscv32", "ilp32", ["-march=rv32imac"], "riscv32"),
              ("riscv64", "lp64", ["-march=rv64imac"], "riscv64")],
    "powerpc": [("powerpc", "sysv_ppc", ["-mno-hard-float"], "ppc")],
    "mips": [("mips", "o32", ["-march=mips32r2", "-msoft-float"], "mips"),
             ("mipsel", "o32", ["-march=mips32r2", "-msoft-float"], "mipsel"),
             ("mips64", "n64", ["-march=mips64r2", "-msoft-float"], "mips64"),
             ("mips64el", "n64", ["-march=mips64r2", "-msoft-float"], "mips64el")],
    "arm": [("arm", "aapcs", [], "arm"), ("armv5te", "aapcs", ["-mthumb"], "arm")],
}
for machine, abi, flags, emulator in targets[arch]:
    qemu = shutil.which("qemu-" + emulator) or shutil.which("qemu-" + emulator + "-static")
    if not qemu:
        sys.exit(77)
    target = ["-target", machine + ("-none-eabi" if arch == "arm" else "-unknown-linux-gnu")]
    cflags = {"riscv": [*flags, "-mabi=" + abi, "-msmall-data-limit=0"],
              "mips": [*flags, "-mno-abicalls", "-G0"], "powerpc": ["-msoft-float"],
              "arm": ["-march=armv4t", "-mfloat-abi=soft", "-marm"]}[arch]
    defines = ["-DC_QUAD"] if abi in ("n64", "ilp32", "lp64") else []
    subprocess.run([clang, *target, *cflags, *defines, "-ffreestanding", "-fno-pic", "-O2",
                    "-c", here / "soft_transport.c", "-o", "caller.o"], check=True)
    for opt in ("-O0", "-O1", "-O2", "-O3", "-Os"):
        print(machine, opt, flush=True)
        subprocess.run([cc, *target, *flags, *defines, opt, "-fcheck-machine-writes", f'-DC_ABI="{abi}"',
                        "-c", here / "soft_transport.x", "-o", "callee.o"], check=True)
        subprocess.run([linker, "--threads=2", "-static", "-e", "_start", "caller.o", "callee.o",
                        "-o", "program"], check=True)
        subprocess.run([qemu, "program"], check=True, timeout=15)
