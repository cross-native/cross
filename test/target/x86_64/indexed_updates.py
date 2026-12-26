# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Execute indexed integer forms, including under register pressure."""
from pathlib import Path
import re
import subprocess
import sys

cc, cxx, directory = sys.argv[1:]
out = Path(directory)
out.mkdir(exist_ok=True)
source = Path(__file__).with_suffix(".x")
args = [cc, "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-fcheck-machine-writes"]
few = [f"-ffixed-r{n}" for n in ("bx", "bp", 8, 9, 12, 13, 14, 15)]


def body(name):
    return text.split(f"\n{name}:\n", 1)[1].split(f"\n.size {name},", 1)[0]


def update(name, opcode):
    return re.search(rf"\t(?:{opcode})\s+(?:[^,\n]+, )?-?\d*\(%\w+,%", body(name))


for opts in (["-O2"], ["-Os"], ["-O3", *few], ["-Os", *few], ["-O2", "-fno-fold-memory-operands"]):
    cmd = [*args, *opts, source]
    text = subprocess.check_output([*cmd, "-S", "-o", "-"], text=True)
    if len(opts) == 1:
        for name in ("count_word", "read_word"):
            assert re.search(r"212\(%\w+,%\w+,4\)", body(name)), body(name)
            assert "$212" not in body(name)
        for name, op in (("bump", "incl|addl"), ("drop", "decq|subq"), ("add_byte", "addb"),
                         ("sub_word", "subw"), ("clear_bits", "andw"), ("set_bits", "orb"),
                         ("flip_bits", "xorq"), ("invert_word", "notl"), ("negate_word", "negl"),
                         ("left_pair", "shll"), ("down_signed", "sarw"), ("down_unsigned", "shrq"),
                         ("down_byte", "shrb"), ("down_word", "shrw"), ("low_mask", "andq"),
                         ("histogram", "incl|addl")):
            assert update(name, op), (opts, body(name))
        assert body("left_pair").count("shll") == 2 and "movl\t(" not in body("left_pair")
    if opts == ["-O2"]:
        for name, op in (("cmp_value", "cmpl"), ("cmp_zero", "cmpl"), ("cmp_less", "cmpl"),
                         ("cmp_mask", "testw"), ("cmp_byte", "testb")):
            assert re.search(rf"\t{op}\s+.*\(%\w+,%", body(name)), body(name)
        assert re.search(r"cmpl\s+.*20\(%", body("cmp_field")), body("cmp_field")
        split = body("partition")
        assert split.count("cmov") == 2 and not re.search(r"cmpq\s+.*\(", split), split
        assert re.search(r"movq\s+\(%\w+,%\w+,8\),.*?leaq\s+.*?cmpq\s+", split, re.S), split
        for name in ("cmp_alias", "cmp_multiple", "cmp_volatile"):
            assert not re.search(r"(?:cmpl|testl)\s+.*\(%", body(name)), body(name)
    if "-fno-fold-memory-operands" in opts:
        assert not update("bump", "incl|addl")
    for name in ("old_value", "new_value", "different", "overlap", "device", "shared"):
        assert not update(name, "incl|addl"), body(name)
    obj, exe = out / "check.o", out / "check"
    subprocess.run([*cmd, "-g", "-c", "-o", obj], check=True)
    subprocess.run([cxx, "-no-pie", source.with_suffix(".cpp"), obj, "-o", exe], check=True)
    subprocess.run([exe], check=True)
