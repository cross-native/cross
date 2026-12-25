# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Accesses to neighbors of a signed index share its one sign extension; x86-64 also runs them with -fwrapv."""
import re
import subprocess
import sys
import tempfile

cc, source, arch, host_cxx, runner = sys.argv[1:]
FLAGS = {"x86_64": ["-target", "x86_64-unknown-linux-gnu"], "aarch64": ["-target", "aarch64-linux-gnu"]}[arch]
EXTENSION = {"x86_64": r"\tmovslq\t", "aarch64": r"\bsxtw\b"}[arch]


def functions(*flags):
    text = subprocess.check_output([cc, "-S", *FLAGS, "-fno-eval-calls", *flags, source, "-o", "-"], text=True)
    return dict(re.findall(r"^(\w+):\n(.*?)^\.size", text, re.M | re.S))


for level in "-O1", "-O2", "-Os":
    bodies = functions(level)
    wrapping = functions(level, "-fwrapv")
    for name in "neighbors", "store_pair", "addresses":
        # AArch64 can extend the index in one access and once in the shared base.
        count, separate = (len(re.findall(EXTENSION, found[name])) for found in (bodies, wrapping))
        assert count <= (1 if arch == "x86_64" else 2) and separate >= 2, (level, name, bodies[name], wrapping[name])

if arch == "x86_64":
    accesses = re.findall(r"\t(?:mov|add)l\t(-?\d*)\(%\w+,%\w+,4\)", functions("-O2")["neighbors"])
    assert sorted(accesses) == ["", "-4", "4", "8"], accesses
    small = functions("-Os")["addresses"]
    assert len(re.findall(r"\tleaq\t\d*\(%\w+,%\w+,4\)", small)) == 3 and not re.search(r"\tadd|\tleaq\t\d*\(%\w+\)", small), small
    with tempfile.TemporaryDirectory() as directory:
        obj, program = f"{directory}/wrap.o", f"{directory}/wrap"
        for level in "-O0", "-O2", "-Os":
            subprocess.check_call([cc, *FLAGS, level, "-fwrapv", "-fno-eval-calls", "-c", source, "-o", obj])
            subprocess.check_call([host_cxx, "-no-pie", "-DCROSS_ENTRY=wrap_entry", runner, obj, "-o", program])
            subprocess.check_call([program])
