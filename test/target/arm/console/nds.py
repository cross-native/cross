# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import struct

from console import assemble, assembler, build, call, cc, emulator, expected, ld, out, start


def crc16(data):
    # Shift each incoming bit through the non-reflected polynomial.
    crc = 65535
    for byte in data:
        for shift in range(8):
            bit = (crc >> 15) ^ ((byte >> shift) & 1)
            crc = (crc << 1) & 65535
            if bit:
                crc ^= 0x8005
    return int(f"{crc:016b}"[::-1], 2)


def parse(rom, arm7):
    assert rom[:12] == b"CROSS".ljust(12, b"\0")
    assert rom[0x40:0x60] == bytes(32)
    assert struct.unpack_from("<HH", rom, 0x15c) == (crc16(rom[0xc0:0x15c]), crc16(rom[:0x15e]))
    pos9, pc9, ram9, size9, pos7, pc7, ram7, size7 = struct.unpack_from("<8I", rom, 0x20)
    assert pos9 == 512 and pc9 == ram9 == 0x02000000
    assert size9 > 0 and size9 % 4 == 0
    assert pos7 == (pos9 + size9 + 511) & ~511 and pc7 == ram7 == 0x03800000
    end = pos7 + size7
    assert size7 == len(arm7) and rom[pos7:end] == arm7
    assert struct.unpack_from("<II", rom, 0x80) == (end, pos9)
    assert len(rom) == 0x20000 << rom[0x14] and rom[end:] == b"\xff" * (len(rom) - end)
    for address in (0x01000000, 0x03000000):
        assert struct.pack("<I", address) in rom[pos9:pos9 + size9]


(out / "start.s").write_text(start("Nintendo DS"))
(out / "start9.s").write_text('.set ARM9, 1\n.include "start.s"\n')
for cpu in ("7", "9"):
    profile = "nds" + cpu
    assert profile + "  target:" in call(cc, "--print-profiles").stdout
    call(assembler, "-mprofile=" + profile, "start.s" if cpu == "7" else "start9.s", "-o", "entry.o")
    build(profile, ".text.fast" if cpu == "7" else ".itcm",
          ".data.extra" if cpu == "7" else ".dtcm", ".bss.extra", main_mode=["-mthumb"])
    assemble("post", f"""
        .text
        .global run
run:    bl compute
        {"mvn r0, r0" if cpu == "7" else ""}
        ldr r1, ={"0x023fe004" if cpu == "7" else "0x023fe000"}
        str r0, [r1]
wait:   b wait
        .ltorg
""")
    call(ld, "--oformat=" + ("nds7" if cpu == "7" else "nds"), "--gc-sections",
         "entry.o", "post.o", "main.o", "fast.o", "-o", "arm7.bin" if cpu == "7" else "test.nds")

parse((out / "test.nds").read_bytes(), (out / "arm7.bin").read_bytes())
if not emulator:
    print("DS parser passed, skipping melonDS execution")
    raise SystemExit(77)
result = call(emulator, "test.nds")
assert list(map(int, result.stdout.split())) == [expected(), expected() ^ 0xffffffff], result
