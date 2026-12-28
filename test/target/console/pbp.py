# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read the PBP directory, parameter keys and mapped ELF module independently."""
import re
import struct
import sys
from common import assemble, build, call, custom, emulator, expected, ld, out


def read_pbp(path, fields, art):
    data = path.read_bytes()
    magic, version, *offsets = struct.unpack_from("<4s9I", data)
    assert magic == b"\0PBP" and version == 0x10000
    assert offsets[0] == 40 and offsets == sorted(offsets) and offsets[-1] == len(data)
    sfo, *files, elf = [data[a:b] for a, b in zip(offsets, offsets[1:])]
    assert files == art + [b""]
    sig, ver, keys, values, count = struct.unpack_from("<4s4I", sfo)
    assert sig == b"\0PSF" and ver == 0x101 and keys == 20 + count * 16
    found = {}
    for i in range(count):
        k, fmt, length, capacity, v = struct.unpack_from("<HHIII", sfo, 20 + 16 * i)
        name = sfo[keys+k:sfo.index(0, keys+k, values)].decode()
        assert fmt == 0x204 and length <= capacity and (values + v) % 4 == 0
        buf = sfo[values+v:values+v+capacity]
        assert len(buf) == capacity and not any(buf[length-1:])
        found[name] = buf[:length-1].decode()
    assert count == len(fields) and fields == found
    return elf


def check_module(elf):
    assert elf[:7] == b"\x7fELF\1\1\1"
    kind, machine, _, pc, ph, sh, flags, _, _, pn, size, count, names = struct.unpack_from("<HH5I6H", elf, 16)
    assert (kind, machine, pn, size) == (2, 8, 1, 40) and flags & 0xf000 == 0x3000
    kind, raw, base, module, filelen, memlen, mode, align = struct.unpack_from("<8I", elf, ph)
    assert kind == 1 and base == pc == 0x08804000 and mode == 7 and (base - raw) % align == 0
    assert filelen + 36 <= memlen and raw + filelen <= sh
    directory = [struct.unpack_from("<10I", elf, sh + size*i) for i in range(count)]
    strings = directory[names][4]
    sections = {}
    for key, kind, _, addr, offset, length, *_ in directory[1:]:
        name = elf[strings+key:elf.index(0, strings+key)].decode()
        if kind in (1, 8):
            assert addr - base == offset - raw and offset + length <= raw + memlen
        sections[name] = (addr, offset, length)
    assert sections[".bss"] == (base + filelen, raw + filelen, memlen - filelen)
    assert sections[".rodata.sceModuleInfo"] == (base + module - raw, module, 52)
    assert elf[module+4:module+32] == b"Cross".ljust(28, b"\0")
    gp, ent, end, imports, limit = struct.unpack_from("<5I", elf, module + 32)
    assert gp > base and end - ent == 16 and limit - imports == 20

    def at(addr):
        assert base <= addr < base + filelen
        return raw + addr - base

    names = struct.unpack_from("<I", elf, at(ent) + 12)[0]
    assert struct.unpack_from("<4I", elf, at(names)) == (0xd632acdb, 0xf01d73a7, pc, base + module - raw)
    lib, _, words, variables, funcs, nids, stub = struct.unpack_from("<IIBBHII", elf, at(imports))
    assert (words, variables, funcs) == (5, 0, 1)
    assert elf[at(lib):at(lib)+16] == b"LoadExecForUser\0"
    assert struct.unpack_from("<I", elf, at(nids))[0] == 0x05572a5f
    assert struct.unpack_from("<II", elf, at(stub)) == (0x03e00008, 0)


build("psp-allegrex", "PlayStation Portable", "compute")
assemble("psp-allegrex", "check", f"""
        .text
        .set noreorder
        .globl run
run:
        addiu $sp,$sp,-16
        sw $ra,0($sp)
        jal compute
        nop
        lw $ra,0($sp)
        li $8,{expected()}
        xor $2,$2,$8
        jr $ra
        addiu $sp,$sp,16
""")
objects = ["start.o", "main.o", "check.o"]
call(ld, "--oformat=pbp", *objects, "-o", "EBOOT.PBP")
elf = read_pbp(out / "EBOOT.PBP", dict(TITLE="Cross", CATEGORY="MG", DISC_VERSION="1.00"), [b""]*4)
check_module(elf)
custom("pbp", 'title = "Bright sky", category = "EG", version = "2.03"')
art = ["icon0", "icon1", "pic0", "pic1"]
assemble("psp-allegrex", "art", "".join(
    f'.section .pbp.{n},"a",@progbits\n.ascii "{n}"\n' for n in art))
call(ld, "-T", "custom.ld", "--gc-sections", *objects, "art.o", "-o", "art.pbp")
assert read_pbp(out / "art.pbp", dict(TITLE="Bright sky", CATEGORY="EG", DISC_VERSION="2.03"),
                [n.encode() for n in art]) == elf
if not emulator:
    sys.exit(77)
p = call(emulator, "--graphics=software", "--timeout=5", "-i", "-l", "--root", out, out / "EBOOT.PBP")
log = p.stdout + p.stderr
assert "Importing Module LoadExecForUser" in log and re.search(
    r"sceKernel\]?: ([^ \n]+ )?sceKernelExitGame", log), log[-1000:]
