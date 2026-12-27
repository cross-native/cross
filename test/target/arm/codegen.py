# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check both ARM assemblers, large literal ranges and debug invariance."""
from pathlib import Path
import random
import shutil
import subprocess
import sys

cc, assembler, ld, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
source = Path(__file__).parent
qemu = shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
if not qemu:
    sys.exit(77)


def run(*args):
    subprocess.run(args, check=True, timeout=120)


def check(target, cpu, path, level, extra=()):
    opts = ("-target", target + "-none-eabi")
    run(assembler, *opts, source / "start.s", "-o", work / "start.o")
    for debug in (False, True):
        stem = work / ("debug" if debug else "plain")
        run(cc, *opts, level, "-fcheck-machine-writes", *extra, *(["-g"] if debug else []),
            "-save-temps", "-c", path, "-o", stem.with_suffix(".o"))
        run(ld, work / "start.o", stem.with_suffix(".o"), "-o", stem)
        run(qemu, "-cpu", cpu, stem)
        if not debug and target == "arm" and shutil.which("arm-none-eabi-as"):
            run("arm-none-eabi-as", "-march=armv4t", stem.with_suffix(".s"), "-o", work / "gnu.o")
    if shutil.which("llvm-objcopy"):
        for stem in ("debug", "plain"):
            run("llvm-objcopy", "--only-section=.text", "-O", "binary", work / (stem + ".o"), work / (stem + ".bin"))
        assert (work / "debug.bin").read_bytes() == (work / "plain.bin").read_bytes()


for target, cpu in [("arm", "arm926"), ("armv5te", "arm926"), ("armv6k", "arm11mpcore"), ("armv7", "cortex-a9")]:
    for level in ("-O0", "-Og", "-O1", "-O2", "-O3", "-Os", "-Oz"):
        check(target, cpu, source / "integer.x", level)
        if level == "-O2":
            assert ".jump.table." in (work / "plain.s").read_text()
        fp = source.parents[1] / "middle/floating_pressure.x"
        check(target, cpu, fp, level)
        if target in ("armv6k", "armv7"):
            check(target, cpu, fp, level, ("-mabi=aapcs_vfp",))

# A single straight-line block, no natural gap within reach of its first load.
rng = random.Random(15)
numbers = [rng.getrandbits(32) for _ in range(1300)]
long = work / "islands.x"
long.write_text("global volatile u32 sum; global i32 test_main() {\n" +
                "".join(f"sum += {k}u32;\n" for k in numbers) +
                f"return sum != {sum(numbers) % (1 << 32)}u32; }}\n")
check("arm", "arm926", long, "-O2")
