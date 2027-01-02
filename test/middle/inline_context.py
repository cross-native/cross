# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check surviving calls and the policy applied at a called-once destination."""

from pathlib import Path
import re
import subprocess
import sys

cc, target, output = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
profile = "-fprofile-sample-use=" + str(source.with_suffix(".prof"))


def check(label, flags, loop_calls, straight_calls, required_calls, late_reason=None):
    result = subprocess.run(
        [cc, "-target", target, *flags, "-fno-eval-calls", "--print-inlining",
         "-S", source, "-o", output],
        check=True, capture_output=True, text=True,
    )
    assembly = Path(output).read_text()
    for caller, expected in (
        ("loop_entry", loop_calls),
        ("straight_entry", straight_calls),
        ("required_entry", required_calls),
        ("recur_entry", {"recur_entry", "boundary"}),
    ):
        body = re.search(rf"^{caller}:\n(.*?)^\s*\.size\s+{caller},", assembly, re.M | re.S)
        assert body, (label, caller)
        names = set(re.findall(
            r"^\s*(?:callq?|jmp|bl|b|jal|j)\s+(\w+)",
            body[1], re.M,
        ))
        assert names == expected, (label, caller, names, expected, body[1])
    if late_reason:
        calls = [line.split("\t") for line in result.stderr.splitlines()
                 if line.startswith("inline-call\t")]
        assert any(row[1:3] == ["loop_entry", "bridge"] and row[6] == "called-once"
                   for row in calls), (label, result.stderr)
        assert any(row[1:3] == ["loop_entry", "mix"] and row[6] == late_reason
                   for row in calls), (label, result.stderr)


# Limits per call without a budget, which leave work to called-once inlining.
RULES = ["-O2", "-fno-inline-unit-growth", "-finline-growth-outside-loops=8", "-finline-limit=36"]
leaf = {"boundary"}
both = {"mix", "boundary"}
check("O1", ["-O1"], leaf, leaf, set())
check("O2", RULES, leaf, both, {"mix"}, "taken")
check("O3", ["-O3"], leaf, leaf, set())
check("Os", ["-Os"], both, both, {"mix"}, "limit")
check("Oz", ["-Oz"], both, both, {"mix"}, "limit")
check("limit", [*RULES, "-finline-limit=0"], both, both, {"mix"}, "limit")
check("growth", [*RULES, "-finline-growth-outside-loops=32"], leaf, leaf, set())
check("no called-once", [*RULES, "-fno-inline-functions-called-once"], {"bridge"}, both, {"mix"})
check("no ordinary", [*RULES, "-fno-inline-functions"], both, both, {"mix"})
check("no inline", [*RULES, "-fno-inline"], {"bridge"}, {"straight_bridge"}, {"mix"})
check("zero allowance", [*RULES, "-finline-group-allowance=0"], both, both, {"mix"}, "budget")
check("positive allowance", [*RULES, "-finline-group-allowance=4096"], leaf, both, {"mix"}, "taken")
check("profile", [*RULES, "-finline-hot-limit=0", "-fno-reorder-blocks-and-partition", profile], both, both, {"mix"}, "cold")


# Only reachable arms of a required expansion spend the ranked budget.
def choices(*flags):
    result = subprocess.run(
        [cc, "-target", target, "-O2", "-fno-eval-calls", "--print-inlining",
         *flags, "-S", source, "-o", output],
        check=True, capture_output=True, text=True,
    )
    return {row[2] for line in result.stderr.splitlines()
            if (row := line.split("\t"))[:2] == ["inline-call", "chosen"] and row[6] == "taken"}


assert choices() == {"triple"}
assert choices("-fno-tree-ccp") == {"increment"}
assert choices("-Os") == {"triple"}
assert choices("-Os", "-fno-tree-ccp") == {"increment"}
assert choices("-Os", "-fno-tree-copy-prop") == {"increment"}


def additions(level, *flags):
    result = subprocess.run(
        [cc, "-target", target, level, *flags, "-fno-eval-calls", "--print-inlining",
         "-S", source, "-o", output], check=True, capture_output=True, text=True,
    )
    return len({row[3] for line in result.stderr.splitlines()
                if (row := line.split("\t"))[:3] == ["inline-call", "accumulate", "add_components"]
                and row[6] == "taken"})


for level in ("-Os", "-Oz"):
    assert (additions(level) == 12) == (not target.startswith("x86_64"))
    assert additions(level, "-mrisc-cisc-balance=100") < 12
    risc = "-mrisc-cisc-balance=0"
    assert additions(level, risc) == 12
    # Without the allowance of records the helper still is a leaf that costs
    # no more than its call.
    assert additions(level, risc, "-fno-tree-slp-vectorize") == 12
    assert additions(level, risc, "-fno-tree-sra") < 12
    assert additions(level, risc, "-finline-limit=0") == 0


def check_state(flags, call, memory):
    subprocess.run([cc, "-target", target, "-O2", "-fno-eval-calls", *flags,
                    "-S", source, "-o", output], check=True)
    body = re.search(r"^roll:\n(.*?)^\s*\.size\s+roll,", Path(output).read_text(), re.M | re.S)
    assert body, flags
    update = re.search(r"^\s*(?:callq?|bl|jal)\s+advance\b", body[1], re.M)
    stack = re.search(r"\(%rsp\)|\[sp[,\]]|\(\$sp\)", body[1])
    assert bool(update) == call and bool(stack) == memory, (flags, body[1])


check_state([], False, False)
check_state(["-fno-inline"], True, True)
check_state(["-finline-limit=0"], True, True)
check_state(["-fno-tree-sra"], False, False)
check_state(["-fno-tree-fre"], False, False)
check_state(["-fno-tree-sra", "-fno-tree-fre"], False, True)
