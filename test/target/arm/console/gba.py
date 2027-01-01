# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import struct
import subprocess

from console import assemble, build, call, cc, emulator, expected, ld, out, src, start


def parse(rom, logo, names=b"CROSS".ljust(12, b"\0") + b"XCRE00\x96", version=0):
    assert len(rom) > 0xc0
    branch, = struct.unpack_from("<I", rom)
    assert branch >> 24 == 0xea and (branch & 0xffffff) * 4 + 8 == 0xc0
    assert rom[4:0xa0] == logo
    assert rom[0xa0:0xb3] == names and rom[0xb3:0xbd] == bytes(9) + bytes([version])
    assert (sum(rom[0xa0:0xbe]) + 25) % 256 == 0
    assert rom[0xbe:0xc0] == bytes(2)
    assert struct.pack("<I", 0x12345678) in rom[0xc0:]


assert "gba  target: arm-none-eabi  abi: x " in call(cc, "--print-profiles").stdout
assert "m.thumb  type: boolean  value: on" in call(cc, "-mprofile=gba", "--print-options=target").stdout
assemble("start", start("Game Boy Advance"))
build("gba", ".iwram", ".ewram", ".ewram.bss")
assemble("exit", """
        .text
        .global run
run:    bl compute
        ldr r1, =reference
        ldr r1, [r1]
        cmp r0, r1
        movne r0, #1
        svc #42
stop:   b stop
reference: .word %d
        .ltorg
""" % expected())
link = [ld, "--oformat=gba", "--fatal-warnings", "start.o", "exit.o", "main.o", "fast.o", "-o", "test.gba"]
p = call(*link)
assert p.stderr.count("note:") == 1 and "missing .gba.logo" in p.stderr
rom = out / "test.gba"
parse(rom.read_bytes(), bytes(156))
logo = bytes(range(156))
for blob in [logo[:-1], logo]:
    (out / "logo.bin").write_bytes(blob)
    assemble("logo", '.section .gba.logo,"a",%progbits\n.incbin "logo.bin"\n')
    p = call(*link[:-2], "logo.o", "-o", "logo.gba", fail=blob != logo)
    if blob != logo:
        assert "156 bytes" in p.stderr
    else:
        assert "note:" not in p.stderr
        parse((out / "logo.gba").read_bytes(), logo)

layout = (src.parents[3] / "model/gba.ld").read_text()
for arguments, wrong in [
        ('title = "FOUR KEYS", code = "AB12", maker = "7Z", version = 3', None),
        ("title = 5", "format parameter 'title' takes a string"),
        ('title = "THIRTEEN KEYS"', "padding target is behind")]:
    (out / "named.ld").write_text(layout.replace("format(gba)", f"format(gba, {arguments})"))
    p = call(ld, "-T", "named.ld", *link[3:-2], "-o", "named.gba", fail=bool(wrong))
    if wrong:
        assert wrong in p.stderr, p.stderr
    else:
        parse((out / "named.gba").read_bytes(), bytes(156), b"FOUR KEYS\0\0\0AB127Z\x96", 3)

if not emulator:
    print("GBA parser passed, skipping mGBA execution")
    raise SystemExit(77)
status = subprocess.run([emulator, "-S", "42", "-R", "r0", rom], cwd=out, timeout=10)
assert status.returncode == expected() & 255 and status.returncode > 1, status

# Both instruction sets in one unit, direct calls and function pointers in
# both directions. fast(x) = (3*x+1) + (3*(x+1)+1).
call(cc, "-mprofile=gba", "-O2", "-g", "-c", src / "states.x", "-o", "states.o")
assemble("check", """
        .text
        .global run
run:    bl compute
        svc #42
stop:   b stop
""")
call(ld, "--oformat=gba", "start.o", "check.o", "states.o", "-o", "states.gba")
status = subprocess.run([emulator, "-S", "42", "-R", "r0", "states.gba"], cwd=out, timeout=10)
assert status.returncode == 70, status

# Cartridge code cannot replace the BIOS vector. Model the hardware
# hand-off with the banked IRQ stack, LR and SPSR already installed.
(out / "irq.x").write_text("""
global volatile u32 ticks;
[[interrupt("irq")]] global void tick() { ticks += 1u32; }
""")
call(cc, "-mprofile=gba", "-marm", "-O2", "-g", "-c", "irq.x", "-o", "irq.o")
assemble("invoke", """
        .text
        .arm
        .global run
run:    msr cpsr_c,#0xdf
        ldr sp,=0x03006000
again:  mov r0,#31
        mov r1,#47
        mov r2,#63
        mov r3,#79
        mov r12,#95
        cmp r1,r1
        mrs r4,cpsr
        msr cpsr_c,#0xd2
        ldr sp,=0x03007004
        msr spsr_cxsf,r4
        ldr lr,=resume+4
        b tick
resume: bne fail
        cmp r0,#31
        cmpeq r1,#47
        cmpeq r2,#63
        cmpeq r3,#79
        cmpeq r12,#95
        bne fail
        ldr r0,=ticks
        ldr r0,[r0]
        cmp r0,#32
        blo again
        svc #42
stop:   b stop
fail:   mov r0,#1
        svc #42
        b stop
        .ltorg
""")
call(ld, "--oformat=gba", "start.o", "invoke.o", "irq.o", "-o", "irq.gba")
status = subprocess.run([emulator, "-S", "42", "-R", "r0", "irq.gba"], cwd=out, timeout=10)
assert status.returncode == 32, status
