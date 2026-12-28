# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check NRO0, MOD0, the PIE tables and optional ASET, then run the loader."""
import struct
import sys
from pathlib import Path
from common import assemble, build, call, custom, emulator, expected, ld, out


def read_nro(data, relocs):
    branch, mod = struct.unpack_from("<II", data)
    assert branch >> 26 == 5 and (branch & 0x3ffffff) * 4 == 0xc0
    magic, version, size, flags, text, rx, ro, r, rw, writable, zero, _ = struct.unpack_from("<4s11I", data, 16)
    assert (magic, version, flags, text) == (b"NRO0", 0, 0, 0)
    assert ro == rx and rw == ro + r and size == rw + writable <= len(data)
    assert all(n and n % 4096 == 0 for n in (rx, r, writable, zero))
    ident = 0xcbf29ce484222325
    for b in data[:64] + bytes(32) + data[96:size]:
        ident = ((ident ^ b) * 0x100000001b3) % 2**64
    assert data[64:96] == ident.to_bytes(32, "little")
    sig, dynamic, first, last, eh, eh_end, obj = struct.unpack_from("<4s6i", data, mod)
    assert sig == b"MOD0" and 128 <= mod < rx and eh == eh_end == 0
    assert mod + first == size and last - first == zero and first <= obj < last
    assert rw <= mod + dynamic < size
    tags = {}
    for offset in range(mod + dynamic, size, 16):
        tag, value = struct.unpack_from("<QQ", data, offset)
        if not tag:
            break
        tags[tag] = value
    else:
        raise AssertionError("no DT_NULL")
    assert tags[0x6ffffffb] & 0x08000000
    assert (tags[7] % 8, tags[8], tags[9], tags[0x6ffffff9]) == (0, 24 * relocs, 24, relocs)
    assert ro <= tags[7] <= tags[7] + tags[8] <= rw
    assert struct.unpack_from("<4I", data, 112) == (tags[5], tags[10], tags[6], tags[11])
    assert ro <= tags[5] < rw and ro <= tags[6] < rw and tags[11] == 24
    targets = []
    for at, kind, addend in struct.iter_unpack("<QQq", data[tags[7]:tags[7]+tags[8]]):
        assert rw <= at <= size - 8 and kind == 1027
        assert struct.unpack_from("<Q", data, at)[0] == addend
        targets.append(addend)
    if relocs:
        assert any(size <= a < size + zero for a in targets)
        assert any(0 < a < rx for a in targets)
    return size


build("switch", "Nintendo Switch")
# One additional relative relocation for the GOT.
assemble("switch", "got", """
    .text
    adrp x0, :got:seed
    ldr x0, [x0, :got_lo12:seed]
""")
objects = ["start.o", "main.o", "got.o"]
call(ld, "--oformat=nro", *objects, "-o", "app.nro")
app = (out / "app.nro").read_bytes()
assert read_nro(app, 3) == len(app)
call(ld, "-pie", "--oformat=nro", *objects, "-o", "pie.nro")
assert (out / "pie.nro").read_bytes() == app
p = call(ld, "-no-pie", "--oformat=nro", *objects, "-o", "bad.nro", fail=True)
assert "position-independent" in p.stderr
assemble("switch", "tiny", ".text\n.global run\nrun: ret\n")
call(ld, "--oformat=nro", "--gc-sections", "start.o", "tiny.o", "-o", "tiny.nro")
tiny = (out / "tiny.nro").read_bytes()
assert read_nro(tiny, 0) == len(tiny) and tiny[64:96] != app[64:96]

custom("nro", 'title = "Night", author = "A. Dev", version = "3.2", assets = 1')
assemble("switch", "art", '.section .nro.icon,"a",%progbits\n.ascii "sample"\n')
for icon in (b"", b"sample"):
    call(ld, "-T", "custom.ld", *objects, *(["art.o"] if icon else []), "-o", "art.nro")
    art = (out / "art.nro").read_bytes()
    assert art[:len(app)] == app
    tail = art[len(app):]
    magic, ver, off, length, pos, size, fs, fsize = struct.unpack_from("<4sI6Q", tail)
    assert magic == b"ASET" and ver == fs == fsize == 0 and tail[off:off+length] == icon
    assert pos == 56 + length and size == 16384 and pos + size == len(tail)
    nacp = tail[pos:]
    assert nacp[:512] == b"Night".ljust(512, b"\0")
    assert nacp[512:768] == b"A. Dev".ljust(256, b"\0")
    assert nacp[0x3060:0x3070] == b"3.2".ljust(16, b"\0")
if not emulator:
    sys.exit(77)
loader = Path(__file__).with_name("load-nro.s").read_text()
assemble("aarch64-linux", "load", loader.replace("RESULT", str(expected())))
call(ld, "load.o", "-o", "load")
call(emulator, "-cpu", "cortex-a57", "./load")
