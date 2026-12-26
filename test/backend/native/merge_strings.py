# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile two units independently, link them and execute the pointer comparisons."""
from pathlib import Path
import platform
import shutil
import subprocess
import sys

cc, assembler, linker, arch, output = sys.argv[1:]
work = Path(output).resolve()
work.mkdir(parents=True, exist_ok=True)
here = Path(__file__).resolve().parent
root = here.parents[2]
a64 = root / "test/target/aarch64/codegen"
mips = root / "benchmark/mips32"


def run(*args):
    return subprocess.check_output(args, cwd=work, text=True, timeout=60)


def require(tool):
    if not shutil.which(tool):
        print(f"skipping {arch}: {tool} unavailable")
        sys.exit(77)


flags = ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"]
if arch == "x86_64":
    if platform.system() != "Linux" or platform.machine() not in ("x86_64", "amd64"):
        sys.exit(77)
    require("ld.bfd")
    startup = work / "start.s"
    startup.write_text(".text\n.globl _start\n_start:\n call test_main\n movl %eax,%edi\n movl $60,%eax\n syscall\n")
    linkers = ["ld.bfd", linker]
    ldflags = ["-e", "_start"]
elif arch == "aarch64":
    require("qemu-system-aarch64")
    flags = ["-target", "aarch64-none-elf"]
    startup = a64 / "start.s"
    linkers = [linker]
    if shutil.which("aarch64-linux-gnu-ld"):
        linkers.append("aarch64-linux-gnu-ld")
    ldflags = ["-T", a64 / "bare.ld"]
else:
    require("qemu-system-mips64")
    require("llvm-objcopy")
    flags = ["-target", "mips-unknown-elf", "-march=vr4300", "-mabi=o32"]
    startup = mips / "startup.s"
    linkers = [linker]
    if shutil.which("mips64-elf-ld"):
        linkers.append("mips64-elf-ld")
    ldflags = ["-T", mips / "bare.ld"]

run(assembler, *flags, startup, "-o", "start.o")
sources = [here / f"merge_strings_{part}.x" for part in ("first", "second")]
for enabled in (False, True):
    option = "-fmerge-constants" if enabled else "-fno-merge-constants"
    definitions = ["-Dtest_main=benchmark_main"] if arch == "mips" else []
    if arch == "x86_64":
        code = run(cc, *flags, "-Oz", option, "-S", sources[0], "-o", "-")
        choice = code.split("\nchoose:\n")[1].split("\n.size choose,")[0]
        assert choice.count("__string_") == (1 if enabled else 3), choice
    for level in ("-O2", "-Os"):
        for source in sources:
            run(cc, *flags, level, option, f"-DMERGE={int(enabled)}",
                *definitions,
                "-ffunction-sections", "-fdata-sections", "-c", source, "-o", source.stem + ".o")
        for ld in linkers:
            run(ld, *ldflags, "start.o", *(s.stem + ".o" for s in sources), "-o", "program")
            if arch == "x86_64":
                run(work / "program")
            elif arch == "aarch64":
                run("qemu-system-aarch64", "-M", "virt", "-cpu", "cortex-a57", "-nographic",
                    "-semihosting", "-kernel", "program")
            else:
                run("llvm-objcopy", "-O", "binary", "program", "program.bin")
                (work / "wrapper.s").write_text((mips / "wrapper.s.in").read_text().replace("@IMAGE@", "program.bin"))
                run(assembler, "-target", "mips64-unknown-elf", "-march=vr4300", "-mabi=n64",
                    "wrapper.s", "-o", "wrapper.o")
                run(linker, "-T", mips / "wrapper.ld", "wrapper.o", "-o", "wrapper")
                run("qemu-system-mips64", "-M", "malta", "-cpu", "R4000", "-m", "64M", "-bios", "none",
                    "-kernel", "wrapper", "-display", "none", "-serial", "none", "-serial", "none",
                    "-serial", "stdio", "-monitor", "none", "-no-reboot", "-semihosting")
