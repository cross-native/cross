# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check variable bit predicates, their other users, and the CPU price."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output, abi, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
directory = Path(output)
directory.mkdir(parents=True, exist_ok=True)
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi, "-march=" + arch,
        "-O2", "-fno-eval-calls"]
model = directory / "slow-bt.xm"
model.write_text(f'''cpu "slow-bt" {{
    architecture = "x86-64";
    inherits = "{arch}";
    instruction "btl" {{ latency = 64; }}
    instruction "btq" {{ latency = 64; }}
}}
''')

def body(assembly, name):
    return assembly.split("\n" + name + ":\n", 1)[1].split("\n.size " + name + ",", 1)[0]

for flags in ([], ["-fno-compare-branch-fusion"], [f"--model={model}", "-mtune=slow-bt"]):
    assembly = subprocess.check_output([*args, *flags, "-S", source, "-o", "-"], text=True)
    for name, width in (("mark_set", "l"), ("mark_clear", "q")):
        symbol = body(assembly, name)
        selected = re.search(r"^\tbt" + width + r"\s+%\w+, %\w+\n\tj(?:b|ae)\s", symbol, re.M)
        assert bool(selected) == (not flags), symbol
    assert not re.search(r"^\tbtq\s", body(assembly, "also_shifted"), re.M)

obj, exe = directory / "bits.o", directory / "bits"
subprocess.run([*args, "-c", source, "-o", obj], check=True)
if arch == "x86-64-v3" and not {"avx2", "bmi2", "fma"} <= set(Path("/proc/cpuinfo").read_text().split()):
    sys.exit(77)
runner = source.parents[2] / "support/native_entry.cpp"
subprocess.run([cxx, "-DCROSS_ENTRY=check_bits", runner, obj, "-o", exe], check=True)
subprocess.run([exe], check=True)
