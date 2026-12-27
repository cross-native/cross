# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A hot indirect call tests for the function that its profile shows most."""
import re
import subprocess
import sys

cc, source, profile, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-mprofile=vr4300-o32"],
}
INDIRECT = {
    "x86_64": r"\t(?:call|jmp)q?\t\*",
    "aarch64": r"\tbl?r\s",
    "mips": r"\t(?:jalr\t|jr\t(?!\$ra|\$31))",
}
USUAL = {"total": "thrice", "spread": "around", "update": "advance"}


def bodies(*flags):
    text = subprocess.check_output([cc, "-S", "-O2", *FLAGS[arch], *flags, source, "-o", "-"], text=True)
    result = {}
    for line in text.splitlines():
        if label := re.match(r"([a-z]\w*):", line):
            name = label[1]
            result[name] = []
        elif result:
            result[name].append(line)
    return result


def tests(body, function):
    """The body names the function without calling it."""
    return any(re.search(rf"\b{function}\b", line) and not re.match(r"\t(?:call|jal|bl)\s", line)
               for line in body)


def indirect(body):
    return sum(bool(re.match(INDIRECT[arch], line)) for line in body)


use = f"-fprofile-sample-use={profile}"
promoted = bodies(use)
for caller, callee in USUAL.items():
    body = promoted[caller]
    assert tests(body, callee) and indirect(body) == 1, (caller, body)
    assert not any(re.match(rf"\t(?:call|jal|bl)\s+{callee}\b", line) for line in body), (caller, body)
assert not tests(promoted["even"], "thrice") and indirect(promoted["even"]) == 1
for flags in ((), (use, "-finline-hot-limit=0"), (use, "-fno-tree-ccp"), (use, "-fno-inline-functions")):
    plain = bodies(*flags)
    for caller, callee in USUAL.items():
        assert not tests(plain[caller], callee) and indirect(plain[caller]) == 1, (flags, caller, plain[caller])
# The inlining report names the usual target of a call that the budget refuses.
report = subprocess.run([cc, "-S", "-O2", *FLAGS[arch], use, "-finline-group-growth=0", "--print-inlining",
                         source, "-o", "-"], text=True, capture_output=True, check=True).stderr
for caller, callee in USUAL.items():
    assert re.search(rf"^inline-call\t{caller}\t{callee}\t.*\tbudget\t", report, re.MULTILINE), report
