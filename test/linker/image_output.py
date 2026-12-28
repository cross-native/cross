# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Records, containers, link scopes, and named object formats."""
from pathlib import Path
import struct
import subprocess
import sys
import zlib

arch, assembler, linker, directory = sys.argv[1:]
root = Path(directory).resolve()
root.mkdir(parents=True, exist_ok=True)
mips = arch == 'mips'
target = {'mips': 'mips-unknown-elf', 'aarch64': 'aarch64-none-elf',
          'x86_64': 'x86_64-unknown-linux-gnu'}[arch]
options = ['-march=vr4300', '-mabi=32'] if mips else []
endian = '>' if mips else '<'


def run(*command, fail=None):
    result = subprocess.run(command, cwd=root, capture_output=True, text=True)
    if fail is None:
        assert result.returncode == 0, (command, result.stderr)
    else:
        assert result.returncode != 0 and fail in result.stderr, (command, result.stderr)


def assemble(name, source):
    (root / f'{name}.s').write_text(source)
    run(assembler, '-target', target, *options, f'{name}.s', '-o', f'{name}.o')
    return f'{name}.o'


def layout(name, script):
    (root / name).write_text(script)


def data(name):
    return (root / name).read_bytes()


assemble('core', '''
.section .text.entry,"ax",@progbits
.globl launch
.type launch,@function
launch: .long 0x12345678
.size launch, .-launch
.section .text.bridge,"ax",@progbits
.globl bridge, _alias
_alias:
.type bridge,@function
bridge: .long 0x76543210
.size bridge, .-bridge
.space 4
.type bridged,@function
bridged: .long 0x10203040
.size bridged, .-bridged
.section .extra,"a",@progbits
.byte 9,8,7
''')
assemble('addon', '''
.section .data.refer,"aw",@progbits
.globl launch_addon
launch_addon: .long bridge
''')
layout('core.ld', '''
ENTRY(launch)
SECTIONS {
    .program 0x4000 : { *(.text.entry .text.bridge) }
    .extra 0x8000 : { KEEP(*(.extra)) }
    /DISCARD/ : { *(*) }
}
''')
layout('addon.ld', '''
ENTRY(launch_addon)
SECTIONS {
    .data 0x4000 : { *(.data.refer) }
    /DISCARD/ : { *(*) }
}
''')
layout('compose.ld', r'''
symbols needed [[inputs, undefined, from("addon"), where(binding == 1), sort(name), unique(name)]];
link core [[gc_sections, roots(needed)]] ("core.ld");
link addon [[imports(core)]] ("addon.ld");
symbols functions [[from("core"), section(".program"), name("b*", "l*", "_a*"), code,
                    sort(address), unique(address), prefer(size != 0), gaps(4)]];
output raw {
    sections(core, ".program");
}
output packed {
    u32be(end); u16le(functions.count); u16be(functions.last - functions.first);
    records(functions, 2) { u32be(address); u32le(names[index]); }
    records(functions) { mark(names); u8(prefix(4, 9)); suffix(4, 9); u8(0); }
    mark(end);
    fill(3, 0xa5);
    pad(align(.p, 16), 0x5a);
    sections(core, ".extra"); sections(addon);
}
output listing [[format(text)]] {
    text("EXTERN(\n");
    records(needed) { text("  "); text(name); text("\n"); }
    text(")\n");
    records(functions) {
        text(name); text("\t"); hex(address, 4); text("\t"); decimal(size);
        text("\t"); decimal(binding); text("\t"); decimal(type); text("\n");
    }
}
''')
run(linker, '-T', 'compose.ld', 'core=core.o', 'addon=addon.o',
    '-o', 'raw=raw.bin', '-o', 'packed=packed.bin', '-o', 'listing=listing.txt')
assert data('raw.bin') == struct.pack(endian + '4I', 0x12345678, 0x76543210, 0, 0x10203040)
front_coded = b'\0launch\0\0bridge\0\0\0\0bridged\0\0\0'
index = struct.pack('>I', 0x4000) + struct.pack('<I', 32)
index += struct.pack('>I', 0x4008) + struct.pack('<I', 48)
index += struct.pack('>I', 0x4010) + struct.pack('<I', 59)
end = 32 + len(front_coded)
expected = struct.pack('>I', end) + struct.pack('<H', 5) + struct.pack('>H', 16)
expected += index + front_coded + b'\xa5' * 3
expected += b'\x5a' * (-len(expected) % 16)
expected += b'\x09\x08\x07' + struct.pack(endian + 'I', 0x4004)
assert data('packed.bin') == expected, data('packed.bin').hex()
assert data('listing.txt') == (
    b'EXTERN(\n  bridge\n)\nlaunch\t4000\t4\t1\t2\nbridge\t4004\t4\t1\t2\n'
    b'\t4008\t0\t0\t0\nbridged\t400c\t4\t0\t2\n\t4010\t0\t0\t0\n'
)

assemble('part', '.section .piece,"ax",@progbits\n.byte 0x11,0x22,0x33,0x44\n')
assemble('other', '.section .piece,"ax",@progbits\n.byte 1,2,3,4\n')
layout('named.ld', '''
image first [[format(elf), entry(first.code.v + 1), flags(97)]] (.v = 0x4000, .p = 0) {
    code { *(.piece) };
}
image second [[format(binary)]] (.v = 0x9000, .p = 0) { code { *(.piece) }; }
output header { u32be(first.start_v); u16le(first.code.size); u8(second.p); sections(first); }
''')
run(linker, '-T', 'named.ld', 'first=part.o', 'second=other.o', '-o', 'first=first.elf',
    '-o', 'second=second.bin', '-o', 'second=second-copy.bin',
    '-o', 'header=header.bin', '-o', 'both.elf')
elf = data('first.elf')
assert elf[:4] == b'\x7fELF'
assert struct.unpack_from(endian + ('I' if mips else 'Q'), elf, 24) == (0x4001,)
assert struct.unpack_from(endian + 'I', elf, 36 if mips else 48) == (97,)
assert b'first.code\0' in elf and b'second.code\0' not in elf
assert b'second.code\0' in data('both.elf')
assert data('second.bin') == data('second-copy.bin') == b'\x01\x02\x03\x04'
assert data('header.bin') == b'\x00\x00\x40\x00\x04\x00\x04\x11\x22\x33\x44'

# The same scoped layout handles both a plain input and a partial link
# carrying its own group table, even when an embedded group names the image.
run(linker, '-r', 'first=part.o', 'second=other.o', '-o', 'pieces.o')
layout('pieces.ld', '''
image first (.v = 0x1000) {
    total = size(*(.piece));
    contents { *(.piece) };
    assert(first.contents.size == total, "bare measurement");
}
''')
layout('shared-layout.ld', '''
link left ("pieces.ld");
link right ("pieces.ld");
output joined { sections(left, "first.contents"); sections(right, "first.contents"); }
''')
run(linker, '-T', 'shared-layout.ld', 'left=part.o', 'right=pieces.o', '-o', 'joined=joined.bin')
assert data('joined.bin') == bytes.fromhex('11223344 11223344 01020304')
layout('pieces.ld', '''
image first (.v = 0) {
    selected { second:*(.piece) };
    remainder { *:*(.piece) };
}
''')
layout('chosen.ld', '''
link right ("pieces.ld");
output chosen { sections(right, "first.selected", "first.remainder"); }
''')
run(linker, '-T', 'chosen.ld', 'right=pieces.o', '-o', 'chosen=chosen.bin')
assert data('chosen.bin') == bytes.fromhex('01020304 11223344')

# Scope values drive the first image expression, participate in object
# relocation, and stay independent across repeated uses of the layout.
assemble('setting', '.section .setting,"a",@progbits\n.long origin\n')
layout('setting.ld', '''
assert(DEFINED(origin) && !DEFINED(late), "definition order");
image payload (.v = origin) {
    content { u32(.); *(.setting) };
    assert(payload.content.v == origin, "initial address");
}
''')
layout('settings.ld', '''
base = 0x3400;
link lower [[define(origin, base + 16)]] ("setting.ld");
link upper [[define(origin, base + 32)]] ("setting.ld");
output joined { sections(lower, "payload.content"); sections(upper, "payload.content"); }
''')
run(linker, '--defsym=origin=3', '-T', 'settings.ld', '--defsym=late=1',
    'lower=setting.o', 'upper=setting.o', '-o', 'joined=settings.bin')
assert data('settings.bin') == struct.pack(endian + '4I', 0x3410, 0x3410, 0x3420, 0x3420)
layout('setting.ld', '''
origin = origin + 4;
image payload (.v = origin) { content { u32(.); *(.setting) }; }
''')
run(linker, '-T', 'settings.ld', 'lower=setting.o', 'upper=setting.o', '-o', 'joined=settings.bin')
assert data('settings.bin') == struct.pack(endian + '4I', 0x3414, 0x3410, 0x3424, 0x3420)
layout('setting.ld', 'SECTIONS { origin = 7; .payload : { *(.setting) } }')
layout('settings.ld', '''link child [[define(origin, 9)]] ("setting.ld");
output joined { sections(child, ".payload"); }''')
run(linker, '-T', 'settings.ld', 'child=setting.o', '-o', 'joined=settings.bin')
assert data('settings.bin') == struct.pack(endian + 'I', 9)

for format_name in ('coff', 'macho', 'other'):
    layout('unsupported.ld', f'image missing [[format({format_name})]] (.v = 0) {{}}')
    run(linker, '-T', 'unsupported.ld', 'part.o', '-o', 'missing=unsupported.bin',
        fail=f"output format '{format_name}' is not supported by the image language yet")

assemble('tiles', '''
.section .text.start,"ax",@progbits
.globl start_tiles
start_tiles: .4byte image_end
.section .text.unused,"ax",@progbits
.globl unused_tile
unused_tile: .4byte 0xfeedface
.section .rodata.z,"a",@progbits
.byte 2
.section .rodata.a,"a",@progbits
.byte 1
.section .rodata.pool.str1.1,"aMS",@progbits,1
.asciz "pool"
''')
assemble('excluded', '.section .rodata.outside,"a",@progbits\n.byte 3\n')
tile_script = '''image tiles (.v = 0x4000, .p = 0x200) {
    global beginning = .v;
    global load_beginning = .p;
    unused { *(.text.unused) };
    assert(tiles.unused.v == beginning && tiles.unused.p == load_beginning, "empty positions");
    assert(tiles.unused.size == 0, "unused section size");
    code { *(.text.start) };
    numbers { KEEP(INPUT_SECTION_FLAGS (SHF_ALLOC & !0x20)
                   EXCLUDE_FILE(excluded.o) *:*(SORT_BY_NAME(.rodata.*))) };
    [[keep]] strings { INPUT_SECTION_FLAGS (SHF_MERGE & SHF_STRINGS) *:*(.rodata.*) };
    [[keep]] other { *:*(.rodata.outside) };
    global image_end = .v;
    assert(.p == 0x20c, "collected image size");
}
'''
tile_link = (linker, '--fatal-warnings', '--gc-sections', '-e', 'start_tiles')
tile_inputs = ('tiles=tiles.o', 'other=excluded.o')
layout('tiles.ld', tile_script)
run(*tile_link, '-T', 'tiles.ld', *tile_inputs, '-o', 'tiles=tiles.bin', '-o', 'tiles.elf')
assert data('tiles.bin') == struct.pack(endian + 'I', 0x400c) + b'\x01\x02pool\0\x03'
assert b'unused_tile\0' not in data('tiles.elf')

layout('missing-size.ld', tile_script + 'global missing = size(*:*(.text.unused));\n')
line = tile_script.count('\n') + 1
image_hint = "keep its input with [[keep]] on the section or extern(...)"
run(*tile_link, '-T', 'missing-size.ld', *tile_inputs, '-o', 'tiles=missing.bin',
    fail=f"missing-size.ld:{line}:1: error: input section '.text.unused' was removed by --gc-sections; {image_hint}")
layout('optional-size.ld', tile_script + 'assert(size(*:*(optional(.text.unused))) == 0, "optional");\n')
run(*tile_link, '-T', 'optional-size.ld', *tile_inputs, '-o', 'tiles=optional.bin')
assert data('optional.bin') == data('tiles.bin')

layout('missing-symbol.ld', tile_script + 'global bad =\n    unused_tile;\n')
run(*tile_link, '-T', 'missing-symbol.ld', *tile_inputs, '-o', 'tiles=missing.bin',
    fail=f"missing-symbol.ld:{line}:1: error: symbol 'unused_tile' was removed by --gc-sections; {image_hint}")

layout('gnu-gc.ld', '''ENTRY(start_tiles)
SECTIONS {
    .code 0x4000 : { *(.text*) }
    image_end = .;
    result =
        unused_tile;
}
''')
run(linker, '--gc-sections', '-T', 'gnu-gc.ld', 'tiles.o', '-o', 'gnu-gc.elf',
    fail="gnu-gc.ld:5:5: error: symbol 'unused_tile' was removed by --gc-sections; keep its input section with KEEP(...)")
run(linker, '--gc-sections', '-u', 'unused_tile', '-T', 'gnu-gc.ld', 'tiles.o', '-o', 'gnu-gc.elf')
assert b'unused_tile\0' in data('gnu-gc.elf')

layout('misplaced.ld', 'image tiles (.v = 0) { code { SORT_BY_ALIGNMENT(*)(.text*) }; }')
run(linker, '-T', 'misplaced.ld', 'tiles.o', '-o', 'tiles=misplaced.bin',
    fail="unexpected 'SORT_BY_ALIGNMENT' in image input description")


if mips:
    # Synthetic cartridge data exercises the CIC checksum's carry and rotation.
    payload = b''.join(struct.pack('>I', (i * 0x6142e381) & 0xffffffff) for i in range(0x40000))
    (root / 'payload.dat').write_bytes(payload)
    assemble('payload', '.section .payload,"a",@progbits\n.incbin "payload.dat"\n')
    layout('rom.ld', r'''
image program (.v = 0x80000400, .p = 0x1000) { data { *(.payload) }; }
output cartridge {
    u32be(0x80371240); u32be(0xf); u32be(program.data.v); u32be(0);
    u64be(checksum(n64_6102, program.start_p, program.p));
    fill(8);
    text("CHECKSUM FIXTURE    ");
    pad(0x40);
    fill(0xfc0, 0x5a);
    sections(program);
    assert(.p == 0x101000, "ROM extent");
    mark(check);
    text("123456789");
    mark(check_end);
    u32le(checksum(crc32, check, check_end));
    u32be(checksum(sum32, check, check_end));
}
''')
    run(linker, '-T', 'rom.ld', 'program=payload.o', '-o', 'cartridge=fixture.z64')
    rom = data('fixture.z64')
    assert rom[:16] == struct.pack('>4I', 0x80371240, 15, 0x80000400, 0)
    assert rom[0x20:0x34] == b'CHECKSUM FIXTURE    '
    assert rom[0x40:0x1000] == b'\x5a' * 0xfc0 and rom[0x1000:0x101000] == payload
    # Calculate using Python integers and an explicit carry, independently of ld.
    modulus = 2**32
    seed = 0xf8ca4ddc
    s, carry, inverted, rotation_sum, mix, digest = [seed] * 6
    for (word,) in struct.iter_unpack('>I', payload):
        overflow, s = divmod(s + word, modulus)
        carry += overflow
        inverted ^= word
        bits = word % 32
        high, low = divmod(word << bits, modulus)
        rotated = low | high
        rotation_sum = (rotation_sum + rotated) % modulus
        mix ^= rotated if word < mix else s ^ word
        digest += rotation_sum ^ word
    assert rom[16:24] == struct.pack('>2I', s ^ (carry % modulus) ^ inverted,
                                     rotation_sum ^ mix ^ (digest % modulus))
    assert rom[0x101009:] == struct.pack('<I', zlib.crc32(b'123456789')) + struct.pack('>I', sum(b'123456789'))


layout('fold.ld', """
fold weighted(u16le) {
    state sum = 0;
    state weight = 0;
    step { sum = sum + word; weight = weight + sum; }
    return weight;
}
output packet {
    u32le(checksum(weighted, 4, end));
    u16le(0x1234); u16le(5); mark(end);
    u32le(checksum(weighted, end, end));
}
""")
run(linker, '-T', 'fold.ld', 'part.o', '-o', 'packet=fold.bin')
assert data('fold.bin') == struct.pack('<IHHI', 0x246d, 0x1234, 5, 0)

# Both checksum destinations start at zero. The second sees the first.
layout('patch.ld', """
output packet {
    fill8(8, 255); u8(3); mark(end);
    patch32le(0, checksum(sum32, 0, end));
    patch16be(4, checksum(sum32, 0, end));
}
""")
run(linker, '-T', 'patch.ld', 'part.o', '-o', 'packet=patch.bin')
assert data('patch.bin') == struct.pack('<I', 513) + struct.pack('>HBBB', 516, 255, 255, 3)

for definition, diagnostic in [
    ('fold foo(u8) { step { x = word; } return 0; }', 'unknown fold state'),
    ('fold foo(u16be, 3) { step {} return 0; }', 'byte count'),
    ('fold sum32(u8) { step {} return 1; }', 'duplicate checksum'),
]:
    layout('invalid.ld', definition + ' output bad { u8(0); }')
    run(linker, '-T', 'invalid.ld', 'part.o', '-o', 'bad=invalid.bin', fail=diagnostic)

for statement, diagnostic in [
    ('u64be(checksum(n64_6102, 0, 8));', 'invalid range'),
    ('u8(256);', 'does not fit'),
    ('u32be(checksum(crc32, 0, 5));', 'range is outside'),
    ('u32be(checksum(missing, 0, 4));', 'unknown checksum'),
    ('u32be(absent[0]);', 'unknown indexed output label'),
    ('u32be(1); pad(3);', 'padding target is behind'),
    ('records(missing) {}', 'unknown symbol table'),
    ('mark(d); mark(d);', 'duplicate output label'),
]:
    layout('invalid.ld', 'output bad { ' + statement + ' }\n')
    run(linker, '-T', 'invalid.ld', 'part.o', '-o', 'bad=invalid.bin', fail=diagnostic)

assemble('slots', '''
.section .text.slots,"ax",@progbits
.globl slot_entry
slot_entry: .4byte 0x10203040
.section .data.slots,"aw",@progbits
.globl slot_data
slot_data: .4byte 0x50607080
.globl slot_constant
.set slot_constant, 17
''')
slots = '''
image slots (.v = 0x6000, .p = 0x100) {
    assert(DEFINED(slot_entry) && !DEFINED(first_word), "definition visibility");
    [[keep]] code {
        global first_word = .;
        *(.text.slots)
        assert(slot_entry == first_word && .p == 0x104, "placed object address");
        extra = 3;
        . += extra;
        u8(slot_constant);
        u16(. - slot_entry);
        u32(slot_entry);
        u64(0x0123456789abcdef);
        global inside_end = .;
    };
    global code_end = .v;
    global code_start = slots.code.v;
    global code_length = code_end - code_start;
    global load_end = .p;
    assert(DEFINED(extra) && DEFINED(code_end) && code_length == 22, "assigned values");
    [[align(4)]] data { *(.data.slots) };
    .v = .v + 16;
    global absolute_end = .v;
}
symbols markers [[from("slots"), section("slots.code"), name("*end", "*start", "first_word"), sort(name)]];
symbols absolute [[name("code_length", "load_end", "absolute_end"), sort(name)]];
output markers [[format(text)]] {
    records(markers) { text(name); text(" "); hex(address); text("\\n"); }
    records(absolute) { text(name); text(" "); hex(address); text("\\n"); }
}
'''
layout('slots.ld', slots)
run(linker, '-T', 'slots.ld', 'slots.o', '-e', 'slot_entry', '-o', 'slots=slots.bin', '-o', 'markers=markers.txt')
assert data('slots.bin') == (struct.pack(endian + 'I', 0x10203040) + b'\0\0\0\x11'
                            + struct.pack(endian + 'HIQ', 8, 0x6000, 0x0123456789abcdef)
                            + b'\0\0' + struct.pack(endian + 'I', 0x50607080))
assert data('markers.txt') == (b'code_end 6016\ncode_start 6000\nfirst_word 6000\ninside_end 6016\n'
                               b'absolute_end 602c\ncode_length 16\nload_end 116\n')
layout('backwards.ld', slots.replace('. += extra;', '. = . - 1;'))
run(linker, '-T', 'backwards.ld', 'slots.o', '-o', 'slots=bad.bin', fail='cannot move the location counter backwards')
layout('section-assert.ld', slots.replace('slot_entry == first_word', 'slot_entry != first_word'))
run(linker, '-T', 'section-assert.ld', 'slots.o', '-o', 'slots=bad.bin', fail='error: placed object address')
layout('early-address.ld', slots.replace('global first_word = .;', 'global first_word = slot_entry;'))
run(linker, '-T', 'early-address.ld', 'slots.o', '-o', 'slots=bad.bin', fail="section defining 'slot_entry' has not been placed")
layout('noload-data.ld', 'image slots (.v = 0) { [[noload]] unusable { u8(1); }; }')
run(linker, '-T', 'noload-data.ld', 'slots.o', '-o', 'slots=bad.bin', fail='data statements require a loadable section')

layout('mixed.ld', '''
image base [[format(binary)]] (.v = 0x4000, .p = 0) {
    text { *(.text.entry .text.bridge) };
    [[noload]] extra { *(.extra) };
    global base_end = base.text.v + base.text.size;
}
link helper [[imports(base), gc_sections, entry(launch_addon)]] ("addon.ld");
link worker [[gc_sections, entry("bridge")]] ("core.ld");
symbols scoped [[from("base", "helper", "worker"), name("base_end", "launch_addon", "bridge"), sort(name)]];
output mixed {
    sections(base);
    sections(helper);
    u8(scoped.count);
}
''')
run(linker, '-T', 'mixed.ld', '-e', 'launch', 'base=core.o', 'helper=addon.o', 'worker=core.o',
    '-o', 'mixed-base.elf', '-o', 'helper=helper.elf', '-o', 'worker=worker.elf',
    '-Map', 'helper=helper.map', '-Map=worker=worker.map', '-o', 'mixed=mixed.bin')
assert data('mixed.bin') == data('raw.bin') + struct.pack(endian + 'I', 0x4004) + b'\x06'
assert b'base.text\0' in data('mixed-base.elf') and b'launch_addon\0' not in data('mixed-base.elf')
assert b'base.text\0' not in data('helper.elf') and b'launch_addon\0' in data('helper.elf')
assert b'addon.o' in data('helper.map') and b'core.o' not in data('helper.map')
assert b'core.o' in data('worker.map') and b'addon.o' not in data('worker.map')
entry_size = 'I' if mips else 'Q'
assert struct.unpack_from(endian + entry_size, data('helper.elf'), 24) == (0x4000,)
assert struct.unpack_from(endian + entry_size, data('worker.elf'), 24) == (0x4000,)
assert b'launch\0' not in data('worker.elf') and b'bridge\0' in data('worker.elf')
run(linker, '-T', 'mixed.ld', 'base=core.o', 'helper=addon.o', 'worker=core.o', '-Map', 'helper=only.map')
assert data('only.map') == data('helper.map')
run(linker, '-T', 'compose.ld', 'core=core.o', 'addon=addon.o', '-o', 'core=core-scope.elf',
    '-Map', 'addon=addon-scope.map')
assert b'.program\0' in data('core-scope.elf') and b'.data' in data('addon-scope.map')
run(linker, '-T', 'compose.ld', 'core=core.o', 'addon=addon.o', '-Map', 'missing=missing.map',
    fail="unknown link scope 'missing' in -Map")
run(linker, '-T', 'compose.ld', 'core=core.o', 'addon=addon.o', '-o', 'core=collision.elf',
    '-Map', 'core=collision.elf', fail="several outputs use 'collision.elf'")

# Follow aliases when checking an existing destination. A new file can
# also be named through two spellings of its parent directory.
def hard_link(name, target):
    path = root / name
    path.unlink(missing_ok=True)
    path.hardlink_to(root / target)

for protected in ('core.o', 'compose.ld', 'addon.ld'):
    hard_link('alias.out', protected)
    run(linker, '-T', 'compose.ld', 'core=core.o', 'addon=addon.o',
        '-Map', 'addon=alias.out', fail="input file is the same as output 'alias.out'")
(root / 'occupied').touch()
hard_link('occupied-alias', 'occupied')
run(linker, '-T', 'compose.ld', 'core=core.o', 'addon=addon.o', '-o', 'core=occupied',
    '-Map', 'addon=occupied-alias', fail="several outputs use 'occupied-alias'")
(root / 'subdir').mkdir(exist_ok=True)
run(linker, '-T', 'compose.ld', 'core=core.o', 'addon=addon.o', '-Map', 'core=new.map',
    '-Map', 'addon=subdir/../new.map', fail="several outputs use 'subdir/../new.map'")

# A file opened by a child GNU layout can also alias its map.
layout('extra-input.ld', 'INPUT(other.o) SECTIONS { .packed : { *(.piece) } }')
layout('extra-scope.ld', 'link child ("extra-input.ld");')
hard_link('alias.out', 'other.o')
run(linker, '-T', 'extra-scope.ld', 'child=part.o', '-Map', 'child=alias.out',
    fail="input file is the same as output 'alias.out'")

# Both scopes can use their own section markers in relocations. An
# unconditional assignment in the importing layout also shadows an export.
assemble('marker', '.section .marks,"a",@progbits\n.long edge,shared_value\n')
layout('provider.ld', '''
hidden private_value = 7;
global shared_value = 0xa0;
image provider (.v = 0x9000) {
    hidden = 3;
    hidden { hidden edge = .; *(.marks) };
    assert(hidden == 3, "ordinary value named hidden");
}
''')
layout('consumer.ld', '''
assert(!DEFINED(edge) && !DEFINED(private_value), "scope-local definitions escaped");
global shared_value = 0xb0;
image consumer (.v = 0x7000) {
    hidden edge = .v;
    marks { *(.marks) };
}
''')
layout('visibility.ld', '''
link provider ("provider.ld");
link consumer [[imports(provider)]] ("consumer.ld");
symbols locals [[from("provider"), name("edge", "private_value"), where(binding == 0)]];
symbols exports [[from("provider"), name("shared_value"), where(binding == 1)]];
output addresses {
    assert(locals.count == 2 && exports.count == 1, "ELF symbol bindings");
    sections(provider, "provider.hidden"); sections(consumer, "consumer.marks");
}
''')
run(linker, '-T', 'visibility.ld', 'provider=marker.o', 'consumer=marker.o',
    '-o', 'addresses=addresses.bin', '-o', 'consumer=consumer.elf', '-Map', 'provider=provider.map')
assert data('addresses.bin') == struct.pack(endian + '4I', 0x9000, 0xa0, 0x7000, 0xb0)
assert b'edge = ' in data('provider.map') and b'private_value = ' in data('provider.map')
assert b'private_value\0' not in data('consumer.elf')

layout('executable-symbols.ld', r'''
symbols saved [[inputs, from("linked"), section(".program"), code, name("bridge*"), sort(address)]];
symbols unresolved [[inputs, from("linked"), undefined, name("bridge")]];
output saved [[format(text)]] {
    assert(unresolved.count == 0, "executable resolves the bridge");
    records(saved) {
        text(name); text(" "); hex(address); text(" "); decimal(size); text(" "); decimal(binding); text("\n");
    }
}
''')
run(linker, '-T', 'executable-symbols.ld', 'linked=worker.elf', 'unselected=addon.o', '-o', 'saved=saved.txt')
assert data('saved.txt') == b'bridge 4000 4 1\nbridged 4008 4 0\n'

(root / 'script-include').mkdir(exist_ok=True)
(root / 'script-include/nested').mkdir(exist_ok=True)
layout('script-include/nested/address.h', '''
#ifndef script$address
#define script$address
#define $SLOT ($BASE + 0x10)
#endif
''')
layout('script-include/memory.h', '#include "nested/address.h"\n#define $BODY code$ { *(.piece) };\n')
layout('preprocessed.ld', '''
#include <memory.h>
#if defined(script$address) && $BASE == 0x4000
image $cartridge (.v = $SLOT) {
    $BODY
    global end$ = .v;
    assert(end$ == 0x4014, "macro computed the base");
}
#endif
output $header { u32be($cartridge.code$.v); sections($cartridge); }
''')
for include in (('-I', 'script-include'), ('-Iscript-include',), ('--include-path=script-include',)):
    run(linker, *include, '-D$BASE=0x4000', '-T', 'preprocessed.ld', '$cartridge=part.o',
        '-o', '$header=preprocessed.bin')
    assert data('preprocessed.bin') == b'\0\0\x40\x10\x11\x22\x33\x44'

# ld predefines $::source::layout, which cc does not, so a header shared with
# source can keep its declarations from layouts. -U removes a definition. A
# layout that a link names has the command line's macros, not its parent's.
layout('script-include/shared.h', '''#pragma once
#define SHARED_SLOT 0x4000
#ifndef $::source::layout
$::static_assert(SHARED_SLOT != 0, "source only");
#endif
''')
layout('macro-child.ld', '''
#include "script-include/shared.h"
#if $::source::layout != 1 || defined(GONE) || defined(PARENT_ONLY) || !defined(COMMAND_LINE)
#error layout macros
#endif
image first (.v = SHARED_SLOT) { contents { *(.piece) }; }
''')
layout('macro-parent.ld', '''
#define PARENT_ONLY 1
link child ("macro-child.ld");
output macros { sections(child, "first.contents"); }
''')
run(linker, '-DGONE', '-UGONE', '-DCOMMAND_LINE', '-T', 'macro-parent.ld', 'child=part.o',
    '-o', 'macros=macros.bin')
assert data('macros.bin') == bytes.fromhex('11223344')
run(linker, '-DGONE', '-DCOMMAND_LINE', '-T', 'macro-parent.ld', 'child=part.o',
    '-o', 'macros=macros.bin', fail='layout macros')
# -D and -U apply in command-line order.
run(linker, '-UCOMMAND_LINE', '-DCOMMAND_LINE', '-T', 'macro-parent.ld', 'child=part.o',
    '-o', 'macros=macros.bin')

layout('forward-data.ld', '''
image slots (.v = 0x3ffc, .p = 0x200) {
    current = 1;
    header {
        u32(memory_end - load_end);
        u32(slot_entry);
        u16(.p - 0x200);
        u8(current);
        u8(DEFINED(later));
        u32(later);
    };
    current = 2;
    code { *(.text.slots) };
    data { *(.data.slots) };
    load_end = .v;
    later = 37;
    [[noload]] reserve { . += 12; };
    memory_end = .v;
}
output entry { u32be(DEFINED(slot_entry) ? slot_entry : 0); }
''')
run(linker, '-T', 'forward-data.ld', 'slots.o', '-e', 'slot_entry',
    '-o', 'slots=forward-data.bin', '-o', 'entry=entry-address.bin')
assert data('forward-data.bin') == (struct.pack(endian + 'IIHBBI', 12, 0x400c, 8, 1, 0, 37)
                                   + struct.pack(endian + 'II', 0x10203040, 0x50607080))
assert data('entry-address.bin') == struct.pack('>I', 0x400c)
