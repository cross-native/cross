# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import struct
import subprocess

from console import assemble, build, call, cc, emulator, expected, ld, out, start


def parse(rom, logo):
    assert len(rom) > 0xc0
    branch, = struct.unpack_from("<I", rom)
    assert branch >> 24 == 0xea and (branch & 0xffffff) * 4 + 8 == 0xc0
    assert rom[4:0xa0] == logo
    assert rom[0xa0:0xb3] == b"CROSS".ljust(12, b"\0") + b"XCRE00\x96"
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

if not emulator:
    print("GBA parser passed, skipping mGBA execution")
    raise SystemExit(77)
status = subprocess.run([emulator, "-S", "42", "-R", "r0", rom], cwd=out, timeout=10)
assert status.returncode == expected() & 255 and status.returncode > 1, status
