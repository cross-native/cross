# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise ELF compression and debug relocations without a host tool dependency."""

from base64 import b64decode
from pathlib import Path
import platform
import shutil
import struct
import subprocess
import sys

ld, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
fixtures = Path(__file__).with_name("fixtures")


def run(*args):
    result = subprocess.run(args, cwd=out, timeout=30, capture_output=True)
    assert result.returncode == 0, (args, result.stderr)
    return result


def section(data, name):
    shoff, = struct.unpack_from("<Q", data, 40)
    entsize, count, strings = struct.unpack_from("<HHH", data, 58)
    stroff, strsize = struct.unpack_from("<QQ", data, shoff + strings * entsize + 24)
    names = data[stroff:stroff + strsize]
    for at in range(shoff, shoff + entsize * count, entsize):
        offset, = struct.unpack_from("<I", data, at)
        if names[offset:].split(b"\0", 1)[0] == name.encode():
            return at
    raise AssertionError(name)


def payload(data):
    at = section(data, ".debug_info")
    offset, size = struct.unpack_from("<QQ", data, at + 24)
    return data[offset:offset + size]


def check_object(obj):
    data = (out / obj).read_bytes()
    if obj != "plain.o":
        at = section(data, ".debug_info")
        flags, = struct.unpack_from("<Q", data, at + 8)
        assert flags & 0x800 and payload(data)[:4] == b"\x02\0\0\0"
    run(ld, "-r", obj, "-o", "cross-r.o")
    for source in (obj, "cross-r.o"):
        run(ld, source, "-o", "final.elf")
        image = (out / "final.elf").read_bytes()
        entry, = struct.unpack_from("<Q", image, 24)
        at = section(image, ".debug_info")
        flags, = struct.unpack_from("<Q", image, at + 8)
        alignment, = struct.unpack_from("<Q", image, at + 48)
        assert not flags & 0x800 and alignment == 32
        expected = (b"debug record" + struct.pack("<Q", entry + 4)) * 48 + b"*" * 150000
        assert payload(image) == expected
        if sys.platform.startswith("linux") and platform.machine() == "x86_64":
            run("./final.elf")


for tool in ("objcopy", "ld-r"):
    (out / "fixture.o").write_bytes(b64decode((fixtures / f"zstd.{tool}.b64").read_bytes()))
    check_object("fixture.o")

# Replace a section's bytes without modifying its relocation table.
fixture = (out / "fixture.o").read_bytes()
header_at = section(fixture, ".debug_info")
compression_header = payload(fixture)[:24]


def replace_stream(stream):
    data = bytearray(fixture)
    struct.pack_into("<QQ", data, header_at + 24, len(data), len(compression_header) + len(stream))
    (out / "framed.o").write_bytes(data + compression_header + stream)


def block(kind, size, data):
    return ((size << 3) | kind).to_bytes(3, "little") + data


magic = b"\x28\xb5\x2f\xfd"
literal_bytes = (b"debug record" + b"\0" * 8) * 48
raw = magic + b"\x00\x38" + block(1, len(literal_bytes), literal_bytes)
skip = b"\x50\x2a\x4d\x18\x02\0\0\0xx"
rle = magic + b"\x00\x38" + block(2, 131072, b"*") + block(3, 18608, b"*")

# Two literal symbols, '*' and '+'. The final weight is implicit.
tree = bytes([127 + 43]) + bytes(21) + b"\x10"

def huffman_block(kind, literals, data):
    header = (kind | (literals << 4) | (len(data) << 14)).to_bytes(3, "little")
    body = header + data + b"\0"  # No sequences.
    return body

single = huffman_block(2, 64, tree + bytes(8) + b"\x01")
four_stream = bytes(8) + b"\x01"
treeless = huffman_block(7, 256, struct.pack("<3H", 9, 9, 9) + four_stream * 4)
huffman = magic + b"\x00\x38" + block(4, len(single), single) + block(5, len(treeless), treeless)
# A checksum-bearing empty frame, with XXH64("") = ef46db3751d8e999.
checked = magic + b"\x24\0" + block(1, 0, b"") + b"\x99\xe9\xd8\x51"
replace_stream(raw + skip + rle + huffman + checked)
check_object("framed.o")
for stream in (raw + rle + huffman + checked[:-1] + b"\0", raw + rle[:-1],
               raw + b"trailing", magic + b"\x21\x01\x00", magic + b"\x08\x38",
               magic + b"\x20\x02" + block(7, 2, b"ab")):
    replace_stream(stream)
    result = subprocess.run([ld, "framed.o", "-o", "bad.elf"], cwd=out, timeout=30, capture_output=True)
    assert result.returncode and b".debug_info: invalid Zstandard stream" in result.stderr, result.stderr

# Also recreate the fixtures with GNU tools when they support the option.
tools = [shutil.which(name) for name in ("as", "objcopy", "ld")]
if all(tools):
    assembler, objcopy, gnu_ld = tools
    supported = all(b"GNU " in run(tool, "--version").stdout for tool in tools)
    if supported and platform.machine() == "x86_64":
        supported = all(b"zstd" in run(tool, "--help").stdout for tool in (objcopy, gnu_ld))
    if supported and platform.machine() == "x86_64":
        run(assembler, "--64", str((fixtures / "zstd.s").resolve()), "-o", "plain.o")
        run(objcopy, "--compress-debug-sections=zstd", "plain.o", "objcopy.o")
        run(gnu_ld, "-r", "--compress-debug-sections=zstd", "plain.o", "-o", "gnu-r.o")
        for obj in ("plain.o", "objcopy.o", "gnu-r.o"):
            check_object(obj)
