# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Isolate called-once inlining and check which definitions survive."""
import re
import subprocess
import sys


def name(symbol):
    return re.sub(r"^__cross_static_[0-9]+_", "", symbol)


cc, source, test_arch = sys.argv[1:]
for target in ("x86_64-unknown-linux-gnu", "aarch64-none-elf",
               "mips-unknown-elf", "mipsel-unknown-elf"):
    if not target.startswith(test_arch):
        continue
    for level in ("-O1", "-O2", "-O3", "-Os", "-Oz"):
        for enabled in (True, False):
            args = [cc, "-target", target, level, "-finline-limit=0", "-fno-eval-calls"]
            if not enabled:
                args.append("-fno-inline-functions-called-once")
            result = subprocess.run([*args, "--print-inlining", "-S", source, "-o", "-"],
                                    text=True, capture_output=True, check=True)
            rows = [line.split("\t") for line in result.stderr.splitlines()]
            once = [(name(r[1]), name(r[2])) for r in rows
                    if r[0] == "inline-call" and r[6] == "called-once"]
            bodies = {name(r[1]) for r in rows if r[0] == "inline-function"}
            expected = [("descend", "adjust")] if enabled else []
            assert once == expected, (args, once)
            assert ("adjust" not in bodies) == enabled, (args, bodies)
            assert {"descend", "step", "self", "back", "shared", "pinned"} <= bodies, (args, bodies)
