# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check GNU script input order, formats and relocatable section layout."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

arch, assembler, ld, directory = sys.argv[1:]
root = Path(directory)
root.mkdir(parents=True, exist_ok=True)
mips = arch == "mips"
triple = {"mips": "mips-unknown-elf", "aarch64": "aarch64-none-elf", "x86_64": "x86_64-unknown-linux-gnu"}[arch]
fmt = {"mips": "elf32-bigmips", "aarch64": "elf64-littleaarch64", "x86_64": "elf64-x86-64"}[arch]
endian = "big" if mips else "little"
readelf = shutil.which("llvm-readelf")
objcopy = shutil.which("llvm-objcopy")
if not readelf or not objcopy:
    sys.exit(77)


def run(*args):
    return subprocess.check_output(args, cwd=root, text=True)


for name, value in [("head", 1), ("tail", 2)]:
    source = name + ".s"
    text = f'.section .part,"ax"\n.globl {name}\n{name}: .long {value}\n'
    if name == "tail":
        text += '.section .fix,"a"\n.long mark\n'
    (root / source).write_text(text)
    run(assembler, "-target", triple, source, "-o", name + ".o")
(root / "raw").write_bytes(b"test")
(root / "main.ld").write_text(f"""
OUTPUT(from-script) OUTPUT(ignored)
ENTRY(head)
STARTUP(head.o)
TARGET(binary) INPUT(raw) TARGET({fmt})
SECTIONS {{
  .bundle 0x1000 : SPECIAL {{
    CREATE_OBJECT_SYMBOLS
    *(.part)
    . = ALIGN(16);
    HIDDEN(private_mark = .);
    mark = .;
    LONG(0x1234)
    *(.data)
  }} =0xab
  .refs 0 : {{ *(.fix) }}
  /DISCARD/ : {{ *(*) }}
}}
""")
(root / "use.s").write_text('.section .refs,"a"\n.long mark\n')
run(assembler, "-target", triple, "use.s", "-o", "use.o")
(root / "finish.ld").write_text("SECTIONS { .bundle 0x2000 : { *(.bundle) } .refs : { *(.refs) } }")
reference = shutil.which({"mips": "mips64-elf-ld", "aarch64": "aarch64-linux-gnu-ld", "x86_64": "ld.bfd"}[arch])
for linker in (ld, reference):
    if not linker:
        continue
    (root / "from-script").unlink(missing_ok=True)
    run(linker, "-r", "tail.o", "-T", "main.ld")
    headers = run(readelf, "-hSWs", "from-script")
    assert re.search(r"Entry point address:\s+0x1000\b", headers)
    assert re.search(r"Type:\s+REL\b", headers)
    assert re.search(r"\.bundle\s+PROGBITS\s+0*1000\s+\w+\s+0*18 ", headers)
    assert re.search(r":\s+0*10\s+0 NOTYPE\s+LOCAL\s+DEFAULT\s+\d+ private_mark", headers)
    relocations = run(readelf, "-rW", "from-script")
    assert re.search(r"R_(?:MIPS_32|AARCH64_ABS32|X86_64_32)\s+\w+\s+mark", relocations), relocations
    for name, offset in [("head", 0), ("tail", 4), ("mark", 16)]:
        assert re.search(rf":\s+0*{offset:x}\s+0 NOTYPE\s+GLOBAL\s+DEFAULT\s+\d+ {name}\b", headers), name
    run(objcopy, "-O", "binary", "--only-section=.bundle", "from-script", "contents")
    word = lambda n: n.to_bytes(4, endian)
    assert (root / "contents").read_bytes() == word(1) + word(2) + b"\xab" * 8 + word(0x1234) + b"test"
    # Even an explicit "-o a.out" takes precedence over OUTPUT.
    (root / "from-script").unlink()
    run(linker, "-o", "a.out", "-r", "tail.o", "-T", "main.ld")
    assert not (root / "from-script").exists()
    run(linker, "-T", "finish.ld", "use.o", "a.out", "-o", "final")
    run(objcopy, "-O", "binary", "--only-section=.refs", "final", "address")
    assert (root / "address").read_bytes() == word(0x2010) * 2

    # Place an unmentioned read-only input between code and writable data.
    # Its VMA starts at zero in a partial link, so the data follows it at 4.
    (root / "orphan.s").write_text(
        '.section .code,"ax"\n.long 0\n.section .ro,"a"\n.long 0\n.section .rw,"aw"\n.long 0\n'
    )
    run(assembler, "-target", triple, "orphan.s", "-o", "orphan.o")
    (root / "orphan.ld").write_text(
        "SECTIONS { .code 0x1000 : { *(.code) } .rw : { *(.rw) } "
        "/DISCARD/ : { *(.text .data .bss .MIPS.* .reginfo .pdr .gnu.attributes) } }"
    )
    run(linker, "-r", "-T", "orphan.ld", "orphan.o", "-o", "orphan-r.o")
    headers = run(readelf, "-SW", "orphan-r.o")
    assert re.search(r"\.rw\s+PROGBITS\s+0*4 ", headers)

    # OUTPUT can also name a path already supplied on the command line.
    # A collision must leave the input object intact.
    (root / "collision.ld").write_text("OUTPUT(tail.o)")
    original = (root / "tail.o").read_bytes()
    result = subprocess.run([linker, "-r", "-T", "collision.ld", "tail.o"], cwd=root, capture_output=True)
    assert result.returncode and b"same as output file" in result.stderr
    assert (root / "tail.o").read_bytes() == original
