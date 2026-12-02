# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Verify the composite locations of a wide integer and a scalarized record."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, arch, directory = sys.argv[1:]
dump = shutil.which("llvm-dwarfdump")
if not dump:
    sys.exit(77)
work = Path(directory)
work.mkdir(exist_ok=True, parents=True)
source = Path(__file__).with_suffix(".x")
obj = work / "pieces.o"
flags = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi"],
    "aarch64": ["-target", "aarch64-none-elf"],
    "mips": ["-mprofile=vr4300-o32"],
}
subprocess.run([cc, "-c", "-g", "-O2", "-fno-eval-calls", "-fno-peel-loops",
                "-fno-unroll-loops", *flags[arch], source, "-o", obj], check=True)
subprocess.run([dump, "--verify", obj], check=True)
info = subprocess.check_output([dump, "--debug-info", obj], text=True)
for name in (("input", "result") if arch == "x86_64" else ("total", "input", "result")):
    match = re.search(rf'DW_AT_name\s+\("{name}"\)(.*?)(?=\n0x|\Z)', info, re.S)
    assert match and any(line.count("DW_OP_piece") >= 2
                         for line in match[1].splitlines()), (arch, name)

# The unused half of each ABI register is still readable until the whole
# carrier is clobbered. The later entries can describe the surviving fields.
source = Path(__file__).with_name("debug_info_record_carriers.x")
record_flags = ["-mprofile=mips64-n64", "-mabi=n64"] if arch == "mips" else flags[arch]
subprocess.run([cc, "-c", "-g", "-O2", "-fno-eval-calls", "-fno-ipa-ra",
                *record_flags, source, "-o", obj], check=True)
subprocess.run([dump, "--verify", obj], check=True)
result = subprocess.check_output([dump, "--name=result", obj], text=True)
whole = r"\[(0x[\da-f]+), (0x[\da-f]+)\): DW_OP_reg[^,]+, DW_OP_piece 0x8, DW_OP_reg[^,]+, DW_OP_piece 0x8"
assert any(int(start, 16) < int(end, 16) for start, end in re.findall(whole, result)), (arch, result)
