# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A user ABI selects the assembler's bare ELF symbol and section layout."""
from pathlib import Path
import subprocess
import sys

assembler, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
model = out / "abi.xm"
model.write_text("""
abi "inherited" { inherits = "o32"; }
abi "sysv-layout" { inherits = "o32"; bare_elf_traditional_format = false; }
abi "native-layout" { inherits = "x32"; bare_elf_traditional_format = true; }
""")
source = out / "layout.s"
source.write_text(".data\n.local item\nitem: .word 0\n.globl exported\nexported: .word item\n")


def object_bytes(abi, *flags, triple="mips-unknown-elf"):
    obj = out / "layout.o"
    subprocess.run([assembler, "-target", triple, "--model=" + str(model),
                    "-mabi=" + abi, *flags, source, "-o", obj], check=True)
    return obj.read_bytes()


native = object_bytes("o32")
system_v = object_bytes("sysv-layout")
assert native != system_v
assert object_bytes("inherited") == system_v
assert object_bytes("sysv-layout", "--traditional-format") == native
assert object_bytes("native-layout") == object_bytes("x32", "--traditional-format")
assert object_bytes("native-layout") != object_bytes("x32")
assert object_bytes("o32", triple="mips-unknown-linux-gnu") == system_v
