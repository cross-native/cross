#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the directory and simulate loading an RPX at two non-default bases."""
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

cc, assembler, ld, directory = sys.argv[1:]
work = Path(directory)
work.mkdir(parents=True, exist_ok=True)
image = work / "app.rpx"
unit = work / "start.o"
program = work / "app.o"
qemu = shutil.which("qemu-ppc") or shutil.which("qemu-ppc-static")


def assemble(text):
    source = work / "start.s"
    source.write_text(".globl _start\n_start:\n" + text)
    subprocess.run([assembler, "-target", "powerpc-none-eabi", source, "-o", unit], check=True)


def link(*objects, error=None):
    r = subprocess.run([ld, "--oformat=rpx", unit, *objects, "-o", image], capture_output=True, text=True)
    if error:
        assert r.returncode and error in r.stderr, r.stderr
    else:
        assert not r.returncode and not r.stderr, r.stderr
        return image.read_bytes()


def string(table, offset):
    return table[offset:table.index(0, offset)].decode()


def sections(file):
    fields = struct.unpack_from(">16sHH5I6H", file)
    assert fields[:6] == (b"\x7fELF\1\2\1\xca\xfe" + bytes(7), 0xfe01, 20, 1, 0x02000000, 0)
    assert fields[6:12] == (64, 0, 52, 0, 0, 40)
    headers = [struct.unpack_from(">10I", file, 64 + i * 40) for i in range(fields[12])]
    assert headers[0] == (0,) * 10
    data = []
    for _, kind, flags, _, offset, size, *_ in headers:
        raw = file[offset:offset + size] if kind != 8 else b""
        if flags & 0x08000000:
            assert raw[4:6] == b"\x78\x01"
            length = int.from_bytes(raw[:4], "big")
            raw = zlib.decompress(raw[4:])
            assert len(raw) == length
        data.append(raw)
    names = [string(data[fields[13]], h[0]) for h in headers]
    assert names[-5:] == [".symtab", ".strtab", ".shstrtab", ".rplcrcs", ".rplfileinfo"]
    assert headers[-2][1] == 0x80000003 and headers[-1][1] == 0x80000004
    crcs = struct.unpack(f">{len(data)}I", data[-2])
    assert list(crcs) == [0 if i == len(data) - 2 else zlib.crc32(d) for i, d in enumerate(data)]
    return headers, names, data


assemble(" blr\n")
sections(link())
assemble(' blr\n.section .fimport_bad,"ax"\n.space 4\n')
link(error="import slots must be eight bytes")
assemble(' blr\n.section .fimport_bad,"ax"\n.space 8\n')
link(error="one global symbol per import slot")
assemble(' blr\n.section .sdata,"aw"\n.space 65537\n')
link(error="writable small data exceeds")
source = work / "app.x"
source.write_text("""
global volatile u32 value = 28u32;
global volatile u32 zero;
global const volatile u32 increment = 7u32;
global u32 compute() {
    zero = value + increment;
    return zero;
}
""")
subprocess.run([cc, "-mprofile=wiiu", "-O2", "-c", source, "-o", program], check=True)
paired = Path(__file__).with_name("console") / "paired.x"
text = subprocess.check_output([cc, "-mprofile=wiiu", "-O2", "-S", paired, "-o", "-"], text=True)
assert "ps_add " in text

# Each library supplies one input section. The second slot of the
# first library is called through a long branch stub.
assemble("""
 b run
callback:
 addi 3,3,7
 blr
run:
 bl compute
 bl AddSeven
 lis 4,ptr@ha
 lwz 4,ptr@l(4)
 lwz 4,0(4)
 subf 3,4,3
 li 0,1
 sc
.section .rodata,"a"
 .space 131070
 .balign 4
relative: .long callback - .
.data
ptr: .long answer
answer: .long 42
 .long Other
.section .fimport_first,"ax"
 .globl Unused,AddSeven
 .type Unused,@function
 .type AddSeven,@function
Unused: .space 8
AddSeven: .space 8
.section .fimport_second,"ax"
 .globl Other
 .type Other,@function
Other: .space 8
""")
headers, names, contents = sections(link(program))
info = struct.unpack(">24I", contents[-1])
assert info[0] == 0xcafe0402 and info[13] == 2
assert info[11] == 65536 and info[14] == 32768
assert info[1] % 32 == 0 and info[3] % 4096 == 0 and info[5] % 32 == 0
assert headers[names.index(".text")][2] == 0x08000006
assert headers[names.index(".rodata")][2] == 0x08000003
for n, area in enumerate((".sdata", ".sdata2")):
    assert info[9 + n] == headers[names.index(area)][3] - 0x10000000 + 0x8000
for lib, count in (("first", 2), ("second", 1)):
    i = names.index(".fimport_" + lib)
    assert headers[i][1:3] == (0x80000002, 6)
    assert struct.unpack_from(">II", contents[i]) == (count, 0)
    assert string(contents[i], 8) == lib and len(contents[i]) == 16 + count * 8

code_base, data_base = 0x03000000, 0x12000000
code, data = bytearray(info[1]), bytearray(info[3])
bases = []
for i, h in enumerate(headers):
    addr = h[3]
    if 0x02000000 <= addr < 0xc0000000:
        region, bias, base = (code, 0x02000000, code_base) if addr < 0x10000000 else (data, 0x10000000, data_base)
        off = addr - bias
        assert off + len(contents[i]) <= len(region)
        region[off:off + len(contents[i])] = contents[i]
        bases.append(base - bias)
    else:
        bases.append(0)
symbols = []
for name, addr, size, typ, other, sec in struct.iter_unpack(">IIIBBH", contents[-5]):
    if headers[sec][1] == 0x80000002:
        assert typ == 0x12
        ident = string(contents[-4], name)
        assert addr - headers[sec][3] == (24 if ident == "AddSeven" else 16)
        symbols.append(code_base + 4 if ident == "AddSeven" else 0)
    else:
        symbols.append(addr + bases[sec])
kinds = set()
for i, h in enumerate(headers):
    if h[1] != 4:
        continue
    assert h[6] == names.index(".symtab") and h[9] == 12 and names[i] == ".rela" + names[h[7]]
    for place, key, addend in struct.iter_unpack(">IIi", contents[i]):
        typ = key & 255
        kinds.add(typ)
        addr = symbols[key >> 8] + addend
        region, bias = (code, 0x02000000) if place < 0x10000000 else (data, 0x10000000)
        if typ in (252, 253):
            addr -= place + bases[h[7]]
        if typ == 6:
            addr += 0x8000
        if typ in (5, 6, 252):
            addr >>= 16
        width = 4 if typ == 1 else 2
        region[place - bias:place - bias + width] = (addr & 0xffffffff).to_bytes(4, "big")[-width:]
assert {1, 4, 6, 252, 253} <= kinds
assert struct.unpack_from(">i", data, 131072)[0] == code_base + 4 - (data_base + 131072)

# Wrap the simulated memory in a Linux ELF. Supply the two SDA values
# with lis/ori immediately before the RPX's entry point.
if not qemu:
    print("skipping: qemu-ppc is not installed")
    sys.exit()
start = code_base - 16
exe = bytearray(struct.pack(">16sHH5I6H", b"\x7fELF\1\2\1", 2, 20, 1, start, 52, 0, 0, 52, 32, 2, 0, 0, 0))
for pos, address, flags, area in ((0, code_base - 65536, 5, code), (0x20000, data_base, 6, data)):
    length = len(area) + (65536 if not pos else 0)
    exe += struct.pack(">8I", 1, pos, address, address, length, length, flags, 65536)
exe += bytes(65536 - 16 - len(exe))
for reg, offset in ((13, info[9]), (2, info[10])):
    value = data_base + offset
    exe += struct.pack(">II", 0x3c000000 | reg << 21 | value >> 16,
                       0x60000000 | reg << 21 | reg << 16 | (value & 65535))
exe += code
exe += bytes(0x20000 - len(exe)) + data
loaded = work / "loaded"
loaded.write_bytes(exe)
loaded.chmod(0o755)
subprocess.run([qemu, "-cpu", "750", loaded], timeout=10, check=True)
