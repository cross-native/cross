# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Image layout, grouping, raw bytes, ELF headers, and source diagnostics."""
import argparse
from pathlib import Path
import shutil
import struct
import subprocess


parser = argparse.ArgumentParser()
parser.add_argument('--assembler', required=True)
parser.add_argument('--linker', required=True)
parser.add_argument('--target', choices=['mips', 'aarch64'], required=True)
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()
args.output.mkdir(parents=True, exist_ok=True)
root = args.output.resolve()
mips = args.target == 'mips'
wide = not mips
order = '>' if mips else '<'
width = 8 if wide else 4
base = 0x80000400 if mips else 0x40080000
slot = base + 0x10000
triple = 'mips-unknown-elf' if mips else 'aarch64-none-elf'
names = ['app', 'ov1', 'ov2', 'ov3', 'debug']


def run(*command, fail=None):
    result = subprocess.run([str(x) for x in command], cwd=root, text=True,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    if fail is not None:
        assert result.returncode != 0, (command, result.stdout)
        assert fail in result.stderr, (command, fail, result.stderr)
    else:
        assert result.returncode == 0, (command, result.stdout, result.stderr)
    return result


def assemble(text, name):
    (root / (name + '.s')).write_text(text)
    flags = ['-march=vr4300', '-mabi=32'] if mips else []
    run(args.assembler, '-target', triple, *flags, name + '.s', '-o', name + '.o')
    return name + '.o'


class Elf:
    def __init__(self, path):
        self.data = Path(path).read_bytes()
        self.wide = self.data[4] == 2
        self.order = '>' if self.data[5] == 2 else '<'
        header = self.unpack('HHIQQQIHHHHHH' if self.wide else 'HHIIIIIHHHHHH', 16)
        self.entry = header[3]
        phoff, shoff = header[4:6]
        phentsize, phnum, shentsize, shnum, shstrndx = header[8:13]
        self.sections = {}
        self.section_headers = {}
        headers = [self.unpack('IIQQQQIIQQ' if self.wide else 'IIIIIIIIII', shoff + i * shentsize)
                   for i in range(shnum)]
        strings = headers[shstrndx]
        for i, h in enumerate(headers):
            start = strings[4] + h[0]
            name = self.data[start:self.data.find(b'\0', start)].decode()
            self.sections[name] = h
            self.section_headers[name] = shoff + i * shentsize
        self.loads = []
        for i in range(phnum):
            h = self.unpack('IIQQQQQQ' if self.wide else 'IIIIIIII', phoff + i * phentsize)
            if h[0] == 1:
                if self.wide:
                    _, flags, offset, v, p, filesz, memsz, align = h
                else:
                    _, offset, v, p, filesz, memsz, flags, align = h
                self.loads.append((offset, v, p, filesz, memsz, flags, align))
        self.symbols = {}
        if '.symtab' in self.sections:
            h = self.sections['.symtab']
            st = headers[h[6]]
            for offset in range(h[4], h[4] + h[5], h[9]):
                s = self.unpack('IBBHQQ' if self.wide else 'IIIBBH', offset)
                start = st[4] + s[0]
                name = self.data[start:self.data.find(b'\0', start)].decode()
                self.symbols[name] = s[4] if self.wide else s[1]

    def unpack(self, fmt, offset):
        return struct.unpack_from(self.order + fmt, self.data, offset)

    def contents(self, name):
        h = self.sections[name]
        return self.data[h[4]:h[4] + h[5]]


# Every image has the usual section names. The one-object version uses
# unique section instances and a hand-written relocation-bearing group table.
def body(name, index, unique=False):
    suffix = f',unique,{index + 1}' if unique else ''
    text = '.set noreorder\n' if mips else ''
    text += f'.section .text,"ax",@progbits{suffix}\n.globl {name}_fn\n{name}_fn:\n'
    if name == 'app':
        text += ('move $16,$31\njal ov1_fn\nnop\nmove $31,$16\njr $31\nnop\n' if mips else 'mov x19,x30\nbl ov1_fn\nmov x30,x19\nret\n')
    elif name.startswith('ov'):
        text += (f'move $17,$31\njal app_helper\nnop\naddiu $2,$2,{index}\nmove $31,$17\njr $31\nnop\n' if mips else f'mov x20,x30\nbl app_helper\nadd x0,x0,#{index}\nmov x30,x20\nret\n')
    else:
        text += ('addiu $2,$0,4\njr $31\nnop\n' if mips else 'mov x0,#4\nret\n')
    if name == 'app':
        text += '.globl app_helper\napp_helper:\n'
        text += 'addiu $2,$0,40\njr $31\nnop\n' if mips else 'mov x0,#40\nret\n'
    text += f'.section .data,"aw",@progbits{suffix}\n{name}_data:\n'
    directive = '.dword' if wide else '.word'
    text += f'{directive} {name}_fn\n{directive} app_helper\n{directive} ov1_fn\n{directive} ov3_end\n'
    text += f'.section .bss,"aw",@nobits{suffix}\n{name}_bss:\n.space {16 + index * 4}\n'
    return text


combined = ''.join(body(name, i, True) for i, name in enumerate(names))
strings = ''.join(name + '\0' for name in names).encode()
offsets = []
count = 0
for name in names:
    offsets.append(count)
    count += len(name) + 1
entries_start = (16 + 4 * len(names) + width - 1) // width * width
strings_offset = entries_start + 3 * len(names) * width * 2
combined += f'.section .cross.groups,"e",@progbits\n.balign {width}\n'
combined += f'.long 1,{len(names)},{3 * len(names)},{strings_offset}\n'
combined += '.long ' + ','.join(str(x) for x in offsets) + '\n'
combined += f'.balign {width}\n'
for i, name in enumerate(names):
    for symbol in [name + '_fn', name + '_data', name + '_bss']:
        combined += f'.long {i}\n.balign {width}\n'
        combined += ('.dword ' if wide else '.word ') + symbol + '\n'
combined += '.ascii "' + ''.join(name + '\\0' for name in names) + '"\n'
combined_object = assemble(combined, 'combined')
objects = [assemble(body(name, i), name) for i, name in enumerate(names)]

(root / 'memmap.h').write_text(f'#define BASE {base}\n#define SLOT {slot}\n')
script = '''#include "memmap.h"
#ifndef ENABLE
#error missing -D
#endif
#define BODY [[align(16)]] text { *(.text*) }; \\
 .p = align(.p + 7, 16); \\
 [[align(16)]] data { *(.data*) *(.rodata*) }; \\
 [[noload]] bss { *(.bss*) *(COMMON) };
'''
for i, name in enumerate(names):
    v = base if i == 0 else (slot if i < 4 else base + 0x20000)
    script += f'image {name} (.p = 0x100, .v = {v}) {{\n'
    script += f' global {name}_start = .v;\n BODY\n global {name}_end = .v;\n'
    script += f' assert({name}.text.v == {v}, "run address");\n'
    script += f' assert({name}.data.p == align({name}.text.p + {name}.text.size + 7, 16), "load address");\n'
    script += f' assert(.v <= {v + 256}, "image too large");\n}}\n'
# Target metadata and empty default sections belong to the default group.
script += 'image metadata (.v = BASE + 0x30000, .p = 0) { data { *:*(.reginfo .MIPS.abiflags) *:*(.text .data .bss) }; }\n'
script += 'assert(app.v == app_end && app.p > 0, "final counters");\n'
script += 'assert((1 || missing) && !(0 && missing) && (1 ? 1 : missing), "short circuit");\n'
(root / 'images.ld').write_text(script)
outputs = [item for name in names for item in ['-o', f'{name}={name}.bin']]
run(args.linker, '-D', 'ENABLE=1', '-T', 'images.ld', '-e', 'app_fn', combined_object,
    *outputs, '-o', 'all.elf')
elf = Elf(root / 'all.elf')
assert elf.entry == base
loads = elf.loads[:5]
assert len(loads) == 5
for i, name in enumerate(names):
    text, data, bss = [elf.sections[name + '.' + x] for x in ['text', 'data', 'bss']]
    v = base if i == 0 else (slot if i < 4 else base + 0x20000)
    assert text[3] == v, (name, text)
    assert text[5] == (36 if mips and i == 0 else 28 if mips and i < 4 else 12 if mips else 24 if i == 0 else 20 if i < 4 else 8)
    assert data[3] == (v + text[5] + 15) // 16 * 16
    assert bss[1] == 8 and bss[3] == data[3] + data[5]
    expected_data = struct.pack(order + ('QQQQ' if wide else 'IIII'), v, elf.symbols['app_helper'], slot, elf.symbols['ov3_end'])
    assert elf.contents(name + '.data') == expected_data
    raw = (root / (name + '.bin')).read_bytes()
    p = (0x100 + text[5] + 7 + 15) // 16 * 16
    assert raw == elf.contents(name + '.text') + bytes(p - 0x100 - text[5]) + expected_data
    offset, sv, sp, filesz, memsz, flags, alignment = loads[i]
    assert (sv, sp, filesz) == (v, 0x100, len(raw))
    assert elf.data[offset:offset + filesz] == raw
    assert memsz >= bss[3] + bss[5] - v
    assert offset % alignment == sv % alignment
    assert elf.symbols[name + '_start'] == v
    assert elf.symbols[name + '_end'] == bss[3] + bss[5]
    # Check both cross-image branch relocations independently of a linker.
    words = struct.unpack(order + 'I' * (text[5] // 4), elf.contents(name + '.text'))
    if i < 4:
        target = slot if i == 0 else elf.symbols['app_helper']
        expected = 0x0C000000 | ((target >> 2) & 0x3FFFFFF) if mips else 0x94000000 | (((target - v - 4) >> 2) & 0x3FFFFFF)
        assert words[1] == expected, (name, hex(words[1]), hex(expected))

for tool, flags in [('llvm-readelf', ['-aW']), ('llvm-objdump', ['-d'])]:
    path = shutil.which(tool)
    if path:
        result = run(path, *flags, 'all.elf')
        (root / (tool + '.txt')).write_text(result.stdout)

# A separate loader transports the raw files to their run addresses. Reload
# all three overlays into the one slot, and call main -> overlay -> main.
qemu = shutil.which('qemu-system-mips64' if mips else 'qemu-system-aarch64')
if qemu:
    loader = '.set noreorder\n.text\n.globl _start\n_start:\n' if mips else '.text\n.globl _start\n_start:\n'
    serial = 0

    def address(register, value):
        if mips:
            return f'lui ${register},{value >> 16 & 65535}\nori ${register},${register},{value & 65535}\n'
        return f'movz x{register},#{value & 65535}\nmovk x{register},#{value >> 16 & 65535},lsl #16\n'

    def copy_image(name):
        global serial
        code = ''
        for kind in ['text', 'data']:
            h = elf.sections[name + '.' + kind]
            raw_start = 0 if kind == 'text' else (0x100 + elf.sections[name + '.text'][5] + 7 + 15) // 16 * 16 - 0x100
            label = 'copy_' + str(serial)
            serial += 1
            if mips:
                code += f'lui $8,%hi(blob_{name}+{raw_start})\naddiu $8,$8,%lo(blob_{name}+{raw_start})\n'
                code += address(9, h[3]) + f'addiu $10,$0,{h[5]}\n{label}:\n'
                code += f'lbu $11,0($8)\nsb $11,0($9)\naddiu $8,$8,1\naddiu $9,$9,1\naddiu $10,$10,-1\nbne $10,$0,{label}\nnop\n'
            else:
                code += f'adr x8,blob_{name}\nadd x8,x8,#{raw_start}\n'
                code += address(9, h[3]) + f'mov x10,#{h[5]}\n{label}:\n'
                code += f'ldrb w11,[x8],#1\nstrb w11,[x9],#1\nsubs x10,x10,#1\nb.ne {label}\n'
        if not mips:
            code += 'dsb ish\n.inst 0xd508751f\ndsb ish\nisb\n'
        return code

    loader += copy_image('app') + copy_image('debug')
    for i, name in enumerate(names[1:4], 1):
        loader += copy_image(name)
        if mips:
            loader += address(25, base) + f'jalr $25\nnop\naddiu $8,$0,{40 + i}\nbne $2,$8,fail\nnop\n'
        else:
            loader += address(16, base) + f'blr x16\ncmp x0,#{40 + i}\nb.ne fail\n'
    if mips:
        loader += address(25, base + 0x20000) + 'jalr $25\nnop\naddiu $8,$0,4\nbne $2,$8,fail\nnop\n'
        loader += 'addiu $9,$0,80\nb print\nnop\nfail:\naddiu $9,$0,70\nprint:\n'
        loader += address(8, 0xBF000900) + 'sb $9,0($8)\naddiu $9,$0,10\nsb $9,0($8)\nmove $4,$0\naddiu $2,$0,1\naddiu $25,$0,1\n.word 0x7000007f\nhalt:\nb halt\nnop\n'
    else:
        loader += address(16, base + 0x20000) + 'blr x16\ncmp x0,#4\nb.ne fail\nmov x0,#0\nb exit\nfail:\nmov x0,#1\nexit:\n'
        loader += 'adr x1,exit_block\nstr x0,[x1,#8]\nmov x0,#0x18\nhlt #0xf000\nhalt:\nb halt\n.balign 8\nexit_block:\n.dword 0x20026,0\n'
    for name in names:
        loader += f'.balign 8\nblob_{name}:\n.incbin "{name}.bin"\n'
    (root / 'loader.s').write_text(loader)
    loader_target = 'mips64-unknown-elf' if mips else triple
    flags = ['-march=vr4300', '-mabi=n64'] if mips else []
    run(args.assembler, '-target', loader_target, *flags, 'loader.s', '-o', 'loader.o')
    loader_base = 0xFFFFFFFF80100000 if mips else 0x40200000
    (root / 'loader.ld').write_text(f'SECTIONS {{ .text {loader_base} : {{ *(.text*) }} /DISCARD/ : {{ *(*) }} }}')
    run(args.linker, '-T', 'loader.ld', '-e', '_start', 'loader.o', '-o', 'loader.elf')
    if mips:
        command = [qemu, '-M', 'malta', '-cpu', 'R4000', '-m', '64M', '-bios', 'none',
                   '-kernel', 'loader.elf', '-display', 'none', '-serial', 'none', '-serial', 'none',
                   '-serial', 'stdio', '-monitor', 'none', '-no-reboot', '-semihosting']
    else:
        command = [qemu, '-M', 'virt', '-cpu', 'cortex-a57', '-nographic', '-semihosting', '-kernel', 'loader.elf']
    result = subprocess.run(command, cwd=root, text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=15)
    assert result.returncode == 0, (result.stdout, result.stderr)
    if mips:
        assert 'P\n' in result.stdout, (result.stdout, result.stderr)
    print('QEMU executed main, each overlay, callbacks, and the debug image')
else:
    print('QEMU absent; cross-image call relocations checked in place')

# The table overrides the command-line fallback group.
run(args.linker, '-DENABLE', '-T', 'images.ld', '-e', 'app_fn', 'ignored=combined.o',
    '-o', 'app=table-override.bin')
assert (root / 'table-override.bin').read_bytes() == (root / 'app.bin').read_bytes()
# A partial link must preserve distinct same-named sections and rebuild one table.
run(args.linker, '-r', combined_object, '-o', 'partial.o')
assert '.cross.groups' in Elf(root / 'partial.o').sections
run(args.linker, '-DENABLE', '-T', 'images.ld', '-e', 'app_fn', 'partial.o', '-o', 'app=partial.bin')
assert (root / 'partial.bin').read_bytes() == (root / 'app.bin').read_bytes()
# Without a table, name=file gives exactly the same image selection.
run(args.linker, '-DENABLE', '-T', 'images.ld', '-e', 'app_fn',
    *[f'{name}={obj}' for name, obj in zip(names, objects)],
    *[item for name in names for item in ['-o', f'{name}=named-{name}.bin']])
for name in names:
    assert (root / ('named-' + name + '.bin')).read_bytes() == (root / (name + '.bin')).read_bytes()

# GNU ld cannot select unique section instances by compilation group; the
# equivalent script selects the per-image input objects instead.
gnu = shutil.which('mips64-elf-ld' if mips else 'aarch64-linux-gnu-ld')
objcopy = shutil.which('llvm-objcopy')
if gnu and objcopy:
    equivalent = 'SECTIONS {\n'
    for i, name in enumerate(names):
        text = elf.sections[name + '.text']
        data = elf.sections[name + '.data']
        bss = elf.sections[name + '.bss']
        p = (0x100 + text[5] + 7 + 15) // 16 * 16
        equivalent += f'{name}.text {text[3]} : AT(0x100) {{ {name}.o(.text*) }}\n'
        equivalent += f'{name}.data {data[3]} : AT({p}) {{ {name}.o(.data* .rodata*) }}\n'
        equivalent += f'{name}.bss {bss[3]} (NOLOAD) : {{ {name}.o(.bss* COMMON) }}\n'
        equivalent += f'{name}_start = {text[3]}; {name}_end = {bss[3] + bss[5]};\n'
    equivalent += '.reginfo : { *(.reginfo) }\n.MIPS.abiflags : { *(.MIPS.abiflags) }\n}\n'
    (root / 'gnu.ld').write_text(equivalent)
    run(gnu, '--no-check-sections', '-T', 'gnu.ld', '-e', 'app_fn', *objects, '-o', 'gnu.elf')
    for name in names:
        run(objcopy, '-O', 'binary', '-j', name + '.text', '-j', name + '.data', 'gnu.elf', 'gnu-' + name + '.bin')
        assert (root / ('gnu-' + name + '.bin')).read_bytes() == (root / (name + '.bin')).read_bytes(), name
    print('GNU ld/objcopy raw images agree byte for byte')
else:
    print('GNU binutils absent; independent address and relocation checks passed')


# Entry, keep and SHF_GNU_RETAIN are independent roots.
# Exported positions use the layout after collection.
ret = 'jr $31\nnop\n' if mips else 'ret\n'
gc_object = assemble(('.set noreorder\n' if mips else '') +
    '.text\n.globl _start\n_start:\n' + ret +
    '.section .text.dead,"ax",@progbits\n' + ret +
    '.section .data.keep,"aw",@progbits\n.long 0x11223344\n' +
    '.section .data.export,"aw",@progbits\n.long 0x55667788\n' +
    '.section .data.retain,"aR",@progbits\n.long 0x12345678\n' +
    '.section .unplaced,"a",@progbits\n.long 0xdeadbeef\n', 'gc')
(root / 'gc.ld').write_text(f'''image app (.v = {base}) {{
 text {{ *(.text*) }};
 [[keep]] kept {{ *(.data.keep) }};
 exported {{ *(.data.export) }};
 global exported_start = app.exported.v;
 retained {{ *(.data.retain) }};
 rest {{ *(.data .bss .reginfo .MIPS.abiflags) }};
}}
''')
run(args.linker, '-T', 'gc.ld', '-e', '_start', 'app=' + gc_object,
    '-o', 'gc.elf', fail='.unplaced')
run(args.linker, '--gc-sections', '-T', 'gc.ld', '-e', '_start', 'app=' + gc_object, '-o', 'gc.elf')
gc = Elf(root / 'gc.elf')
assert gc.sections['app.text'][5] == (8 if mips else 4)
assert gc.contents('app.kept') == struct.pack(order + 'I', 0x11223344)
assert 'app.exported' not in gc.sections
assert gc.symbols['exported_start'] == gc.sections['app.retained'][3]
assert gc.contents('app.retained') == struct.pack(order + 'I', 0x12345678)
assert '.unplaced' not in gc.sections
# An image whose name has no matching group selects ungrouped inputs.
run(args.linker, '--gc-sections', '-T', 'gc.ld', '-e', '_start', gc_object, '-o', 'default.elf')
assert Elf(root / 'default.elf').contents('app.kept') == gc.contents('app.kept')


if mips:
    # Address-sized entries and absolute relocations in both ELF classes
    # and byte orders, including partial-link transport.
    for elf64, little in [(False, True), (True, False), (True, True)]:
        w = 8 if elf64 else 4
        entries = (20 + w - 1) // w * w
        source = (f'.section .data.group,"aw",@progbits\nvalue:\n' +
                  ('.dword value\n' if elf64 else '.word value\n') +
                  f'.section .cross.groups,"e",@progbits\n.balign {w}\n' +
                  f'.long 1,1,1,{entries + 2 * w}\n.long 0\n.balign {w}\n.long 0\n.balign {w}\n' +
                  ('.dword value\n' if elf64 else '.word value\n') + '.ascii "g\\0"\n')
        stem = f'table-{elf64}-{little}'
        (root / (stem + '.s')).write_text(source)
        target = ('mips64' if elf64 else 'mips') + ('el' if little else '') + '-unknown-elf'
        run(args.assembler, '-target', target, '-march=vr4300', '-mabi=' + ('n64' if elf64 else '32'),
            stem + '.s', '-o', stem + '.o')
        (root / (stem + '.ld')).write_text('image g (.v = 0x80000400) { data { *(.data.group) }; }\n'
                                         'image rest (.v = 0) { rest { *:*(*) }; }')
        run(args.linker, '-r', stem + '.o', '-o', stem + '-r.o')
        run(args.linker, '-T', stem + '.ld', stem + '-r.o', '-o', 'g=' + stem + '.bin')
        assert (root / (stem + '.bin')).read_bytes() == (0x80000400).to_bytes(w, 'little' if little else 'big')


small = assemble('.section .a,"a",@progbits\n.byte 1,2,3\n'
                 '.section .b,"a",@progbits\n.byte 4,5\n.bss\n.space 5\n'
                 '.section .debug_info,"",@progbits\n.long 0\n', 'small')
(root / 'small.ld').write_text('''image tiny (.v = 0x102) {
 [[keep]] [[align(8)]] a { *(.a) };
 assert(.v == 0x10b && .p == 0x10b, "default load counter");
 .p = 0x110;
 b { *(.b) };
 [[noload]] bss { *(.bss) };
 global bound = .v;
 empty { *(.absent) };
 assert(tiny.empty.size == 0 && tiny.empty.v == bound, "empty fields");
}
local = tiny.p;
image metadata (.v = bound, .p = local) { rest { *:*(*) }; }
image empty (.v = 0) {}
''')
run(args.linker, '-T', 'small.ld', 'tiny=' + small, '-o', 'tiny=small.bin', '-o', 'empty=empty.bin', '-o', 'small.elf')
assert (root / 'small.bin').read_bytes() == bytes([1, 2, 3, 0, 0, 0, 0, 0, 4, 5])
assert (root / 'empty.bin').read_bytes() == b''
small_elf = Elf(root / 'small.elf')
assert small_elf.symbols['bound'] == 0x112
assert 'local' not in small_elf.symbols
(root / 'repeated.ld').write_text('''image tiny (.v = 0x1000, .p = 0) {
 repeated { *(.a) };
 before = tiny.repeated.v;
 .v = 0x2000;
 repeated { *(.b) };
 assert(before == 0x1000 && tiny.repeated.v == 0x2000 && tiny.repeated.size == 2, "eager repeated description");
 [[noload]] rest { *:*(*) };
}
''')
run(args.linker, '-T', 'repeated.ld', 'tiny=' + small, '-o', 'tiny=repeated.bin')
assert (root / 'repeated.bin').read_bytes() == bytes([1, 2, 3, 4, 5])
# size() measures where it stands, so blocks can be placed down from a ceiling.
down = assemble('.section .bss.hot,"aw",@nobits\n.balign 8\n.space 6\n'
                '.section .bss.hot.b,"aw",@nobits\n.balign 4\n.space 3\n'
                '.section .bss.warm,"aw",@nobits\n.balign 16\n.space 20\n'
                '.section .sbss,"aw",@nobits\n.balign 4\n.space 4\n'
                '.data\n.byte 9\n', 'down')
(root / 'down.ld').write_text('''image tiny (.v = 0x1000, .p = 0) {
 data { *(.data) };
 .v = (0x2000 - size(*(.bss.hot*))) & ~0xf;
 [[noload]] hot { *(.bss.hot*) };
 assert(size(*(.bss.hot*)) == 0, "placed inputs are not measured");
 .v = (tiny.hot.v - size(*(.bss*) *(.sbss) *(.bss.warm))) & ~0xf;
 [[noload]] warm { *(.bss*) *(.sbss) *(.bss.warm) };
 assert(tiny.hot.v == 0x1ff0 && tiny.hot.size == 11, "hot below the ceiling");
 assert(tiny.warm.v == 0x1fd0 && tiny.warm.size == 24, "warm below hot");
 [[noload]] rest { *:*(*) };
}
''')
run(args.linker, '-T', 'down.ld', 'tiny=' + down, '-o', 'tiny=down.bin')
assert (root / 'down.bin').read_bytes() == bytes([9])
# Check the memory extent independently of the NOBITS file offsets. A
# file-backed section above the zero-fill run needs its own load header.
for mode, header, counter, payload in [
        ('implicit', '', '', ''), ('explicit', ', .p = 0x800', '', ''),
        ('counter', '', '.p = 0x800;', ''), ('mixed', '', '', 'bytes { u32(0x98765432); };')]:
    script = f'''image arena (.v = 0x8000{header}) {{
        {counter} {payload}
        .v = 0x6120;
        [[noload]] upper {{ *(.bss.hot*) }};
        [[noload, end_at(arena.upper.v), align(16)]] lower {{ *(.bss.warm .sbss) }};
        [[noload]] rest {{ *:*(*) }};
    }}'''
    (root / 'extent.ld').write_text(script)
    run(args.linker, '-T', 'extent.ld', down, '-o', 'extent.elf')
    extent = Elf(root / 'extent.elf')
    low = extent.sections['arena.lower'][3]
    high = max(h[3] + h[5] for name, h in extent.sections.items()
               if name.startswith('arena.') and h[1] == 8)
    zero, = [load for load in extent.loads if load[3] == 0]
    offset, virt, phys, _, memory, flags, alignment = zero
    assert low < extent.sections['arena.upper'][3]
    assert (virt, phys, memory) == (low, 0x800 if mode in ('explicit', 'counter') else low, high - low)
    assert flags & 2 and offset % alignment == virt % alignment
    if payload:
        load, = [load for load in extent.loads if load[3]]
        assert load[1:5] == (0x8000, 0x8000, 4, 4)
        assert extent.data[load[0]:load[0] + 4] == struct.pack(order + 'I', 0x98765432)
# The trial base affects the counter expression. The final pass alone owns
# the assignments, assertions, and deferred data fields.
(root / 'end.ld').write_text('''image tiny (.v = 0x500, .p = 3) {
 count = 0;
 [[end_at(0x122), align(4)]] payload {
     global start_here = .;
     count += 1;
     *(.a)
     . += start_here == 0 ? 1 : 5;
     *(.a .b)
     u16(trailer);
     assert(start_here > 0 && count == 1, "provisional values escaped");
 };
 global trailer = .v;
 assert(tiny.payload.v == 0x114 && tiny.payload.size == 12, "aligned down");
 assert(.p == 16 && trailer == 0x120, "final counters");
 [[noload, end_at(trailer + size(*(.bss)))]] rest { *(.bss) };
 assert(tiny.rest.v == trailer && .p == 16, "noload counter");
}
''')
run(args.linker, '-T', 'end.ld', 'tiny=' + small, '-o', 'end.elf')
anchored = Elf(root / 'end.elf')
assert anchored.symbols['start_here'] == 0x114
assert anchored.contents('tiny.payload') == bytes([1, 2, 3, 0, 0, 0, 0, 0, 4, 5]) + struct.pack(order + 'H', 0x120)
(root / 'begin.ld').write_text('image tiny (.v = 0x102) { global begin = .v; a { *(.a) }; [[noload]] rest { *:*(*) }; }')
run(args.linker, '--gc-sections', '-T', 'begin.ld', 'tiny=' + small, '-o', 'tiny=begin.bin')
assert (root / 'begin.bin').read_bytes() == b''
(root / 'select.ld').write_text(f'global ov3_end = 0; image selected (.v = {base}, .p = 0) {{ '
                              'text { ov2:*(.text) }; rest { *:*(*) }; }')
run(args.linker, '-T', 'select.ld', combined_object, '-e', 'ov2_fn', '-o', 'select.elf')
selected = Elf(root / 'select.elf')
assert selected.symbols['ov2_fn'] == base
assert selected.symbols['app_fn'] >= base + selected.sections['selected.text'][5]


# Definitions take qualified and quoted link names, at every level.
(root / 'part').mkdir(exist_ok=True)
(root / 'part' / 'limits.x').write_text('#define LIMIT 0x40\n')
(root / 'scopes.ld').write_text("""#include <limits.x>
sys::limit = LIMIT;
global sys::module::start = 0x100 + sys::limit;
image tiny (.v = sys::module::start) {
    a { hidden sys::inside = .; *(.a) sys::count = . - sys::inside; };
    [[noload]] rest { *:*(*) };
    global "sys::module::end" = .v;
    global plain = sys::count ? sys::module::start : 0;
}
""")
run(args.linker, '-I', 'part', '-T', 'scopes.ld', 'tiny=' + small, '-o', 'scopes.elf', '-o', 'tiny=scopes.bin',
    '--dependency-file=scopes.d')
symbols = Elf(root / 'scopes.elf').symbols
assert symbols['sys::module::start'] == symbols['plain'] == symbols['sys::inside'] == 0x140, symbols
assert symbols['sys::module::end'] > 0x140, symbols
rule, *empty = (root / 'scopes.d').read_text().splitlines()
targets, inputs = (part.split() for part in rule.split(': '))
assert targets == ['scopes.elf', 'scopes.bin'], rule
assert set(inputs) == {small, 'scopes.ld', 'part/limits.x'}, rule
assert sorted(empty) == sorted(name + ':' for name in inputs), empty


def error(text, expected, *options):
    (root / 'error.ld').write_text(text + '\nglobal ov3_end = 0;\n')
    return run(args.linker, '-T', 'error.ld', 'combined.o', '-o', 'error.elf', *options, fail=expected)


error('image app (.v = 0) { [[end_at(3)]] all { *:*(*) . += 4; }; }', 'does not fit below end_at')
error('image app (.v = 0) { [[end_at(16)]] a { . += (. & 1) + 1; }; all { *:*(*) }; }',
      'end_at placement did not converge')
error('image app (.v = 0) { [[end_at(app.a.size)]] a { *:*(*) }; }', 'used before its definition')
error('image app (.v = 0) {}', 'allocated input section is not placed')
error('image app (.v = 0) { a::b { *:*(*) }; }', 'expected an assignment')
error('image app (.v = 0) { all { *:*(*) }; } a::b { }', 'expected an assignment or image')
error('image app (.v = 0) { all { *:*(*) }; } a:: b = 1;', 'expected an assignment or image')
error('image app (.v = 0) { text { absent:*(.text) }; }', "unknown group 'absent'")
error('image app (.v = 0) { .v = size(absent:*(.text)); text { *:*(*) }; }', "unknown group 'absent'")
error('image app (.v = 0) { [[align(3)]] text { *:*(*) }; }', 'alignment must be a nonzero power of two')
error('image app (.v = 0) { text { *:*(*) }; assert(0, "too large"); }', 'too large')
error('image app (.v = 0) { text { *:*(*) }; assert(0, "app" ": too "\n "large"); }', 'app: too large')
error('image app (.v = later) { text { *:*(*) }; } later = 4;', "name 'later' used before its definition")
error('image app (.v = app.text.v) { text { *:*(*) }; }', 'used before its definition')
error('image app (.v = 0) {} image app (.v = 4) {}', "duplicate image 'app'")
error('image app (.v = 0) {} image rom (.v = 4) { text { *:*(*) };', "expected '}' to close image 'rom'")
error('image app (.v = 0) { text { *:*(*) }; assert(0, bare); }', 'expected a quoted assertion message')
error('image app (.v = 0) { text { *:*(*) }; assert(1, "ok") }', "expected ';'")
error('image app (.v = 0) { text { *:*(*) }; .v = align(.v, 0); }', 'alignment must be a nonzero power of two')

run(args.linker, '-DENABLE', '-T', 'images.ld', 'combined.o', '-o', 'absent=unknown.bin', fail="unknown image 'absent'")
(root / 'bad.h').write_text('\n\nassert(0, "included failure");\n')
r = error('#include "bad.h"\nimage app (.v = 0) { text { *:*(*) }; }', 'included failure')
assert 'bad.h:3:' in r.stderr, r.stderr
r = error('#define FAIL assert(0, "macro failure");\nimage app (.v = 0) { text { *:*(*) };\nFAIL\n}', 'macro failure')
assert 'error.ld:3:' in r.stderr, r.stderr

corrupt = bytearray((root / 'combined.o').read_bytes())
metadata = Elf(root / 'combined.o').sections['.cross.groups']
corrupt[metadata[4]:metadata[4] + 4] = (2).to_bytes(4, 'big' if mips else 'little')
(root / 'corrupt.o').write_bytes(corrupt)
run(args.linker, '-DENABLE', '-T', 'images.ld', 'corrupt.o', '-o', 'corrupt.elf', fail='invalid .cross.groups header')
# Excluded metadata still requires its header and a section-bearing symbol.
empty_table = assemble(f'.section .cross.groups,"e",@progbits\n.balign {width}\n', 'empty-table')
run(args.linker, empty_table, '-o', 'bad.elf', fail='invalid .cross.groups section')
first = (20 + width - 1) // width * width
reference = assemble('.section .a,"a",@progbits\nreference: .byte 1\n' +
    f'.section .cross.groups,"e",@progbits\n.balign {width}\n' +
    f'.long 1,1,1,{first + 2 * width}\n.long 0\n.balign {width}\n.long 0\n.balign {width}\n' +
    ('.dword reference\n' if wide else '.word reference\n') + '.ascii "g\\0"\n', 'reference')
reference_elf = Elf(root / reference)
missing_symbols = bytearray(reference_elf.data)
struct.pack_into(order + 'I', missing_symbols, reference_elf.section_headers['.symtab'] + 4, 0)
relocation = reference_elf.sections['.rela.cross.groups' if wide else '.rel.cross.groups']
struct.pack_into(order + ('Q' if wide else 'I'), missing_symbols, relocation[4] + (8 if wide else 4),
                 257 if wide else 2)
(root / 'missing-symbols.o').write_bytes(missing_symbols)
run(args.linker, 'missing-symbols.o', '-o', 'bad.elf', fail='invalid .cross.groups section reference')
if mips:
    (root / 'x86.s').write_text('.text\n.globl _start\n_start: .byte 0xc3\n')
    run(args.assembler, '-target', 'x86_64-unknown-linux-gnu', 'x86.s', '-o', 'x86.o')
    run(args.linker, 'x86.o', '-o', 'x86.elf')
    unknown = bytearray((root / 'x86.o').read_bytes())
    struct.pack_into('<H', unknown, 18, 0xffff)
    (root / 'unknown.o').write_bytes(unknown)
    run(args.linker, 'unknown.o', '-o', 'bad.elf', fail='ELF machine 65535 is not supported')

print(args.target + ': grouped and named inputs, overlays, raw/ELF outputs, partial links, and diagnostics passed')
