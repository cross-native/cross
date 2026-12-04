# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A user ABI selects the assembler's bare ELF symbol and section layout."""
from pathlib import Path
import subprocess
import sys

assembler, compiler, directory = sys.argv[1:]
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


def object_bytes(abi, *flags, triple="mips-unknown-elf", models=(model,)):
    obj = out / "layout.o"
    subprocess.run([assembler, "-target", triple, *("--model=" + str(m) for m in models),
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


def print_abi(abi, *models):
    return subprocess.check_output([compiler, "-target", "mips-unknown-elf",
                                    *("--model=" + str(m) for m in models),
                                    "--print-model-entry=abi:" + abi], text=True)


layout = "bare_elf_traditional_format"
original = out / "original.xm"
listing = print_abi("o32")
assert f"    {layout} = true;\n" in listing
original.write_text(listing)
assert object_bytes("o32", models=[original]) == native

full_replacement = out / "full-replacement.xm"
full_replacement.write_text(listing.replace(f"    {layout} = true;\n", ""))
assert object_bytes("o32", models=[full_replacement]) == system_v

tuned = out / "tuned.xm"
tuned.write_text('abi "o32" { replaces = true; inherits = "o32"; }\n')
assert f"{layout} = true;" in print_abi("o32", tuned)
assert object_bytes("o32", models=[tuned]) == native

override = out / "override.xm"
override.write_text(f'abi "o32" {{ replaces = true; inherits = "o32"; {layout} = false; }}\n')
exported = out / "exported.xm"
exported.write_text(print_abi("o32", override))
assert f"{layout} = false;" in exported.read_text()
assert object_bytes("o32", models=[exported]) == system_v

custom = out / "custom.xm"
custom_listing = print_abi("native-layout", model)
assert f"{layout} = true;" in custom_listing
custom.write_text(custom_listing)
assert object_bytes("native-layout", models=[model, custom]) == object_bytes("native-layout")
