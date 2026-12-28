# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Link M-profile objects, including calls across the 16 MiB BL limit."""
from pathlib import Path
import shutil
import struct
import subprocess
import sys

from arm_forms import section

assembler, linker, directory = sys.argv[1:]
out = Path(directory).resolve()
out.mkdir(parents=True, exist_ok=True)


def run(*args, reject=None):
    p = subprocess.run(args, cwd=out, text=True, capture_output=True, timeout=20)
    if reject:
        assert p.returncode and reject in p.stderr, p.stderr
    else:
        assert p.returncode == 0, (args, p.stderr)


def assemble(file, arch, source):
    (out / "part.s").write_text(".syntax unified\n" + source + "\n")
    run(assembler, "-target", arch + "-none-eabi", "part.s", "-o", file)


def tags(file):
    data = section(out / file, ".ARM.attributes")[16:]
    return dict(zip(data[::2], data[1::2]))


(out / "map.ld").write_text("""
ENTRY(_start)
SECTIONS {
 . = 0x10000;
 .text : { *(.text) }
 . = 0x1200000;
 .far : { *(.far) }
 .ARM.attributes 0 : { *(.ARM.attributes) }
}
""")
for arch, cpu, level, width in [("thumbv6m", "cortex-m0", 12, 1), ("thumbv7m", "cortex-m3", 10, 2),
                                ("thumbv7em", "cortex-m4", 13, 2)]:
    prefix = ".global _start\n.thumb_func\n_start:\n"
    assemble("main.o", arch, prefix + """
    movs r0,#5
    movs r1,#6
    bl other
    subs r0,#11
    movs r7,#1
    svc #0
""")
    assemble(arch + ".o", arch, """
    .section .far,"ax",%progbits
    .global other
    .thumb_func
other:
    adds r0,r0,r1
    bx lr
""")
    attrs = tags("main.o")
    assert (attrs[6], attrs[7], attrs[9]) == (level, ord("M"), width)
    assert not attrs.get(8) and bool(attrs.get(34)) == (width == 2)
    run(linker, "-T", "map.ld", "main.o", arch + ".o", "-o", "image")
    text = section(out / "image", ".text")
    assert struct.pack("<I", 0x1200001) in text
    assert (bytes.fromhex("03b40148019001bd") if width == 1 else bytes.fromhex("dff800f0")) in text
    assert struct.unpack_from("<I", (out / "image").read_bytes(), 24)[0] == 0x10001
    if shutil.which("qemu-arm"):
        run("qemu-arm", "-cpu", cpu, "./image")

for i, arch in enumerate(("thumbv6m", "thumbv7m", "thumbv7em")):
    assemble(f"{i}.o", arch, "bx lr")
for order in (["0.o", "1.o"], ["1.o", "0.o"], ["2.o", "1.o", "0.o"]):
    run(linker, "-r", *order, "-o", "merged.o")
    assert tags("merged.o")[6] == (13 if "2.o" in order else 10)
assemble("arm.o", "arm", "bx lr")
run(linker, "-r", "arm.o", "0.o", "-o", "bad.o", reject="A32")
for fpu, tag, single in [("fpv4-sp-d16", 6, True), ("fpv5-sp-d16", 8, True), ("fpv5-d16", 8, False)]:
    assemble(fpu, "thumbv7em", ".fpu " + fpu + "\nvadd.f32 s0,s1,s2")
    assert tags(fpu)[10] == tag and bool(tags(fpu).get(27)) == single
run(linker, "-r", "fpv5-d16", "fpv4-sp-d16", "-o", "merge.o")
assert tags("merge.o")[10] == 8 and not tags("merge.o").get(27)
assemble("changes.o", "thumbv7em", """
    .fpu fpv5-d16
    vadd.f64 d0,d1,d2
    .fpu fpv4-sp-d16
    vadd.f32 s0,s1,s2
    .cpu cortex-m0
    bx lr
""")
attrs = tags("changes.o")
assert (attrs[6], attrs[9], attrs[10]) == (13, 2, 8) and not attrs.get(27)
if not shutil.which("qemu-arm"):
    raise SystemExit(77)
