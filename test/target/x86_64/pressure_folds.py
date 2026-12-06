# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Exercise selected spill operands and forward joins on each integer ABI."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, output, abi = sys.argv[1:]
directory = Path(output)
directory.mkdir(parents=True, exist_ok=True)
tests = Path(__file__).resolve().parents[2]
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=" + abi,
        "-O2", "-fno-eval-calls", "-fcheck-machine-writes"]
home = r"-?\d*\(%r(?:bp|sp)\)"

for fixture in (tests / "backend/native/scratch_colors.x",
                tests / "target/x86_64/loop_operand_folds.x",
                tests / "language/semantics/memory_intrinsics.x", Path(__file__).with_suffix(".x")):
    source = directory / fixture.name
    source.write_text(fixture.read_text() +
                      '\n[[abi("sysv_abi")]] global u32 check_pressure() { return (u32)test_entry(); }\n')
    flags = {"scratch_colors": ["-g"], "loop_operand_folds": ["-march=x86-64-v3"],
             "memory_intrinsics": ["-g", "-I", str(fixture.parent)], "pressure_folds": ["-fno-register-allocation"]}[fixture.stem]
    for folded in (True, False):
        disable = "-fno-peephole2" if fixture.stem == "memory_intrinsics" else "-fno-fold-memory-operands"
        mode = [] if folded else [disable]
        assembly = subprocess.check_output([*args, *flags, *mode, "-S", source, "-o", "-"], text=True)
        if fixture.stem == "scratch_colors":
            body = assembly.split("\ncrowded:\n", 1)[1].split("\n.size crowded,", 1)[0]
            update = re.search(r"^\t(?:add|xor|and|or)[lq]\s+(?:%\w+|\$-?\d+), " + home, body, re.M)
            assert bool(update) == folded, body
        elif fixture.stem == "pressure_folds":
            for name, pattern in (("smaller", r"cmpq\s+" + home + r", %"),
                                  ("equal", r"cmpq\s+\$1712, " + home),
                                  ("masked", r"testb\s+\$16, " + home)):
                symbol = assembly.split("\n" + name + ":\n", 1)[1].split("\n.size " + name + ",", 1)[0]
                assert bool(re.search(pattern, symbol)) == folded, symbol
        elif fixture.stem == "memory_intrinsics":
            symbol = re.search(r"^(__cross_static_\d+_check_copy):$", assembly, re.M).group(1)
            body = assembly.split("\n" + symbol + ":\n", 1)[1].split("\n.size " + symbol + ",", 1)[0]
            stores = list(re.finditer(r"^\tmovb\s+%\w+, (?:[123])?\((%\w+),%\w+\)$", body, re.M))
            assert len(stores) >= 4, body
            first, fourth = stores[0], stores[3]
            assert re.search(r"\tmovq\s+" + home + r", " + first.group(1) + r"\n\Z", body[:first.start()]), body
            reloads = re.findall(r"^\tmovq\s+" + home + r", " + first.group(1) + "$",
                                 body[first.end():fourth.start()], re.M)
            assert len(reloads) == (0 if folded else 3), body
        elif folded:
            body = assembly.split("\nupdate_rows:\n", 1)[1].split("\n.size update_rows,", 1)[0]
            assert re.search(r"^\taddl\s+%\w+, %\w+\n\tjns\s", body, re.M), body
        if "-march=x86-64-v3" in flags and not {"avx2", "bmi2", "fma"} <= set(Path("/proc/cpuinfo").read_text().split()):
            continue
        obj, exe = directory / "fixture.o", directory / "fixture"
        subprocess.run([*args, *flags, *mode, "-c", source, "-o", obj], check=True)
        subprocess.run([cxx, "-DCROSS_ENTRY=check_pressure", tests / "support/native_entry.cpp",
                        obj, "-o", exe], check=True)
        subprocess.run([exe], check=True)
