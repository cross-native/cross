# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the scratch registers reserved for a record transfer after allocation."""
from pathlib import Path
import re
import shutil
import subprocess
import sys

cc, arch, directory = sys.argv[1:]
dump = shutil.which('llvm-dwarfdump')
if not dump:
    sys.exit(77)

source = Path(__file__).with_suffix(".x")
work = Path(directory)
work.mkdir(parents=True, exist_ok=True)
obj = work / "copy.o"
target = {"arm": "armv7-linux-gnueabihf", "powerpc": "powerpc-linux-gnu"}[arch]
subprocess.run([cc, "-target", target, "-g", "-O1", "-c", source, "-o", obj], check=True)
subprocess.run([dump, "--verify", obj], check=True)
info = subprocess.check_output([dump, "--debug-info", "--debug-line", obj], text=True)
decl = re.search(r'DW_AT_name\s+\("a"\)(.*?)(?=\n0x)', info, re.S)
assert decl, info
locations = re.findall(r"\[(0x\w+), (0x\w+)\): (.*)", decl[1])


def held(statement):
    row = source.read_text().split(statement)[0].count("\n") + 1
    pc = int(re.search(rf"(?m)^(0x\w+)\s+{row}\s", info)[1], 16)
    return [expr for start, end, expr in locations if int(start, 16) <= pc < int(end, 16)]


# The record transfer uses the register of a dead argument as scratch.
# The caller's entry value can still be valid after the transfer.
assert any(expr.startswith("DW_OP_reg") for expr in held("*outp =")), decl[1]
assert not any(expr.startswith("DW_OP_reg") for expr in held("marker = 99")), decl[1]

if arch == "powerpc":
    # The return register still describes the last use of dead_value
    # at the move that sets up the tied input. The insert itself sees
    # the input, so the old location must end at that boundary.
    objdump = shutil.which("llvm-objdump")
    if not objdump:
        sys.exit(77)
    code = subprocess.check_output([objdump, "-d", "--no-show-raw-insn", obj], text=True)
    body = code.split("<put>:")[1].split("\n\n")[0]
    pair = re.search(r"(?m)^\s*([0-9a-f]+):\s+mr\s+(\d+),.*\n\s*[0-9a-f]+:\s+rlwimi\s+\2,", body)
    assert pair, body
    pc = int(pair[1], 16)
    value = re.search(r'DW_AT_name\s+\("dead_value"\)(.*?)(?=\n0x)', info, re.S)
    assert value, info
    ranges = re.findall(r"\[(0x\w+), (0x\w+)\): DW_OP_reg" + pair[2] + r"\b", value[1])
    assert any(int(lo, 16) <= pc and int(hi, 16) == pc + 4 for lo, hi in ranges), value[1]

    # An FPR contains a double even for a single-precision variable.
    # Read the full register, test for negative zero and narrow.
    real = source.with_name("debug_info_real.x")
    subprocess.run([cc, "-target", target, "-g", "-Og", "-c", real, "-o", obj], check=True)
    subprocess.run([dump, "--verify", obj], check=True)
    info = subprocess.check_output([dump, "--debug-info", obj], text=True)
    narrow = re.search(r'DW_AT_name\s+\("signed_zero"\)(.*?)(?=\n0x)', info, re.S)
    wide = re.search(r'DW_AT_name\s+\("input"\)(.*?)(?=\n0x)', info, re.S)
    assert narrow and "DW_OP_regval_type" in narrow[1] and "DW_OP_bra" in narrow[1]
    assert wide and "DW_OP_regx" in wide[1]
