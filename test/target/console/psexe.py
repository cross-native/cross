# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read PS-X EXE and transport its exact RAM block in the MIPS test ELF."""
import struct
import sys
from common import assemble, assembler, build, call, cc, emulator, expected, ld, out, root

build("ps1", "PlayStation", "compute")
assert "ps1  target: mipsel-unknown-elf  abi: x32 " in call(cc, "--print-profiles").stdout
features = call(cc, "-mprofile=ps1", "--print-features").stdout
assert "soft-float target extension [enabled]" in features
assert "hard-float target extension [disabled]" in features
obj = (out / "main.o").read_bytes()
assert obj[:6] == b"\x7fELF\1\1" and struct.unpack_from("<I", obj, 36)[0] >> 28 == 0
# Check both loaded registers. Malta UART and UHI report success to QEMU.
assemble("ps1", "report", f"""
        .text
        .set noreorder
        .globl run
run:
        li $8,0x801fff00
        bne $8,$sp,bad
        nop
        lui $8,%hi(_gp)
        addiu $8,$8,%lo(_gp)
        bne $8,$gp,bad
        nop
        jal compute
        nop
        li $8,{expected()}
        bne $8,$2,bad
        nop
        lui $8,0xbf00
        li $9,80
        sb $9,0x900($8)
        move $4,$zero
        b exit
        nop
bad:    li $4,1
exit:   li $2,1
        li $25,1
        .word 0x7000007f
        .data
        .word _gp, __bss_start, __bss_end, __stack_top
        .space 2048
""")
call(ld, "--oformat=psexe", "start.o", "report.o", "main.o", "-o", "app.exe")
data = (out / "app.exe").read_bytes()
assert data[:16] == b"PS-X EXE" + bytes(8)
pc, gp, load, size, daddr, dsize, zero, count, sp, off = struct.unpack_from("<10I", data, 16)
assert pc == load == 0x80010000 and sp == 0x801fff00
assert size == len(data) - 2048 == 4096 and zero == load + size
assert count >= 36 and count % 4 == 0 and zero + count < sp
assert not (off or daddr or dsize or any(data[56:2048]))
body = data[2048:]
assert struct.pack("<4I", gp, zero, zero + count, sp) in body
assert body[-128:] == bytes(128)

if not emulator:
    sys.exit(77)
mips = root / "test/target/mips"
(out / "app.bin").write_bytes(body)
wrapper = (mips / "runtime64.s.in").read_text().replace("@IMAGE@", "app.bin")
script = (mips / "bare64.ld").read_text().replace("80100000", f"{load:08x}")
(out / "wrapper.s").write_text(wrapper)
(out / "wrapper.ld").write_text(script)
call(assembler, "-target", "mips64el-unknown-elf", "-march=mips3", "wrapper.s", "-o", "wrapper.o")
call(ld, "-T", "wrapper.ld", "wrapper.o", "-o", "wrapper.elf")
call(ld, "-T", "wrapper.ld", "--oformat=binary", "wrapper.o", "-o", "wrapper.bin")
assert (out / "wrapper.bin").read_bytes() == body
p = call(emulator, "-M", "malta", "-cpu", "R4000", "-m", "64M", "-bios", "none",
         "-kernel", "wrapper.elf", "-display", "none", "-serial", "none", "-serial", "none",
         "-serial", "stdio", "-monitor", "none", "-no-reboot", "-semihosting")
assert p.stdout.strip() == "P", p.stdout
