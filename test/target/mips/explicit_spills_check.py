# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
import re
import sys
from pathlib import Path

prefix = sys.argv[1]


def body(mode):
    assembly = Path(prefix + '.' + mode + '.s').read_text()
    return assembly.split('\nscalar_colors:\n', 1)[1].split('.size scalar_colors,', 1)[0]


def reload_gaps(assembly):
    instructions = [line.strip() for line in assembly.splitlines() if line.startswith('\t')]
    gaps = {}
    for i, line in enumerate(instructions):
        match = re.fullmatch(r'lw\s+(\$\w+),(\d+)\(\$sp\)', line)
        if not match:
            continue
        reg, slot = match.groups()
        for j in range(i + 1, len(instructions)):
            if reg in re.findall(r'\$\w+', instructions[j]):
                # Exclude an overwrite and include an actual reader.
                opcode, operands = instructions[j].split(None, 1)
                if reg in operands.split(',')[1:] or opcode == 'sw':
                    gaps.setdefault(slot, []).append(j - i)
                break
    return gaps


scheduled, original = body('scheduled'), body('original')
assert re.search(r'\bsw\s+\$\w+,\d+\(\$sp\)', scheduled), 'no frame stores'
assert '$t2' in scheduled and '$t3' in scheduled, 'spill discarded scratch colors'
a, b = reload_gaps(scheduled), reload_gaps(original)
assert any(max(gaps) > 1 and max(gaps) > max(b.get(slot, [0]))
           for slot, gaps in a.items()), 'no frame reload moved away from its reader'
mir = Path(prefix + '.scheduled.mir').read_text()
assert re.search(r'\$\w+\) = mips.load.signed slot', mir), 'no colored integer reload'
assert re.search(r'\$f\d+\) = mips.fload slot', mir), 'no colored floating reload'
assert re.search(r'mips.fstore slot', mir), 'no explicit floating spill store'
sections = mir.split('# Machine IR after ')
before = ''.join(s for s in sections if s.startswith('materialize-slot-operands'))
after = ''.join(s for s in sections if s.startswith('forward-spill-loads'))
assert after.count('mips.fload slot') < before.count('mips.fload slot'), 'no floating spill forwarded'
assert after.count('mips.load.signed slot') <= before.count('mips.load.signed slot'), 'forwarding added integer reloads'
assert after.count('mips.fstore slot') == before.count('mips.fstore slot'), 'forwarding changed stores'
stores = {}
block = None
crossed_branch = False
for line in after.splitlines():
    if line.startswith('function '):
        stores = {}
    elif line.startswith('bb'):
        block = line.split()[0]
    match = re.search(r'mips.fstore slot\d+:i\d+, (%\d+):', line)
    if match:
        stores[match[1]] = block
    for value in re.findall(r'(%\d+):', line):
        if value in stores and stores[value] != block:
            crossed_branch = True
assert crossed_branch, 'no stored register forwarded across a branch'

# Evicting a live-through register ends its old SSA range. The reload
# starts a fresh range in the same register, backed by the saved word.
pressure = ''.join(s for s in sections if s.startswith('split-local-spills'))
ring = pressure.split('function integer_ring\n', 1)[1].split('\nfunction ', 1)[0]
victims = re.findall(r'(slot\d+) spill [^\n]*"\$evict\.(\d+)"', ring)
assert victims, 'integer_ring did not exercise a live-through eviction'
for slot, victim in victims:
    saved = re.search(rf'mips.store {slot}:i32, %{victim}:i32\((\$\w+)\)', ring)
    assert saved, f'{slot} has no save of its victim'
    reload = re.search(rf'%(\d+):i32\({re.escape(saved[1])}\) = mips.load.signed {slot}:i32',
                       ring[saved.end():])
    assert reload and reload[1] != victim, f'{slot} did not restore a new range in {saved[1]}'

# Every scalar read and write in this no-allocation leaf uses a selected
# short range. The durable frame homes still belong to the original values.
frame = Path(prefix + '.frame.mir').read_text().split('function word_step\n', 1)[1].split('\nfunction ', 1)[0]
declarations, code = frame.split('\nbb0 ', 1)
homes = set(re.findall(r'spill-for (%\d+) ', declarations))
colored = set(re.findall(r'^  (%\d+):i\d+ integer -> ', declarations, re.M))
assert homes and colored
assert re.search(r'mips\.store slot\d+:i32,', code)
assert re.search(r'mips\.load\.signed slot\d+:i32', code)
assert set(re.findall(r'(%\d+):', code)) <= colored, 'frame operand reached an instruction without a short range'
