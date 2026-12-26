# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""ARM target queries, ELF32 interchange, and executable A32 tests."""

import shutil
import struct
import subprocess
import sys
from pathlib import Path

from arm_forms import run, section

case, assembler, linker, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(exist_ok=True, parents=True)
target = "arm-none-eabi"


def reject(*args, message):
    result = subprocess.run(args, check=False, capture_output=True, text=True)
    assert result.returncode > 0 and message in result.stderr, (args, result)


def assemble(name, text, cpu="arm7tdmi", *flags):
    source = out / (name + ".s")
    source.write_text(".syntax unified\n.arm\n" + text)
    obj = source.with_suffix(".o")
    run(assembler, "-target", target, "-march=" + cpu, *flags, source, "-o", obj)
    return obj


def diagnostics():
    bad = out / "bad.s"
    for cpu, text in [
        ("arm7tdmi", "blx r2"),
        ("arm11mpcore", "strexd r3,r2,r3,[r1]"),
        ("arm11mpcore", "strex r2,r0,[r2]"),
        ("arm946e-s", "ldrex r0,[r1]"),
        ("arm11mpcore", "movw r2,#1"),
        ("arm11mpcore", "vmov.f64 d0,#2.0"),
        ("cortex-a9", "udiv r1,r2,r3"),
        ("cortex-a9", "vadd.f64 d16,d0,d1"),
        ("cortex-a9", "add r2,r0,#0x123456"),
        ("cortex-a9", "dmbne ish"),
        ("cortex-a9", "ldr r2,[r3,#4096]"),
        ("arm7tdmi", "ldr r0,=label\n.space 4100\nlabel:"),
    ]:
        bad.write_text(text + "\n")
        reject(
            assembler,
            "-target",
            target,
            "-march=" + cpu,
            bad,
            "-o",
            out / "bad.o",
            message="error",
        )
    assemble("divide", "udiv r1,r2,r3\n", "cortex-a9", "-midiv")
    bad.write_text("vadd.f32 s0,s1,s2\n")
    reject(
        assembler,
        "-target",
        target,
        "-march=cortex-a9",
        "-mno-vfpv2",
        bad,
        "-o",
        out / "bad.o",
        message="error",
    )
    obj = assemble(
        "mapping",
        """
        .text
        .global entry
        .type entry,%function
    entry:
        ldr r0,=0x11223344 @ a literal in text
        b 1f
        .ltorg
    1:  bx lr
        .size entry,.-entry
    """,
    )
    assert section(obj, ".text") == struct.pack(
        "<4I", 0xE59F0000, 0xEA000000, 0x11223344, 0xE12FFF1E
    )
    assert section(obj, ".ARM.attributes").startswith(b"A")
    if shutil.which("arm-none-eabi-readelf"):
        text = run("arm-none-eabi-readelf", "-sA", obj)
        assert text.count("$a") == 2 and "$d" in text and "v4T" in text, text

    aliases = assemble(
        "aliases",
        """
        mov r0,#-1
        mov r2,#0x1234
        ldr r3,=0x1234
        cmp r4,#-2
        and r5,r1,#-16
        ldr r7,=0x12345678
        ldr r8,=0x12345678
        ldrd r0,[sp,#24]
        add r1,#4
        adds r1,#-4
        lsl r1,#4
        mul r2,r3
        push {r4}
        pop {r4}
        pop {pc}
        .pool
    """,
        "cortex-a9",
    )
    assert section(aliases, ".text") == struct.pack(
        "<17I",
        0xE3E00000,
        0xE3012234,
        0xE59F302C,
        0xE3740002,
        0xE3C1500F,
        0xE59F7024,
        0xE59F8020,
        0xE1CD01D8,
        0xE2811004,
        0xE2511004,
        0xE1A01201,
        0xE0020293,
        0xE52D4004,
        0xE49D4004,
        0xE49DF004,
        0x1234,
        0x12345678,
    )
    if shutil.which("arm-none-eabi-as"):
        ref = aliases.with_suffix(".gnu.o")
        run("arm-none-eabi-as", "-mcpu=cortex-a9", aliases.with_suffix(".s"), "-o", ref)
        assert section(aliases, ".text") == section(ref, ".text")


diagnostics()
