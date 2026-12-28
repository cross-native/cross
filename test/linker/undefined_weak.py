# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Absolute references to weak symbols in executables and shared objects."""

from pathlib import Path
import re
import shutil
import subprocess
import sys

arch, assembler, linker, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(parents=True, exist_ok=True)
readelf = shutil.which("readelf") or shutil.which("llvm-readelf")
if not readelf:
    sys.exit(77)
target, relocation = {
    "x86_64": ("x86_64-unknown-linux-gnu", "R_X86_64_64"),
    "aarch64": ("aarch64-none-elf", "R_AARCH64_ABS64"),
    "mips": ("mips-unknown-elf", "R_MIPS_32"),
}[arch]


def run(*args, reject=None):
    p = subprocess.run(args, cwd=out, capture_output=True, text=True, timeout=30)
    if reject:
        assert p.returncode != 0 and reject in p.stderr, (args, p.stderr)
    else:
        assert p.returncode == 0, (args, p.stderr)
    return p.stdout


def assemble(name, source):
    (out / (name + ".s")).write_text(source)
    run(assembler, "-target", target, name + ".s", "-o", name + ".o")


def check(kind, field, expected):
    assemble("use", f"""
.text
.globl _start
_start: .long 0
.data
.weak optional
{field} optional
{field} optional+7
""")
    records = run(readelf, "-Wr", "use.o")
    assert records.count(kind + " ") == 2, records
    inputs = ["use.o"]
    if arch != "mips":
        # Retain a DSO even when it supplies no definition.
        inputs.append("other.so")
    run(linker, *inputs, "-o", "exe")
    records = run(readelf, "-Wr", "exe")
    assert "R_" not in records, records
    data = run(readelf, "-x", ".data", "exe")
    assert expected in data, data

    for mode in ("-pie", "-shared"):
        reject = None
        if arch == "mips":
            run(linker, mode, *inputs, "-o", "pic")
            # REL holds the addend in the section. Only the DSO leaves
            # the weak reference for the loader to resolve.
            assert expected in run(readelf, "-x", ".data", "pic")
            records = run(readelf, "-Wr", "--dyn-syms", "pic")
            if mode == "-pie":
                assert "R_MIPS_" not in records, records
            else:
                assert records.count("R_MIPS_REL32 ") == 2, records
                assert re.search(r"WEAK\s+DEFAULT\s+UND optional", records), records
            continue
        elif kind == "R_X86_64_32":
            reject = "cannot bind dynamically"
        run(linker, mode, *inputs, "-o", "pic", reject=reject)
        if not reject:
            records = run(readelf, "-Wr", "--dyn-syms", "pic")
            assert records.count(kind + " ") == 2, records
            assert re.search(r"WEAK\s+DEFAULT\s+UND optional", records), records
            assert "optional + 7" in records, records


if arch == "mips":
    check(relocation, ".long", "00000000 00000007")
else:
    assemble("other", ".data\n.globl other\nother: .long 1\n")
    run(linker, "-shared", "other.o", "-o", "other.so")
    if arch == "x86_64":
        check("R_X86_64_32", ".long", "00000000 07000000")
    check(relocation, ".quad", "00000000 00000000 07000000 00000000")

    # A weak reference satisfied by a shared library still uses the loader.
    assemble("provider", ".data\n.globl optional\noptional: .long 1\n")
    run(linker, "-shared", "provider.o", "-o", "provider.so")
    run(linker, "use.o", "provider.so", "-o", "import")
    records = run(readelf, "-Wr", "import")
    assert records.count(relocation + " ") == 2 and "optional + 7" in records, records

    # GOT and PLT references still permit runtime binding.
    code = ("movq hook@GOTPCREL(%rip), %rax\ncall callback" if arch == "x86_64" else
            "adrp x0, :got:hook\nldr x0, [x0, :got_lo12:hook]\nbl callback")
    assemble("indirect", ".text\n.globl _start\n.weak hook\n.weak callback\n_start:\n" + code + "\n")
    run(linker, "indirect.o", "other.so", "-o", "indirect")
    records = run(readelf, "-Wr", "indirect")
    assert re.search(r"GLOB_DAT .* hook ", records) and re.search(r"JUMP_SLOT .* callback ", records), records
