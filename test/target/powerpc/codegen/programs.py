#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""programs.py CC AS LD ABI LEVEL[,OPTION...] WORK [SOURCE...]: the self-checking programs that all targets share, on PowerPC under qemu-ppc."""
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

cc, assembler, ld, abi, level = sys.argv[1:6]
work = Path(sys.argv[6])
work.mkdir(parents=True, exist_ok=True)
tests = Path(__file__).resolve().parents[3]
target = ["-target", "powerpc-unknown-linux-gnu"]
sys.path.insert(0, str(tests / "backend/native"))
from program_corpus import programs as corpus
qemu = shutil.which("qemu-ppc") or shutil.which("qemu-ppc-static")
if not qemu:
    print("skipping: qemu-ppc is not installed")
    sys.exit()
start = work / "start.s"
start.write_text((Path(__file__).parent / "start.s").read_text().replace("bl test", "bl test_main"))
subprocess.run([assembler, *target, start, "-o", work / "start.o"], check=True)


def check(source):
    name = source.relative_to(tests).with_suffix("")
    unit = work / f"{str(name).replace('/', '-')}.o"
    image = unit.with_suffix("")
    for command in ([cc, *target, f"-mabi={abi}", *f"-{level}".split(","), "-c", source, "-o", unit],
                    [ld, work / "start.o", unit, "-o", image], [qemu, "-cpu", "750", image]):
        result = subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=60)
        if result.returncode:
            return f"{name}: {Path(command[0]).name} status {result.returncode} {result.stderr[:300]}"
    return None


programs = [tests / source for source in sys.argv[7:]] or corpus(tests)
with ThreadPoolExecutor(4) as pool:
    failures = [failure for failure in pool.map(check, programs) if failure]
print(f"{len(programs)} programs, {len(failures)} failed", *failures, sep="\n")
sys.exit(bool(failures))
