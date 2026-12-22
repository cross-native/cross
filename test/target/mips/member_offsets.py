# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

import re
import subprocess
import sys

cc, source = sys.argv[1:]


def compile_functions(arch, cpu, abi, *flags):
    asm = subprocess.check_output(
        [cc, '-S', '-O2', '-fno-eval-calls', '-target', arch + '-unknown-elf',
         '-march=' + cpu, '-mabi=' + abi, *flags, source, '-o', '-'],
        text=True,
    )
    return dict(re.findall(r'^\.ent (\w+)\n(.*?)^\.end \1$', asm, re.M | re.S))


for endian in ('big', 'little'):
    little = endian == 'little'
    for config in ('o32', 'x32', 'x64', 'n64'):
        arch = 'mips' if config in ('o32', 'x32') else 'mips64'
        cpu = 'vr4300' if arch == 'mips' else 'mips64'
        base = r'\$a0' if arch == 'mips' else r'\$4'
        if little:
            arch += 'el'
        functions = compile_functions(arch, cpu, config)

        def require(name, pattern):
            assert re.search(pattern, functions[name]), (endian, config, name, functions[name])

        def reject(name, pattern):
            assert not re.search(pattern, functions[name]), (endian, config, name, functions[name])

        def access(name, opcode, offset, address=base):
            require(name, rf'\t{opcode}\t[^,\n]+,{offset}\({address}\)\n')

        for offset in (4, 8):
            access('sum', 'lwc1', offset)
            access('escape', 'lwc1', offset)
            access('write_pair', '(?:sw|swc1)', offset)
        for name in ('sum', 'flags', 'write_pair', 'packed_access',
                     'copy_member', 'copy_fields', 'copy_from_vector'):
            reject(name, r'\td?addiu\t')
        require('escape', rf'\td?addiu\t[^,\n]+,{base},4\n')
        # The return slot can still take the final store after folding.
        require('write_pair', r'\tjr\t[^\n]+\n\tsw(?:c1)?\t[^\n]+,8\(')
        access('flags', 'lhu', 4)
        access('flags', 'lhu', 6)

        for name, offset in (('first', 4), ('second', 8)):
            access(name, 'lwc1', offset)
            reject(name, r'\t(?:ld[lr]?|dsr[al]32|mtc1)\t')
        access('volatile_high', 'ld', 0)
        reject('volatile_high', r'\tlw\t')

        access('byte_limits', 'sb', -32768)
        access('byte_limits', 'sb', 32767)
        reject('byte_limits', rf'\tlbu\t[^,\n]+,-?(?:32768|32769)\({base}\)')

        def pair(name, prefix, start, width, address=base):
            high = start + width - 1
            access(name, prefix + 'l', high if little else start, address)
            access(name, prefix + 'r', start if little else high, address)

        pair('unaligned_second', 'lw', 5, 4)
        reject('unaligned_second', r'	(?:ld[lr]?|dsr[al]32|lwc1)	')
        pair('packed_access', 'lw', 1, 4)
        pair('packed_access', 'sw', 5, 4)
        for name, size, load, store in (
            ('word_limits', 4, 'lw', 'sw'),
            ('double_limits', 8, 'ld', 'sd'),
        ):
            pair(name, store, -32768, size)
            pair(name, store, 32768 - size, size)
            formed = re.search(rf'\td?addiu\t(\$\w+),{base},{32769 - size}\n',
                               functions[name])
            assert formed, (endian, config, name, functions[name])
            pair(name, load, 0, size, re.escape(formed[1]))

        access('live_member', 'lhu', 4)
        access('live_member', 'lhu', 6)
        reject('live_member', rf'\td?addiu\t[^,\n]+,{base},4\n')
        for name in ('dead_member', 'terminal_member'):
            formed = re.search(rf'\td?addiu\t(\$\w+),{base},4\n', functions[name])
            assert formed, (endian, config, name, functions[name])
            access(name, 'lhu', 2, re.escape(formed[1]))
        without_summaries = compile_functions(arch, cpu, config, '-fno-ipa-ra')
        folded_lane = rf'\tlhu\t[^,\n]+,6\({base}\)\n'
        assert re.search(folded_lane, without_summaries['terminal_member'])
        assert not re.search(folded_lane, without_summaries['dead_member'])

        for offset in (7, 8, 9):
            access('disjoint_lanes', 'lbu', offset)
        for offset in (4, 5, 6):
            access('disjoint_lanes', 'sb', offset)
        disjoint = functions['disjoint_lanes']
        loads = [m.start() for m in re.finditer(r'\tlbu\t', disjoint)]
        stores = [m.start() for m in re.finditer(r'\tsb\t', disjoint)]
        assert any(load < store for load, store in zip(loads[1:], stores)), (
            endian, config, disjoint)

        formed = re.search(rf'\td?addiu\t(\$\w+),{base},4\n', functions['copy_lanes'])
        assert formed, (endian, config, functions['copy_lanes'])
        for offset in (1, 2):
            access('copy_lanes', 'sb', offset, re.escape(formed[1]))
        assert re.findall(r'\t(lbu|sb)\t', functions['copy_lanes']) == ['lbu', 'sb'] * 3

        if config == 'o32':
            require('copy_lanes', rf'\tlbu\t[^\n]+\n\taddiu\t[^,\n]+,{base},4\n\tsb\t')
            disabled = compile_functions(arch, cpu, config, '-fno-combine-addresses')
            assert not re.search(rf'\tlhu\t[^\n]+,6\({base}\)', disabled['flags'])
