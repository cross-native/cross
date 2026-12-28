# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""C and Cross callers, readers and forwarders, with no target C library."""
from pathlib import Path
import platform
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
START = {
    "x86_64": "call test_main\n mov %eax, %edi\n mov $60, %eax\n syscall",
    "aarch64": "bl test_main\n mov x8, #93\n svc #0",
    "powerpc": "stwu 1,-16(1)\n bl test_main\n li 0,1\n sc",
    "mips": ".set noreorder\n jal test_main\n addiu $sp,$sp,-32\n move $4,$2\n li $2,4001\n syscall",
    "mips64": ".set noreorder\n jal test_main\n daddiu $sp,$sp,-32\n move $4,$2\n li $2,5058\n syscall",
}
ABIS = {"x86_64": ["sysv_abi", "ms_abi"], "aarch64": ["aapcs64"],
        "powerpc": ["sysv_ppc", "eabi_ppc"], "mips": ["o32", "n64"]}


def settings(arch, abi, little):
    machine = "mips64" if abi == "n64" else arch
    target = machine + ("el" if little else "")
    triple = target + "-unknown-linux-gnu"
    x = ["-target", triple, "-mabi=" + abi]
    c = ["-target", triple, "-ffreestanding", "-fno-stack-protector", "-fno-pic"]
    if arch == "mips":
        cpu = "-march=" + ("mips32" if abi == "o32" else "mips64") + "r2"
        x += [cpu]
        c += [cpu, "-mno-abicalls", "-G0"]
    if abi in ("sysv_abi", "aapcs64"):
        wide = ["-DWIDE"] + (["-DEXTENDED"] if abi == "sysv_abi" else [])
        c += wide
        x += wide
    if abi == "ms_abi":
        c += ["-DMS"]
        x += ["-DMS"]
    native = arch == "x86_64" and platform.system() == "Linux" and platform.machine() == arch
    emulator = [] if native else ["qemu-" + target.replace("powerpc", "ppc")]
    return x, c, START[machine], emulator


def run(*args):
    subprocess.run(args, check=True, timeout=60)


def test(cc, clang, arch):
    if not shutil.which("ld.lld"):
        sys.exit(77)
    for abi in ABIS[arch]:
        for little in ([False, True] if arch == "mips" else [False]):
            flags, cflags, start, emulator = settings(arch, abi, little)
            if emulator and not shutil.which(emulator[0]):
                sys.exit(77)
            print(*flags, flush=True)
            Path("start.s").write_text(".text\n.globl _start\n_start:\n " + start + "\n")
            run(clang, *cflags, "-c", "start.s", "-o", "start.o")
            run(clang, *cflags, "-O2", "-c", HERE / "next.c", "-o", "driver.o")
            for level in ("-O0", "-O2"):
                run(cc, *flags, level, "-DINTEROP", "-c", HERE / "next.x", "-o", "cross.o")
                run("ld.lld", "-static", "-e", "_start", "start.o", "driver.o", "cross.o", "-o", "check")
                run(*emulator, "./check")
            if abi not in ("ms_abi", "eabi_ppc"):
                own = "x" if arch != "mips" else ("x64" if abi == "n64" else "x32")
                run(cc, *[f for f in flags if not f.startswith("-mabi=")], "-mabi=" + own,
                    "-O2", "-c", HERE / "next.x", "-o", "own.o")
                run("ld.lld", "-static", "-e", "_start", "start.o", "own.o", "-o", "own")
                run(*emulator, "./own")
                if own == "x32":
                    for mode in ("-mhard-float", "-msoft-float"):
                        run(clang, *cflags, mode, "-c", "start.s", "-o", "stack_start.o")
                        run(cc, *[f for f in flags if not f.startswith("-mabi=")], "-mabi=stack-list",
                            mode, "--model=" + str(HERE / "stack_list.xm"), "-O2", "-c", HERE / "next.x",
                            "-o", "stack.o")
                        run("ld.lld", "-static", "-e", "_start", "stack_start.o", "stack.o", "-o", "stack")
                        run(*emulator, "./stack")
    if arch == "x86_64":
        run(cc, "-target", "x86_64-unknown-linux-gnu", "-O2", "--model=" + str(HERE / "two_banks.xm"),
            "-c", HERE / "two_banks.x", "-o", "custom.o")
        run("ld.lld", "-static", "-e", "_start", "start.o", "custom.o", "-o", "custom")
        run(*emulator, "./custom")


if __name__ == "__main__":
    test(*sys.argv[1:])
