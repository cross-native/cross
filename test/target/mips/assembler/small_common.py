# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check common symbol placement, size and alignment at assembly and partial link."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

assembler, linker, directory = sys.argv[1:]
directory = Path(directory)
directory.mkdir(parents=True, exist_ok=True)
source = Path(__file__).with_suffix(".s")
readelf = shutil.which("readelf") or shutil.which("llvm-readelf")
if not readelf:
    sys.exit(77)


def symbols(obj):
    table = subprocess.check_output([readelf, "-SWs", obj], text=True)
    sections = dict(re.findall(r"\[\s*(\d+)\]\s+(\.\S+)\s+\w+\s+[\da-f]+", table))
    result = {}
    for value, size, index, name in re.findall(
        r"^\s*\d+:\s+([\da-f]+)\s+(\d+)\s+OBJECT\s+\w+\s+DEFAULT\s+(\S+)\s+(\w+)$",
        table, re.M,
    ):
        result[name] = (sections.get(index, index), int(value, 16), int(size))
    return result


for limit, flags in [(8, []), (0, ["-G0"]), (4, ["-G", "4"]), (12, ["-G12"]), (0, ["-KPIC"])]:
    expected = None
    for tool, options in [(assembler, ["-target", "mips-unknown-elf"]), (shutil.which("mips64-elf-as"), ["-32"])]:
        if not tool:
            continue
        obj = directory / "common.o"
        subprocess.run([tool, *options, *flags, source, "-o", obj], check=True)
        rows = symbols(obj)
        for name in ("empty", "four", "eight", "nine", "bound"):
            section, _, size = rows[name]
            assert section == (".sbss" if size <= limit else ".bss"), (flags, name, rows[name])
        for name, alignment in [("shared", 8), ("large", 16), ("aligned", 32)]:
            assert rows[name][:2] == ("COM", alignment), rows[name]
        if expected is not None:
            assert rows == expected, (flags, rows, expected)
        expected = rows

# Link the Cross object and compare raw symbol indices at both thresholds.
obj = directory / "cross.o"
subprocess.run([assembler, "-target", "mips-unknown-elf", source, "-o", obj], check=True)
for flags, small in [([], True), (["-G4"], False)]:
    for link in (linker, shutil.which("mips64-elf-ld")):
        if link:
            partial = directory / "partial.o"
            subprocess.run([link, "-r", *flags, obj, "-o", partial], check=True)
            rows = symbols(partial)
            expected = ("SCOM", "SCOMMON", "PRC[0xff03]") if small else ("COM",)
            assert rows["large"][0] == "COM" and rows["shared"][0] in expected, rows
