# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Every line sequence starts with a row. On MIPS the cold part of `chk`
starts with the jump of a merged tail, which has no source position, so its
sequence starts at line zero."""
from pathlib import Path
import shutil
import subprocess
import sys

cc, directory, test_arch = sys.argv[1:]
work = Path(directory).resolve()
work.mkdir(parents=True, exist_ok=True)
dump = shutil.which("llvm-dwarfdump")
if not dump:
    sys.exit(77)
source = Path(__file__).with_suffix(".x")
profile = Path(__file__).with_suffix(".prof")
for name, target in (("o32", ["-target", "mips-unknown-elf"]), ("n64", ["-mprofile=n64"]),
                     ("x86_64", ["-target", "x86_64-unknown-linux-gnu"])):
    if ("x86_64" if name == "x86_64" else "mips") != test_arch:
        continue
    obj = work / (name + ".o")
    subprocess.run([cc, *target, "-c", "-O2", "-g", "-ffunction-sections", "-fno-eval-calls",
                    f"-fprofile-sample-use={profile}", source, "-o", obj], check=True)
    lines = subprocess.run([dump, "--debug-line", obj], check=True, text=True,
                           stdout=subprocess.PIPE).stdout
    rows = [line.split() for line in lines.splitlines() if line.startswith("0x")]
    # With -ffunction-sections each part starts its own section at zero.
    starts = [row for i, row in enumerate(rows) if i == 0 or "end_sequence" in rows[i - 1]]
    assert len(starts) == 2 and all(int(row[0], 16) == 0 for row in starts), (name, lines)
    if name == "o32":
        assert starts[1][1] == "0", lines
