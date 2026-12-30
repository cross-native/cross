# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Loads that a loop does not change leave it even where it has no register for them: their addresses cost more than a home."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"x86_64": ["x86_64-linux-gnu"], "aarch64": ["aarch64-linux-gnu"], "arm": ["armv7-linux-gnueabihf"],
          "mips": ["mips-elf", "-mprofile=vr4300-o32"], "powerpc": ["powerpc-linux-gnu"]}[arch]
text = subprocess.check_output([cc, "-target", *target, "-O2", "-fno-eval-calls", "-fcheck-machine-writes",
                                "-S", source, "-o", "-"], text=True)
lines = re.search(r"^weave:\n(.*?)^\.(size|end) weave\b", text, re.M | re.S)[1].splitlines()
labels = {line[:-1]: at for at, line in enumerate(lines) if line.endswith(":")}
call = next(at for at, line in enumerate(lines) if re.match(r"\s+(jal|bl|call)\s.*copy", line))
# The innermost loop is the last label before the call that a branch behind it reaches.
start = max(labels[word] for line in lines[call:] for word in re.findall(r"\.L[\w.]+", line) if labels.get(word, call) < call)
tables = [line for line in lines[start:call] if "aggregate" in line]
assert not tables, "\n".join(lines[start:call])
