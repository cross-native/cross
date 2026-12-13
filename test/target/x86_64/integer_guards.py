# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check the integer guard, mask and bounded cursor selections on each ABI."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output, abi = sys.argv[1:]
directory = Path(output)
directory.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".x")
runner = source.parents[2] / "support/native_entry.cpp"
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi,
        "-fno-eval-calls", "-fcheck-machine-writes"]


def body(text, name):
    return text.split("\n" + name + ":\n", 1)[1].split("\n.size ", 1)[0]


def offsets(text):
    return re.findall(r"\bmovb\s+[^,]+, ([12])\(%\w+,%\w+\)", text)


for flags in (["-O2"], ["-O3"], ["-O3", "-fno-machine-combine"],
              ["-O3", "-fno-compare-branch-fusion"], ["-O3", "-fno-tree-slsr"],
              ["-O3", "-fif-conversion-limit=12"], ["-O3", "-fno-peel-loops"],
              ["-O3", "-fno-peephole2"], ["-O3", "-fno-tree-reassoc"],
              ["-O3", "-fno-ivopts"], ["-O3", "-fno-schedule-insns2"],
              ["-Os"], ["-Oz"]):
    code = subprocess.check_output([*args, *flags, "-S", source, "-o", "-"], text=True)
    speed = flags[0] in ("-O2", "-O3")
    combine = speed and "-fno-machine-combine" not in flags
    assert ("xorl\t$47," in body(code, "reflect")) == combine, (abi, flags)
    assert ("xorq\t$63," in body(code, "reflect_wide")) == combine, (abi, flags)
    assert "subl" in body(code, "borrow"), (abi, flags)
    if speed:
        # With separate MIR exits the comparisons can fuse even when
        # the machine combiner cannot split a boolean conjunction.
        fused = "-fno-compare-branch-fusion" not in flags
        stop = body(code, "find_stop")
        assert ("setne" not in stop) == fused, (abi, flags)
        if fused:
            assert "\tje\t" in stop and "\tjne\t" in stop, (abi, flags)
        if not combine:
            combined = subprocess.check_output([*args, *flags, "-fif-conversion-limit=12",
                                                "-S", source, "-o", "-"], text=True)
            assert body(combined, "find_stop").count("setne") == 2, (abi, flags)
        explicit = "-fif-conversion-limit=12" in flags
        assert body(code, "bounds").count("cmov") == (3 if explicit else 0), (abi, flags)
        if flags[0] == "-O3":
            guarded = combine and "-fno-peel-loops" not in flags
            assert ("cmpq\t$4," in body(code, "pairs")) == guarded, (abi, flags)
        if flags in (["-O3"], ["-O3", "-fno-peephole2"]):
            before, after = body(code, "classify").split("testb\t$64,", 1)
            move = re.search(r"(movl\s+%\w+, %\w+)\s*$", before)
            # Only the copy into the range test can reuse this value.
            # The test can overwrite that register before the division.
            setup, _ = after.split("cmpl\t$14,", 1)
            assert move and (move[1] in setup) == ("-fno-peephole2" in flags), (abi, flags)
    if flags in (["-O2"], ["-O3"], ["-O3", "-fno-ivopts"], ["-O3", "-fno-schedule-insns2"]):
        scan = body(code, "backward")
        if flags != ["-O3"]:
            assert "cmpl\t$35," in scan, (abi, flags)
        else:
            assert all(op in scan for op in ("-3(", "-35(", "subl\t$1,")), (abi, flags)
    folded = combine and "-fno-tree-slsr" not in flags and "-fno-ivopts" not in flags
    assert sorted(offsets(body(code, "scatter"))) == (["1", "1", "2"] if folded else []), (abi, flags)
    assert not offsets(body(code, "wrap_index")), (abi, flags)
    for symbol, width in (("prefixes", "l"), ("prefixes_wide", "q")):
        group = body(code, symbol)
        balanced = combine and "-fno-tree-reassoc" not in flags
        assert bool(re.search(rf"lea{width}\s+\(%\w+,%\w+,4\)", group)) == balanced, (abi, flags)
        if balanced:
            assert "sub" + width in group and ",2)" in group, (abi, flags)
    assert ",4)" not in "\n".join(line for line in body(code, "visible").splitlines()
                                  if "leal" in line), (abi, flags)
    obj, exe = directory / "probe.o", directory / "probe"
    subprocess.run([*args, *flags, "-c", source, "-o", obj], check=True)
    subprocess.run([cxx, "-DCROSS_ENTRY=test_entry", runner, obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
