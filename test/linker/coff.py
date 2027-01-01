# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""AMD64 COFF objects, archives and imports in static images."""
from pathlib import Path
import shutil
import struct
import subprocess
import sys


cc, ld, mc, family, directory = sys.argv[1:]
root = Path(directory)
root.mkdir(parents=True, exist_ok=True)
triple = 'x86_64-w64-windows-gnu'
base = 0x400000
start = base + 0x1000


def run(*args, fail=None):
    result = subprocess.run(args, cwd=root, capture_output=True, text=True)
    if fail:
        assert result.returncode and fail in result.stderr, (args, result.stderr)
    else:
        assert not result.returncode, (args, result.stderr)
    return result.stdout


def assemble(name, source, target=triple):
    (root / (name + '.s')).write_text(source)
    run(mc, '-triple=' + target, '-filetype=obj', name + '.s', '-o', name + '.o')
    return name + '.o'


def image(inputs, sections, *options, fail=None, define=True):
    script = '__ImageBase = 0x400000;\n' if define else ''
    script += 'SECTIONS { . = 0x401000; ' + sections + ' }\n'
    (root / 'layout.ld').write_text(script)
    run(ld, *options, '-T', 'layout.ld', '--oformat=binary', *inputs, '-o', 'out.bin', fail=fail)
    if not fail:
        return (root / 'out.bin').read_bytes()


def cross():
    (root / 'caller.x').write_text('''
[[abi("ms_abi")]] global i32 external(in i32 x);
[[abi("ms_abi")]] global i32 bridge(in i32 x) { return external(x + 1) + 5; }
''')
    run(cc, '-target', triple, '-c', '-O2', '-ffunction-sections', '-funwind-tables',
        'caller.x', '-o', 'caller.o')
    (root / 'callee.x').write_text(
        '[[abi("ms_abi")]] global i32 external(in i32 x) { return x; }\n')
    run(cc, '-target', triple, '-c', '-O2', 'callee.x', '-o', 'callee.o')
    linked = image(['caller.o', 'callee.o'], '''
        .code : { *(.text$*) *(.text) }
        .address 0x401080 : { QUAD(external) }
        .pdata 0x401100 : { *(.pdata*) }
        .xdata 0x401200 : { *(.xdata*) }
    ''', '--gc-sections', '-e', 'bridge')
    begin, end, info = struct.unpack_from('<III', linked, 0x100)
    assert begin == 0x1000 and begin < end < 0x1100 and info == 0x1200
    call = linked.index(b'\xe8')
    dest = call + 5 + struct.unpack_from('<i', linked, call + 1)[0]
    assert dest >= end - begin and struct.unpack_from('<Q', linked, 0x80) == (start + dest,)


def fields():
    fields = assemble('fields', '''
.data
.quad target+5
.long target+3
.rva target+9
.long target-.-4
.secidx target
.secrel32 target+1
''')
    target = assemble('target', '''
.section .rdata$verylongname,"dr"
.p2align 5
.byte 0x42
.globl target
target: .byte 0x43
.section .rdata$early,"dr"
.byte 0x41
''')
    layout = '.fields : { *(.data) } .const : { *(SORT(.rdata$*)) }'
    # MC uses REL32 with an adjusted addend. Change just the relocation
    # number to exercise each instruction-tail length directly.
    obj = bytearray((root / fields).read_bytes())
    rels, = struct.unpack_from('<I', obj, 20 + 40 + 24)
    at = rels + 3 * 10 + 8
    assert struct.unpack_from('<H', obj, at) == (4,)
    for tail in range(6):
        struct.pack_into('<H', obj, at, 4 + tail)
        (root / 'tail.o').write_bytes(obj)
        data = image(['tail.o', target], layout)
        value = start + 65
        assert data[32] == 0x41 and data[64:] == b'BC', data
        assert struct.unpack_from('<QIIiHI', data) == (
            value + 5, value + 3, value + 9 - base, value - start - 20 - tail, 2, 34), data
    image([fields, target], layout, define=False, fail='__ImageBase')
    provided = 'PROVIDE(__ImageBase = 0x400000); ' + layout
    assert image([fields, target], provided, define=False)[12:16] == struct.pack('<I', 0x104a)
    (root / 'query.ld').write_text('''
symbols api [[inputs, defined, name("target")]];
output values { u32le(api.count); records(api) { u32le(address); } }
''')
    run(ld, '-T', 'query.ld', target, '-o', 'values=vals.bin')
    assert (root / 'vals.bin').read_bytes() == struct.pack('<II', 1, 1)
    image([fields, target], layout.replace('.const :', '.const 0x140000000 :'), fail='out of range')
    struct.pack_into('<H', obj, at, 15)
    (root / 'unsupported.o').write_bytes(obj)
    image(['unsupported.o'], layout, fail='unsupported COFF relocation')
    other = assemble('other', '.text\n.byte 1\n', 'aarch64-windows-msvc')
    image([other], layout, fail='unsupported COFF machine')
    (root / 'truncated.o').write_bytes(obj[:36])
    image(['truncated.o'], layout, fail='invalid COFF section table')


def symbols():
    refs = assemble('refs', '''
.weak alias
.set alias,local
.weak absent
.data
.quad alias, absent, common, local
local: .byte 7
.comm common,21,6
''')
    other = assemble('override', '''
.data
.globl alias
alias: .byte 9
.comm common,48,4
''')
    layout = '.data : { *(.data) } .bss : { *(.bss) *(COMMON) } .end : { QUAD(SIZEOF(.bss)) }'
    for objects, offset, size in [([refs], 32, 21), ([refs, other], 36, 48)]:
        data = image(objects, layout)
        assert struct.unpack_from('<QQQQ', data) == (start + offset, 0, start + 64, start + 32), data
        assert struct.unpack_from('<Q', data, len(data) - 8) == (size,), data


def archives():
    ar = Path(mc).with_name(Path(mc).name.replace('llvm-mc', 'llvm-ar'))
    lib = Path(mc).with_name(Path(mc).name.replace('llvm-mc', 'llvm-lib'))
    if not ar.is_file():
        return
    first = assemble('member-with-a-long-name', '.data\n.globl first\nfirst: .quad second\n')
    second = assemble('second-member-with-a-long-name', '.data\n.globl second\nsecond: .quad 17\n')
    unused = assemble('unused', '.data\n.globl unused\nunused: .quad missing\n')
    layout = '.data : { *(.data) }'
    for name, tool in [('gnu.a', [ar, '--format=gnu', 'rcs', 'gnu.a']),
                       ('microsoft.lib', [lib, '/out:microsoft.lib'])]:
        if not tool[0].is_file():
            continue
        (root / name).unlink(missing_ok=True)
        run(*tool, second, unused, first)
        assert image([name], layout, '-u', 'first') == struct.pack('<QQ', start + 8, 17)
    # A weak external does not pull a library definition by default.
    ref = assemble('weak', '.data\n.weak second\n.quad second\n')
    assert image([ref, 'gnu.a'], layout) == bytes(8)
    obj = bytearray((root / ref).read_bytes())
    table, count = struct.unpack_from('<II', obj, 8)
    weak = next(i for i in range(count) if obj[table + 18 * i + 16] == 105)
    struct.pack_into('<I', obj, table + 18 * weak + 22, 2)  # SEARCH_LIBRARY
    (root / ref).write_bytes(obj)
    assert image([ref, 'gnu.a'], layout) == struct.pack('<QQ', start + 8, 17)


def comdat():
    def make(name, rule, values, tag):
        return assemble(name, f'''
.section .value,"dr",{rule},key
.globl key
key: .byte {values}
.section .child,"dr",associative,key
.byte {tag}
''')

    layout = '.value : { *(.value) *(.child) }'
    for rule, expected in [('discard', b'AC'), ('largest', b'BBD'), ('newest', b'BBD'),
                           ('same_size', 'different sizes'), ('same_contents', 'does not match'),
                           ('one_only', 'does not allow duplicates')]:
        a = make('first', rule, '65', 67)
        b = make('second', rule, '66' if rule == 'same_contents' else '66,66', 68)
        obj = bytearray((root / b).read_bytes())
        struct.pack_into('<I', obj, 4, 99)
        (root / b).write_bytes(obj)
        if isinstance(expected, str):
            image([a, b], layout, fail=expected)
        else:
            assert image([a, b], layout, '--gc-sections', '-e', 'key') == expected
    a = make('identical', 'same_contents', '7', 8)
    assert image([a, a], layout) == bytes([7, 8])
    main = assemble('main', '.text\n.globl root\nroot: ret\n')
    for script in [layout, layout.replace('*(.child)', 'KEEP(*(.child))')]:
        assert image([a, main], script + '.text : { *(.text) }', '--gc-sections', '-e', 'root') == b'\xc3'
    assert image([a, main], '/DISCARD/ : { *(.value) } ' + layout + '.text : { *(.text) }') == b'\xc3'


def pdata():
    table = assemble('pdata', '''
.section .text$live,"xr"
.globl root
root: ret
.section .text$dead,"xr"
dead: nop
.section .xdata$live,"dr"
unwind: .long 42
.section .xdata$dead,"dr"
unused: .long 77
.section .pdata,"dr"
.rva dead,dead+1,unused
.rva root,root+1,unwind
.rva dead,dead+1,unused
''')
    layout = '''
      .text : { *(.text$*) }
      .pdata 0x401010 : { *(.pdata) }
      .xdata 0x401040 : { *(.xdata*) }
    '''
    assert image([table], layout)[64:] == struct.pack('<II', 42, 77)
    entry = assemble('entry', '.text\n.globl entry\nentry: ret\n')
    empty = layout.replace('*(.text$*)', '*(.text*)')
    assert image([entry, table], empty, '-e', 'entry', '--gc-sections', define=False) == b'\xc3'
    for script in [layout, layout.replace('*(.pdata)', 'KEEP(*(.pdata))')]:
        data = image([table], script, '--gc-sections', '-e', 'root')
        assert data[:16] == b'\xc3' + bytes(15)
        assert data[16:64] == struct.pack('<III', 0x1000, 0x1001, 0x1040) + bytes(36), data
        assert data[64:] == struct.pack('<I', 42)


def partial():
    gnu = shutil.which('x86_64-w64-mingw32-ld')
    dump = shutil.which('x86_64-w64-mingw32-objcopy')
    if not gnu or not dump:
        sys.exit(77)
    entry = assemble('entry', '''
.text
.globl mainCRTStartup
mainCRTStartup: call key
ret
.data
.weak alias
.set alias,key
.quad alias, key+5
.section .drectve,"yn"
.ascii " -export:key"
''')
    group = '''
.section .text$key,"xr",discard,key
.globl key
key: ret
.section .rdata$key,"dr",associative,key
.byte '''
    a = assemble('a', group + '17\n')
    b = assemble('b', group + '18\n')
    run(ld, '-r', entry, a, b, '-o', 'all.o')
    obj = (root / 'all.o').read_bytes()
    table, count = struct.unpack_from('<II', obj, 8)
    symbols = [table + 18 * i for i in range(count)]
    assert any(obj[i+16] == 105 and obj[i+17] == 1 for i in symbols)
    assert any(obj[i+16:i+18] == b'\x03\x01' and obj[i+32] == 5 for i in symbols)
    assert b'-export:key' in obj
    layout = '.text : { *(.text) *(.text$*) } .data : { *(.data) } .rdata : { *(.rdata$*) }'
    original = image([entry, a, b], layout)
    assert image(['all.o'], layout) == original and original.endswith(b'\x11')
    for name, inputs in [('direct', [entry, a, b]), ('partial', ['all.o'])]:
        run(gnu, *inputs, '-o', name + '.exe')
        run(dump, '-O', 'binary', '-j', '.text', '-j', '.data', name + '.exe', name + '.bin')
    assert (root / 'partial.bin').read_bytes() == (root / 'direct.bin').read_bytes()

    many = assemble('many', '.data\n.rept 65537\n.quad key\n.endr\n')
    run(ld, '-r', many, a, '-o', 'many-r.o')
    obj = (root / 'many-r.o').read_bytes()
    data = next(i for i in range(20, 20 + 40 * struct.unpack_from('<H', obj, 2)[0], 40)
                if obj[i:i+6] == b'.data\0')
    assert struct.unpack_from('<H', obj, data + 32)[0] == 65535
    assert struct.unpack_from('<I', obj, data + 36)[0] & 0x01000000
    records = struct.unpack_from('<I', obj, data + 24)[0]
    assert struct.unpack_from('<I', obj, records)[0] == 65538
    for inputs, name in [([many, a], 'direct'), (['many-r.o'], 'partial')]:
        run(gnu, '-e', 'key', *inputs, '-o', name + '.exe')
        run(dump, '-O', 'binary', '-j', '.data', name + '.exe', name + '.bin')
    assert (root / 'partial.bin').read_bytes() == (root / 'direct.bin').read_bytes()


def imports():
    if family == 'mingw':
        gcc = shutil.which('x86_64-w64-mingw32-gcc')
        if not gcc:
            sys.exit(77)
        libs = [run(gcc, '-print-file-name=' + name).strip() for name in ['libkernel32.a', 'libmsvcrt.a']]
        if not all(Path(lib).is_file() for lib in libs):
            sys.exit(77)
        funcs, item = ['Sleep', 'puts'], '_iob'
        expected = {'kernel32.dll': {'Sleep'}, 'msvcrt.dll': {'puts', '_iob'}}
    else:
        if family == 'short':
            tool = Path(mc).with_name('llvm-dlltool' + Path(mc).name[len('llvm-mc'):])
            if not tool.is_file():
                sys.exit(77)
        else:
            tool = shutil.which('x86_64-w64-mingw32-dlltool')
            if not tool:
                sys.exit(77)
        (root / 'stub.def').write_text('''LIBRARY examplelongname.dll
EXPORTS
    Alpha @123
    Other @16 NONAME
    DataItem DATA
    Unused
''')
        run(tool, '-m', 'i386:x86-64', '-d', 'stub.def', '-l', 'imports.a')
        libs = ['imports.a']
        funcs, item = ['Alpha', 'Other'], 'DataItem'
        expected = {'examplelongname.dll': {'Alpha', 16, 'DataItem'}}
    refs = assemble('refs', f'''
.data
.globl root
root: .quad {funcs[0]}, {funcs[1]}, __imp_{item}
''')
    layout = '''
        .data : { *(.data) }
        .text : { *(.text*) }
        .idata 0x401100 : {
            KEEP(SORT(*)(.idata$2)) . = . + 20;
            KEEP(SORT(*)(.idata$4)) KEEP(SORT(*)(.idata$5))
            KEEP(SORT(*)(.idata$6)) KEEP(SORT(*)(.idata$7))
        }
    '''
    data = image([*libs, refs], layout, '--gc-sections', '-e', 'root')
    seen = {}
    cells = {}
    at = 0x100
    while any(data[at:at + 20]):
        ilt, time, forward, dll, iat = struct.unpack_from('<IIIII', data, at)
        assert not time and not forward and ilt and iat
        name = data[dll - 0x1000:].split(b'\0', 1)[0].decode().lower()
        assert name not in seen
        seen[name] = set()
        while True:
            slot, = struct.unpack_from('<Q', data, ilt - 0x1000)
            assert struct.unpack_from('<Q', data, iat - 0x1000) == (slot,)
            if not slot:
                break
            if slot >> 63:
                symbol = slot ^ (1 << 63)
            else:
                symbol = data[slot - 0x1000 + 2:].split(b'\0', 1)[0].decode()
                if symbol == 'Alpha' and family == 'short':
                    assert struct.unpack_from('<H', data, slot - 0x1000) == (123,)
            seen[name].add(symbol)
            cells[symbol] = base + iat
            ilt += 8
            iat += 8
        at += 20
    assert seen == expected, seen
    one, two, cell = struct.unpack_from('<QQQ', data)
    assert cell == cells[item]
    for name, addr in zip(funcs, [one, two]):
        offset = addr - start
        assert data[offset:offset + 2] == b'\xff\x25'
        disp, = struct.unpack_from('<i', data, offset + 2)
        assert addr + 6 + disp == cells[16 if name == 'Other' else name]
    bare = assemble('bare', '.data\n.quad ' + item + '\n')
    image([bare, *libs], layout, fail='auto-import')


if family == 'cross':
    cross()
elif not mc or not Path(mc).is_file():
    sys.exit(77)
elif family == 'partial':
    partial()
elif family == 'objects':
    fields()
    symbols()
    archives()
    comdat()
    pdata()
else:
    imports()
