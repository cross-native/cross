#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""programs.py CC AS LD ABI LEVEL WORK [SOURCE...]: the self-checking programs that all targets share, on PowerPC under qemu-ppc."""
import re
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
OTHERS = {
    "vectors": """middle/packed_bytes middle/vector_identities middle/vector_limits middle/vector_loop_entry
        backend/native/vector/wide_integer_runtime""",
    "ABIs and models of other targets": """backend/abi/large_record_runtime backend/native/atomic/wide
        backend/native/record_argument_models frontend/address_taken_statics language/address_space""",
    "a second file or macros": """backend/native/aggregate/bit_field_rules backend/native/merge_constants
        backend/native/merge_strings_second backend/native/range_designators/runtime backend/native/tail_returns/shared
        backend/native/variadic/unnamed_caller""",
    "identities that keep the bits of a NaN": "middle/floating_identities",
}
if abi != "x":
    OTHERS["128-bit parameters and results"] = "middle/bitwise_conditions middle/constant_additions middle/wide_division"
others = {name for names in OTHERS.values() for name in names.split()}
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
    for command in ([cc, *target, f"-mabi={abi}", f"-{level}", "-c", source, "-o", unit],
                    [ld, work / "start.o", unit, "-o", image], [qemu, "-cpu", "750", image]):
        result = subprocess.run(command, capture_output=True, text=True, errors="replace", timeout=60)
        if result.returncode:
            return f"{name}: {Path(command[0]).name} status {result.returncode} {result.stderr[:300]}"
    return None


programs = [tests / source for source in sys.argv[7:]] or [
            path for area in ("middle", "backend", "frontend", "language") for path in sorted((tests / area).rglob("*.x"))
            if str(path.relative_to(tests).with_suffix("")) not in others
            and re.search(r"global\s+[iu]32\s+test_main\s*\(", path.read_text(errors="replace"))]
with ThreadPoolExecutor(4) as pool:
    failures = [failure for failure in pool.map(check, programs) if failure]
print(f"{len(programs)} programs, {len(failures)} failed", *failures, sep="\n")
sys.exit(bool(failures))
