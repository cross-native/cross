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
    # Exclude the 32-bit discriminator. Both arms compare before the join.
    wide_compare = r"^\s*cmpq?\s"
    expect("join_equal", wide_compare, 2 if enabled else 3)
    for name in ("join_different", "join_overwrite", "join_call"):
        expect(name, wide_compare, 3)
    # One of them is with zero.
    expect("loop_header", r"^\s*(?:cmpq?|testq)\s", 3)
    # AArch64 rotates the loop, so both the guard and latch feed its exit.
    loop_count = 2 if target.startswith("x86_64") else 3
    expect("loop_exit", wide_compare, loop_count - int(enabled))
    if target.startswith("x86_64"):
        # An iteration takes one jump, the copies before it.
        for name in ("edge_copies", "sign_copies"):
            expect(name, r"\bjmp\s", 1)
            expect(name, r"edge\.stub", 0)
    if enabled and target.startswith("x86_64"):
        expect("join_zero", r"\btestq\s", 2)
        # The branch on the tag, but none at the join.
        expect("join_result", r"\btestl\s", 1)
        expect("join_result", r"\bcmovsl\s", 1)
        expect("increment", r"\bleaq\s+19\(", 1)
        expect("retreat", r"\bleal\s+-13\(", 1)
        expect("zero", r"\b(?:testq|cmpq)\s", 1)
        expect("wrapped", r"\b(?:testl|cmpl)\s", 0)
        # The logic on two conditions answers the branch on them.
        expect("both", r"\btest", 0)
        expect("edge_copies", r"\btest", 0)
        expect("sign_copies", r"\b(?:test|cmp)", 0)
        expect("high_bits", r"\btest", 0)
        expect("by_count", r"\btest", 1)
        expect("low_half", r"\btestw\s+%", 1)


targets = {"x86_64": "x86_64-unknown-linux-gnu", "aarch64": "aarch64-none-elf"}
for combine in (False, True):
    check(targets[sys.argv[3]], combine)
