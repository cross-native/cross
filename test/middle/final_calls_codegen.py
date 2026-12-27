# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A function without a path to a return has none in its code, and no code follows its calls."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-mprofile=vr4300-o32"],
}
RETURN = {"x86_64": r"^\tretq", "aarch64": r"^\tret\b", "mips": r"^\tjr\t\$ra"}
CALL = {"x86_64": r"^\tcall\t", "aarch64": r"^\tbl ", "mips": r"^\tjal\t"}


def functions(*flags):
    text = subprocess.check_output([cc, "-S", "-fno-eval-calls", "-fno-reorder-blocks-and-partition", *FLAGS[arch], *flags, source, "-o", "-"], text=True)
    found = re.findall(r"^(?:__cross_(?:static_\d+|group)_)?(\w+):\n(.*?)^\.(?:size|end)\b", text, re.M | re.S)
    # Labels and instructions, without the notes of the stack unwinder.
    return {name: re.findall(r"^(?:\t(?!\.)|\.\w+[^\n]*:$)[^\n]*", body, re.M) for name, body in found}


def returns(body):
    return sum(bool(re.match(RETURN[arch], line)) for line in body)


def after_call(body, callee):
    """What follows the call of `callee` in its block, without a MIPS delay slot."""
    at = next(i for i, line in enumerate(body) if re.match(CALL[arch], line) and re.search(callee + r"(@PLT)?$", line))
    rest = body[at + (2 if arch == "mips" else 1):]
    return rest[:next((i for i, line in enumerate(rest) if line[0] == "."), len(rest))]


for level in ("-O1", "-O2", "-Os"):
    code = functions(level)
    for name in ("halt", "fail", "reject", "ping", "pong"):
        assert not returns(code[name]), (level, name, code[name])
    for name, callee in (("fail", "halt"), ("checked", "reject"), ("merged", "reject"), ("rally", "ping")):
        assert not after_call(code[name], callee), (level, name, code[name])
    for name, callee in (("returning", "maybe"), ("calls_replaceable", "replaceable")):
        assert returns(code[name]) and after_call(code[name], callee), (level, name)
kept = functions("-O2", "-fno-ipa-modref")
assert returns(kept["fail"]) and after_call(kept["checked"], "reject"), kept
