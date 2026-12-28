# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import argparse
from pathlib import Path
import re
import subprocess


TARGETS = {
    "mips": (["-mprofile=vr4300-o32"], r"b\w*", r"[ls][bhwd](?:c1)?"),
    "aarch64": (["-target", "aarch64-none-elf"], r"(?:b(?:\.\w+)?|[ct]b(?:n?z))", r"(?:ldr|str)\w*"),
    "x86_64": (["-target", "x86_64-unknown-linux-gnu"], r"j\w+", r"(?:mov|add|sub|xor)\w*"),
}
ATOMIC = {"mips": r"\bsync\b", "aarch64": r"\bstlr\b", "x86_64": r"\bxchg\w*\b"}
CASES = {
    "top_tested": ("top_cell", True),
    "conditional": ("conditional_cell", True),
    "exit_pair": ("exit_cell", True),
    "pair": ("pair_cell", True),
    "calls_write": ("write_cell", False),
    "calls_read": ("read_cell", False),
    "calls_clear": ("clear_cell", True),
    "effectful": ("volatile_cell", False),
    "recurrence": ("recurrence_cell", True),
    "mixed_recurrence": ("mixed_cell", False),
    "typed_load": ("type_cell", True),
    "rotated": ("rotated_cell", True),
}
# The operand at an offset from a pointer; without one, any memory operand.
OPERAND = {
    "mips": r"\b{}\(\$(?!sp)",
    "aarch64": r"\[x\d+, #{}\]",
    "x86_64": r"\b{}\(%(?!rsp)",
}
MEMORY = {"mips": r"\d\(\$", "aarch64": r"\[x", "x86_64": r"(?m)^\s*(?!lea)\w+\s[^\n]*\(%"}
POINTERS = {
    "pointer_sum": (None, True),
    "pointer_parts": (52, True),
    "pointer_both": (None, True),
    "pointer_last": (56, True),
    "pointer_index": (None, True),
    "pointer_some": (52, False),
    "pointer_rare": (52, False),
    "pointer_alias": (52, False),
    "pointer_call": (52, False),
    "pointer_moves": (52, False),
}
RELOAD = {
    "mips": r"(?m)^\s*lw\s+.*\bexit_cell\b",
    "aarch64": r"(?m)^\s*ldr\s+.*\bexit_cell\b",
    "x86_64": r"(?m)^\s*mov\w*\s+exit_cell\(",
}
EXIT_TEST = {"mips": r"b(?:eq|ne)\w*", "aarch64": r"(?:b\.\w+|[ct]b(?:n?z))",
             "x86_64": r"j(?!mp)\w+"}


def loop_lines(body, branch, delay_slot, skip_calls=False):
    labels, lines, edges = {}, [], []
    for line in body.splitlines():
        if line.startswith(".L") and line.endswith(":"):
            labels[line[:-1]] = len(lines)
        elif re.match(r"\s+[a-z]", line):
            lines.append(line)
            edges.append([])

    def reach(start, graph):
        seen, pending = {start}, [start]
        while pending:
            for next_node in graph[pending.pop()]:
                if next_node not in seen:
                    seen.add(next_node)
                    pending.append(next_node)
        return seen

    backedges = []
    i = 0
    while i < len(lines):
        line = lines[i]
        opcode = line.split()[0]
        jump = re.match(rf"\s*{branch}\s+.*?(\.L[\w.]+)\s*$", line)
        returns = opcode in {"jr", "ret", "retq"}
        if skip_calls and opcode in {"bl", "call", "callq", "jal", "jalr", "bal"}:
            returns = True
        unconditional = opcode in {"b", "j", "jmp", "jmpq"} or returns
        if delay_slot and (jump or returns):
            edges[i].append(i + 1)
            i += 1
        if jump and jump[1] in labels and labels[jump[1]] < len(lines):
            target = labels[jump[1]]
            edges[i].append(target)
            if target <= i:
                backedges.append((i, target))
        if not unconditional and i + 1 < len(lines):
            edges[i].append(i + 1)
        i += 1
    reverse = [[] for _ in lines]
    for i, successors in enumerate(edges):
        for successor in successors:
            reverse[successor].append(i)
    members = set()
    for source, target in backedges:
        members.update(reach(target, edges) & reach(source, reverse))
    if not members:
        raise AssertionError(f"no backedge in\n{body}")
    return (lines[i] for i in sorted(members))


def check_pointers(args):
    flags, branch, _ = TARGETS[args.target]
    for option in "-fmove-loop-invariants", "-fno-move-loop-invariants":
        output = args.output / f"pointers{option}.s"
        subprocess.run([args.cc, "-S", "-O2", "-fno-eval-calls", *flags, option, args.source, "-o", output],
                       check=True)
        asm = output.read_text()
        for name, (offset, moved) in POINTERS.items():
            moved &= option == "-fmove-loop-invariants"
            access = OPERAND[args.target].format(offset) if offset else MEMORY[args.target]
            body = re.search(rf"\n{name}:\n(.*?)\n\.size\s+{name},", asm, re.S)[1]
            loop = "\n".join(loop_lines(body, branch, args.target == "mips"))
            if not re.search(access, body) or bool(re.search(access, loop)) == moved:
                expected = "outside" if moved else "inside"
                raise AssertionError(f"{args.target} {option}: expected the location {expected} "
                                     f"the loop of {name}\n{body}")


def check(args):
    flags, branch, memory = TARGETS[args.target]
    for mode, overrides in {
        "on": ["-fmove-loop-invariants", "-fstrict-aliasing"],
        "off": ["-fno-move-loop-invariants", "-fstrict-aliasing"],
        "neither": ["-fno-move-loop-invariants", "-fno-tree-sra", "-fstrict-aliasing"],
        "no-modref": ["-fno-ipa-modref", "-fstrict-aliasing"],
        "no-strict-aliasing": ["-fno-strict-aliasing"],
        "size": ["-Os", "-fstrict-aliasing"],
        "size-off": ["-Os", "-fno-move-loop-invariants", "-fstrict-aliasing"],
    }.items():
        output = args.output / f"{mode}.s"
        # Keep the load/store groups and exit reload for the late pass.
        subprocess.run(
            [args.cc, "-S", "-O2", "-fno-tree-loop-rotate", "-fno-eval-calls",
             "-fno-tree-pre", "-fno-tree-fre",
             *flags, *overrides, args.source, "-o", output],
            check=True,
        )
        asm = output.read_text()
        # Even with loop motion disabled, splitting at the call should
        # keep the local in a register on the path that skips the call.
        if mode in {"off", "size-off"}:
            stack = {"aarch64": "[sp", "mips": "($sp)", "x86_64": "(%rsp)"}[args.target]
            # The smaller final_record has fewer static accesses than
            # borrowed_word. Its hot update only pays off for speed.
            for name in ("borrowed_word", "final_record"):
                body = re.search(rf"\n{name}:\n(.*?)\n\.size\s+{name},", asm, re.S)[1]
                loop = "\n".join(loop_lines(body, branch, args.target == "mips", skip_calls=True))
                keep = name == "final_record" and mode == "size-off"
                if stack not in body or (stack in loop) != keep:
                    raise AssertionError(f"{mode}: unexpected home in {name}\n{body}")
            if mode == "size-off":
                continue
        if args.target in {"aarch64", "x86_64"} and mode in {"on", "off", "neither"}:
            body = re.search(r"\ncold_observer:\n(.*?)\n\.size\s+cold_observer,", asm, re.S)[1]
            loop = "\n".join(loop_lines(body, branch, False, skip_calls=True))
            stack = "[sp" if args.target == "aarch64" else "(%rsp)"
            if (stack in loop) != (mode == "neither"):
                raise AssertionError(f"{mode}: unexpected hot loop access to the borrowed record\n{body}")
        if args.target in {"x86_64", "aarch64"} and mode in {"off", "neither"}:
            for name in ("seeded_fields", "initial_fields", "partial_seed"):
                body = re.search(rf"\n{name}:\n(.*?)\n\.size\s+{name},", asm, re.S)[1]
                loop = "\n".join(loop_lines(body, branch, False))
                if (stack in loop) != (mode == "neither"):
                    raise AssertionError(f"{mode}: unexpected home in {name}\n{body}")
        if args.target in {"x86_64", "aarch64"} and mode == "off":
            body = re.search(r"\nseparate_fields:\n(.*?)\n\.size\s+separate_fields,", asm, re.S)[1]
            loop = loop_lines(body, branch, False)
            if any(stack in line and not line.strip().startswith("lea") for line in loop):
                raise AssertionError(f"unrelated borrower caused a home access\n{body}")
        if mode == "neither":
            continue
        if args.target == "mips":
            body = re.search(r"\nminimum_index:\n(.*?)\n\.size\s+minimum_index,", asm, re.S)[1]
            loop = "\n".join(loop_lines(body, branch, True))
            if not re.search(r"(?m)^\s*sw\s+\$\w+,\d+\(\$sp\)", loop):
                raise AssertionError(f"{mode}: expected minimum-index store in the loop\n{body}")
        for name, (symbol, moved) in CASES.items():
            if mode == "size" and name not in {"conditional", "exit_pair"}:
                continue
            moved = (
                moved
                and mode not in {"off", "size"}
                and (mode != "no-modref" or name != "calls_clear")
                and (mode != "no-strict-aliasing" or name != "typed_load")
            )
            body = re.search(rf"\n{name}:\n(.*?)\n\.size\s+{name},", asm, re.S)[1]
            loop = "\n".join(loop_lines(body, branch, args.target == "mips"))
            access = rf"(?m)^\s*{memory}\s+[^\n]*\b{symbol}\b"
            if not re.search(access, body) or bool(re.search(access, loop)) == moved:
                expected = "outside" if moved else "inside"
                raise AssertionError(f"{args.target} {mode}: expected {symbol} {expected} the loop of {name}\n{body}")
            if name == "effectful" and not re.search(ATOMIC[args.target], loop):
                raise AssertionError(f"{args.target} {mode}: atomic operation left the loop\n{body}")
            if name == "exit_pair" and moved:
                if len(re.findall(RELOAD[args.target], body)) != 1:
                    raise AssertionError(f"{args.target} {mode}: expected only the entry load\n{body}")
                branches = rf"(?m)^\s*{EXIT_TEST[args.target]}\s+[^\n]+"
                if not set(re.findall(branches, body)) - set(re.findall(branches, loop)):
                    raise AssertionError(f"{args.target} {mode}: expected a dirty test at the exit\n{body}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("cc")
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("target", choices=TARGETS)
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    check(args)
    check_pointers(args)
