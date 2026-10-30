# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check an object's .cross.groups table through llvm-readelf.

Usage: check_table.py READELF OBJECT RELOCATION NAME,... SYMBOL=GROUP...

NAME,... are the named groups in table order. SYMBOL=GROUP says that the
section defining SYMBOL belongs to GROUP; an empty GROUP is the default
group, whose sections no entry names.
"""

import re
import subprocess
import sys


def readelf(tool, path, *options):
    return subprocess.run([tool, "--wide", *options, path], check=True,
                          capture_output=True, text=True).stdout


def fail(message):
    sys.exit("check_table: " + message)


def main():
    tool, path, relocation, names = sys.argv[1:5]
    names = names.split(",")
    members = dict(argument.split("=", 1) for argument in sys.argv[5:])

    header = readelf(tool, path, "-h")
    wide = "ELF64" in header
    address = 8 if wide else 4
    order = "big" if "big endian" in header else "little"
    # A little-endian MIPS64 r_info reads with the symbol in its low half.
    swapped = wide and order == "little" and re.search(r"Machine:\s+MIPS", header)

    sections = {}
    for line in readelf(tool, path, "-S").splitlines():
        match = re.match(r"\s*\[\s*(\d+)\]\s+(\S+)\s+(\S+)\s+[0-9a-f]+\s+[0-9a-f]+"
                         r"\s+([0-9a-f]+)\s+[0-9a-f]+\s+(\S*?)\s*(\d+)\s+(\d+)\s+(\d+)$", line)
        if match:
            sections[int(match.group(1))] = match.groups()[1:]
    table = [index for index, section in sections.items() if section[0] == ".cross.groups"]
    if len(table) != 1:
        fail("expected one .cross.groups section")
    _, kind, _, flags, _, _, alignment = sections[table[0]]
    if kind != "PROGBITS" or flags != "E" or int(alignment) != address:
        fail(f".cross.groups is {kind}, flags '{flags}', alignment {alignment}")

    data = bytearray()
    for line in readelf(tool, path, "-x", ".cross.groups").splitlines():
        match = re.match(r"\s*0x[0-9a-f]+ ((?:[0-9a-f]{2,8} ){1,4})", line + " ")
        if match:
            data += bytes.fromhex(match.group(1).replace(" ", ""))

    def u32(offset):
        return int.from_bytes(data[offset:offset + 4], order)

    version, groups, entries, strings = u32(0), u32(4), u32(8), u32(12)
    if version != 1 or groups != len(names):
        fail(f"version {version}, {groups} groups")
    found = []
    for group in range(groups):
        start = strings + u32(16 + 4 * group)
        found.append(data[start:data.index(0, start)].decode())
    if found != names:
        fail(f"group names {found}, expected {names}")
    first = (16 + 4 * groups + address - 1) // address * address
    entry_bytes = 2 * address
    if first + entries * entry_bytes != strings:
        fail("entries do not end at the names")

    symbols = {}
    section_symbols = {}
    for line in readelf(tool, path, "-s").splitlines():
        fields = line.split()
        if len(fields) >= 7 and fields[0].endswith(":") and fields[6].isdigit():
            index = int(fields[0][:-1])
            if fields[3] == "SECTION":
                section_symbols[index] = int(fields[6])
            elif len(fields) == 8:
                symbols[fields[7]] = int(fields[6])

    grouped = {}
    in_table = False
    relocations = 0
    for line in readelf(tool, path, "-r").splitlines():
        if line.startswith("Relocation section"):
            in_table = "'.rel.cross.groups'" in line or "'.rela.cross.groups'" in line
            continue
        fields = line.split()
        if not in_table or len(fields) < 3 or not re.fullmatch(r"[0-9a-f]+", fields[0]):
            continue
        # MIPS64 shows a type triple whose first type applies.
        offset, info, kind = int(fields[0], 16), int(fields[1], 16), fields[2].split("/")[0]
        symbol = info & 0xffffffff if swapped else info >> 32 if wide else info >> 8
        if kind != relocation:
            fail(f"relocation {kind}, expected {relocation}")
        if symbol not in section_symbols:
            fail(f"relocation at {offset:#x} is not against a section symbol")
        entry, rest = divmod(offset - first, entry_bytes)
        if offset < first or entry >= entries or rest != entry_bytes - address:
            fail(f"relocation at {offset:#x} is not an entry's address word")
        group = u32(first + entry * entry_bytes)
        if group >= groups:
            fail(f"entry {entry} names group {group}")
        # REL keeps the addend in the word, RELA in the relocation.
        addend = int.from_bytes(data[offset:offset + address], order)
        if len(fields) >= 2 and fields[-2] in "+-":
            addend += int(fields[-1], 16)
        if addend != 0:
            fail(f"entry {entry} is not at offset 0 of its section")
        grouped.setdefault(names[group], set()).add(section_symbols[symbol])
        relocations += 1
    if relocations != entries:
        fail(f"{relocations} relocations for {entries} entries")

    for symbol, group in members.items():
        section = symbols.get(symbol)
        if section is None:
            fail(f"no symbol {symbol}")
        owners = [name for name, listed in grouped.items() if section in listed]
        if owners != ([group] if group else []):
            fail(f"{symbol} is in section {section} of groups {owners}, expected '{group}'")


main()
