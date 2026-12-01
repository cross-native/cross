# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Records, containers, link scopes, and named object formats."""
from pathlib import Path
import shutil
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

if not mips:
    layout('native.ld', '''
image pe [[format(pe), base(0x400000), entry(pe.code.v), subsystem(10)]] (.v = 0x401000) {
    code { *(.piece) };
}
image coff [[format(coff)]] (.v = 0) { code { *(.piece) }; }
image macho [[format(macho), base(0x100000000), entry(macho.code.v), flags(1)]] (.v = 0x100004000) {
    code { *(.piece) };
}
''')
    run(linker, '-T', 'native.ld', 'pe=part.o', 'coff=part.o', 'macho=part.o',
        '-o', 'pe=out.efi', '-o', 'coff=out.obj', '-o', 'macho=out.macho')
    pe, coff, macho = map(data, ['out.efi', 'out.obj', 'out.macho'])
    assert pe[:2] == b'MZ'
    offset, = struct.unpack_from('<I', pe, 0x3c)
    assert pe[offset:offset+4] == b'PE\0\0'
    assert struct.unpack_from('<I', pe, offset + 24 + 16) == (0x1000,)
    assert struct.unpack_from('<Q', pe, offset + 24 + 24) == (0x400000,)
    assert struct.unpack_from('<H', pe, offset + 24 + 68) == (10,)
    assert pe[0x200:0x204] == b'\x11\x22\x33\x44'
    assert struct.unpack_from('<HH', coff) == (0xaa64 if arch == 'aarch64' else 0x8664, 1)
    assert coff[20:28] == b'.code\0\0\0' and coff[60:] == pe[0x200:0x204]
    assert struct.unpack_from('<I', macho) == (0xfeedfacf,)
    assert struct.unpack_from('<I', macho, 12) == (2,)
    assert struct.unpack_from('<Q', macho, 32 + 72 + 24) == (0x100004000,)
    thread = 32 + 72 + 152
    assert struct.unpack_from('<Q', macho, thread + 16 + (32 if arch == 'aarch64' else 16) * 8) == (0x100004000,)
    assert macho[(0x4000 if arch == 'aarch64' else 0x1000):][:4] == pe[0x200:0x204]
    if reader := shutil.which('llvm-readobj'):
        run(reader, '--file-headers', '--sections', 'out.efi', 'out.obj', 'out.macho')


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


for statement, diagnostic in [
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
