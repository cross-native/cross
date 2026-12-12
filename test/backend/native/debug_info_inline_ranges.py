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

# Each helper has one concrete instance. Check its call site as well as
# its ranges, including the enclosing instance of each inner call.
calls = {"quantize": (source, 7), "portion": (header, 10),
         "append": (source, 11), "advance": (header, 29)}
scopes = {}
for die in re.split(r"^0x[\da-f]+:", info, flags=re.M):
    if die.lstrip().startswith("DW_TAG_inlined_subroutine"):
        name = re.search(r'DW_AT_abstract_origin\s+\(0x[\da-f]+ "[^"]*_([a-z]+)"', die)[1]
        path, line = calls[name]
        assert Path(re.search(r'DW_AT_call_file\s+\("([^"]+)"', die)[1]).name == path.name
        assert int(re.search(r'DW_AT_call_line\s+\((\d+)', die)[1]) == line
    elif die.lstrip().startswith("DW_TAG_subprogram") and "DW_AT_low_pc" in die:
        name = re.search(r'DW_AT_name\s+\("([^"]+)"', die)[1]
    else:
        continue
    spans = re.findall(r"\[(0x[\da-f]+), (0x[\da-f]+)\)", die)
    if not spans:
        lo = re.search(r"DW_AT_low_pc\s+\((0x[\da-f]+)", die)[1]
        hi = re.search(r"DW_AT_high_pc\s+\((0x[\da-f]+)", die)[1]
        spans = [(lo, hi)]
    for lo, hi in spans:
        for pc in range(int(lo, 16), int(hi, 16)):
            scopes.setdefault(pc, []).append(name)

# Check all bytes of both functions, including variable-length instructions,
# delay slots and rows that cross a range boundary. Ignore alignment padding.
files = {int(n): Path(path).name for n, path in
         re.findall(r'file_names\[ *(\d+)\]:\s+name: "([^"]+)"', lines)}
rows = [(int(pc, 16), int(line), files[int(file)], "end_sequence" in rest)
        for pc, line, file, rest in re.findall(r'^(0x[\da-f]+)\s+(\d+)\s+\d+\s+(\d+)(.*)', lines, re.M)]
locations = {}
for (pc, line, file, stop), (end, *_) in zip(rows, rows[1:]):
    if not stop:
        for addr in range(pc, end):
            locations[addr] = (file, line)

expected = {}
for file, first, last, frames in [
        (source, 6, 8, ["convert"]), (source, 10, 12, ["emit"]),
        (header, 4, 7, ["convert", "quantize", "portion"]),
        (header, 9, 12, ["convert", "quantize"]),
        (header, 16, 26, ["emit", "append", "advance"]),
        (header, 28, 30, ["emit", "append"])]:
    for line in range(first, last + 1):
        expected[file.name, line] = frames

seen = set()
for pc, frames in scopes.items():
    location = locations.get(pc)
    assert expected.get(location) == frames, (arch, hex(pc), location, frames)
    seen.add(frames[-1])
assert seen == calls.keys() | {"convert", "emit"}, (arch, seen)
