# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""An argument on the stack that gets no register stays in its slot: the function reads it there and stores no copy in its own frame.
One that nothing reads is not loaded."""
import re
import shutil
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target, stores, limit = {
    "x86_64": (["x86_64-linux-gnu", "-mabi=sysv_abi"], r"mov\w* %\w+, ?-?\d*\(%r[sb]p\)", 2),
    "aarch64": (["aarch64-linux-gnu"], r"st[pr] .*\[sp", 8),
    "arm": (["armv7-linux-gnueabihf"], r"str\w* .*\[r13", 0),
    "powerpc": (["powerpc-linux-gnu"], r"stw?u? .*\(%r1\)", 19),
}[arch]

for level in ("-O2", "-Os"):
    text = subprocess.check_output([cc, "-target", *target, level, "-fno-eval-calls", "-fcheck-machine-writes",
                                    "-S", source, "-o", "-"], text=True)
    code = re.search(r"^many:\n(.*?)^\.size many\b", text, re.M | re.S)[1].replace("\t", " ")
    found = [line for line in code.splitlines() if re.match(r" " + stores, line)]
    assert len(found) <= limit, (level, len(found), found)
    if arch != "x86_64":
        code = re.search(r"^skipped:\n(.*?)^\.size skipped\b", text, re.M | re.S)[1].replace("\t", " ")
        found = [line for line in code.splitlines() if re.match(r" (ldr|ldp|lwz)", line)]
        assert len(found) <= 1, (level, found)

# A debugger finds the last one in the caller's area, or in the register
# that it moves to, until the return.
dump = shutil.which("llvm-dwarfdump")
if not dump:
    sys.exit(77)
subprocess.run([cc, "-target", *target, "-O2", "-g", "-fno-eval-calls", "-c", source, "-o", "arguments.o"], check=True)
info = subprocess.check_output([dump, "--name", "a35", "arguments.o"], text=True)
places = re.findall(r"\[(0x[\da-f]+), (0x[\da-f]+)\): (DW_OP_\w+)", info)
assert places and places[0][2] == "DW_OP_fbreg", info
assert arch == "aarch64" or all(what in ("DW_OP_fbreg", "DW_OP_breg7") for _, _, what in places), info
assert all(end == begin for (_, end, _), (begin, _, _) in zip(places, places[1:])), info
