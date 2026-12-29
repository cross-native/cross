# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Repeated record calls that fit their transfer cost at the size preset."""

from pathlib import Path
import subprocess
import sys

cc, arch, output = sys.argv[1:]
source = Path(__file__).with_name("inline_context.x")
if arch == "powerpc":
    abi, caller, callee = "sysv_ppc", "test_product", "product"
else:
    abi, caller, callee = "sysv_abi", "test_tags", "matches"


def decisions(*flags):
    result = subprocess.run(
        [cc, "-target", arch + "-unknown-linux-gnu", "-mabi=" + abi,
         "-Os", "-fno-eval-calls", "-fno-inline-functions-called-once", "-ffp-contract=off",
         "-fcheck-machine-writes", "--print-inlining", *flags, "-S", source, "-o", output],
        check=True, text=True, capture_output=True,
    )
    # A size trial can price the same calls more than once.
    return {row[6] for line in result.stderr.splitlines()
            if (row := line.split("\t"))[:3] == ["inline-call", caller, callee]}


assert decisions() == {"taken"}
for flag in ("-finline-limit=10", "-fno-tree-sra"):
    assert decisions(flag) - {"taken"}, flag
