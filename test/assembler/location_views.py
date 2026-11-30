# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check view counts in the line program and in assembly expressions."""
import shutil
import subprocess
import sys
from pathlib import Path

triple, assembler, directory = sys.argv[1:]
root = Path(directory)
root.mkdir(parents=True, exist_ok=True)
objcopy = shutil.which("llvm-objcopy")
if not objcopy:
    sys.exit(77)
source = """\
.file 1 "views.c"
.text
.loc 1 1 0 view -0
.loc 1 2 1 view .Lsecond
.if .Lsecond != 1
.error "wrong immediate view"
.endif
.loc 1 3 1 view -0
.loc 1 4 1 view .Lreset
.byte 7
.p2align 3
.loc 1 5 1 view 0
.loc 1 6 1 view .Laligned
.section .other,"ax"
.loc 1 7 1 view .Lfirst
.text
.loc 1 8 1 view .Lback
.section .views,""
.uleb128 .Lfirst
.uleb128 .Lsecond
.uleb128 .Lreset
.uleb128 .Laligned
.uleb128 .Lback
"""
(root / "rows.s").write_text(source)
subprocess.run([assembler, "-target", triple, "rows.s", "-o", "rows.o"], cwd=root, check=True)
subprocess.run([objcopy, "--dump-section", ".views=counts", "rows.o"], cwd=root, check=True)
assert (root / "counts").read_bytes() == bytes([0, 1, 1, 1, 2])
(root / "bad.s").write_text(source.replace("view .Lreset", "view 0"))
bad = subprocess.run([assembler, "-target", triple, "bad.s", "-o", "bad.o"],
                     cwd=root, stderr=subprocess.PIPE, text=True)
assert bad.returncode and "view is not zero" in bad.stderr, bad.stderr
