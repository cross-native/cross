# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check what non-allocated sections hold for addresses of removed code."""
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

arch, cc, assembler, linker, directory = sys.argv[1:]
work = Path(directory).resolve()
work.mkdir(parents=True, exist_ok=True)
dump = shutil.which("llvm-dwarfdump")
if not dump:
    sys.exit(77)
triple, flags, width, ret = {
    "x86_64": ("x86_64-unknown-linux-gnu", [], 8, "ret"),
    "aarch64": ("aarch64-none-elf", [], 8, "ret"),
    "powerpc": ("powerpc-unknown-linux-gnu", [], 4, "blr"),
    "mips32": ("mips-unknown-elf", ["-march=vr4300", "-mabi=o32"], 4, "jr $ra\n\tnop"),
    "mips64": ("mips64el-unknown-elf", ["-march=mips64r2", "-mabi=n64"], 8, "jr $ra\n\tnop"),
}[arch]
target = ["-target", triple, *flags]


def run(*args, ok=True):
    result = subprocess.run(args, cwd=work, text=True, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, timeout=60)
    assert (result.returncode == 0) == ok, (args, result.stdout)
    return result.stdout


def contents(path):
    """The entry point and each section's words, read as the fields below."""
    data = path.read_bytes()
    wide, order = data[4] == 2, "<" if data[5] == 1 else ">"
    entry, offset = struct.unpack_from(order + ("Q8xQ" if wide else "I4xI"), data, 24)
    size, count, names = struct.unpack_from(order + "HHH", data, 58 if wide else 46)
    headers = [struct.unpack_from(order + ("I4x8x8xQQ" if wide else "I4x4x4xII"), data, offset + i * size)
               for i in range(count)]
    table = data[headers[names][1]:]
    result = {}
    for name, start, length in headers:
        key = table[name:table.index(b"\0", name)].decode()
        word = "Q" if width == 8 else "I"
        result[key] = struct.unpack_from(order + word * 3 + "I", data, start) if length == 3 * width + 4 else None
        if key == ".debug_fields":
            result[key] = struct.unpack_from(order + "HI", data, start)
    return entry, result


# Each section names the removed `dead`, `dead+4`, the kept `entry`, and
# `dead` again in a 4-byte field.
word = ".8byte" if width == 8 else ".4byte"
source = (f'\t.section .text.entry,"ax"\n\t.globl entry\nentry:\n\t{ret}\n'
          f'\t.section .text.dead,"ax"\ndead:\n\t{ret}\n')
names = (".debug_info", ".debug_line", ".debug_ranges", ".debug_loc", ".extra")
for name in names:
    source += f'\t.section {name},"{"R" if name == ".extra" else ""}"\n\t{word} dead\n\t{word} dead+4\n\t{word} entry\n\t.4byte dead\n'
if arch == "powerpc":
    source += ('.section .tdata.dead,"awT",@progbits\nunused: .long 1\n'
               '.section .debug_fields,""\n.short dead+5\n.long unused@dtprel+32768\n')
elif arch.startswith("mips"):
    source += ('.section .debug_fields,""\n.align 0\n.reloc ., R_MIPS_16, dead\n'
               '.short 5\n.4byte dead\n')
(work / "fields.s").write_text(source)
run(assembler, *target, "-o", "fields.o", "fields.s")

ones = (1 << 8 * width) - 1


def check(output, expected, *options):
    run(linker, "--gc-sections", "-e", "entry", *options, "fields.o", "-o", output)
    entry, fields = contents(work / output)
    for name in names:
        value, plus = expected[name] if isinstance(expected[name], tuple) else (expected[name],) * 2
        want = (value & ones, plus & ones, entry, value & 0xffffffff)
        assert fields[name] == want, (output, name, [hex(v) for v in fields[name]])
    if arch == "powerpc" or arch.startswith("mips"):
        value = expected[".debug_line"] & 0xffffffff
        assert fields[".debug_fields"] == (value & 0xffff, value), fields[".debug_fields"]


# DWARF tombstones by default; other sections keep the addend.
check("default.elf", {".debug_info": ones, ".debug_line": ones, ".debug_ranges": 1,
                      ".debug_loc": 1, ".extra": (0, 4)})
# The last matching rule wins, in any non-allocated section.
check("rules.elf", {".debug_info": 0x123456789, ".debug_line": 7, ".debug_ranges": 7,
                    ".debug_loc": 7, ".extra": 0x55},
      "-z", "dead-reloc-in-nonalloc=.debug_*=7", "-z", "dead-reloc-in-nonalloc=.debug_info=0x123456789",
      "-z", "dead-reloc-in-nonalloc=.ex*=0x55")
for bad in (".debug_info", ".debug_info=", "=1", ".debug_info=-1", ".debug_info=x"):
    output = run(linker, "-z", "dead-reloc-in-nonalloc=" + bad, "fields.o", "-o", "bad.elf", ok=False)
    assert "dead-reloc-in-nonalloc" in output, output

# Compiled debugging information of a removed function.
(work / "unit.x").write_text("global i32 unused(i32 x) { return x * 5 - 7; }\n"
                             "global i32 entry() { return 3; }\n")
run(cc, *target, "-O2", "-g", "-ffunction-sections", "-c", "unit.x", "-o", "unit.o")
run(linker, "--gc-sections", "-e", "entry", "unit.o", "-o", "unit.elf")
assert "No errors." in run(dump, "--verify", "unit.elf")
info = run(dump, "--debug-info", "unit.elf")
low = {re.search(r'DW_AT_name\t\("(\w+)"\)', die)[1]: re.search(r"DW_AT_low_pc\t\(([^)]*)\)", die)[1]
       for die in info.split("DW_TAG_subprogram")[1:]}
# llvm-dwarfdump shows the all-ones tombstone as dead code.
assert low["unused"] == "dead code" and int(low["entry"], 16) not in (0, ones), low
ranges = run(dump, "--debug-rnglists", "unit.elf")
assert f"[0x{ones:0{2 * width}x}," in ranges and not re.search(r"\[0x0+,", ranges), ranges
