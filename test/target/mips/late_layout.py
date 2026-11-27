# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import re
import subprocess
import sys

cc, unit_dir, output = sys.argv[1:]
units = Path(unit_dir)
output = Path(output)
output.mkdir(parents=True, exist_ok=True)

def dump(name, cpu, *extra):
    return subprocess.run(
        [cc, "-S", "-O2", "-fno-eval-calls", "--print-machine-after=final",
         "-target=mips-unknown-elf", "-mabi=o32", f"-march={cpu}", *extra,
         units / f"{name}.x", "-o", output / f"{name}.s"],
        check=True, capture_output=True, text=True).stderr

patch = dump("patch_layout", "r3000")
assert len(re.findall(r"mips\.control\.data8 ", patch)) == 1
for width in (8, 16, 32, 64):
    assert re.search(
        rf"mips\.control\.b @(\S+) [^\n]*\n"
        r"\s+delay-slot mips\.control\.nop [^\n]*\n"
        rf"\s+mips\.control\.align [^\n]*\n\s+mips\.control\.data{width} [^\n]*\n"
        r"\s+mips\.control\.label @\.Lcross\.patch\.value\.\d+\.end [^\n]*\n"
        r"\s+mips\.control\.align 2:u32 [^\n]*\n\s+mips\.control\.label @\1 ",
        patch,
    ), f"missing selected {width}-bit patch layout"

local = dump("branch_forms", "mips32r2")
for form in ("mips.float.unordered", "mips.insn.cvt.s.w", "mips.insn.cvt.d.w", "mips.ll", "mips.sc"):
    assert form in local, f"missing {form}"
assert re.search(r"conditional-branch @\.L\S+\.tmp\.\d+ .*predicate mips\.b", local)
assert "mips.control.label @.L" in local

partition = dump("hot_cold", "vr4300", f"-fprofile-sample-use={units / 'hot_cold.prof'}")
assert re.search(r"mips\.control\.j @\.L\S+\.bb\.\d+ reloc\(jump26\)", partition)
assert re.search(r"mips\.control\.fallthrough @\.L\S+", partition)
