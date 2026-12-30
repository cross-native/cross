# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Load a relocatable PSP module with pointers between both segments."""
from pathlib import Path
import re
import struct
import subprocess
import sys

cc, assembler, ld, emulator, arch = sys.argv[1:]
root = Path(__file__).resolve().parents[2]
profile = "-mprofile=psp-allegrex"


def run(*cmd):
    subprocess.run(cmd, check=True, timeout=30)


def assemble(name, text):
    Path(name + ".s").write_text(text)
    run(assembler, profile, name + ".s", "-o", name + ".o")


doc = (root / "doc/consoles.md").read_text().split("## PlayStation Portable\n")[1]
assemble("start", doc.split("```text\n")[1].split("```")[0])
run(cc, profile, "-O2", "-fcheck-machine-writes", "-DENTRY=compute", "-c",
    root / "test/target/console/main.x", "-o", "main.o")

# The upper halves name different symbols. The low half of distant
# changes sign when the writable segment is placed at its load address.
n = 0xabcde12345678901 + 23
expected = ((n >> 32) ^ n ^ 0x734752ac) & 0xffffffff
assemble("check", f"""
    .set noreorder
    .text
    .globl run
run:
    addiu $sp,$sp,-16
    sw $ra,0($sp)
    lui $8,%hi(distant)
    lui $9,%hi(nearby)
    lw $8,%lo(distant)($8)
    lw $9,%lo(nearby)($9)
    bne $8,$9,fail
    nop
    jal compute
    nop
    lw $ra,0($sp)
    li $8,{expected}
    xor $2,$2,$8
    jr $ra
    addiu $sp,$sp,16
fail:
    b fail
    nop
    .data
    .globl nearby, distant
nearby:
    .word 0x24681357
    .space 0x5000
distant:
    .word 0x24681357
""")
objects = ["start.o", "check.o", "main.o"]
run(ld, "--oformat=prx", "--gc-sections", *objects, "-o", "demo.prx")
image = Path("demo.prx").read_bytes()
assert image[:7] == b"\x7fELF\1\1\1"
assert struct.unpack_from("<HH", image, 16) == (0xffa0, 8)
entry, phoff = struct.unpack_from("<II", image, 24)
assert struct.unpack_from("<HH", image, 42) == (32, 3)
text, data, rel = (struct.unpack_from("<8I", image, phoff + 32 * i) for i in range(3))
assert (text[0], data[0], rel[0]) == (1, 1, 0x700000a0)
assert entry < text[4] and text[2] == 0 and data[2] == text[4]
assert data[5] > data[4] >= 0x5008 and rel[1] + rel[4] == len(image)
module = text[3]
assert image[module + 4:module + 10] == b"Cross\0"
assert struct.unpack_from("<I", image, module + 32)[0] == data[4] + 0x7ff0

sites = {}
pending = []
values = []
for offset, info in struct.iter_unpack("<II", image[rel[1]:]):
    kind, source, target = info & 255, (info >> 8) & 255, info >> 16
    assert kind in (2, 4, 5, 6) and source < 2 and target < 2
    segment = (text, data)[source]
    assert offset % 4 == 0 and offset + 4 <= segment[4]
    at = segment[1] + offset
    assert at not in sites
    sites[at] = (kind, source, target)
    field = struct.unpack_from("<I", image, at)[0]
    if kind == 5:
        pending.append((field, target))
    elif pending:
        assert kind == 6
        for high, index in pending:
            assert index == target
            values.append((((high & 65535) << 16) + (field & 32767) - (field & 32768)) & 0xffffffff)
        pending.clear()
assert not pending and 0x5004 in values and 0 in values and data[4] + 0x7ff0 in values
assert sites[module + 32] == (2, 0, 1)
assert {(2, 0, 0), (2, 1, 0), (2, 1, 1), (4, 0, 0)} <= set(sites.values())

assemble("unpaired", ".text\nlui $8,%hi(distant)\n")
failure = subprocess.run([ld, "--oformat=prx", *objects, "unpaired.o", "-o", "bad.prx"],
                         text=True, capture_output=True)
assert failure.returncode > 0 and "unpaired PRX high half" in failure.stderr

if emulator:
    p = subprocess.run([emulator, "--graphics=software", "--timeout=5", "-i", "-l",
                        "--root", Path.cwd(), Path.cwd() / "demo.prx"],
                       text=True, capture_output=True, timeout=30, check=True)
    log = p.stdout + p.stderr
    assert "Importing Module LoadExecForUser" in log
    assert re.search(r"sceKernel\]?: ([^ \n]+ )?sceKernelExitGame", log)
