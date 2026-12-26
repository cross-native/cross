#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""PowerPC GOT, secure PLT and static PIE with startup relocation."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, assembler, ld = sys.argv[1:4]
work = Path(sys.argv[4])
work.mkdir(parents=True, exist_ok=True)
target = ["-target", "powerpc-unknown-linux-gnu"]
qemu = shutil.which("qemu-ppc") or shutil.which("qemu-ppc-static")


def run(*args):
    return subprocess.check_output(args, cwd=work, timeout=60)


def reject(message, *args):
    result = subprocess.run(args, cwd=work, capture_output=True, text=True, timeout=60)
    assert result.returncode and message in result.stderr, result.stderr


(work / "body.x").write_text("""
u32 twice(u32 a);
u32 input;
static volatile u32 items[3] = { 1u32, 4u32, 9u32 };
[[noinline]] global u32 read_item() { return items[2]; }
[[noinline]] global u32 tail(u32 a) { return twice(a); }
[[noinline]] global f64 scaled(f64 a) { return a * 1.25; }
[[noinline]] global u32 dispatch(u32 op, u32 value) {
    switch (op) {
    case 0: return value * 91u32;
    case 1: return value - 2u32;
    case 2: return value ^ 345u32;
    case 3: return value >> 1;
    case 4: return value * value;
    case 5: return value & 0xFF00u32;
    case 6: return $::return_address();
    case 7: return value + 18u32;
    case 8: return value / 5u32;
""" + "".join(f"    case {i}: return value * {i*29}u32;\n" for i in range(9, 25)) + """
    default: return 0u32;
    }
}
global u32 test() {
    if (dispatch(input, 3u32) != 21u32) return 4u32;
    if (scaled(2.0) != 2.5) return 1u32;
    if (twice(input) + read_item() != 23u32) return 2u32;
    if (tail(8u32) != 16u32) return 3u32;
    return 0u32;
}
""")
(work / "other.x").write_text("""
global u32 input = 7u32;
global u32 twice(u32 a) { return a * 2u32; }
""")
# Find the load bias from an unrelocated self-reference. Walk DT_RELA,
# adding the bias to each relative relocation's destination and addend.
(work / "start.s").write_text("""
.data
anchor: .long anchor
.text
.globl _start
_start:
 stwu 1,-16(1)
 bcl 20,31,1f
1: mflr 10
 addis 4,10,(anchor-1b)@ha
 addi 4,4,(anchor-1b)@l
 lwz 5,0(4)
 subf 6,5,4
 addis 7,10,(_DYNAMIC-1b)@ha
 addi 7,7,(_DYNAMIC-1b)@l
 li 8,0
 li 9,0
tags:
 lwz 4,0(7)
 cmpwi 4,0
 beq ready
 cmpwi 4,7
 bne size
 lwz 8,4(7)
size:
 cmpwi 4,8
 bne next
 lwz 9,4(7)
next:
 addi 7,7,8
 b tags
ready:
 cmpwi 9,12
 blt bad
 add 8,8,6
relocate:
 lwz 4,4(8)
 cmpwi 4,22
 bne bad
 lwz 4,0(8)
 lwz 5,8(8)
 add 5,5,6
 stwx 5,4,6
 addi 8,8,12
 addic. 9,9,-12
 bgt relocate
 li 3,6
 li 4,0
 bl dispatch
 mflr 4
 cmpw 3,4
 bne bad
 bl test
 b done
bad:
 li 3,9
done:
 li 0,1
 sc
""")
run(assembler, *target, "start.s", "-o", "start.o")
run(cc, *target, "-fPIE", "-O2", "-c", "other.x", "-o", "other.o")
for option in ("-fPIE", "-fPIC"):
    for level in ("-O0", "-O2", "-Os"):
        flags = [cc, *target, option, level, "-fcheck-machine-writes", "-ffunction-sections", "-g"]
        text = run(*flags, "-S", "body.x", "-o", "-")
        for pattern in (b"twice@plt", b"input@got", b"bcl 20,31", b"_GLOBAL_OFFSET_TABLE_-"):
            assert pattern in text, text
        leaf = text.split(b"read_item:\n", 1)[1].split(b".size", 1)[0]
        assert b"%r30" not in leaf, leaf
        if level == "-O2":
            assert b"jump.table.0@got" in text, text
        run(*flags, "-c", "body.x", "-o", "body.o")
        run(ld, "-pie", "start.o", "body.o", "other.o", "-o", "image")
        if qemu:
            run(qemu, "-cpu", "750", "./image")
        if option == "-fPIC" and (tool := shutil.which("powerpc-linux-gnu-ld")):
            run(tool, "--secure-plt", "-shared", "-z", "text", "body.o", "-o", "libbody.so")
indirect = run(cc, *target, "-fPIC", "-fno-plt", "-O2", "-S", "body.x", "-o", "-")
assert b"@plt" not in indirect and b"twice@got" in indirect and b"bctrl" in indirect
run(cc, *target, "-fPIC", "-fno-semantic-interposition", "-O2", "-c", "body.x", "-o", "local.o")
if tool := shutil.which("powerpc-linux-gnu-ld"):
    run(tool, "--secure-plt", "-shared", "-z", "text", "local.o", "-o", "liblocal.so")
run(ld, "-r", "body.o", "other.o", "-o", "part.o")
run(ld, "-pie", "start.o", "part.o", "-o", "partial")
if qemu:
    run(qemu, "-cpu", "750", "./partial")
plain = run(cc, *target, "-fPIC", "-fno-PIC", "-O2", "-S", "body.x", "-o", "-")
assert b"@got" not in plain and b"@plt" not in plain
run(cc, *target, "-c", "body.x", "-o", "absolute.o")
reject("absolute address", ld, "-pie", "start.o", "absolute.o", "other.o", "-o", "bad")
reject("dynamic linking requires", ld, "-shared", "body.o", "-o", "bad.so")
reject("data-bases", cc, "-mprofile=wii", "-fPIC", "-c", "other.x", "-o", "bad.o")
if not qemu:
    print("skipping: qemu-ppc is not installed")
