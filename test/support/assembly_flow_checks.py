# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

from pathlib import Path
import re
import sys

from assembly_loop import control_flow, reachable


def check_exclusive_regions(assembly):
    functions = re.findall(r'^\.type ([\w.$]+),[@%]function\n(.*?)^\.size \1,',
                           assembly, re.M | re.S)
    if not functions:
        raise ValueError('expected function bodies')
    for name, body in functions:
        lines, following, _ = control_flow(body, 'aarch64')
        for load, line in enumerate(lines):
            if not re.match(r'\s+ld(?:ax|x)[rp]\w*\s', line):
                continue
            pending = list(following[load])
            seen = set()
            while pending:
                index = pending.pop()
                if index in seen or index == len(lines):
                    continue
                seen.add(index)
                opcode = lines[index].split()[0]
                if opcode == 'clrex' or re.fullmatch(r'st(?:lx|x)[rp]\w*', opcode):
                    continue
                if opcode.startswith(('ld', 'st')):
                    raise ValueError(f'{name}: memory traffic in exclusive region: {lines[index]}')
                pending.extend(following[index] - seen)


def check_selector_guard(assembly, symbol):
    body = re.search(rf'^{symbol}:\n(.*?)^\.size {symbol},', assembly, re.M | re.S)
    if not body:
        raise ValueError(f'missing {symbol}')
    lines, following, _ = control_flow(body[1], 'x86')
    masks = [i for i, line in enumerate(lines) if re.match(r'\s+andl\s+\$3,', line)]
    updates = {i for i, line in enumerate(lines)
               if (xor := re.fullmatch(r'\s+xorq\s+(.+),\s*(%\w+)', line))
               and xor[1] != xor[2]}
    if len(masks) != 1 or not updates:
        raise ValueError(f'{symbol}: expected a selector mask and XOR updates')
    # The mask sets flags for the zero test. Stop at the next conditional
    # branch so a later comparison cannot stand in for the guard.
    branch = next((i for i in range(masks[0] + 1, len(lines))
                   if re.match(r'\s+j', lines[i])), None)
    if branch is None or len(following[branch]) != 2:
        raise ValueError(f'{symbol}: expected a branch after the selector mask')
    opcode = lines[branch].split()[0]
    if opcode not in ('je', 'jz', 'jne', 'jnz'):
        raise ValueError(f'{symbol}: expected a zero test after the selector mask')
    fallthrough = branch + 1
    taken, = following[branch] - {fallthrough}
    zero, nonzero = (taken, fallthrough) if opcode in ('je', 'jz') else (fallthrough, taken)
    following[branch].clear()
    if updates & (reachable(following, 0) | reachable(following, zero)):
        raise ValueError(f'{symbol}: an XOR is reachable without the nonzero guard')
    if updates - reachable(following, nonzero):
        raise ValueError(f'{symbol}: the nonzero guard does not reach its XOR updates')


if __name__ == '__main__':
    path, *symbol = sys.argv[1:]
    assembly = Path(path).read_text()
    try:
        if symbol:
            check_selector_guard(assembly, *symbol)
        else:
            check_exclusive_regions(assembly)
    except ValueError as error:
        sys.exit(str(error))
