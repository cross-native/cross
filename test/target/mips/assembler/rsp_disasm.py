# Copyright (C) 2027 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Print the instructions of a raw big-endian RSP image using the shipped models."""
from pathlib import Path
import re
import struct
import sys


def forms():
    model = Path(__file__).resolve().parents[4] / 'model'
    for path in ('mips_rsp.xm', 'mips_instructions.xm'):
        source = (model / path).read_text()
        for name, body in re.findall(r'instruction "(\w+)(?:/rsp)?" \{(.*?)\n\}', source, re.S):
            pattern = re.search(r'encoding = "([^"]+)"', body)
            if not pattern or (path == 'mips_instructions.xm' and
                               ('features =' in body or '"rsp"' in body)):
                continue
            # Skip aliases with implicit register operands, e.g. beqz.
            if 'zero:' in pattern[1] or 'ra:' in pattern[1]:
                continue
            mask = bits = 0
            fields = {}
            pos = 32
            for token in pattern[1].split():
                if ':' in token:
                    field, width = token.split(':')
                    pos -= int(width)
                    fields[field] = pos, (1 << int(width)) - 1
                else:
                    pos -= len(token)
                    mask |= ((1 << len(token)) - 1) << pos
                    bits |= int(token, 2) << pos
            assert pos == 0, name
            operands = re.search(r'operands = \[(.*?)\]', body, re.S)
            args = re.findall(r'"(\w+):(\w+)', operands[1]) if operands else []
            yield mask, bits, name, fields, args


table = list(forms())
select = ['', '[$1]', '[0q]', '[1q]'] + [f'[{i}h]' for i in range(4)] + [f'[{i}]' for i in range(8)]
controls = ('sp.mem_addr sp.dram_addr sp.rd_len sp.wr_len sp.status sp.dma_full sp.dma_busy '
            'sp.semaphore dpc.start dpc.end dpc.current dpc.status dpc.clock dpc.bufbusy '
            'dpc.pipebusy dpc.tmem').split()


def signed(n, width):
    sign = 1 << (width-1)
    return (n ^ sign) - sign


def decode(word):
    if word == 0:
        return 'nop'
    for mask, bits, op, fields, args in table:
        if word & mask != bits:
            continue
        values = {k: word >> shift & low for k, (shift, low) in fields.items()}
        text = []
        for name, kind in args:
            n = values.get(name, 0)
            if kind.startswith('gpr'):
                text.append(f'${n}')
            elif kind in ('rspv', 'rspgroup'):
                text.append(f'$v{n:02}')
            elif kind in ('rspcp0', 'rspflag'):
                names = controls if kind == 'rspcp0' else ['vco', 'vcc', 'vce']
                if n >= len(names):
                    return f'.word 0x{word:08x}'
                text.append('$' + names[n])
            elif name == 'de' or (name == 'e' and not op.startswith('v')):
                text[-1] += f'[{n}]'
            elif name == 'e' and op != 'vsar':
                text[-1] += select[n]
            elif kind.startswith('mem'):
                scale, width = 1, 16
                if kind == 'mem_simm7':
                    scale = dict(b=1, s=2, l=4, d=8, p=8, u=8).get(op[1], 16)
                    width = 7
                offset = signed(values['address.offset'], width) * scale
                text.append(f"{offset}(${values['address.base']})")
            elif kind == 'jump':
                text.append(hex(n*4))
            elif kind == 'branch':
                text.append(f'.{4 + signed(n, 16)*4:+}')
            else:
                text.append(str(signed(n, 16) if kind == 'simm16' else n))
        return op + (' ' + ','.join(text) if text else '')
    return f'.word 0x{word:08x}'


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('usage: rsp_disasm.py IMEM')
    image = Path(sys.argv[1]).read_bytes()
    if len(image) % 4:
        sys.exit('incomplete word in IMEM')
    print('.text\n.set noreorder')
    for (word,) in struct.iter_unpack('>I', image):
        print(decode(word))
