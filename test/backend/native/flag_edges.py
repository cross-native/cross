# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check compare availability at the actual machine branches and selects."""
import re
import subprocess
import sys


def check(target, enabled):
    option = "-fmachine-combine" if enabled else "-fno-machine-combine"
    assembly = subprocess.check_output(
        [sys.argv[1], "-S", "-target", target, "-O2", "-fno-eval-calls",
         option, sys.argv[2], "-o", "-"], text=True)

    def body(name):
        return assembly.split(f"\n{name}:\n")[1].split(".size")[0]

    def expect(name, pattern, count):
        text = body(name)
        if len(re.findall(pattern, text, re.MULTILINE)) != count:
            raise AssertionError(f"{target} {option} {name} expected {count} {pattern}\n{text}")

    compare = r"^\s*cmp[lq]?\s"
    for name in ("order", "reverse", "offset", "increment", "retreat", "combine_values"):
        expect(name, compare, 1 if enabled else 2)
    expect("across_call", compare, 2)
    expect("merge", compare, 3)
    expect("intervening", compare, 3)
    if enabled and target.startswith("x86_64"):
        expect("increment", r"\bleaq\s+19\(", 1)
        expect("retreat", r"\bleal\s+-13\(", 1)
        expect("zero", r"\b(?:testq|cmpq)\s", 1)
        expect("wrapped", r"\b(?:testl|cmpl)\s", 0)


for cpu in ("x86_64-unknown-linux-gnu", "aarch64-none-elf"):
    for combine in (False, True):
        check(cpu, combine)
