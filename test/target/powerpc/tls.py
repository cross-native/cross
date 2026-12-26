#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise two independent TLS blocks, including an offset above 64 KiB."""
import shutil
import struct
import subprocess
import sys
from pathlib import Path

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


(work / "test.x").write_text("""
[[thread_local, tls_model("local-exec")]] static u32 n = 7u32;
[[thread_local, tls_model("initial-exec")]] global u32 zeros[3];
[[thread_local]] u32 other;
[[noinline]] global u32 *address() { return &zeros[2]; }
global u32 step() {
    u32 result = n + other + *address();
    n += 1u32;
    other += 2u32;
    zeros[2] += 3u32;
    return result;
}
""")
(work / "start.s").write_text("""
.section .tdata,"awT",@progbits
.globl other
other: .long 5
.space 98300
.bss
.balign 64
first: .space 100000
.balign 64
second: .space 100000
.text
.globl _start
_start:
 stwu 1,-16(1)
 lis 2,first+0x7000@ha
 addi 2,2,first+0x7000@l
 bl init
 bl step
 cmpwi 3,12
 bne fail
 mr 14,2
 lis 2,second+0x7000@ha
 addi 2,2,second+0x7000@l
 bl init
 bl step
 cmpwi 3,12
 bne fail
 mr 2,14
 bl step
 cmpwi 3,18
 bne fail
 li 3,0
 b done
fail:
 li 3,1
done:
 li 0,1
 sc
init:
 lis 4,__tdata_start@ha
 addi 4,4,__tdata_start@l
 addi 5,2,-28672
 lwz 6,0(4)
 stw 6,0(5)
 addis 4,4,2
 addis 5,5,2
 lwz 6,-32768(4)
 stw 6,-32768(5)
 blr
""")
run(assembler, *target, "start.s", "-o", "start.o")
for level in ("-O0", "-O2", "-Os"):
    flags = [cc, *target, level, "-fcheck-machine-writes", "-fdata-sections"]
    text = run(*flags, "-S", "test.x", "-o", "-")
    assert b"@tprel@ha" in text and b"@got@tprel" in text and b"@tls" in text
    debug = run(*flags, "-g", "-S", "test.x", "-o", "-")
    assert b"@dtprel+32768" in debug
    run(*flags, "-g", "-c", "test.x", "-o", "test.o")
    for tool in (ld, shutil.which("powerpc-linux-gnu-ld")):
        if not tool:
            continue
        run(tool, "start.o", "test.o", "-o", "image")
        data = (work / "image").read_bytes()
        phoff = struct.unpack_from(">I", data, 28)[0]
        headers = [struct.unpack_from(">8I", data, phoff + 32*i) for i in range(struct.unpack_from(">H", data, 44)[0])]
        tls, = [h for h in headers if h[0] == 7]
        assert tls[4] == 98308 and tls[5] >= tls[4] + 12, tls
        if tool == ld:
            # Every initial-exec pair relaxed. No GOT slots left.
            shoff = struct.unpack_from(">I", data, 32)[0]
            sections = [struct.unpack_from(">10I", data, shoff + 40*i)
                        for i in range(struct.unpack_from(">H", data, 48)[0])]
            names = sections[struct.unpack_from(">H", data, 50)[0]][4]
            assert all(not s[5] for s in sections if data.startswith(b".got\0", names + s[0]))
        if qemu:
            run(qemu, "-cpu", "750", "./image")

# An initial-exec load without a matching add still needs a GOT slot.
(work / "slot.s").write_text("""
.section .tdata,"awT",@progbits
.long 0
v: .long 42
.text
.globl _start
_start:
 lis 4,_GLOBAL_OFFSET_TABLE_@ha
 addi 4,4,_GLOBAL_OFFSET_TABLE_@l
 lwz 3,v@got@tprel(4)
 addi 3,3,28668
 cntlzw 3,3
 subfic 3,3,32
 li 0,1
 sc
""")
run(assembler, *target, "slot.s", "-o", "slot.o")
run(ld, "slot.o", "-o", "slot")
if qemu:
    run(qemu, "-cpu", "750", "./slot")
for model in ("global-dynamic", "local-dynamic"):
    (work / "bad.x").write_text(f'[[thread_local, tls_model("{model}")]] global i32 x;\n')
    reject("only local-exec and initial-exec", cc, *target, "-c", "bad.x", "-o", "bad.o")
reject("thread pointer", cc, "-mprofile=gamecube", "-c", "test.x", "-o", "bad.o")
(work / "range.s").write_text(".text\n.globl _start\n_start: addi 3,2,end@tprel\n"
                             '.section .tbss,"awT",@nobits\n.space 98304\nend: .space 4\n')
run(assembler, *target, "range.s", "-o", "range.o")
reject("out of range", ld, "range.o", "-o", "range")
if not qemu:
    print("skipping: qemu-ppc is not installed")
