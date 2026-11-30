# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A pair of REL relocations must keep the named local merge entry."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

assembler, directory = sys.argv[1:]
root = Path(directory)
root.mkdir(parents=True, exist_ok=True)
readelf = shutil.which("llvm-readelf")
if not readelf:
    sys.exit(77)
(root / "names.s").write_text("""\
.text
lui $2,%hi($suffix)
addiu $2,$2,%lo($suffix)
.globl anchor
anchor:
lui $2,%hi($first)
lui $3,%hi($second)
addiu $3,$3,%lo($second)
addiu $2,$2,%lo($first)
.section .pool,"aMS",@progbits,1
.local $word
.type $word,@object
$word: .asciz "abc"
.size $word,4
.set $suffix,$word+1
.set $unused,$word
$first: .asciz "a"
$second: .asciz "b"
.data
.word $suffix
""")
flags = ["-march=vr4300", "-mabi=32"]
for command in ([assembler, "-target", "mips-unknown-elf"], [shutil.which("mips64-elf-as")]):
    if not command[0]:
        continue
    subprocess.run([*command, *flags, "names.s", "-o", "names.o"], cwd=root, check=True)
    symbols = subprocess.check_output([readelf, "-Ws", "names.o"], cwd=root, text=True)
    relocs = subprocess.check_output([readelf, "-Wr", "names.o"], cwd=root, text=True)
    assert re.search(r"0*1\s+4 OBJECT\s+LOCAL\s+DEFAULT\s+\d+ \$suffix", symbols), symbols
    assert "$word" not in symbols and "$unused" not in symbols
    assert symbols.index("anchor") < symbols.index("$suffix") < symbols.index("$second") < symbols.index("$first")
    for kind in ["HI16", "LO16"]:
        assert re.search(rf"R_MIPS_{kind}\s+\w+\s+\$suffix", relocs), relocs
    assert re.search(r"R_MIPS_32\s+\w+\s+\.pool", relocs), relocs
