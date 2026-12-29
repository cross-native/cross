# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Assemble and execute both edges of a branch at the last and first failing word,
or of a far join whose comparison result shares a register with long jumps."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, assembler, cpu, level, directory, *fixture = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
here = Path(__file__).resolve().parent
flags = ["-target", "mips-unknown-elf", "-march=" + cpu, "-mabi=o32"]
pic = cpu == "mips32r2"
join = fixture == ["join"]
source = out / "choose.x"
assembly = out / "choose.s"


def run(*args, **kwargs):
    return subprocess.run(args, check=True, cwd=out, **kwargs)


def compile_padding(words):
    clobber = pic and level == "-O0"
    source.write_text(("global void disturb();\n" if clobber else "") + "global u32 choose(in u32 selector) {\n"
                      + ("    disturb();\n" if clobber else "") +
                      "    if (selector) {\n" + "        $::_nop();\n" * words +
                      "        return 42u32;\n    }\n    return 19u32;\n}\n")
    run(cc, *flags, level, *(["-fPIC"] if pic else []), "-S", source, "-o", assembly)
    return assembly.read_text()


def displacement(text):
    pcs = {}
    pc = 0
    for line in text.splitlines():
        if line.endswith(":"):
            pcs[line[:-1]] = pc
        elif re.match(r"\t[a-z]", line):
            if line.startswith("\tbeq\t"):
                branch, target = pc, line.rsplit(",", 1)[1]
            pc += 1
    return pcs[target] - branch - 1


def compile_join():
    source.write_text("global u32 choose(in i32* cell, in i32 a, in i32 b) {\n    if (*cell) {\n"
                      + "        $::_nop();\n" * 40000 + "        *cell = a;\n    }\n"
                      "    if (a < b) {\n        *cell = b;\n        return 19u32;\n    }\n"
                      "    *cell = a;\n    return 42u32;\n}\n")
    run(cc, *flags, level, "-fPIC" if pic else "-mlong-calls", "-S", source, "-o", assembly)
    text = assembly.read_text()
    assert text.index("\tslt\t$at,") < text.index("\tnop\n" * 3), "the far edge does not compute the comparison"


startup = (here.parent.parent / "support/mips_entry_start.s").read_text()
if cpu != "vr4300":
    startup = startup.replace(".set mips3", ".set " + cpu)
if cpu == "mips32r6":
    startup = startup.replace("0x7000007f", "0x0000004e")
startup += """
.globl disturb
disturb:
        jr $31
        move $gp,$0
test_entry:
        move $17,$31
        lui $25,%hi(choose)
        addiu $25,$25,%lo(choose)
        jalr $25
        move $4,$0
        addiu $3,$0,19
        bne $2,$3,fail
        nop
        lui $25,%hi(choose)
        addiu $25,$25,%lo(choose)
        jalr $25
        addiu $4,$0,1
        jr $17
        addiu $2,$2,-42
"""
if join:
    startup = startup[:startup.index("test_entry:\n")] + "test_entry:\n        move $17,$31\n        addiu $29,$29,-32\n"
    for a, b, expected in ((1, 2, 19), (2, 1, 42)):
        startup += f"""
        sw $0,24($29)
        lui $25,%hi(choose)
        addiu $25,$25,%lo(choose)
        addiu $4,$29,24
        addiu $5,$0,{a}
        jalr $25
        addiu $6,$0,{b}
        addiu $3,$0,{expected}
        bne $2,$3,fail
        nop
"""
    startup += "        addiu $29,$29,32\n        jr $17\n        move $2,$0\n"
(out / "start.s").write_text(startup)

gnu_as = shutil.which("mips64-elf-as")
gnu_ld = shutil.which("mips64-elf-ld")
qemu = shutil.which("qemu-system-mips64")
assemblers = [[assembler, *flags]]
if gnu_as:
    assemblers.append([gnu_as, "-EB", "-mabi=32", "-march=" + cpu])
run(assembler, *flags, "start.s", "-o", "start.o")


def boundary_assemblies():
    # Calibrate with the actual frame, fallthrough, and return-slot selection.
    base = displacement(compile_padding(4)) - 4
    for words in (32767, 32768):
        text = compile_padding(words - base)
        if words == 32767:
            assert displacement(text) == words and "%got(.L" not in text
        else:
            assert "\tbne\t" in text
            assert ("\tjr\t$at" in text and "%got(.L" in text) if pic else "\tj\t.L" in text
        yield assembly


if join:
    compile_join()
    cases = [assembly]
elif fixture:
    run(fixture[0], cpu, assembly)
    cases = [assembly]
else:
    cases = boundary_assemblies()
for source_assembly in cases:
    for command in assemblers:
        run(*command, source_assembly, "-o", "choose.o")
        if not (gnu_ld and qemu):
            sys.exit(77)
        run(gnu_ld, "-m", "elf32ebmip", "-T", here / ("abicalls.ld" if pic else "bare.ld"), "start.o", "choose.o", "-o", "image.elf")
        run("llvm-objcopy", "-O", "binary", "image.elf", "image.bin")
        (out / "wrapper.s").write_text((here / "runtime64.s.in").read_text().replace("@IMAGE@", "image.bin"))
        run("llvm-mc", "--filetype=obj", "--triple=mips64-unknown-elf", "--mcpu=mips3",
            "wrapper.s", "-o", "wrapper.o")
        run("ld.lld", "-m", "elf64btsmip", "-T", here / "bare64.ld", "wrapper.o", "-o", "wrapper.elf")
        model = {"mips32r6": "mips32r6-generic", "mips32r2": "24Kf", "vr4300": "R4000"}[cpu]
        result = run(qemu, "-M", "malta", "-cpu", model, "-m", "256M" if cpu == "mips32r6" else "64M",
                     "-bios", "none", "-kernel", "wrapper.elf", "-display", "none",
                     "-serial", "none", "-serial", "none", "-serial", "stdio", "-monitor", "none",
                     "-no-reboot", "-semihosting", timeout=30, capture_output=True)
        assert result.stdout.strip() == b"P", result
if cpu == "mips32r6":
    for name in ("choose.o", "image.elf", "image.bin", "wrapper.o", "wrapper.elf"):
        (out / name).unlink()
