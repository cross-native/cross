# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare GNU_RELRO headers with GNU ld on the static ELF targets."""
from pathlib import Path
import shutil
import subprocess
import sys

arch_family, ld, directory = sys.argv[1:]
out = Path(directory).resolve()
out.mkdir(exist_ok=True, parents=True)
readelf = shutil.which("readelf")
if not readelf:
    sys.exit(77)


def run(*argv):
    return subprocess.run(argv, cwd=out, stdout=subprocess.PIPE, check=True, text=True).stdout


source = """.text
.global _start
_start: nop
.section .data.rel.ro,"aw"
.balign 32
.word 3
.section .extra,"aw"
.balign 16
.word 4
.data
.word 5
"""
script = """SECTIONS {
 . = 0x10000;
 .text : { *(.text) }
 . = DATA_SEGMENT_ALIGN(0x1000, 0x100);
 .one : { *(.data.rel.ro) }
 .two : { *(.extra) }
 . = DATA_SEGMENT_RELRO_END(OFFSET, .);
 .data : { *(.data) }
 . = DATA_SEGMENT_END(.);
 /DISCARD/ : { *(.MIPS.abiflags) *(.MIPS.options) *(.reginfo) }
}
"""
cases = [
    ("mips32be", "mips64-elf", ["-EB", "-32"], ["--oformat=elf32-bigmips", "-z", "max-page-size=0x1000"]),
    ("mips32le", "mips64-elf", ["-EL", "-32"], ["--oformat=elf32-littlemips", "-z", "max-page-size=0x1000"]),
    ("mips64be", "mips64-elf", ["-EB", "-64"], ["--oformat=elf64-bigmips", "-z", "max-page-size=0x1000"]),
    ("mips64le", "mips64-elf", ["-EL", "-64"], ["--oformat=elf64-littlemips", "-z", "max-page-size=0x1000"]),
    ("aarch64", "aarch64-linux-gnu", [], []),
    ("x86_64", "x86_64-linux-gnu", ["--64"], []),
]
checked = 0
for arch, prefix, aflags, lflags in cases:
    if not arch.startswith(arch_family):
        continue
    gas, gld = (shutil.which(f"{prefix}-{tool}") for tool in ("as", "ld"))
    if not gas or not gld:
        print(f"{arch} skipped")
        continue
    for case in ("default", "empty", "tbss", "ctors", "jcr", "offset0", "offset8", "partial", "phdrs", "pie", "relocatable"):
        if case == "pie" and arch.startswith("mips"):
            continue
        simple = source.split(".section .data.rel.ro")[0] + ".data\n.word 5\n"
        if case in ("tbss", "ctors", "jcr"):
            name = {"tbss": '.tbss,"awT",%nobits', "ctors": '.ctors.33,"aw"', "jcr": '.jcr,"aw"'}[case]
            simple += f".section {name}\n.balign 8\n.zero 32\n"
        (out/"input.s").write_text(simple if case in ("empty", "tbss", "ctors", "jcr") else source)
        run(gas, *aflags, "input.s", "-o", "input.o")
        opts = []
        if case in ("offset0", "offset8", "partial", "phdrs"):
            (out/"layout.ld").write_text(script.replace("OFFSET", "0" if case == "offset0" else "8"))
            opts = ["-T", "layout.ld", "-z", "max-page-size=0x1000"]
            if case == "partial":
                (out/"layout.ld").write_text((out/"layout.ld").read_text().replace("*(.extra)", "*(.extra) . += 3;"))
        if case == "phdrs":
            explicit = (out/"layout.ld").read_text().replace("*(.text) }", "*(.text) } :t")
            explicit = explicit.replace("*(.data.rel.ro) }", "*(.data.rel.ro) } :d :ro")
            explicit = explicit.replace("*(.data) }", "*(.data) } :d")
            (out/"layout.ld").write_text("PHDRS { t PT_LOAD FLAGS(5); d PT_LOAD FLAGS(6); ro PT_GNU_RELRO; }\n" + explicit)
        if case == "pie":
            opts = ["-pie", "-Ttext=0x400000"]
        if case == "relocatable":
            opts = ["-r"]
        if arch.startswith("mips64") and case in ("default", "empty", "tbss", "ctors", "jcr"):
            opts.append("-Ttext=0x401000")
        for policy in (["-z", "norelro", "-z", "relro"], ["-z", "relro", "-z", "norelro"]):
            headers = []
            for tool in (ld, gld):
                run(tool, *lflags, *opts, *policy, "input.o", "-o", "image")
                rows = run(readelf, "-lW", "image").splitlines()
                headers.append([line.split() for line in rows if "GNU_RELRO" in line or (case == "phdrs" and "NULL" in line)])
            if arch.startswith("mips64") and case in ("default", "ctors", "jcr"):
                # GNU's installed MIPS emulation starts at a 32-bit base;
                # the LOAD including the ABI sections can differ by a file page.
                for group in headers:
                    for h in group:
                        h[1] = hex(int(h[1], 16) % 4096)
            if case == "pie":
                # Different dynamic sections give different VMAs and file sizes.
                headers = [[(h[-2], h[-1], int(h[2], 16) + int(h[5], 16) & 65535)
                            for h in group] for group in headers]
            if headers[0] != headers[1]:
                raise AssertionError((arch, case, policy, headers))
            expected = policy[-1] == "relro" and case not in ("empty", "tbss", "relocatable")
            present = bool(headers[0]) if case == "pie" else any(h[0] == "GNU_RELRO" for h in headers[0])
            if present != expected:
                raise AssertionError((arch, case, policy, headers[0]))
            checked += 1
if not checked:
    sys.exit(77)
print(f"{checked} GNU RELRO comparisons passed")
