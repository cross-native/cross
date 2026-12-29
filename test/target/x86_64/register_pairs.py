# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import re
import subprocess
import sys
from pathlib import Path

cc, cxx, abi, arch, directory = sys.argv[1:]
directory = Path(directory)
directory.mkdir(parents=True, exist_ok=True)
fixture = Path(__file__).with_suffix(".x")
args = [cc, "-O2", "-fno-eval-calls", "-fno-share-operations", "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi",
        f"-march={arch}", *{"sysv": ["-DTEST_SYSV"], "win64": ["-DTEST_WIN64"], "cross": []}[abi]]
compiled = subprocess.run([*args, "-S", "--print-machine-after=final", fixture, "-o", "-"],
                          text=True, capture_output=True, check=True)
asm = compiled.stdout

def body(name):
    return asm.split(f"\n{name}:\n", 1)[1].split(f"\n.size {name},", 1)[0]

for name in ("unsigned_quotient", "unsigned_rest", "signed_quotient", "signed_rest", "unsigned_both", "signed_both"):
    # The restoring loop should only shift registers.
    assert not re.search(r"^\s*(?:shl|rcl)q\s+.*\(", body(name), re.M), body(name)
    assert len(re.findall(r"^\s*divq\s", body(name), re.M)) == 2, body(name)
# Absolute-value conversion and result correction each branch on a
# potentially negative word. Zero extension and positive literals remove
# exactly the corrections that cannot change the result. Win64 passes the
# values through memory, so they are not pairs there.
for name, corrections in (("quotient_seven", 2), ("positive_rest", 1), ("positive_both", 0)) if abi != "win64" else ():
    assert len(re.findall(r"^\s*jns\s", body(name), re.M)) == corrections, body(name)
assert not re.search(r"\(%r(?:sp|bp)\)", body("memory_divide")), body("memory_divide")
assert re.search(r"\(%r(?:sp|bp)\)", body("observed_divide")), body("observed_divide")
if abi == "win64":
    assert len(re.findall(r"^\s*pushq\s", body("signed_quotient"), re.M)) <= 1, body("signed_quotient")
model = directory / "division.xm"
model.write_text(f'''cpu "slow-divide" {{
    architecture = "x86-64";
    inherits = "{arch}";
    instruction "divq" {{ latency = 64; }}
    instruction "shlq" {{ latency = 1; }}
}}
''')
for flags in (["-fno-wide-digit-division"], ["-Os"], ["-Oz"], [f"--model={model}", "-mtune=slow-divide"]):
    compact = subprocess.check_output([*args, *flags, "-S", fixture, "-o", "-"], text=True)
    assert not re.search(r"^\s*divq\s", compact, re.M)
if abi == "sysv":
    for name in ("pair_left", "pair_right", "pair_signed", "pair_product", "signed_product", "unsigned_product",
                 "unsigned_quotient", "unsigned_rest", "signed_quotient", "signed_rest"):
        assert not re.search(r"\(%r(?:sp|bp)\)", body(name)), body(name)
        machine = compiled.stderr.split(f"function {name}\n")[1].split("\nfunction ")[0]
        assert not re.search(r"spill size 16 align \d+ offset .*spill-for", machine), machine
    # The fixed accumulator setup is the only input copy a widening
    # multiply needs after consuming the original 64-bit operands.
    for name in ("signed_product", "unsigned_product"):
        assert len(re.findall(r"^\tmovq\s", body(name), re.M)) == 1, body(name)
if arch == "x86-64-v3":
    assert "rorxq" in body("field"), body("field")
assert "rorxq" not in body("filled_field"), body("filled_field")
obj, exe = directory / "pairs.o", directory / "pairs"
subprocess.run([*args, "-c", fixture, "-o", obj], check=True)
if arch == "x86-64-v3" and "bmi2" not in Path("/proc/cpuinfo").read_text().split():
    sys.exit(77)
subprocess.run([cxx, "-std=c++17", fixture.with_suffix(".cpp"), obj, "-o", exe], check=True)
subprocess.run([exe], check=True)
