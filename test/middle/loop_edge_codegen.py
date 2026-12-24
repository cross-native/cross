# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import re
import subprocess
import sys


def compile_asm(profile, *flags):
    return subprocess.check_output(
        [sys.argv[1], "-S", "-O2", "-mprofile=" + profile, *flags, sys.argv[2], "-o", "-"],
        text=True,
    )


def body(assembly, name):
    return assembly.split("\n" + name + ":\n", 1)[1].split("\n.end " + name + "\n", 1)[0]


def graph(text):
    labels = {}
    code = []
    for line in text.splitlines():
        if line.endswith(":"):
            labels[line[:-1]] = len(code)
        elif line.startswith("\t") and not line.startswith("\t."):
            op, *args = line.strip().split()
            code.append((op, args[0].split(",") if args else []))
    edges = []
    for index, (op, args) in enumerate(code):
        # Treat a branch and its delay slot as one control transfer.
        if op == "jr":
            targets = []
        elif op == "b":
            targets = [labels[args[-1]]]
        elif op.startswith("b"):
            targets = [labels[args[-1]], index + 2]
        else:
            targets = [index + 1]
        edges.append([i for i in targets if i < len(code)])
    return code, edges


def cycle(edges, start, blocked=()):
    pending = list(edges[start])
    seen = set(blocked)
    while pending:
        at = pending.pop()
        if at == start:
            return True
        if at not in seen:
            seen.add(at)
            pending.extend(edges[at])
    return False


def rejection_skips_null(assembly):
    code, edges = graph(body(assembly, "review_batch"))
    # Track the two pointer arguments and a materialized nonnull predicate.
    tested = {"$a1"}
    default = {"$a2"}
    blocked = set()
    comparisons = []
    for i, (op, args) in enumerate(code):
        if op == "move":
            if args[1] == "$a1":
                tested.add(args[0])
            if args[1] == "$a2":
                default.add(args[0])
        if op == "sltu" and args[1] == "$zero" and args[2] in tested:
            tested.add(args[0])
        if op == "jal" or (op.startswith(("beq", "bne")) and args[0] in tested
                           and (args[1] == "$zero" or len(args) == 2)):
            blocked.add(i)
        if op.startswith(("beq", "bne")) and args[0] in tested and args[1] in default:
            comparisons.append(i)
    assert comparisons and blocked, code
    return any(cycle(edges, i, blocked) for i in comparisons)


def sweeps_untested(assembly):
    """Whether the mask test repeats without a test of the box or a call."""
    code, edges = graph(body(assembly, "sweep"))
    box = {"$a1"}
    for op, args in code:
        if op == "move" and args[1] in box:
            box.add(args[0])
    tests = {i for i, (op, args) in enumerate(code)
             if op == "jal" or (op.startswith(("beq", "bne")) and box & set(args[:-1]))}
    masks = [i for i, (op, _) in enumerate(code) if op == "and"]
    assert masks and tests, code
    return any(cycle(edges, i, tests) for i in masks)


def check_window(assembly, peeled):
    code, edges = graph(body(assembly, "limiter"))
    subs = [i for i, (op, _) in enumerate(code) if op == "sub.s"]
    if peeled:
        assert len(subs) == 6 and not any(cycle(edges, i) for i in subs), code
    else:
        assert any(cycle(edges, i) for i in subs), code


normal = compile_asm("vr4300-o32")
assert rejection_skips_null(normal)
assert not rejection_skips_null(compile_asm("vr4300-o32", "-fno-thread-jumps"))
assert sweeps_untested(normal), body(normal, "sweep")
assert not sweeps_untested(compile_asm("vr4300-o32", "-fno-thread-jumps"))
check_window(normal, True)
check_window(compile_asm("vr4300-o32", "-fno-peel-loops"), False)
check_window(compile_asm("vr4300-o32", "-fpeel-limit=1"), False)
check_window(compile_asm("n64", "-ffp-exception-behavior=strict"), False)
