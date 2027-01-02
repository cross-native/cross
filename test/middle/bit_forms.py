# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Updates of several fields of a word are one, and a field goes in with one insertion."""
import os
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
TARGET = {"x86_64": ("x86_64-unknown-linux-gnu",), "aarch64": ("aarch64-unknown-linux-gnu",), "arm": ("armv7-none-eabi",),
          "mips": ("mips-unknown-linux-gnu", "-march=mips32r2"), "powerpc": ("powerpc-unknown-linux-gnu",)}[arch]
LOGIC = {"x86_64": r"\t(?:and|or|xor|not|shr|shl)[lqwb]?\t", "aarch64": r"\t(?:and|orr|eor|bic|orn|bfi|bfxil|ubfx|lsr|lsl) ",
         "arm": r"\t(?:and|orr|eor|bic|bfi|ubfx|lsr|lsl) ", "mips": r"\t(?:andi?|ori?|xori?|nor|ins|ext|srl|sll)\t",
         "powerpc": r"\t(?:andi?\.?|andis\.|oris?|xoris?|or|xor|and|andc|rlwinm|rlwimi|nor|eqv) "}[arch]
INSERT = {"aarch64": r"\t(?:bfi|bfxil) ", "arm": r"\tbfi ", "mips": r"\tins\t", "powerpc": r"\trlwimi "}


def bodies(*flags):
    # Poison freed storage on glibc. Emitting a bit move can grow the
    # value array while the destination type is still needed.
    text = subprocess.check_output([cc, "-target", *TARGET, "-S", "-O2", *flags, source, "-o", "-"],
                                   text=True, env=dict(os.environ, MALLOC_PERTURB_="153"))
    text = re.sub(r"^\t\.word\s\S+\s*# ", "\t", text, flags=re.M)
    return dict(re.findall(r"^(\w+):\n(.*?)^(?:\.end|\.size)", text, re.M | re.S))


def count(pattern, body):
    return len(re.findall(pattern, body))


code, plain = bodies(), bodies("-fno-tree-ccp")
for name, most in (("set_fields", 2), ("change_fields", 2), ("cleared_twice", 2), ("complemented", 1)):
    assert count(LOGIC, code[name]) <= most, (name, code[name])
    assert count(LOGIC, plain[name]) > count(LOGIC, code[name]), (name, plain[name])
assert count(LOGIC, code["moved"]) <= 4, code["moved"]
if arch in ("x86_64", "aarch64"):
    assert count(LOGIC, code["low_word"]) == 1, code["low_word"]
    assert count(LOGIC, code["change_wide"]) <= 3, code["change_wide"]
if arch in INSERT:
    for name in ("in_place", "to_low", "downward", "upward", "top", "half", "from_wide"):
        assert count(INSERT[arch], code[name]) == 1, (name, code[name])
        assert count(LOGIC, code[name]) <= (1 if arch == "powerpc" else 2), (name, code[name])
    assert count(INSERT[arch], code["copied"]) == 3, code["copied"]
if arch == "aarch64":
    assert re.search(r"\tbfxil w0, w1, #9, #4\n", code["to_low"]), code["to_low"]
    # The base and the result share a register.
    assert not re.search(r"\tmov ", code["copied"]), code["copied"]
if arch == "powerpc":
    separate = bodies("-fno-machine-combine")
    for name, op in (("and_not", "andc"), ("not_or", "orc"), ("invert_or", "nor"),
                     ("invert_and", "nand"), ("invert_xor", "eqv"), ("test_mask", "andc.")):
        assert f"\t{op} " in code[name] and "\tnot " not in code[name], code[name]
        assert f"\t{op} " not in separate[name], separate[name]
    assert "\tcmpwi " not in code["test_mask"], code["test_mask"]
    assert "\tandc " not in code["shared_not"], code["shared_not"]
    assert "\tnor " not in code["shared_or"], code["shared_or"]
