# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Image formats over linked sections and relocated fields."""
from pathlib import Path
import struct
import subprocess
import sys
import zlib

arch, assembler, linker, catalog_linker, directory = sys.argv[1:]
root = Path(directory).resolve()
root.mkdir(exist_ok=True, parents=True)
target, machine = {'mips': ('mips64-unknown-elf', 8), 'aarch64': ('aarch64-none-elf', 183),
                   'x86_64': ('x86_64-unknown-linux-gnu', 62)}[arch]
options = ['-march=mips64', '-mabi=n64'] if arch == 'mips' else []
order = '>' if arch == 'mips' else '<'


def run(*args, fail=None):
    result = subprocess.run(args, cwd=root, text=True, capture_output=True)
    if fail:
        assert result.returncode > 0 and fail in result.stderr, (args, result.stderr, fail)
    else:
        assert result.returncode == 0, (args, result.stderr)


def assemble(name, text):
    (root / (name + '.s')).write_text(text)
    run(assembler, '-target', target, *options, name + '.s', '-o', name + '.o')


def link(script, *args, inputs=('start.o',), tool=linker, fail=None):
    (root / 'layout.ld').write_text(script)
    run(tool, '-T', 'layout.ld', '-e', 'launch', *inputs, *(args or ('-o', 'file')), fail=fail)


def data(name='file'):
    return (root / name).read_bytes()


assemble('start', '''
.section .start,"ax",@progbits
.globl launch
launch: .long 0x12345678
''')
start = struct.pack(order + 'I', 0x12345678)
link('/* catalog */\n  format catalog(tag = 0x53) { u8(tag); sections(image); }',
     fail='layout.ld:2:3: error: an output script without image layout requires named outputs')
assemble('pointers', '''
.section .pointers,"aw",@progbits
.quad launch+4
.long launch
.long marker
.quad launch+8
.quad constant
''')
# The page break leaves an odd number of fixups on the second page.
pages = '''
format pages(base = origin, boundary, enabled = 1) {
    fixups entries [[from(image), where(enabled)]];
    sections all [[from(image), where(size != 0)]];
    sections writable [[from(image), where(writable && loaded)]];
    sections code [[from(image), where(executable && matches(".text"))]];
    [[name(".reloc"), align(boundary)]] reloc {
        records(entries, group(address >> 12)) {
            mark(begin);
            u32le((address & ~0xfff) - base);
            u32le(end[index] - begin[index]);
            records(group) {
                assert(kind == abs32 || kind == abs64, "invalid kind");
                u16le((kind == abs64 ? 0xa000 : 0x3000) | (address & 0xfff));
            }
            pad(align(., 4));
            mark(end);
        }
    };
    u16le(image.machine); u32le(image.entry);
    u32le(image.v); u32le(image.p); u32le(image.size);
    u16le(image.reloc.size); u8(all.count); u8(code.count);
    u16le(sum(writable, align(size, 16)));
    u32le(entries.first); u32le(entries.last);
    records(all) {
        mark(field); text(name, 8); pad(field[index] + 8);
        u32le(address); u32le(load); u16le(size); u16le(align);
        u8(loaded | (writable << 1) | (executable << 2)); u8(index);
        u16le(raw[index]);
    }
    records(all) { mark(raw); contents(); }
    records(entries, group(address >> 12)) {
        u8(index); u8(group.count); u32le(address);
        records(group) { u8(index); u8(width); u32le(target); }
    }
}
global constant = 17;
image app [[format(pages, boundary = unit), entry(app.code.v + 2)]] (.v = 0x4000, .p = 0) {
    origin = .v;
    [[align(4), name(".text")]] code { *(.start) };
    .v = 0x4ff0;
    [[name(".data"), align(8)]] pointers { *(.pointers) };
    [[noload]] zero { . += 5; };
    global marker = app.code.v + 12;
    unit = 16;
}
'''
inputs = ('start.o', 'pointers.o')
link(pages, '-o', 'file', '-o', 'app=named', inputs=inputs)
pointers = struct.pack(order + 'QIIQQ', 0x4004, 0x4000, 0x400c, 0x4008, 17)
reloc = struct.pack('<II4HIIHH', 0, 16, 0xaff0, 0x3ff8, 0x3ffc, 0, 0x1000, 12, 0xa000, 0)
header = struct.pack('<HIIIIHBBHII', machine, 0x4002, 0x503c, 76, 76, 28, 4, 1, 32, 0x4ff0, 0x5000)
sections = [(b'.text', 0x4000, 0, 4, 4, 5), (b'.data', 0x4ff0, 8, 32, 8, 3),
            (b'zero', 0x5010, 40, 5, 1, 2), (b'.reloc', 0x5020, 48, 28, 16, 1)]
directory_bytes = b''.join(struct.pack('<8sIIHHBBH', *row, i, offset)
                     for i, (row, offset) in enumerate(zip(sections, [128, 132, 164, 164])))
groups = (struct.pack('<BBIBBIBBIBBI', 0, 3, 0x4ff0, 0, 8, 0x4004, 1, 4, 0x4000, 2, 4, 0x400c)
          + struct.pack('<BBIBBI', 1, 1, 0x5000, 3, 8, 0x4008))
expected = header + directory_bytes + start + pointers + reloc + groups
assert data() == data('named') == expected, (data().hex(), expected.hex())

# Parameters are bound once at the end of each image, even for defaults
# that read names reassigned by the next image. Declaration order is free.
twice = '''
tag = 0;
image a [[format(packet, length = .v - a.start_v)]] (.v = 0x10) {
    tag = 7; code { *(.start) };
}
image b [[format(packet, tag = tag + 4, length = b.code.size)]] (.v = 0x40) {
    tag = 9; code { u8(0xcc); };
}
format packet(length, tag = tag) {
    sections list [[from(image)]];
    tail { u8(tag); };
    u8(length); u8(tag); u8(image.start_v); u8(image.start_p);
    u8(image.code.size); u8(image.size); u8(image.entry); u8(list.count);
    sections(image);
}
'''
link(twice, '-o', 'a=a.bin', '-o', 'b=b.bin', '-o', 'both.elf')
assert data('a.bin') == bytes([4, 7, 16, 16, 4, 5, 16, 2]) + start + b'\x07'
assert data('b.bin') == bytes([1, 13, 64, 64, 1, 2, 16, 2, 0xcc, 13])
assert data('both.elf').startswith(b'\x7fELF') and b'a.tail\0' in data('both.elf')

# Sort after relocation. Stable ties retain their payload, and fixups
# follow the entries including an offset within each entry.
assemble('rows', '''
.section .rows,"a",@progbits
.long launch+32,1,launch+8
.long 12,2,3
.long launch,4,5
.long launch,6,7
''')
sorted_script = '''
sections rows [[from("a*"), section("app.table")]];
fixups fields [[section("*.table"), where(width == 4)]];
image app (.v = 0x1000) {
    code { *(.start) };
    [[sort_entries(12, read32(0))]] table { *(.rows) };
    extra {
        records(fields) { u32be(address); u32be(target); }
        records(rows) { contents(); }
    };
}
output bytes {
    records(rows) { contents(); }
    records(fields) { u32be(address); u32be(target); }
    sections(app, "app.extra");
    u64be(sum(fields, 0xffffffffffffffff));
}
'''
def sorted_link(script, fail=None):
    link(script, '-o', 'bytes=file', inputs=('start.o', 'rows.o'), fail=fail)


sorted_link(sorted_script)
rows = struct.pack(order + '12I', 12, 2, 3, 0x1000, 4, 5, 0x1000, 6, 7, 0x1020, 1, 0x1008)
fields = struct.pack('>8I', 0x1010, 0x1000, 0x101c, 0x1000, 0x1028, 0x1020, 0x1030, 0x1008)
assert data() == rows + fields + fields + rows + struct.pack('>Q', (1 << 64) - 4), data().hex()
sorted_link(sorted_script.replace('12, read32(0)', '13, read32(0)'), 'positive size dividing')
sorted_link(sorted_script.replace('read32(0)', 'read64(5)'), 'read outside')
assemble('pc', '.section .pc,"a",@progbits\n.long launch - .\n')
link('image app (.v = 0) { code { *(.start) }; [[sort_entries(4, .)]] bad { *(.pc) }; }',
     inputs=('start.o', 'pc.o'), fail='PC-relative relocation')

# Statements share the section's counters and checksums see relocated bytes.
mixed = r'''
image app (.v = 0x3010, .p = 4) {
    packet {
        mark(first);
        u8(last - first); text("A\0"); fill(1, 0x7e);
        *(.start)
        mark(body);
        u32be(.); u16le(.p); u16(last - .);
        slot = 3;
        u8(slot); slot = 4;
        decimal(slot); hex(15, 2);
        pad(align(., 8), 0xcc);
        mark(last);
        u32be(checksum(crc32, first, last));
    };
}
'''
link(mixed, '-o', 'app=file')
mixed_bytes = (b'\x18A\0~' + start + struct.pack('>I', 0x3018) + b'\x10\0'
               + struct.pack(order + 'H', 10) + b'\x0340f' + b'\xcc' * 4)
assert data() == mixed_bytes + struct.pack('>I', zlib.crc32(mixed_bytes)), data().hex()
link(mixed.replace('packet {', '[[noload]] packet {'), '-o', 'app=file', fail='loadable section')
link(mixed.replace('last - first', 'missing'), '-o', 'app=file', fail="name 'missing'")

link('''
image app (.v = 0) {
    code { *(.start) };
    [[sort_entries(10, read64(2) + read16(0))]] records {
        u16(2); u64(0x100000001); u16(1); u64(0x100000000);
    };
    [[sort_entries(1, ~.)]] reverse { text("abc"); };
}
''', '-o', 'app=file')
assert data() == start + struct.pack(order + 'HQHQ', 1, 0x100000000, 2, 0x100000001) + b'cba'

# A section reads a prefix. Later matches are diagnosed even for fixed fields.
late = '''
sections rows [[from("app")]];
image app (.v = 0) {
    code { *(.start) };
    info { u32le(rows.count); };
    late { u8(1); };
}
'''
link(late, fail="later section 'app.late'")
link(late.replace('from("app")', 'where(matches("code"))'), '-o', 'app=file')
assert data() == start + b'\1\0\0\0\1'
link('''
fixups f;
global constant = 1;
image app (.v = 0) {
    code { *(.start) };
    info { records(f) { u8(index); } };
    late { global marker = .; *(.pointers) };
}
''', inputs=inputs, fail="later section 'app.late'")
assemble('forward', '.section .ref,"a",@progbits\n.long launch\n')
forward = '''
fixups pointers;
image app (.v = 0x1000) {
    slot { *(.ref) };
    values { records(pointers) { u32le(address); u32le(target); } };
    code { *(.start) };
}
'''
link(forward, '-o', 'app=file', inputs=('start.o', 'forward.o'))
assert data() == struct.pack(order + 'I', 0x100c) + struct.pack('<II', 0x1000, 0x100c) + start
link(forward.replace('u32le(target)', 'decimal(target)'), inputs=('start.o', 'forward.o'),
     fail='fixup target has not been placed')
link('image app (.v = 0) { code { *(.start) }; } output bad { contents(); }',
     '-o', 'bad=file', fail='contents requires a section row')

# A link scope exposes its image's section names, bytes and fixups.
(root / 'child.ld').write_text('''
image inner (.v = 0x300) {
    [[name(".code")]] code { *(.start) };
    slot { *(.ref) };
}
''')
link('''
link child ("child.ld");
sections s [[from("ch*"), section("inner.*")]];
fixups f [[from("child")]];
output list {
    records(s) { text(name); contents(); }
    u8(f.count); u32be(f.first); u32be(sum(f, target));
}
''', '-o', 'list=file', inputs=('child=start.o', 'child=forward.o'))
assert data() == (b'.code' + start + b'slot' + struct.pack(order + 'I', 0x300)
                  + struct.pack('>BII', 1, 0x304, 0x300))

catalog = 'image app [[format(catalog)]] (.v = 0) { code { *(.start) }; }'
strings = r'format label(a = "A\n", b = "") { text(a); text(b); }'
link(catalog.replace('catalog', r'label, b = "B\t"') + '\n' + strings)
assert data() == b'A\nB\t'
link(strings + '\n' + catalog.replace('catalog', r'label, a = "\"\\\0"'))
assert data() == b'"\\\0'
link(strings + '\n' + catalog.replace('catalog', r'label, a = "\x"'), fail='unknown escape')
link('format numeric(x) { u8(x); }\n' + catalog.replace('catalog', 'numeric, x = "launch"'))
assert data() == b'\0'

link(catalog, tool=catalog_linker)
assert data() == b'S' + start
override = 'format catalog() [[replaces]] { text("custom"); sections(image); }\n'
link(override + catalog, tool=catalog_linker)
assert data() == b'custom' + start
link(override.replace('[[replaces]]', '') + catalog, tool=catalog_linker, fail='requires [[replaces]]')
link(override + catalog, fail='no shipped format')
for name in ('binary', 'elf', 'text'):
    link(f'format {name}() {{}}\n' + catalog, fail='cannot redeclare built-in')
for change, message in [
        ('catalog', 'missing format parameter'),
        ('catalog, different = 0', 'unknown format parameter'),
        ('catalog, x = 1, x = 2', 'duplicate format argument'),
        ('catalog, 1', 'expected a name')]:
    link('format catalog(x) { u8(x); }\n' + catalog.replace('catalog', change), fail=message)
link('format catalog(x, x) {}\n' + catalog, fail='duplicate format parameter')
link('format catalog() {} format catalog() {}\n' + catalog, fail='duplicate format')

# Equal keys on opposite sides of a different key form distinct groups.
# The group cursor survives both an inner sum and a records(group) loop.
link('''
image app (.v = 0x100) {
    code { *(.start) };
    empty {};
    [[noload]] space { . += 1; };
    data { u8(3); };
}
sections runs [[from("app")]];
output groups {
    records(runs, group(loaded)) {
        u8(index); u8(sum(runs, loaded)); u8(group.count);
        records(group) { u8(index); }
        u16be(address);
    }
}
''', '-o', 'groups=file')
assert data() == bytes.fromhex('00 03 02 00 01 0100  01 03 01 02 0104  02 03 01 03 0105')

# The same table is valid after all of its contributors have been placed.
link('''
symbols names [[from("app"), name("launch")]];
image app (.v = 0x80) {
    code { *(.start) };
    names { records(names) { text(name); u32be(address); } };
}
''', '-o', 'app=file')
assert data() == start + b'launch' + struct.pack('>I', 0x80)
link('''
symbols names [[from("app"), name("launch")]];
image app (.v = 0x80) {
    names { records(names) { text(name); } };
    code { *(.start) };
}
''', fail="later section 'app.code'")

# Copy previously linked sections into a generated one in declaration order.
link('''
link z ("child.ld");
link a ("child.ld");
sections previous [[from("a", "z"), section("inner.code")]];
format joined() {
    sections previous [[from(image)]];
    records(previous) { contents(); }
}
image out [[format(joined)]] (.v = 0x1000) {
    local { *(.start) };
    combined {
        mark(begin);
        records(previous) { contents(); }
        assert(. - begin == 8, "unexpected size");
    };
}
''', inputs=('start.o', 'z=start.o', 'z=forward.o', 'a=start.o', 'a=forward.o'))
assert data() == start * 3

link('''
image app [[format(elf), entry(launch)]] (.v = 0x8000) {
    [[name(".code")]] code { *(.start) };
}
''', '-o', 'app=single.elf', '-o', 'combined.elf')
assert b'.code\0' in data('single.elf') and b'app.code\0' not in data('single.elf')
assert b'app.code\0' in data('combined.elf')

# Defaults that measure input selections belong to each application.
assemble('byte', '.section .start,"ax",@progbits\n.byte 3\n')
link('''
format incoming(n = size(*(.start))) {
    part { *(.start) };
    u8(n); sections(image);
}
image a [[format(incoming)]] (.v = 0) {}
image b [[format(incoming)]] (.v = 0) {}
''', '-o', 'a=a', '-o', 'b=b', inputs=('a=start.o', 'b=byte.o'))
assert data('a') == b'\4' + start and data('b') == b'\1\3'

# Static PIE is a property of the applied format. An unused definition
# must leave ordinary images alone, including on machines without PIE.
pie = """
format movable() [[pie]] {
    u8(image.bits); u8(image.big_endian);
    sections(image, "*.rela");
}
"""
link(pie + catalog, tool=catalog_linker)
assert data() == b'S' + start
layout = pie + """
image app [[format(movable)]] (.v = 0x1000) {
    code { *(.start) };
    [[align(8)]] pointer { *(.ptr) };
    [[align(8)]] rela { *(.rela.dyn) };
    dynamic { *(.dynstr .dynsym .hash .gnu.hash .dynamic) };
}
"""
assemble("ptr", '.section .ptr,"aw",@progbits\n.quad launch+4\n')
if arch == "mips":
    link(layout.replace(".rela.dyn", ".rel.dyn"), inputs=("start.o", "ptr.o"))
    # n64 REL32 followed by R_MIPS_64 in the same record.
    assert data() == struct.pack(">BBQQ", 64, 1, 0x1008, 0x1203)
else:
    link(layout, inputs=("start.o", "ptr.o"))
    relocation = 1027 if arch == "aarch64" else 8
    assert data() == struct.pack("<BBQQQ", 64, 0, 0x1008, relocation, 0x1004)

if arch == 'mips':
    target, options = 'mips-unknown-elf', ['-march=vr4300', '-mabi=32']
    assemble('o32', '''
.section .part,"a",@progbits
.globl launch
launch: .long launch+7
''')
    link('''
format address() {
    fixups list [[from(image)]];
    records(list) { u32le(target); u8(kind == abs32); u8(width); }
}
image app [[format(address)]] (.v = 0x80000000) { part { *(.part) }; }
''', inputs=('o32.o',))
    assert data() == struct.pack('<IBB', 0x80000007, 1, 4)
