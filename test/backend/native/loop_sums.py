# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A sum carried across calls keeps one register in its loop."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
TARGET, MOVE, ARGUMENT = {
    "aarch64": ("aarch64-unknown-linux-gnu", r"\tmov (\S+), [wx]\d", r"[wx]0"),
    "arm": ("armv7-none-eabi", r"\tmov (\S+),r\d", "r0"),
    "powerpc": ("powerpc-unknown-linux-gnu", r"\tmr (\S+),%r\d", "%r3"),
}[arch]
text = subprocess.check_output([cc, "-target", TARGET, "-O2", "-S", source, "-o", "-"], text=True)
body = text.split("\ntotal:\n")[1].split("\n.size")[0]
rows = body.splitlines()
labels = {row[:-1]: n for n, row in enumerate(rows) if row.endswith(":")}
loops = [(labels[row.split()[-1].split(",")[-1]], n) for n, row in enumerate(rows)
         if row.startswith("\tb") and labels.get(row.split()[-1].split(",")[-1], n) < n]
assert loops, body
start, end = min(loops)
moves = re.findall(MOVE, "\n".join(rows[start:end + 1]))
assert all(re.fullmatch(ARGUMENT, move) for move in moves), body
