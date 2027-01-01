# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read Mach-O directly so the compiler checks also run without LLVM."""
from pathlib import Path
import shutil
from struct import unpack_from
import subprocess
import sys


def run(*args):
    subprocess.run(args, check=True)


class Object:
    def __init__(self, path):
        data = Path(path).read_bytes()
        magic, cpu, subtype, kind, count, size, flags, _ = unpack_from("<8I", data)
        assert (magic, cpu, subtype, kind, flags) == (0xfeedfacf, 0x100000c, 0, 1, 0x2000)
        pos = 32
        self.sections = {}
        self.symbols = {}
        self.relocs = {}
        self.version = None
        for _ in range(count):
            cmd, length = unpack_from("<II", data, pos)
            if cmd == 0x19:
                for offset in range(pos + 72, pos + length, 80):
                    sec, seg, addr, n, start, align, rel, nr, attrs = unpack_from(
                        "<16s16sQQIIIII", data, offset)
                    key = (seg.rstrip(b'\0') + b',' + sec.rstrip(b'\0')).decode()
                    self.sections[key] = (attrs, align, data[start:start+n] if start else n)
                    self.relocs[key] = [unpack_from("<II", data, rel + 8*i) for i in range(nr)]
            elif cmd == 0x32:
                self.version = unpack_from("<III", data, pos + 8)
            elif cmd == 2:
                start, nsym, strings = unpack_from("<III", data, pos + 8)
                names = []
                for i in range(nsym):
                    off, typ, section, desc, value = unpack_from("<IBBHQ", data, start + i*16)
                    names.append(data[strings+off:].split(b'\0')[0].decode())
                    self.symbols[names[-1]] = (typ, section, desc, value)
            pos += length
        assert pos == 32 + size
        for section, entries in self.relocs.items():
            self.relocs[section] = [(addr, r >> 28, (r >> 24) & 7,
                                     names[r & 0xffffff] if r & 0x8000000 else r & 0xffffff)
                                    for addr, r in entries]


def objects(cc, assembler, mode):
    target = "aarch64-apple-darwin"
    text = "__TEXT,__text"
    const = "__TEXT,__const"
    if mode == "llvm" and not all(shutil.which(tool) for tool in ("llvm-mc", "clang")):
        sys.exit(77)
    Path("rel.s").write_text("""
.build_version macos, 11, 1, 2 sdk_version 13, 0
.section __TEXT,__text,regular,pure_instructions
.globl _run
_run:
    bl _ext-4
    adrp x3, Lp@PAGE
    add x3, x3, Lp@PAGEOFF
    adrp x4, _x@GOTPAGE
    ldr x4, [x4, _x@GOTPAGEOFF]
    adrp x0, _t@TLVPPAGE
    ldr x0, [x0, _t@TLVPPAGEOFF]
Lret:
    ret
.section __TEXT,__const
l_table:
    .long Lret-l_table
    .long 0
Lp:
    .quad _x@GOT
    .quad Lret
.subsections_via_symbols
""")
    run(assembler, "-target", "arm64-apple-macos11", "rel.s", "-o", "rel.o")
    obj = Object("rel.o")
    assert obj.version == (1, 0xb0102, 0xd0000)
    assert obj.sections[text][0] == 0x80000400
    assert "Lret" not in obj.symbols and obj.symbols["l_table"][0] == 14
    assert obj.relocs[text] == [
        (24, 9, 4, "_t"), (20, 8, 5, "_t"), (16, 6, 4, "_x"), (12, 5, 5, "_x"),
        (8, 10, 4, 8), (8, 4, 4, "l_table"), (4, 10, 4, 8), (4, 3, 5, "l_table"),
        (0, 10, 4, 0xfffffc), (0, 2, 5, "_ext")], obj.relocs
    assert obj.relocs[const] == [
        (16, 0, 6, "_run"), (8, 7, 6, "_x"), (0, 1, 4, "l_table"), (0, 0, 4, "_run")]
    assert unpack_from("<3Q", obj.sections[const][2]) == (28, 0, 28)
    Path("calls.x").write_text("""
global i32 a = 4;
i32 x;
global i32 f(i32 n);
global i32 g(i32 n) { return f(n) + x + a; }
""")
    switch = Path(__file__).resolve().parents[3] / "language/switch/dispatch.x"
    generic = Path(__file__).resolve().parents[3] / "backend/native/generic_instance_first.x"
    for source, level in [("calls.x", "-O2"), (switch, "-O2"), (switch, "-Os"), (generic, "-O2")]:
        run(cc, "-target", target, level, "-c", source, "-o", "direct.o")
        run(cc, "-target", "arm64-apple-darwin", level, "-S", source, "-o", "out.s")
        run(assembler, "-target", "aarch64-macos", "out.s", "-o", "via.o")
        assert Path("direct.o").read_bytes() == Path("via.o").read_bytes()
        obj = Object("direct.o")
        assert obj.version == (1, 11 << 16, 0)
        if source == switch:
            assert const in obj.sections and ".jump.table." in Path("out.s").read_text()
        elif source == generic:
            assert obj.symbols["_pick::<u32>"][2] & 128
            assert ".data_region jt32" in Path("out.s").read_text() and const not in obj.sections
        else:
            assert {2, 3, 4, 5, 6} <= {r[1] for r in obj.relocs[text]}, obj.relocs
        if mode == "llvm":
            run("llvm-mc", "-triple=arm64-apple-macos11", "-filetype=obj", "out.s", "-o", "llvm.o")
            assert Path("direct.o").read_bytes() == Path("llvm.o").read_bytes()
    if mode == "llvm":
        Path("clang.c").write_text("""
extern int x, f(int);
_Thread_local int t;
int a = 3;
int g(int n) { return f(n) + a + x + t; }
typedef unsigned char bytes __attribute__((vector_size(8)));
typedef unsigned short shorts __attribute__((vector_size(16)));
shorts widen(bytes a) { return __builtin_convertvector(a, shorts); }
bytes invert(bytes a) { return ~a; }
bytes narrow(shorts a) { return __builtin_convertvector(a, bytes); }
unsigned lane(bytes a) { return a[3]; }
typedef unsigned char pair __attribute__((vector_size(2)));
pair identity(pair a) { return a; }
""")
        for source in ("clang.c", Path(__file__).with_name("abi.c")):
            run("clang", "-target", "arm64-apple-macos11", "-O2", "-ffreestanding",
                "-fno-stack-protector", "-S", source, "-o", "clang.s")
            run(assembler, "-target", target, "clang.s", "-o", "clang.o")
            run("llvm-mc", "-triple=arm64-apple-macos11", "-filetype=obj", "clang.s", "-o", "ref.o")
            actual, ref = Object("clang.o"), Object("ref.o")
            assert actual.sections == ref.sections and actual.relocs == ref.relocs


if __name__ == "__main__":
    objects(*sys.argv[1:4])
