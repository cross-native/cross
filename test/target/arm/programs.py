# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the shared self-checking programs as static ARM ELF executables."""
import shutil
import subprocess
import sys
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor

cc, assembler, ld, version, abi, level, directory, *sources = sys.argv[1:]
tests = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(tests / "backend/native"))
from program_corpus import programs

qemu = shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
if not qemu:
    sys.exit(77)
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
cpu = {"arm": "arm926", "armv5te": "arm926", "armv6k": "arm11mpcore", "armv7": "cortex-a9"}[version]
target = ["-target", f"{version}-none-eabi"]
start = work / "start.o"
subprocess.run([cc, *target, f"-mabi={abi}", "-O2", "-c",
                tests / "backend/native/linux_start.x", "-o", start], check=True)


def check(source):
    stem = "-".join(source.relative_to(tests).with_suffix("").parts)
    obj = work / (stem + ".o")
    exe = work / stem
    # These programs exercise the runtime-free atomic operations.
    # Original Thumb must reject them even with an ARMv6K CPU.
    reject = "-mthumb" in level and version != "armv7" and stem in {
        "middle-loaded_loop_bounds", "middle-loop_field_reuse", "middle-store_promotion", "language-byte_order"
    }
    for cmd in ([cc, *target, f"-mabi={abi}", *("-" + level).split(","), "-fcheck-machine-writes",
                 "-c", source, "-o", obj],
                [ld, "-e", "_start", start, obj, "-o", exe], [qemu, "-cpu", cpu, exe]):
        result = subprocess.run(cmd, capture_output=True, text=True, errors="replace", timeout=90)
        if reject and cmd[0] == cc:
            if result.returncode and ("no runtime-free atomic operation" in result.stderr or
                                      "atomic operations in Thumb-1" in result.stderr):
                return None
            return f"{stem} expected Thumb-1 atomic diagnostic"
        if result.returncode:
            return f"{stem} {Path(cmd[0]).name} {result.returncode} {result.stderr[:300]}"


cases = [tests / s for s in sources] or programs(tests)
with ThreadPoolExecutor(4) as pool:
    errors = [e for e in pool.map(check, cases) if e]
print(f"{len(cases)} programs, {len(errors)} failed", *errors, sep="\n")
sys.exit(bool(errors))
