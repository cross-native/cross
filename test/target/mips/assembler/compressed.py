# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Check compressed instruction encoding and standard/compressed ELF links."""

from pathlib import Path
import struct
import subprocess
import sys

assembler, linker, directory = sys.argv[1:]
directory = Path(directory)
directory.mkdir(parents=True, exist_ok=True)
fixtures = Path(__file__).resolve().parent


def run(command, *, stdin=None, error=None):
    result = subprocess.run(command, input=stdin, text=True, capture_output=True)
    if error is None:
        assert result.returncode == 0, result.stderr
    else:
        assert result.returncode and error in result.stderr, result.stderr


def assemble(source, target, output, *, error=None, fatal_warnings=False, march="mips32r2"):
    flags = [assembler, "-target", target, "-march=" + march, "-mabi=32", "-o", output]
    if fatal_warnings:
        flags.append("--fatal-warnings")
    if isinstance(source, Path):
        run([*flags, source], error=error)
    else:
        run([*flags, "-"], stdin=source, error=error)


def elf(path):
    data = path.read_bytes()
    endian = "<" if data[5] == 1 else ">"
    entry, _, shoff, flags = struct.unpack_from(endian + "4I", data, 24)
    entsize, count, names = struct.unpack_from(endian + "3H", data, 46)
    headers = [struct.unpack_from(endian + "10I", data, shoff + i * entsize)
               for i in range(count)]
    names = headers[names][4]
    sections = {}
    for header in headers:
        name = data[names + header[0]:data.index(b"\0", names + header[0])].decode()
        sections[name] = (header[3], data[header[4]:header[4] + header[5]])
    return endian, flags, entry, sections


def halfwords(endian, *words):
    return struct.pack(endian + "H" * len(words), *words)


script = directory / "layout.ld"
script.write_text("""
ENTRY(_start)
SECTIONS {
    . = 0x80100000;
    .text : { *(.text) }
    .data : { *(.data) }
}
""")
for endian, target, emulation in (
    (">", "mips-unknown-elf", "elf32ebmip"),
    ("<", "mipsel-unknown-elf", "elf32elmip"),
):
    boot = directory / "standard.o"
    assemble(fixtures / "compressed-start.s", target, boot)
    for mode, ase, flag, marker, body, words in (
        ("mips16", 0x400, 0x04000000, 0xf0,
         "li $2,65535\nsll.t $2,$3,8\nsave $ra,$s0-$s2,32\n",
         (0xf7ff, 0x6a1f, 0x3260, 0xf100, 0x64f4, 0x6500)),
        ("micromips", 0x800, 0x02000000, 0x80,
         "addu16 $2,$3,$4\naddiu $8,$9,100\n"
         "jalrs16 $25\nnop\njal target\nnop\ntarget: nop\n",
         (0x0546, 0x3109, 0x0064, 0x45f9, 0x0c00, 0xf400,
          0x0000, 0x0000, 0x0000, 0x0c00)),
    ):
        obj = directory / (mode + ".o")
        assemble(f".text\n.set noreorder\n.set {mode}\n{body}", target, obj)
        _, flags, _, sections = elf(obj)
        assert flags == 0x70001001 | flag, hex(flags)
        assert struct.unpack_from(endian + "I", sections[".MIPS.abiflags"][1], 12)[0] == ase
        assert sections[".text"][1] == halfwords(endian, *words), sections[".text"][1].hex()

        nop = 0x6500 if mode == "mips16" else 0x0c00
        assemble(f".text\n.set noreorder\njal packed\nnop\n.set push\n.set {mode}\n"
                 f"packed: .insn\n.half {nop}\n.set pop\nstandard: nop\n", target, obj)
        assert elf(obj)[3][".text"][1] == struct.pack(endian + "IIHHI", 0x0c000000, 0, nop, 0, 0)

        assemble(fixtures / f"compressed-{mode}.s", target, obj)
        image = directory / (mode + ".elf")
        run([linker, "-m", emulation, "-T", script, boot, obj, "-o", image])
        _, flags, entry, sections = elf(image)
        text = sections[".text"][1]
        assert flags & flag and entry == 0x80100000
        assert struct.unpack_from(endian + "I", text, 8)[0] == 0x74040017
        assert struct.unpack_from(endian + "I", sections[".data"][1])[0] == 0x8010005d
        assert bytes([0x12, marker]) in sections[".symtab"][1]
        run([linker, "-m", emulation, "-T", script, "-e", "compressed", boot, obj, "-o", image])
        assert elf(image)[2] == 0x8010005d

    run([linker, "-m", emulation, "-T", script, directory / "mips16.o", directory / "micromips.o",
         "-o", directory / "incompatible.elf"], error="cannot link MIPS16e and microMIPS")
    assemble(".set micromips\n.set noreorder\njals add_five\nnop\n"
             ".globl compressed\ncompressed: nop\n", target, obj)
    run([linker, "-m", emulation, "-T", script, boot, obj, "-o", image],
        error="unsupported jump between ISA modes")
    assemble(".set mips16\nli.t $2,256\n", target, obj, error="fits the operands")
    assemble(".set mips16\nli $8,1\n", target, obj, error="fits the operands")
    assemble(".set micromips\naddu16 $8,$3,$4\n", target, obj, error="fits the operands")
    assemble(".set micromips\nandi16 $2,$3,5\n", target, obj, error="fits the operands")
    assemble(".set micromips\n.set insn32\naddu16 $2,$3,$4\n", target, obj, error="insn32 mode")
    assemble(".set micromips\n.set insn32\njals ext\n", target, obj, error="fits the operands")
    assemble(".set micromips\nbeqzc $0,target\ntarget: nop\n", target, obj,
             error="fits the operands", march="mips32r6")
    assemble(".set mips16\n.set noreorder\njal ext\nli.e $2,900\n", target, obj,
             error="extended instruction in a MIPS16 delay slot", fatal_warnings=True)

    prefix = ".text\n.set noreorder\n.set micromips\n"
    assemble(prefix + "break16 3\nsdbbp16 5\n", target, obj, march="mips32r5")
    assert elf(obj)[3][".text"][1] == halfwords(endian, 0x4683, 0x46c5)
    assemble(prefix + "beqc $3,$10,target\nbltzalc $2,target\nbc1eqzc $f4,target\n"
             "bgezalc $3,target\ntarget: nop\n", target, obj, march="mips32r6")
    assert elf(obj)[3][".text"][1] == halfwords(
        endian, 0x7543, 6, 0xe042, 4, 0x4104, 2, 0xc063, 0, 0, 0)
    assemble(prefix + "bgeuc $3,$3,target\ntarget: nop\n", target, obj,
             error="fits the operands", march="mips32r6")

    script.write_text("""
ENTRY(_start)
SECTIONS {
    .text 0x80100000 : { *(.text) }
    .data 0x80100080 : { _gp = . + 16; *(.data) }
}
""")
    data = directory / "data.o"
    assemble(".data\n.globl item\n.type item,@object\nitem: .word 55\n",
             target, data, march="mips32r5")
    body = ".globl _start\n_start:\nnop16\n"
    for source in (
        "addiupc $2,item+4\nlw16 $3,%gp_rel(item)($gp)\n",
        "a: addiupc $2,0\n.reloc a,R_MICROMIPS_PC23_S2,item+4\n"
        "b: lw16 $3,0($gp)\n.reloc b,R_MICROMIPS_GPREL7_S2,item\n",
    ):
        assemble(prefix + body + source, target, obj, march="mips32r5")
        relocations = elf(obj)[3][".rel.text"][1]
        assert [info & 255 for _, info in struct.iter_unpack(endian + "II", relocations)] == [173, 172]
        run([linker, "-m", emulation, "-T", script, obj, data, "-o", image])
        assert elf(image)[3][".text"][1] == halfwords(endian, 0x0c00, 0x7900, 33, 0x65fc)
    # Restore the layout for the next byte order's interworking checks.
    script.write_text("""
ENTRY(_start)
SECTIONS {
    . = 0x80100000;
    .text : { *(.text) }
    .data : { *(.data) }
}
""")
