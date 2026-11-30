# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check GNU script evaluation and the final ELF or binary output."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

case, arch, assembler, linker, directory = sys.argv[1:]
root = Path(directory)
root.mkdir(parents=True, exist_ok=True)
triple, gnu = {
    "mips": ("mips-unknown-elf", "mips64-elf-ld"),
    "aarch64": ("aarch64-none-elf", "aarch64-linux-gnu-ld"),
    "x86_64": ("x86_64-unknown-linux-gnu", "ld.bfd"),
}[arch]
readelf = shutil.which("llvm-readelf")
if not readelf:
    sys.exit(77)


def run(*args):
    return subprocess.check_output(args, cwd=root, text=True)


def assemble(name, source):
    (root / (name + ".s")).write_text(source)
    run(assembler, "-target", triple, "-o", name + ".o", name + ".s")


def script(source):
    (root / "layout.ld").write_text("ENTRY(begin) SECTIONS {\n" + source + "\n/DISCARD/ : { *(*) }\n}\n")


def provide(ld):
    assemble("input", '.text\n.globl begin\nbegin: .long 0\n')
    for enabled in (0, 1):
        script(f"""
.text 0x1000 : {{ *(.text) }}
.x : {{ PROVIDE_HIDDEN(optional_end = .); }}
PROVIDE(fallback = base_value + 1);
PROVIDE(base_value = 16);
PROVIDE(unused = 23);
value = flag ? (flag == 1 ? optional_end : unused) : fallback;
flag = {enabled};
ASSERT(DEFINED(absent) ? unused : 1, "unexpected read")
was_defined = DEFINED(optional_end);
""")
        run(ld, "-T", "layout.ld", "input.o", "-o", "result")
        syms = run(readelf, "-Ws", "result")
        assert (" optional_end\n" in syms) == bool(enabled), syms
        assert (" base_value\n" in syms) == (not enabled), syms
        assert (" fallback\n" in syms) == (not enabled) and " unused\n" not in syms, syms
        assert re.search(rf":\s+0*{enabled}\s+0 NOTYPE.* was_defined$", syms, re.M), syms
        assert re.search(rf":\s+0*{0x1004 if enabled else 17:x}\s+0 NOTYPE.* value$", syms, re.M), syms


def imports(ld):
    assemble("base", """.text
.globl begin, picked, neighbor, original_abs
begin: .long 0
.data
picked: .long 0
neighbor: .long 0
original_abs = 96
""")
    script(".text 0x1000 : { *(.text) } .data : { *(.data) }")
    run(ld, "-T", "layout.ld", "base.o", "-o", "base")
    assemble("use", '.text\n.globl entry\nentry: .long picked\n.section .drop,"ax"\n.long begin\n')
    script(".text 0x2000 : { *(.text .drop) }")
    for gc in (False, True):
        run(ld, *(["--gc-sections"] if gc else []), "-e", "entry", "-T", "layout.ld", "use.o",
            "-R", "base", "-o", "result")
        syms = run(readelf, "-Ws", "result")
        for name in ("begin", "picked", "neighbor", "original_abs"):
            binding = "LOCAL" if gc and name == "begin" else "GLOBAL"
            assert re.search(rf"\b{binding}\s+DEFAULT\s+ABS {name}$", syms, re.M), syms


def alignment(ld):
    assemble("input", """.section .a,"aw",%nobits
.p2align 3
.space 8
.section .b,"aw",%nobits
.p2align 4
.space 16
""")
    for address, size, align in [(0, 32, 16), (0x1008, 24, 8), (0x1001, 31, 1)]:
        script(f".payload {address} (NOLOAD) : {{ *(.a) *(.b) }} begin = ALIGNOF(.payload);")
        run(ld, "-T", "layout.ld", "input.o", "-o", "result")
        headers = run(readelf, "-WSs", "result")
        assert re.search(rf"\.payload\s+NOBITS\s+0*{address:x}\s+\w+\s+0*{size:x}\s+.*\s{align}$",
                         headers, re.M), headers
        assert re.search(r":\s+0*10\s+0 NOTYPE.*\bbegin$", headers, re.M), headers


def binary(ld):
    assemble("input", '.text\n.globl begin\nbegin: .long begin\n.section .bytes,"a"\n.byte 0x7b\n')
    script("""
.last 0x1000 : AT(0x1020) { *(.text) }
.first 0x8000 : AT(0x1010) { *(.bytes) BYTE(SIZEOF_HEADERS) }
.scratch 0x5000 (NOLOAD) : { . += 8; }
.notes 0 (INFO) : { BYTE(0xff) }
""")
    expected = b"\x7b" + bytes(15) + (0x1000).to_bytes(4, "big" if arch == "mips" else "little")
    for args in (["--oformat=binary"], ["--oformat", "binary"]):
        run(ld, *args, "-T", "layout.ld", "input.o", "-o", "raw")
        assert (root / "raw").read_bytes() == expected
    if ld == linker and arch == "aarch64" and shutil.which(gnu) and shutil.which("aarch64-linux-gnu-objcopy"):
        # This GNU emulation links only to ELF. Stand in the binary header
        # size before using objcopy as the raw-image reference.
        layout = root / "layout.ld"
        layout.write_text(layout.read_text().replace("SIZEOF_HEADERS", "0"))
        run(gnu, "-N", "-T", "layout.ld", "input.o", "-o", "reference.elf")
        run("aarch64-linux-gnu-objcopy", "-O", "binary", "reference.elf", "reference.bin")
        assert (root / "reference.bin").read_bytes() == expected
    script(".empty (NOLOAD) : { *(.text) }")
    run(ld, "--oformat=binary", "-T", "layout.ld", "input.o", "-o", "raw")
    assert (root / "raw").read_bytes() == b""


# GNU's AArch64 emulation only links to ELF. Check Cross against the
# specified bytes here, and use GNU ld's binary backend on MIPS and x86.
reference = None if arch == "aarch64" and case == "binary" else shutil.which(gnu)
for tool in (linker, reference):
    if tool:
        {"provide": provide, "imports": imports, "alignment": alignment, "binary": binary}[case](tool)
