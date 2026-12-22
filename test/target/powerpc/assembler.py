#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""assembler.py AS WORK SOURCE CPU [CC]: checks each instruction of SOURCE
against the word, and the relocation if any, in its comment, `# NAME: WORD`
or `# WORD TYPE SYMBOL+ADDEND`. Where GNU as for PowerPC is installed, it has
to write the same words. With CC, SOURCE holds one statement for each form of
the shipped instruction table."""
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

NAMES = {1: "ADDR32", 2: "ADDR24", 3: "ADDR16", 4: "ADDR16_LO", 5: "ADDR16_HI", 6: "ADDR16_HA", 7: "ADDR14", 10: "REL24",
         11: "REL14", 26: "REL32", 32: "SDAREL16", 109: "EMB_SDA21"}


def text_and_relocations(path):
    data = path.read_bytes()
    assert data[:6] == b"\x7fELF\x01\x02" and struct.unpack_from(">H", data, 18)[0] == 20, "not a PowerPC object"
    table, count, names = struct.unpack_from(">I", data, 32)[0], *struct.unpack_from(">HH", data, 48)
    headers = [struct.unpack_from(">10I", data, table + 40 * i) for i in range(count)]
    string = lambda section, at: data[headers[section][4] + at:].split(b"\0", 1)[0].decode()
    sections = {string(names, h[0]): i for i, h in enumerate(headers)}
    text = headers[sections[".text"]]
    words = struct.unpack_from(f">{text[5] // 4}I", data, text[4])
    relocations = {}
    if ".rela.text" in sections:
        rela = headers[sections[".rela.text"]]
        symbols = headers[rela[6]]
        for at in range(rela[4], rela[4] + rela[5], 12):
            offset, info, addend = struct.unpack_from(">IIi", data, at)
            name, _, _, kind, _, home = struct.unpack_from(">IIIBBH", data, symbols[4] + 16 * (info >> 8))
            spelled = string(names, headers[home][0]) if kind & 15 == 3 else string(symbols[6], name)
            relocations[offset] = f"R_PPC_{NAMES[info & 255]} {spelled}{addend:+d}".removesuffix("+0")
    return words, relocations


assembler, work, source, cpu = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3]), sys.argv[4]
work.mkdir(parents=True, exist_ok=True)
expected = []
for number, line in enumerate(source.read_text().splitlines(), 1):
    if m := re.match(r"\t\S.*# (?:(\S+): )?([0-9a-f]{8})(?: (\S+ \S+))?$", line):
        expected.append((number, m[1], int(m[2], 16), m[3]))
output = work / "cross.o"
subprocess.run([assembler, "-target", "powerpc-none-eabi", f"-march={cpu}", source, "-o", output], check=True)
words, relocations = text_and_relocations(output)
assert len(words) == len(expected), f"{len(words)} words for {len(expected)} statements"
wrong = []
for i, ((number, _, value, relocation), word) in enumerate(zip(expected, words)):
    # The relocation of a halfword starts at it.
    place = 4 * i + (2 if relocation and re.search("ADDR16|SDAREL16", relocation) else 0)
    if word != value or relocations.pop(place, None) != relocation:
        wrong.append(f"{source.name}:{number}: {word:08x}, not {value:08x} {relocation or ''}")
wrong += [f"unexpected {relocation} at {place:#x}" for place, relocation in relocations.items()]
gnu = next(filter(None, map(shutil.which, ("powerpc-linux-gnu-as", "powerpc-none-eabi-as", "powerpc-eabi-as"))), None)
if gnu:
    # GNU as leaves mftb out of the 750CL.
    copy, output = work / "gnu.s", work / "gnu.o"
    copy.write_text(re.sub(r"(?m)^\tmftb.*: ([0-9a-f]{8})$", r"\t.long\t0x\1", source.read_text()))
    subprocess.run([gnu, f"-m{cpu}", "-mregnames", copy, "-o", output], check=True)
    if text_and_relocations(output) != text_and_relocations(work / "cross.o"):
        wrong.append(f"GNU as writes other words for {source.name}")
if len(sys.argv) > 5:
    listing = subprocess.run([sys.argv[5], "-target", "powerpc-none-eabi", "--print-instructions"], check=True,
                             capture_output=True, text=True).stdout
    forms = len(re.findall(r"source: shipped:powerpc_instructions[.]xm:\d+", listing))
    names = {name for _, name, _, _ in expected}
    if not forms == len(names) == len(expected):
        wrong.append(f"{len(expected)} statements name {len(names)} entries; the shipped table has {forms} forms")
if wrong:
    sys.exit("\n".join(wrong[:40]))
print(len(expected), "statements match", "with GNU as" if gnu else "")
