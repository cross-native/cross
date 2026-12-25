# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Constants reach the callee's assigned parameters and the calls of a function
whose callers agree; calls on rare paths do not grow their caller."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-mprofile=vr4300-o32"],
}


def decisions(*flags):
    result = subprocess.run([cc, *FLAGS[arch], "-fno-eval-calls", "--print-inlining", *flags,
                             "-S", source, "-o", "-"], text=True, capture_output=True, check=True)
    rows = [re.sub(r"__cross_(?:static_\d+|group)_", "", line).split("\t")
            for line in result.stderr.splitlines() if line.startswith("inline-call\t")]
    return {(row[1], row[2]): row[6] for row in rows}


for level in ("-O2", "-O3"):
    calls = decisions(level, "-finline-limit=36", "-finline-growth-outside-loops=8")
    assert calls["constant", "place"] == "taken", (level, calls)
    assert calls["agreed", "place"] == "taken", (level, calls)
    assert calls["usual", "note"] == "taken", (level, calls)
    assert calls["unlikely", "note"] == "cold", (level, calls)
    assert calls["fatal", "note"] == "cold", (level, calls)
    assert calls["variable", "place"] in ("limit", "outside-loop", "called-once"), (level, calls)
# Without constant propagation the body does not know what its callers agree on.
calls = decisions("-O2", "-fno-tree-ccp", "-finline-limit=36", "-finline-growth-outside-loops=8")
assert calls["agreed", "place"] in ("limit", "outside-loop"), calls
