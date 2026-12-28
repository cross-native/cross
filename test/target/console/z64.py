# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the PI and RAM views, header and both CIC-6102 accumulators."""
import os
import struct
from common import assemble, build, call, custom, emulator, expected, ld, out


def checksums(data):
    mask = 2**32 - 1
    seed = 0xf8ca4ddc
    wide, bits, rolling, mixed, digest = [seed] * 5
    for (n,) in struct.iter_unpack(">I", data[4096:4096 + 2**20]):
        wide += n
        bits ^= n
        shift = n % 32
        r = ((n | (n << 32)) >> (32 - shift)) & mask
        rolling += r
        mixed ^= r if mixed > n else (wide & mask) ^ n
        digest += rolling ^ n
    a = wide ^ (seed + (wide >> 32)) ^ bits
    return a & mask, (rolling ^ mixed ^ digest) & mask


build("n64", "Nintendo 64", "compute")
# Fetch a cartridge word through the PI into uncached memory and verify that
# the startup cleared the BSS even though the IPL copied these same bytes.
assemble("n64", "dma", f"""
        .text
        .set noreorder
        .globl run
run:
        jal compute
        nop
        li $8,{expected()}
        bne $8,$2,fail
        nop
        lui $8,0xa460
        lui $9,0x30
        sw $9,0($8)
        lui $9,%hi(asset)
        addiu $9,$9,%lo(asset)
        sw $9,4($8)
        li $9,63
        sw $9,12($8)
1:      lw $9,16($8)
        nop
        andi $9,$9,3
        bnez $9,1b
        nop
        lui $8,0xa030
        lw $9,0($8)
        li $10,0x2468ace0
        bne $9,$10,fail
        nop
        li $9,0x5945530a
        b report
        nop
fail:   li $9,0x4241440a
report: lui $8,0xb3ff
        sw $9,32($8)
        li $9,4
        sw $9,20($8)
2:      b 2b
        nop
        .section .rom,"a",@progbits
asset:  .word 0x2468ace0
        .word asset, __rom_start, __rom_end
        .fill 48,1,0xcd
""")
inputs = ["start.o", "dma.o", "main.o"]
p = call(ld, "--oformat=z64", *inputs, "-o", "app.z64")
assert p.stderr.count("note:") == 1 and "missing .n64.ipl3" in p.stderr
data = (out / "app.z64").read_bytes()
assert len(data) == 2**21 and data[64:4096] == bytes(4032)
assert struct.unpack_from(">6I", data) == (0x80371240, 15, 0x80000400, 0, *checksums(data))
assert data[24:64] == bytes(8) + b"CROSS".ljust(20) + bytes(7) + b"NXCE\0"
pos = data.index(bytes.fromhex("2468ace0"), 4096)
cart = 0x10000000 + pos
assert pos % 16 == 0 and struct.unpack_from(">III", data, pos + 4) == (cart, cart, cart + 64)
assert data[pos + 16:pos + 64] == bytes([0xcd]) * 48 and not any(data[pos + 64:])
custom("z64", 'timing = 7, clock = 8, release = 9, title = "DEMO", code = "HOME", version = 4')
assemble("n64", "test", '.section .n64.ipl3,"a",@progbits\n.fill 4032,1,90\n')
p = call(ld, "-T", "custom.ld", *inputs, "test.o", "-o", "test.z64")
assert "missing" not in p.stderr
test = (out / "test.z64").read_bytes()
assert struct.unpack_from(">4I", test) == (7, 8, 0x80000400, 9)
assert test[16:32] == data[16:32] and test[32:64] == b"DEMO".ljust(20) + bytes(7) + b"HOME\4"
assert test[64:4096] == b"Z" * 4032 and test[4096:] == data[4096:]
assemble("n64", "bad", '.section .n64.ipl3,"a",@progbits\n.byte 0\n')
p = call(ld, "--oformat=z64", *inputs, "bad.o", "-o", "bad.z64", fail=True)
assert "4032 bytes" in p.stderr

ipl, pif = os.getenv("CROSS_N64_IPL3"), os.getenv("CROSS_N64_PIF")
if emulator and ipl and pif:
    try:
        assemble("n64", "boot", f'.section .n64.ipl3,"a",@progbits\n.incbin "{ipl}"\n')
        call(ld, "--oformat=z64", *inputs, "boot.o", "-o", "boot.z64")
        p = call(emulator, "-window", "BEGIN", "YES", "-headless", "-is-viewer", pif, "boot.z64")
        assert "YES" in p.stdout, p.stdout
    finally:
        for name in ("boot.s", "boot.o", "boot.z64"):
            (out / name).unlink(missing_ok=True)
else:
    print("CEN64 run needs a window-capable build, CROSS_N64_IPL3 and CROSS_N64_PIF")
