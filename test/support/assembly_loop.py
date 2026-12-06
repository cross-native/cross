# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

"""Print the largest cyclic region in a small assembly test function."""

from pathlib import Path
import re
import sys


def reachable(edges, start):
    seen = set()
    pending = [start]
    while pending:
        node = pending.pop()
        if node not in seen:
            seen.add(node)
            pending.extend(edges[node] - seen)
    return seen


def control_flow(body, arch):
    labels = {}
    lines = []
    for line in body.splitlines():
        if re.fullmatch(r'[\w.$]+:', line):
            labels[line[:-1]] = len(lines)
        elif re.match(r'\s+[a-z]', line):
            lines.append(line)

    following = [{i + 1} for i in range(len(lines))] + [set()]
    slots = set()
    calls = {}
    for i, line in enumerate(lines):
        if i in slots:
            continue
        opcode, *operands = line.strip().split(maxsplit=1)
        operand = operands[0].split(',')[-1].strip() if operands else ''
        if arch == 'mips':
            jump = opcode in ('b', 'j', 'jr')
            call = opcode in ('jal', 'jalr', 'bal')
            branch = re.fullmatch(r'b(eq|ne|gez|gtz|lez|ltz)z?l?|bc1[tf]l?', opcode)
            if not (jump or call or branch):
                continue
            slots.add(i + 1)
            if call:
                calls[i + 1] = operand
            following[i + 1] = {i + 2} if branch or call else set()
            if operand in labels and not call:
                following[i + 1].add(labels[operand])
            if branch and opcode.endswith('l'):
                following[i].add(i + 2)
                following[i + 1].remove(i + 2)
        else:
            if opcode in ('b', 'br', 'jmp', 'jmpq', 'ret', 'retq'):
                following[i].clear()
            if (opcode.startswith(('j', 'b.')) or opcode in ('b', 'cbz', 'cbnz', 'tbz', 'tbnz')) and operand in labels:
                following[i].add(labels[operand])

    return lines, following, calls


def loop_region(following, anchors):
    preceding = [set() for _ in following]
    for i, successors in enumerate(following):
        for successor in successors:
            preceding[successor].add(i)
    candidates = reachable(following, 0) - {len(following) - 1}
    largest = set()
    while candidates:
        i = min(candidates)
        forward = reachable(following, i)
        region = forward & reachable(preceding, i)
        candidates -= region
        if len(region) == 1 and i not in following[i]:
            continue
        if len(region) > len(largest) and (
            anchors is None or region & anchors
        ):
            largest = region
    if not largest:
        raise ValueError('no matching loop')
    return largest


def bound_paths(lines, following, calls, callee, policy):
    matching_calls = {i for i, name in calls.items() if name.endswith(callee)}
    loop = loop_region(following, matching_calls)
    tests = [(i, match[1]) for i in loop
             if (match := re.fullmatch(r'\s+slt\s+[^,]+,[^,]+,(\$\w+)', lines[i]))]
    if len(tests) != 1:
        raise ValueError('expected one loop bound comparison')
    latch, bound = tests[0]
    load = re.compile(rf'\s+lw\s+{re.escape(bound)},0\(\$\w+\)')
    reloads = {i for i in loop if load.fullmatch(lines[i])}
    if policy == 'initial-and-after-call' and not any(load.fullmatch(line) for i, line in enumerate(lines)
                                          if i not in loop):
        raise ValueError('expected an initial bound load outside the loop')

    # Stop at the next test. Also start just after it to cover later passes.
    # Completing the call slot invalidates any old value on that path.
    pending = [(0, False, False), *((i, False, False) for i in following[latch])]
    seen = set()
    paths = set()
    while pending:
        state = pending.pop()
        if state in seen:
            continue
        seen.add(state)
        i, called, reloaded = state
        if i == latch:
            paths.add((called, reloaded))
            continue
        if i in matching_calls:
            called, reloaded = True, False
        elif i in reloads:
            reloaded = True
        pending.extend((j, called, reloaded) for j in following[i])
    expected = {(False, False), (True, True)} if policy != 'every-pass' else {(False, True), (True, True)}
    if paths != expected:
        raise ValueError(f'bound paths (call, reload): {paths}, expected {expected}')


def rejection_paths(lines, following, calls, policy):
    """Follow the initial test and every route back to the bound compare."""
    loop = loop_region(following, set(calls))
    tests = [(i, m[1]) for i in loop
             if (m := re.fullmatch(r'\s+slt\s+[^,]+,[^,]+,(\$\w+)', lines[i]))]
    bases = {m[1] for line in lines
             if (m := re.fullmatch(r'\s+move\s+(\$s[0-9]+),\$a0', line))}
    if len(tests) != 1 or len(bases) != 1:
        raise ValueError('expected one bound compare and a preserved first parameter')
    test, bound = tests[0]
    read = re.compile(rf'\s+lw\s+{re.escape(bound)},0\({re.escape(bases.pop())}\)')
    store = re.compile(r'\s+(?:sb|sw)\s+')
    first = re.compile(r'\s+lw\s+\$\w+,0\(\$a0\)')
    if not any(first.fullmatch(lines[i]) for i in range(min(calls))):
        raise ValueError('missing the distinct entry read before the first callback')

    def paths(starts):
        pending = [(pc, False, False, False) for pc in starts]
        seen, arrivals = set(), set()
        while pending:
            state = pending.pop()
            if state in seen:
                continue
            seen.add(state)
            pc, called, stored, loaded = state
            if pc == test:
                arrivals.add((called, stored, loaded))
                continue
            if pc == len(lines):
                continue
            if store.match(lines[pc]) and '($sp)' not in lines[pc]:
                stored, loaded = True, False
            if read.fullmatch(lines[pc]):
                loaded = True
            if pc in calls:
                called, loaded = True, False
            pending.extend((j, called, stored, loaded) for j in following[pc])
        return arrivals

    entry = paths([0])
    loop = paths(following[test])
    if entry != {(True, False, True)}:
        raise ValueError(f'expected the first test to reload after the callback: {entry}')
    if not any(c for c, s, r in loop) or not any(s for c, s, r in loop):
        raise ValueError(f'missing a store or call continuation: {loop}')
    if any(not r for c, s, r in loop if c or s):
        raise ValueError(f'dirty continuation reaches the test without reloading: {loop}')
    if ((False, False, False) in loop) != (policy == 'carry'):
        raise ValueError(f'unexpected clean rejection under {policy}: {loop}')


if __name__ == '__main__':
    path, symbol, arch, *args = sys.argv[1:]
    assembly = Path(path).read_text()
    function = re.search(rf'^{re.escape(symbol)}:\n(.*?)^(?:\.size |\.end ){re.escape(symbol)}(?=[,\s]|$)',
                         assembly, re.M | re.S)
    if not function:
        sys.exit(f'{path} does not define {symbol}')
    lines, following, calls = control_flow(function[1], arch)
    try:
        if args and args[0] == 'bound':
            bound_paths(lines, following, calls, *args[1:])
        elif args and args[0] == 'guarded':
            # Removing the writer and call edges leaves the verification cycle.
            # A flag load on its entry is reachable but outside that cycle.
            _, flag, policy = args
            clean = [edges.copy() for edges in following]
            for i, line in enumerate(lines):
                if i in calls or re.match(r'\s+s[bhw]\s', line) and '($sp)' not in line:
                    clean[i].clear()
            region = loop_region(clean, None)
            reads = {i for i, line in enumerate(lines) if re.match(r'\s+lw\s', line) and flag in line}
            if not reads or bool(reads & region) != (policy == 'reload'):
                raise ValueError(f'unexpected {flag} placement on the guarded cycle under {policy}')
        elif args and args[0] == 'rejection':
            rejection_paths(lines, following, calls, *args[1:])
        else:
            anchors = {i for i, line in enumerate(lines) if line.strip() == args[0]} if args else None
            print('\n'.join(lines[i] for i in sorted(loop_region(following, anchors))))
    except ValueError as error:
        sys.exit(f'{error}\n{function[0]}')
