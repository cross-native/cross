# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Thumb layout, entry tags, relocations and legality across CPU levels."""

import shutil
import struct
import subprocess
import sys
from pathlib import Path

from arm_forms import elf_section, run, section

assembler, cc, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(exist_ok=True, parents=True)
target = ["-target", "arm-none-eabi"]


def assemble(name, text, arch="armv7-a", compare=True):
    source, obj = out / (name + ".s"), out / (name + ".o")
    source.write_text(".syntax unified\n" + text + "\n")
    run(assembler, *target, "-march=" + arch, source, "-o", obj)
    if compare and shutil.which("arm-none-eabi-as"):
        gnu = out / (name + ".gnu.o")
        run("arm-none-eabi-as", "-march=" + arch, source, "-o", gnu)
        assert section(obj, ".text") == section(gnu, ".text"), name
    return obj


def reject(program, *args, match="error"):
    result = subprocess.run(
        [program, *args], check=False, capture_output=True, text=True
    )
    assert result.returncode and match in result.stderr, (args, result.stderr)


def symbols(obj):
    strings = section(obj, ".strtab")
    for index, value, size, info, _, _ in struct.iter_unpack(
        "<IIIBBH", section(obj, ".symtab")
    ):
        yield strings[index:].split(b"\0", 1)[0].decode(), value, size, info & 15


def relocations(obj):
    return sorted(
        (at, info & 255)
        for at, info in struct.iter_unpack("<II", section(obj, ".rel.text"))
    )


def words(obj, offset, *values):
    assert (
        struct.unpack_from("<" + "H" * len(values), section(obj, ".text"), offset)
        == values
    )


nar = assemble(
    "nar",
    """
    .thumb
    .text
    .balign 4
    mov r3,r1
    movs r3,r1
    add r0,r0,r1
    add r1,r4,r1
    add r4,r0,r1
    add.w r4,r4,r5
    adds r2,r2,#8
    adds r5,r3,#1
    sub sp,sp,#508
    add r5,sp,#1020
    add r6,sp,#516
    adds r0,r0,#1
    cmp r8,r9
    mov r10,r2
    push {r0,lr}
    pop {r0,pc}
    push {r7-r9,lr}
    pop {r7-r9,pc}
    push {r9}
    pop {r9}
    muls r3,r3,r4
    muls r3,r4,r3
    ittee le
    addle r3,r3,#8
    suble r3,r3,#1
    movgt r6,r4
    bxgt lr
    it ne
    addsne r7,r2,#2
    itt eq
    cmpeq r0,#3
    beq loc
loc:
    nop
    .balign 4
""",
)
relax = assemble(
    "relax",
    """
    .thumb
    .text
    .balign 4
start:
    bne shortc
    .space 256
shortc:
    b sh
    .space 2048
sh:
    beq far
    ldr r0,=0x98765432
    ldr r1,=0x98765432
    ldr r10,=0xaabbccdd
    adr r3,back
    adr r4,far
back:
    b far
    .space 2052
    .ltorg
far:
    bne start
    adr r2,back
    cbz r2,a
    a: cbnz r3,b
    .space 128
b:
    ldr r3, =0x12
    ldr r4, =0x1234
    ldr r5, =0x98765432
    .pool
""",
)
big = assemble(
    "big",
    """
    .thumb
    .balign 4
entry:
    bne.w a
    b.w b
    bl a
    .space 800000
a:
    beq.w entry
    .space 3500000
b:
    bl entry
    b.w entry
""",
)
rel = assemble(
    "rel",
    """
    .thumb
    .text
    .balign 4
    bl func
    blx other
    b func
    beq func
    b.n func
    blt.n func
    movw r2, #:lower16:func+24
    movt r2, #:upper16:func-4
    .word func
""",
)
offsets = assemble(
    "aliases",
    """
    .thumb
    add r1,r3,#273
    add r1,r13,#852
    add sp,#508
    add r6,sp,#1020
    sub sp,sp,#512
    add r4,r2,#-1025
    ldr r4,=0xfffffffe
    ldmia r1!,{r3}
    ldmia r2,{r2,r3}
    ldmia.w r10!,{r4}
    stmdb r5!,{r2}
    pop.w {r0}
    push.w {r1}
""",
)
words(offsets, 0, 0xF203, 0x1111, 0xA9D5, 0xB07F, 0xAEFF)
pairs = assemble("pairs", ".thumb\nldrd r2, [r6], #8\nstrd r1, [sp, #16]")
words(pairs, 0, 0xE8F6, 0x2302, 0xE9CD, 0x1204)
traps = assemble("traps", ".thumb\nite eq\nbkpt #3\nudfne #2", compare=False)
words(traps, 0, 0xBF0C, 0xBE03, 0xDE02)
words(nar, 0, 0x460B, 0x000B, 0x4408, 0x4421, 0xEB00, 0x0401, 0xEB04, 0x0405)
words(nar, 56, 0xBFD9, 0x3308, 0x3B01, 0x4626, 0x4770, 0xBF18, 0xF112, 0x0702)
words(relax, 0, 0xD17F)
words(relax, 258, 0xE3FF)
words(relax, 2308, 0xF000, 0x8412, 0xF8DF, 0x0818, 0xF8DF, 0x1814)
words(relax, 4396, 0xF47E, 0xAF68, 0xF6AF, 0x0218, 0xBF00, 0xBBFB)
assert section(relax, ".text").count(struct.pack("<I", 0x98765432)) == 2
assert len(section(big, ".text")) == 4300024
assert relocations(rel) == [
    (0, 10),
    (4, 10),
    (8, 30),
    (12, 51),
    (16, 102),
    (18, 103),
    (20, 47),
    (24, 48),
    (28, 2),
]
literal = assemble("nonlocal", ".thumb\nldr.w r8, external+12", compare=False)
assert relocations(literal) == [(0, 54)]
words(literal, 0, 0xF8DF, 0x8008)

# ADR takes the tagged address, B takes the instruction address. All four
# relocations must retain the function symbol even though it is local.
local = assemble(
    "address",
    """
    .thumb_func
local:
    bx lr
    adr.w r1,local
    ldr r2,=local
    movw r3,#:lower16:local
    movt r3,#:upper16:local
    b local
    .balign 4
    .ltorg
    .word local
""",
)
words(local, 2, 0xF2AF, 0x0103)
words(local, 16, 0xE7F6)
assert relocations(local) == [(8, 47), (12, 48), (20, 2), (24, 2)]
names = list(symbols(local))
for _, info in struct.iter_unpack("<II", section(local, ".rel.text")):
    assert names[info >> 8] == ("local", 1, 0, 2)

for arch in ("armv4t", "armv5t", "armv5te", "armv6", "armv6k", "armv6t2", "armv7-a"):
    obj = assemble(
        arch,
        """
    .text
    .arm
    bx lr
    .thumb_func
first:
    movs r0,#2
    bl second
    bx lr
    .size first,.-first
    .type second,%function
second:
    bx lr
    .size second,.-second
    .code 16
    nop
    .word first
    .thumb_set alias, first
    .code 32
    bx lr
""",
        arch,
    )
    entries = list(symbols(obj))
    for item in [("first", 5, 8, 2), ("second", 13, 2, 2), ("alias", 5, 8, 2)]:
        assert item in entries, (arch, item, entries)
    assert sorted(
        (value, name) for name, value, _, _ in entries if name.startswith("$")
    ) == [(0, "$a"), (4, "$t"), (16, "$d"), (20, "$a")]
    assert relocations(obj) == [(16, 2)]
    words(obj, 14, 0xBF00 if arch in ("armv6t2", "armv7-a") else 0x46C0)

legacy = assemble(
    "legacy",
    """
    .code 16
    .balign 4
    push {r4, lr}
    mov r8,r0
    ldr r4,=0xabc
    adds r0,r4,#5
    b end
    .pool
end:
    pop {r4,pc}
    .balign 4
""",
    "armv4t",
)
words(legacy, 0, 0xB510, 0x4680, 0x4C01, 0x1D60)
t2 = assemble(
    "t2", ".thumb\nit eq\nmoveq r0,r1\nmovw r2,#65535\nblx r2\nnop", "armv6t2"
)
words(t2, 0, 0xBF08, 0x4608, 0xF64F, 0x72FF)
raw = assemble("raw", ".thumb\n.inst.n 0xbf00\n.inst.w 0xf3af8000\n.inst 0x4770")
words(raw, 0, 0xBF00, 0xF3AF, 0x8000, 0x4770)
assert elf_section(raw, ".text")[1][8] >= 2

for arch, invalid in [
    (
        "armv4t",
        [
            "blx r3",
            "mov r1,r2",
            "bl .+4194308",
            "rev r0,r1",
            "bkpt #1",
            "b ext+2052",
            "ldr r1,=42\n.space 1028",
        ],
    ),
    ("armv5te", ["mov r1,r2", "sxth r1,r2", "it eq", "b.w ."]),
    (
        "armv6k",
        [
            "cbz r0,.+6",
            "add r0,r1",
            "movw r1,#1",
            "it ne\nmovne r3,r4",
            "vadd.f64 d0,d1,d2",
        ],
    ),
    ("armv6t2", ["dmb sy", "clrex", "ldrexd r0,r1,[r3]"]),
    (
        "armv7-a",
        [
            ".code 8",
            ".thumb_func",
            "it nv",
            "ite al",
            "ittttt eq",
            "it eq\nit eq",
            "it eq\nmovne r3,r4",
            "it eq\nbkpteq #1",
            "it eq\nmov r1,r2",
            "it eq\n.arm",
            "itt eq\nmoveq r0,r1",
            "b 1f\nit eq\n1: moveq r2,r3",
            "it eq\ncbzeq r0,.+6",
            "it eq\n.word 1",
            "itt eq\nbeq .\nmoveq r1,r2",
            "itt eq\npopeq {pc}\nmoveq r1,r2",
            "itt eq\nldreq pc,[r1]\nmoveq r0,r1",
            "movne r0,r1",
            "movs.n r8,#5",
            "mov.n r2,#3",
            "ands.n r0,r1,r2",
            "adds.n r0,r1,#8",
            "ldr.n r2,[r0,#126]",
            "str.n r8,[r1]",
            "ldr.w r2,[r3,#-256]",
            "ldr r2,[r3,r1,lsl #4]",
            "ldr r2,[r2],#4",
            "ldrd r1,r1,[r3]",
            "ldrd r12,[r3]",
            "strexd r1,r0,r1,[r2]",
            "push {pc}",
            "pop {lr,pc}",
            "cbz r0,.",
            "cbnz r0,.+132",
            "cbz r9,.+10",
            "cbz r1,external",
            "adr.n r8,.+8",
            "b.n .+2052",
            "bne.n .+260",
            "b.w .+16777220",
            "bne.w .+1048580",
            "b.n .+3",
            "adr.w r1,.+4100",
            "ldr.n r1,=external\n.space 1028",
            "ldr.w r0,=external\n.space 4098",
            "tbh [r2,r1]",
            "tbb [r0,r1,lsl #1]",
            "udiv r0,r1,r2",
        ],
    ),
]:
    for text in invalid:
        bad = out / "bad.s"
        bad.write_text(".syntax unified\n.thumb\n" + text + "\n")
        reject(
            assembler,
            *target,
            "-march=" + arch,
            bad,
            "-o",
            out / "bad.o",
            match="bad.s:",
        )

entry = run(cc, *target, "--print-model-entry=instruction:ands/t16/reg")
assert (
    'isa_mode = "thumb"' in entry and "rd-rn == 0" in entry and '"rd", "apsr"' in entry
)
model = out / "custom.xm"
model.write_text(entry.replace("rd-rn == 0", "rd-rn != 0"))
reject(cc, *target, "--model=" + str(model), "--print-instructions", match="tied GPR")
model.write_text(entry.replace("010000 0000", "010000 00"))
reject(
    cc, *target, "--model=" + str(model), "--print-instructions", match="16 or 32 bits"
)
model.write_text(entry.replace("010000 0000", "111100 0000"))
reject(
    cc, *target, "--model=" + str(model), "--print-instructions", match="Thumb prefix"
)
