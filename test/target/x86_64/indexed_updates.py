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
        assert re.search(r"movl\s+220\(%", body("poll")), body("poll")
        for name in ("read_at", "publish"):
            assert re.search(r"movl\s+.*212\(%\w+,%\w+,4\)", body(name)), body(name)
            assert "%r11" not in body(name)
        for name, count in (("ordered", 3), ("twice", 2), ("observed", 1), ("small", 2),
                            ("half", 2), ("big", 2), ("floating", 2)):
            assert len(re.findall(r"\tmov\w+\s+.*\(%", body(name))) == count, body(name)
        assert "xchgl" in body("seq"), body("seq")
        assert "lock addl" in body("fetch_unused"), body("fetch_unused")
        assert "lock xaddl" in body("fetch_used")
        for op in ("sub", "and", "or", "xor"):
            assert f"lock {op}l" in body("other_updates"), body("other_updates")
        for name in ("count_word", "read_word"):
            assert re.search(r"212\(%\w+,%\w+,4\)", body(name)), body(name)
            assert "$212" not in body(name)
        for name, op in (("bump", "incl|addl"), ("drop", "decq|subq"), ("add_byte", "addb"),
                         ("sub_word", "subw"), ("clear_bits", "andw"), ("set_bits", "orb"),
                         ("flip_bits", "xorq"), ("add_each", "addl"), ("set_kept", "orq"),
                         ("flip_kept", "xorw"), ("invert_word", "notl"), ("negate_word", "negl"),
                         ("left_pair", "shll"), ("down_signed", "sarw"), ("down_unsigned", "shrq"),
                         ("down_byte", "shrb"), ("down_word", "shrw"), ("low_mask", "andq"),
                         ("histogram", "incl|addl")):
            assert update(name, op), (opts, body(name))
        assert body("left_pair").count("shll") == 2 and "movl\t(" not in body("left_pair")
    if opts == ["-O2"]:
        for name in ("scaled_pair", "scaled_sum", "scaled_long"):
            assert re.search(r"\tlea[lq]\s+\(%\w+,%\w+,[48]\), %", body(name)) and "add" not in body(name), body(name)
        # The product has a reader of its own.
        assert not re.search(r"\tleal\s+\(%\w+,%\w+,8\)", body("scaled_twice")), body("scaled_twice")
        assert "shll" not in body("shifted_low"), body("shifted_low")
        assert "andl" in body("flag_pair") and "movzwl" not in body("flag_pair"), body("flag_pair")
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
