# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check split bounds and shifted carriers on each x86-64 ABI."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output, abi = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
directory = Path(output)
directory.mkdir(parents=True, exist_ok=True)
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi,
        "-march=x86-64-v3", "-fno-eval-calls"]
obj = directory / "loop.o"
exe = directory / "loop"

def machine_pass(flags, name):
    result = subprocess.run([*args, *flags, "-S", "--print-machine-after=" + name,
                             source, "-o", "-"], check=True, capture_output=True, text=True)
    return result.stderr

def function(dump, name):
    return dump.split("\nfunction " + name + "\n", 1)[1].split("\nfunction ", 1)[0]

def has_shifted_carrier(dump):
    for reg in re.findall(r"(%\d+:i64) = x86.shr.u.imm .*?, 32:u64", dump):
        if re.search(r"= x86.reinterpret " + reg + r"$", dump, re.M):
            return True
    return False

for flags, guard, shift in (
    (["-O2"], True, True),
    (["-O3"], True, True),
    (["-O2", "-fno-compare-branch-fusion"], False, True),
    (["-O2", "-fno-peephole2"], True, False),
    (["-Os"], False, False),
    (["-Oz"], False, False),
):
    scan = function(machine_pass(flags, "fuse-compare-branches"), "scan")
    # MIR keeps both bounds as branches by default. Also exercise the
    # machine splitter by explicitly budgeting the boolean combination.
    assert scan.count("conditional-branch") == 3 and '"guard.continue"' not in scan, (abi, flags)
    if flags[0] in ("-O2", "-O3"):
        combined = function(machine_pass([*flags, "-fif-conversion-limit=12"],
                                         "fuse-compare-branches"), "scan")
        assert ('"guard.continue"' in combined) == guard, (abi, flags)
        assert combined.count("conditional-branch") == (3 if guard else 2), (abi, flags)
    # MIR drops the extension of the carry when it knows its upper bits.
    words = function(machine_pass([*flags, "-fno-tree-bit-ccp"], "fold-shifted-truncations"), "carry_words")
    assert has_shifted_carrier(words) == shift, (abi, flags)

if not {"avx2", "bmi2", "fma"} <= set(Path("/proc/cpuinfo").read_text().split()):
    sys.exit(77)

runner = source.parents[2] / "support/native_entry.cpp"
for flags in (["-O2"], ["-O3"], ["-O2", "-fno-machine-combine"], ["-Os"], ["-Oz"]):
    subprocess.run([*args, *flags, "-c", source, "-o", obj], check=True)
    subprocess.run([cxx, "-DCROSS_ENTRY=test_entry", runner, obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
