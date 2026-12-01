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


def data_expressions(ld):
    assemble("input", '''.section .record,"a"
.globl begin, obj_abs
begin: .byte 0x7b
obj_abs = 0x2337
''')
    # An unaligned section base makes the expression context visible even in BYTE.
    fields = [
        ("BYTE", "tail - mark", 0x11),
        ("SHORT", "tail - mark", 0x11),
        ("LONG", "tail - mark", 0x11),
        ("QUAD", "tail - mark", 0x11),
        ("QUAD", "tail + mark", 0x3155),
        ("QUAD", "mark + tail", 0x3155),
        ("QUAD", "mark - tail", -0x11),
        ("QUAD", "obj_abs - mark", 0x0a95),
        ("QUAD", "mark + obj_abs", 0x3bd9),
        ("QUAD", "ABSOLUTE(mark) - mark", 0),
        ("QUAD", ". - mark", -0x20),
        ("QUAD", "begin + mark", 0xbe),
        ("QUAD", "other - mark", 0x195e),
        ("LONG", "serial", 0x55),
        ("LONG", "late_number", 0x12345678),
    ]
    # Assignments inside and outside use their own section contexts.
    assignments = [
        ("tail - mark", 0x3097, 0x11),
        ("tail + mark", 0x3155, 0x3155),
        ("mark + tail", 0x3155, 0x3155),
        ("mark - tail", -0x11, -0x11),
        ("obj_abs - mark", 0x3b1b, 0x0a95),
        ("mark + obj_abs", 0x3bd9, 0x3bd9),
        ("ABSOLUTE(mark) - mark", 0x1843, 0),
        ("other - mark", 0x31a1, 0x195e),
    ]
    data = "\n".join(f"{op}({expr});" for op, expr, _ in fields)
    inside = "\n".join(f"in_{i} = {expr};" for i, (expr, _, _) in enumerate(assignments))
    outside = "\n".join(f"out_{i} = {expr};" for i, (expr, _, _) in enumerate(assignments))
    script(f"""
serial = 0x55;
.payload 0x1843 : {{
    {data}
    mark = .;
    *(.record)
    . += 16;
    {inside}
}}
tail = .;
serial = 0xaa;
late_number = 0x12345678;
.other 0x3200 : {{ other = .; LONG(tail - mark); SQUAD(obj_abs - mark); }}
{outside}
""")
    run(ld, "-T", "layout.ld", "input.o", "-o", "result")
    headers = run(readelf, "-WSs", "result")
    elf = (root / "result").read_bytes()

    def section(name):
        match = re.search(rf"^\s*\[\s*(\d+)\]\s+\.{name}\s+PROGBITS\s+"
                          r"[a-f0-9]+\s+([a-f0-9]+)\s+([a-f0-9]+)", headers, re.M)
        assert match, headers
        index, offset, size = match.groups()
        offset = int(offset, 16)
        return index, elf[offset:offset + int(size, 16)]

    order = "big" if arch == "mips" else "little"
    widths = {"BYTE": 1, "SHORT": 2, "LONG": 4, "QUAD": 8}
    expected = b"".join(value.to_bytes(widths[op], order, signed=value < 0) for op, _, value in fields)
    payload_index, payload = section("payload")
    other_index, other = section("other")
    assert payload == expected + b"\x7b" + bytes(16), (ld, payload.hex())
    assert other == (0x11).to_bytes(4, order) + (0x0a95).to_bytes(8, order), (ld, other.hex())
    mask = (1 << (32 if arch == "mips" else 64)) - 1
    symbols = {name: (int(value, 16), ndx) for value, ndx, name in re.findall(
        r"^\s*\d+:\s+([a-f0-9]+)\s+\d+ NOTYPE\s+GLOBAL\s+DEFAULT\s+(\w+)\s+(\w+)$",
        headers, re.M)}
    assert symbols["tail"] == (0x18b3, payload_index), (ld, symbols)
    assert symbols["other"] == (0x3200, other_index), (ld, symbols)
    for i, (_, in_value, out_value) in enumerate(assignments):
        assert symbols[f"in_{i}"] == (in_value & mask, payload_index), (ld, symbols)
        assert symbols[f"out_{i}"] == (out_value & mask, "ABS"), (ld, symbols)
    return payload, other


# GNU's AArch64 emulation only links to ELF. Check Cross against the
# specified bytes here, and use GNU ld's binary backend on MIPS and x86.
reference = None if arch == "aarch64" and case == "binary" else shutil.which(gnu)
if case == "data_expressions":
    actual = data_expressions(linker)
    if reference:
        assert actual == data_expressions(reference)
else:
    for tool in (linker, reference):
        if tool:
            {"provide": provide, "imports": imports, "alignment": alignment, "binary": binary}[case](tool)
