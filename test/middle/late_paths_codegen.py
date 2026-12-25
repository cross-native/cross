# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A loaded value that one path into a join lacks is loaded on that path only,
the guard of a rotated loop decides the tests after the loop, and a comparison
that branches of several blocks read is made next to each of them."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-mprofile=vr4300-o32"],
}
LOAD = {"x86_64": r"^\tmovl\t\d*\(%\w+\), %", "aarch64": r"^\tldr w", "mips": r"^\tlwl?\t\$(?!ra)\w+,\d+\(\$(?!sp)"}
COMPARE = {"x86_64": r"^\tv?u?comiss\t", "aarch64": r"^\tfcmpe? ", "mips": r"^\tc\.\w+\.s\t"}
ANSWER = {"x86_64": r"^\tset\w+\t", "aarch64": r"^\tcset "}
RETURN = {"x86_64": "\tretq", "aarch64": "\tret"}
BRANCH = {"x86_64": r"^\tj(?!mp)\w+\t(\S+)\n", "aarch64": r"^\tb\.\w+ (\S+)\n"}


def functions(*flags):
    text = subprocess.check_output([cc, "-S", "-fno-eval-calls", *FLAGS[arch], *flags, source, "-o", "-"], text=True)
    return dict(re.findall(r"^(\w+):\n(.*?)^\s*\.(?:size|end)\b", text, re.M | re.S))


def count(pattern, text):
    return len(re.findall(pattern, text, re.M))


for level in ("-O2", "-O3", "-Os"):
    code = functions(level)
    # The word and the count, but no second count, outside the block that refills.
    blocks = re.split(r"^\.L\S+:\n", code["take"], flags=re.M)
    usual = "".join(block for block in blocks if "refill" not in block)
    assert count(LOAD[arch], usual) == 2, (level, code["take"])
    # A call that may not return comes first.
    checked = code["checked"]
    assert re.search(LOAD[arch], checked[checked.rindex("limit"):], re.M), (level, checked)
    # Each branch on the test comes right after it.
    assert count(COMPARE[arch], code["between"]) == 2, (level, code["between"])
    if arch == "mips":
        continue
    assert count(ANSWER[arch], code["ordered"]) == 0, (level, code["ordered"])
    if level == "-Os":
        continue
    # Without a second byte the function returns.
    branch = re.search(BRANCH[arch], code["pack"], re.M)
    ways = code["pack"][branch.end():], code["pack"].split(branch[1] + ":\n", 1)[1]
    assert any(re.sub(r"^(?:\.L\S+:|\s*\.p2align.*)\n", "", way, flags=re.M).startswith(RETURN[arch])
               for way in ways), (level, code["pack"])
