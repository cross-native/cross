# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import re
import subprocess
import sys
from pathlib import Path


def run(*args):
    return subprocess.run(args, check=True, capture_output=True, text=True)


def body(text, name):
    return re.search(rf"<{name}>:\n([^\n]+\n)+", text)[0]


def check(flags, relocation, expected):
    obj = output / "materialization.o"
    machine = run(cc, "-c", "-O2", "-g", "-fno-schedule-insns2", "-fno-delayed-branch",
                  *flags, source, "-o", obj,
                  "--print-machine-after=split-allocated-materializations").stderr
    disassembly = run("llvm-objdump", "-d", "-r", obj).stdout
    word = body(disassembly, "materialization_word")
    # The exact I-format words are independent of endian spelling and aliases.
    byte_order = "little" if obj.read_bytes()[5] == 1 else "big"
    words = [int.from_bytes(bytes.fromhex(field), byte_order)
             for field in re.findall(r"^\s*[0-9a-f]+:\s+((?:[0-9a-f]{2} ){3}[0-9a-f]{2})", word, re.M)]
    assert words[:2] == [0x3c021234, 0x3442abcd], word
    assert re.search(r"mips\.lui 4660:u32", machine), machine
    assert re.search(r"mips\.ori\.lo 43981:u32 uses\(\$v0:i32\)", machine), machine
    assert "mips.mtc1 uses($t0:i32)" in machine, machine
    page = body(disassembly, "materialization_page")
    assert relocation in page, page
    for pattern in expected:
        assert re.search(pattern, machine), machine


cc, source, output = sys.argv[1:]
output = Path(output)
output.mkdir(parents=True, exist_ok=True)

for flags in [
    ["-mprofile=r3000-o32"],
    ["-target", "mips-unknown-elf", "-mabi=o32", "-march=mips2"],
    ["-mprofile=vr4300-o32"],
    ["-target", "mipsel-unknown-elf", "-mabi=o32", "-march=mips32r2"],
    ["-target", "mips-unknown-elf", "-mabi=o32", "-march=mips32r6"],
    ["-target", "mips64-unknown-elf", "-mabi=n64", "-march=mips64"],
    ["-target", "mips64el-unknown-elf", "-mabi=n64", "-march=mips64r6"],
]:
    check(flags, "R_MIPS_HI16", [r"mips\.lui\.hi @.*materialization_local",
                                  r"mips\.addiu\.lo @.*materialization_local",
                                  r"mips\.lui\.hi bb\d+",
                                  r"mips\.addiu\.lo bb\d+"])

check(["-mprofile=vr4300-o32", "-fPIC"], "R_MIPS_GOT16",
      [r"mips\.load\.got @.*materialization_local",
       r"mips\.pointer\.offset %\d+:i32\(\$\w+\), @.*materialization_local reloc\(lo\)"])
check(["-target", "mips64-unknown-elf", "-mabi=n64", "-march=mips64", "-fPIC"],
      "R_MIPS_GOT_PAGE",
      [r"mips\.load\.got\.page @.*materialization_local",
       r"mips\.pointer\.offset %\d+:i64\(\$\w+\), @.*materialization_local reloc\(got_ofst\)"])
check(["-mprofile=vr4300-o32", "-mdata-bases=mips-gp"], "R_MIPS_GPREL16",
      [r"mips\.global\.address @.*materialization_local"])

padding = output / "padding.o"
run(cc, "-c", "-Og", "-mprofile=vr4300-o32", "-mfix4300", "-fno-schedule-insns2",
    Path(source).with_name("materialization_padding.x"), "-o", padding)
sequence = body(run("llvm-objdump", "-d", "-r", padding).stdout, "materialization_padding")
# Both issued halves of the constant separate MFHI from the next HI/LO write.
assert re.search(r"\bmfhi\b[^\n]*\n[^\n]*\blui\b[^\n]*\n[^\n]*\bori\b[^\n]*\n"
                 r"[^\n]*\bmult\b", sequence), sequence

scheduled = output / "scheduled.o"
machine = run(cc, "-c", "-O2", "-mprofile=vr4300-o32", source, "-o", scheduled,
              "--print-machine-after=split-allocated-materializations").stderr
assert "mips.ori 43981:u32" in machine, machine
disassembly = run("llvm-objdump", "-d", "-r", scheduled).stdout
word = body(disassembly, "materialization_word")
assert re.search(r"\blui\b[^\n]*\n[^\n]*\bjr\b[^\n]*\n[^\n]*\bori\b", word), word

# A non-fallthrough arm of the label selection moves the low address
# word to the otherwise empty ordinary jump slot, with its relocation.
label_code = body(disassembly, "materialization_label")
assert re.search(r"\bb\b[^\n]*\n[^\n]*\baddiu\b[^\n]*\n[^\n]*R_MIPS_LO16",
                 label_code), label_code
early_source = Path(source).with_name("materialization_return_slot.x")
run(cc, "-c", "-O2", "-mprofile=vr4300-o32", early_source, "-o", scheduled)
disassembly = run("llvm-objdump", "-d", "-r", scheduled).stdout
early = body(disassembly, "materialization_early_word")
assert re.search(r"\bjr\b[^\n]*\n[^\n]*\bori\b", early), early

integer = Path(source).with_name("materialization_integer.x")
machine = run(cc, "-c", "-O2", "-mprofile=vr4300-x64", integer, "-o", scheduled,
              "--print-machine-after=split-allocated-materializations").stderr
for opcode in ("sltu", "slt", "xori", "xor.word", "sltiu", "dsll32", "dsrl32"):
    assert re.search(rf"mips\.{re.escape(opcode)}[ \n]", machine), machine
disassembly = run("llvm-objdump", "-d", "-r", scheduled).stdout
for name, *words in (
        ("compare_unsigned", "sltu", "jr", "xori"),
        ("compare_signed", "slt", "jr", "xori"),
        ("compare_equal", "xor", "jr", "sltiu"),
        ("compare_immediate", "addiu", "jr", "sltiu"),
        ("extend_word", "dsll32", "dsrl32")):
    sequence = body(disassembly, name)
    pattern = r"[^\n]*\n[^\n]*".join(rf"\b{word}\b" for word in words)
    assert re.search(pattern, sequence), sequence
