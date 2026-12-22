#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""DOL directories, grouping, alignment, and zero fill."""
import struct
import subprocess
import sys
from pathlib import Path

assembler, linker, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(parents=True, exist_ok=True)
source = work / "image.s"
unit = work / "image.o"
layout = work / "image.ld"
image = work / "image.dol"


def link(text, body=None, error=None):
    source.write_text(".globl _start\n_start:\n blr\n" + text)
    subprocess.run([assembler, "-target", "powerpc-none-eabi", source, "-o", unit], check=True)
    args = ["--oformat=dol"]
    if body is not None:
        layout.write_text("image app [[format(dol)]] (.v = 0x80003100) { text { *(.text) }; " + body + " }")
        args = ["-T", layout]
    result = subprocess.run([linker, *args, unit, "-o", image], capture_output=True, text=True)
    if error:
        assert result.returncode and error in result.stderr, result.stderr
        return
    assert not result.returncode and not result.stderr, result.stderr
    return image.read_bytes()


header = [0] * 64
header[0], header[18], header[36], header[56] = 256, 0x80003100, 32, 0x80003100
code = bytes.fromhex("4e800020") + bytes(28)
assert link("") == struct.pack(">64I", *header) + code
header[7], header[25], header[43] = 288, 0x80003120, 64
header[54], header[55] = 0x80003160, 32
assert link('.section .rodata,"a"\n.byte 1\n.data\n.byte 2\n.bss\n.space 8\n') == (
    struct.pack(">64I", *header) + code + b"\1" + bytes(31) + b"\2" + bytes(31))

for kind, flags, limit in [("code", "ax", 7), ("data", "aw", 11)]:
    count = limit + (kind == "data")
    inputs = "".join(f'.section .part{i},"{flags}"\n.long {i}\n' for i in range(count))
    sections = "".join(f".v = .v + 60; part{i} {{ *(.part{i}) }}; " for i in range(count))
    link(inputs, sections, f"more than {limit} {kind} segments")
    packed = "".join(f"part{i} {{ *(.part{i}) }}; " for i in range(count))
    link(inputs, ".v = align(.v, 32); " + packed)
link(".bss\n.space 4\n", "[[noload]] bss { *(.bss) };", "zero range overlaps code")

# A constant that is zero stays near the others, however much data follows.
link(".globl zero\n lwz %r3,zero@sda21(0)\n lwz %r4,one@sda21(0)\n"
     '.section .sdata2,"a"\none: .long 1\n.data\n.space 0x20000\n.section .sbss2,"a",@nobits\nzero: .space 4\n')
layout.write_text("SECTIONS { .text : { *(.text) } }")
result = subprocess.run([linker, "--oformat=dol", "-T", layout, unit, "-o", image], capture_output=True, text=True)
assert result.returncode and "--oformat=dol requires an image with [[format(dol)]]" in result.stderr, result.stderr
