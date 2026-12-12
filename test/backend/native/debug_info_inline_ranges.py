# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Every byte attributed to an inline body must have the corresponding frames."""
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
header = source.with_suffix(".h")
obj = work / "ranges.o"
flags = {"mips": ["-mprofile=vr4300-o32"], "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
         "aarch64": ["-target", "aarch64-none-elf"]}
subprocess.run([cc, "-c", "-O2", "-g", *flags[arch], source, "-o", obj], check=True)
subprocess.run([dump, "--verify", obj], check=True)
info = subprocess.check_output([dump, "--debug-info", obj], text=True)
lines = subprocess.check_output([dump, "--debug-line", obj], text=True)
ranges = {"portion": [], "quantize": []}
for die in re.split(r"^0x[\da-f]+:", info, flags=re.M):
    if not die.lstrip().startswith("DW_TAG_inlined_subroutine"):
        continue
    name = re.search(r'DW_AT_abstract_origin\s+\(0x[\da-f]+ "[^"]*_(portion|quantize)"', die)[1]
    spans = re.findall(r"\[(0x[\da-f]+), (0x[\da-f]+)\)", die)
    if not spans:
        lo = re.search(r"DW_AT_low_pc\s+\((0x[\da-f]+)", die)[1]
        hi = re.search(r"DW_AT_high_pc\s+\((0x[\da-f]+)", die)[1]
        spans = [(lo, hi)]
    ranges[name].extend((int(a, 16), int(b, 16)) for a, b in spans)

# File zero is the caller, which shares line numbers with the header.
files = {int(n): Path(path).name for n, path in
         re.findall(r'file_names\[ *(\d+)\]:\s+name: "([^"]+)"', lines)}
rows = [(int(pc, 16), int(line), files[int(file)]) for pc, line, file in
        re.findall(r'^(0x[\da-f]+)\s+(\d+)\s+\d+\s+(\d+)', lines, re.M)]
seen = set()
for (pc, line, file), (end, _, _) in zip(rows, rows[1:]):
    if file != header.name or not line or pc == end:
        continue
    callee = "portion" if line <= 7 else "quantize"
    seen.add(callee)
    for frame in {callee, "quantize"}:
        assert all(any(a <= addr < b for a, b in ranges[frame]) for addr in range(pc, end)), (
            arch, file, line, hex(pc), hex(end), frame, ranges)
assert seen == ranges.keys(), (arch, seen)
