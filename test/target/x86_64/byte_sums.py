# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""byte_sums.py CC SOURCE: a byte or word of which only the low part of a sum is kept is an operand in memory, and the truncated result stays in its register."""
import re
import subprocess
import sys

cc, source = sys.argv[1:]


def bodies(*options):
    text = subprocess.check_output([cc, "-S", "-target", "x86_64-unknown-linux-gnu", "-mabi=sysv_abi", "-fcheck-machine-writes",
                                    *options, source, "-o", "-"], text=True)
    return dict(re.findall(r"(?ms)^(\w+):$(.*?)^\.size", text))


folded = {"add": "addb", "added": "addb", "subtract": "subb", "mask": "andb", "join": "orb", "flip": "xorb", "word": "addw", "half": "subw"}
for level in ("-O2", "-Os"):
    code = bodies(level)
    for name, opcode in folded.items():
        assert re.search(rf"\t{opcode}\s+\(%rdi\), %", code[name]), f"{level} {name}\n{code[name]}"
        assert not re.search(r"\tmov[sz]\w+\s+.*\(%rdi\)", code[name]), f"{level} {name}\n{code[name]}"
    # Another reader or a wider value needs the register.
    for name in ("reversed", "low", "twice", "device"):
        assert re.search(r"\tmovz\w+\s+.*\(%rdi\)", code[name]), f"{level} {name}\n{code[name]}"
        assert not re.search(r"\t(add|sub)[bw]\s", code[name]), f"{level} {name}\n{code[name]}"
code = bodies("-O2")
for name, count in (("unfilter", 4), ("squares", 1)):
    sums = re.findall(r"(\t\w+[^\n]*)\n\t(?:addb|xorb)\s+[^\n]*\(%", code[name])
    assert len(sums) == count, code[name]
    for before in sums:
        assert not re.match(r"\tmov[lb]\s+%\w+, %", before), code[name]
code = bodies("-O2", "-fno-fold-memory-operands")
for name in folded:
    assert re.search(r"\tmov[sz]\w+\s+.*\(%rdi\)", code[name]), code[name]
